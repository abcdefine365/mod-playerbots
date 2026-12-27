/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <list>
#include <map>
#include <vector>

#include "AllBattlegroundScript.h"
#include "Battleground.h"
#include "GameObject.h"
#include "Group.h"
#include "Map.h"
#include "MotionMaster.h"
#include "Opcodes.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "RandomPlayerbotMgr.h"
#include "ServerFacade.h"
#include "Spell.h"
#include "SpellHistory.h"
#include "WorldPacket.h"
#include "WorldSession.h"

namespace
{
constexpr uint32 Refreshment = 43987;
constexpr uint32 RefreshmentRankTwo = 58659;
constexpr uint32 Souls = 29893;
constexpr uint32 SoulsRankTwo = 58887;
constexpr uint32 UpdateMs = 500;
constexpr int32 LastStartMs = 16000;
constexpr int32 ReleaseMs = 4000;

struct Ritual
{
    uint8 casterClass;
    std::array<uint32, 2> spells;
    std::array<uint32, 2> portals;
    std::vector<uint32> results;
};

// The warlock's Improved Healthstone talent changes the soulwell entry.
std::array<Ritual, 2> const Rituals = {{
    {CLASS_MAGE, {RefreshmentRankTwo, Refreshment}, {193062, 186811}, {193061, 186812}},
    {CLASS_WARLOCK, {SoulsRankTwo, Souls}, {193168, 181622}, {193169, 193170, 193171, 181621, 183510, 183511}},
}};

struct Request
{
    ObjectGuid caster;
    uint32 spell = 0;
    uint32 started = 0;
    uint32 retry = 0;
    bool served = false;
};

struct Preparation
{
    uint32 elapsed = 0;
    uint32 next = 0;
    std::array<std::array<Request, 2>, PVP_TEAMS_COUNT> teams{};
};

bool Available(Player* player)
{
    if (!player->IsAlive() || player->IsInCombat() || player->GetVehicle() || player->GetTransport() ||
        player->IsInFlight() || player->IsFlying() || player->IsNonMeleeSpellCast(false) || player->IsGameMaster() ||
        player->IsBeingTeleported() || player->GetSession()->IsLoggingOut() || !player->GetGroup())
        return false;

    PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
    return ai && !IsSelfBot(player) && !ai->HasGameClientMaster() && sRandomPlayerbotMgr.IsRandomBot(player) &&
           ai->CanMove();
}

bool StandStill(Player* player)
{
    if (player->IsMounted())
    {
        WorldPacket cancel(CMSG_CANCEL_MOUNT_AURA);
        player->GetSession()->HandleCancelMountAuraOpcode(cancel);
        if (player->IsMounted())
            return false;
    }

    player->GetMotionMaster()->Clear();
    player->StopMoving();
    if (player->IsSitState())
        player->SetStandState(UNIT_STAND_STATE_STAND);
    return true;
}

bool CanHelp(Player* player, Player* caster)
{
    return player != caster && player->IsWithinDistInMap(caster, 25.0f) && player->IsInSameRaidWith(caster) &&
           Available(player) && player->IsWithinLOSInMap(caster);
}

// Both spells open five yards in front. Face the nearby group instead of the closed starting gate.
Player* FindDirection(Player* caster, std::vector<Player*> const& members)
{
    uint32 count = 0;
    Player* best = nullptr;
    float score = 100.0f;
    for (Player* member : members)
    {
        if (!CanHelp(member, caster))
            continue;
        ++count;
        // Several battlegrounds start everyone at exactly the same position.
        if (!best)
            best = member;
        float const distance = caster->GetExactDist2d(member);
        if (distance < 1.0f)
            continue;
        float const deviation = std::abs(distance - 5.0f);
        if (deviation < score)
        {
            score = deviation;
            best = member;
        }
    }
    return count >= 2 ? best : nullptr;
}

void Assist(Player* caster, GameObject* portal, std::vector<Player*> const& members)
{
    uint32 const required = portal->GetGOInfo()->summoningRitual.reqParticipants;
    uint32 const present = portal->GetUniqueUseCount();
    if (present >= required || portal->getLootState() != GO_READY)
        return;

    std::vector<Player*> helpers;
    for (Player* player : members)
        if (CanHelp(player, caster) && player->CanSeeOrDetect(portal) &&
            player->IsWithinLOS(portal->GetPositionX(), portal->GetPositionY(), portal->GetPositionZ() + 1.0f))
            helpers.push_back(player);

    std::sort(helpers.begin(), helpers.end(),
              [portal](Player* a, Player* b) { return a->GetExactDistSq(portal) < b->GetExactDistSq(portal); });
    uint32 needed = required - present;
    for (Player* helper : helpers)
    {
        if (!needed)
            break;

        PlayerbotAI* ai = GET_PLAYERBOT_AI(helper);
        if (!portal->IsWithinDistInMap(helper, portal->GetInteractionDistance()))
        {
            MotionMaster* motion = helper->GetMotionMaster();
            float x, y, z;
            if (!motion->GetDestination(x, y, z) || portal->GetExactDist(x, y, z) > 2.5f)
                motion->MovePoint(0, portal->GetPosition(), FORCED_MOVEMENT_RUN, 0.0f, true, false);
            ai->SetNextCheckDelay(1000);
            --needed;
            continue;
        }

        if (!StandStill(helper))
            continue;

        WorldPacket use(CMSG_GAMEOBJ_USE);
        use << portal->GetGUID();
        helper->GetSession()->HandleGameObjectUseOpcode(use);
        if (helper->GetCurrentSpell(CURRENT_CHANNELED_SPELL))
        {
            ai->SetNextCheckDelay(6000);
            --needed;
        }
    }
}

bool Served(Player* anchor, Ritual const& ritual)
{
    std::list<GameObject*> objects;
    anchor->GetGameObjectListWithEntryInGrid(objects, ritual.results, 75.0f);
    for (GameObject* object : objects)
        if (object->isSpawned() && object->getLootState() != GO_JUST_DEACTIVATED &&
            anchor->GetGroup()->IsMember(object->GetOwnerGUID()))
            return true;
    return false;
}

void Release(Request& request, Battleground* bg)
{
    if (request.caster.IsEmpty())
        return;
    auto const it = bg->GetPlayers().find(request.caster);
    if (it != bg->GetPlayers().end())
    {
        Player* player = it->second;
        if (player && player->IsInWorld() && !player->IsBeingTeleported() && GET_PLAYERBOT_AI(player) &&
            !IsSelfBot(player))
            if (Spell* cast = player->GetCurrentSpell(CURRENT_CHANNELED_SPELL))
                if (cast->m_spellInfo->Id == request.spell)
                    player->InterruptSpell(CURRENT_CHANNELED_SPELL);
    }
    request.caster.Clear();
}

void Arrange(Battleground* bg, std::vector<Player*> const& members, Request& request, Ritual const& ritual,
             uint32 elapsed)
{
    if (request.served || members.empty())
        return;

    if (!request.caster.IsEmpty() && elapsed >= request.started + 15000)
        Release(request, bg);

    // Give priority to any channel already in progress, including one begun by a human.
    for (Player* player : members)
    {
        Spell* cast = player->GetCurrentSpell(CURRENT_CHANNELED_SPELL);
        if (!cast)
            continue;
        uint32 const id = cast->m_spellInfo->Id;
        if (id != ritual.spells[0] && id != ritual.spells[1])
            continue;

        GameObject* portal = player->GetGameObject(id);
        if (!portal || !portal->isSpawned() || portal->GetOwnerGUID() != player->GetGUID() ||
            (portal->GetEntry() != ritual.portals[0] && portal->GetEntry() != ritual.portals[1]))
            continue;

        if (request.caster == player->GetGUID())
            if (PlayerbotAI* ai = GET_PLAYERBOT_AI(player))
                ai->SetNextCheckDelay(1000);
        if (bg->GetStartDelayTime() > 9000)
            Assist(player, portal, members);
        return;
    }

    if (elapsed < request.retry)
        return;

    request.retry = elapsed + 1500;
    // The first raid member can be hundreds of yards down the beach when a late caster arrives.
    Player* anchor = members.front();
    if (!request.caster.IsEmpty())
        for (Player* member : members)
            if (member->GetGUID() == request.caster)
            {
                anchor = member;
                break;
            }
    if (Served(anchor, ritual))
    {
        request.served = true;
        request.caster.Clear();
        return;
    }
    if (members.size() < 3 || bg->GetStartDelayTime() < LastStartMs)
        return;

    // Try the best learned rank first. The ordinary spell path checks cost, cooldown and preparation.
    for (uint32 spell : ritual.spells)
    {
        for (Player* player : members)
        {
            if (player->getClass() != ritual.casterClass || !player->HasSpell(spell) ||
                player->GetSpellHistory()->HasCooldown(spell) || !Available(player))
                continue;

            Player* direction = FindDirection(player, members);
            if (!direction || !StandStill(player))
                continue;

            if (player->GetExactDist2d(direction) >= 1.0f)
                ServerFacade::instance().SetFacingTo(player, direction);
            if (player->CastSpell(player, spell, false) != SPELL_CAST_OK)
                continue;

            request.caster = player->GetGUID();
            request.spell = spell;
            request.started = elapsed;
            request.retry = elapsed + 3000;
            GET_PLAYERBOT_AI(player)->SetNextCheckDelay(1000);
            return;
        }
    }
}

class BattlegroundSupplies final : public AllBattlegroundScript
{
public:
    BattlegroundSupplies()
        : AllBattlegroundScript("BattlegroundSupplies",
                                {ALLBATTLEGROUNDHOOK_ON_BATTLEGROUND_UPDATE, ALLBATTLEGROUNDHOOK_ON_BATTLEGROUND_START,
                                 ALLBATTLEGROUNDHOOK_ON_BATTLEGROUND_DESTROY})
    {
    }

    void OnBattlegroundUpdate(Battleground* bg, uint32 diff) override
    {
        if (bg->isArena() || bg->GetStatus() != STATUS_WAIT_JOIN || !bg->GetInstanceID())
            return;
        if (bg->GetStartDelayTime() <= ReleaseMs)
        {
            Finish(bg);
            return;
        }

        Preparation& prep = matches[bg->GetInstanceID()];
        prep.elapsed += diff;
        if (prep.elapsed < prep.next)
            return;
        prep.next = prep.elapsed + UpdateMs;

        std::array<std::vector<Player*>, PVP_TEAMS_COUNT> teams;
        for (auto const& [guid, player] : bg->GetPlayers())
        {
            if (!player || !player->IsInWorld() || !player->GetSession() || player->IsBeingTeleported() ||
                player->GetBattleground() != bg || player->GetMap() != bg->GetBgMap() || !player->GetGroup() ||
                player->GetBgTeamId() >= PVP_TEAMS_COUNT || player->GetTransport() || player->GetVehicle())
                continue;
            teams[player->GetBgTeamId()].push_back(player);
        }
        for (TeamId team : {TEAM_ALLIANCE, TEAM_HORDE})
            for (std::size_t i = 0; i < Rituals.size(); ++i)
                Arrange(bg, teams[team], prep.teams[team][i], Rituals[i], prep.elapsed);
    }

    void OnBattlegroundStart(Battleground* bg) override { Finish(bg); }

    void OnBattlegroundDestroy(Battleground* bg) override { matches.erase(bg->GetInstanceID()); }

private:
    void Finish(Battleground* bg)
    {
        auto const it = matches.find(bg->GetInstanceID());
        if (it == matches.end())
            return;
        for (auto& team : it->second.teams)
            for (Request& request : team)
                Release(request, bg);
        matches.erase(it);
    }

    // BattlegroundMgr updates and retires matches on the world thread. Never retain player or object pointers.
    std::map<uint32, Preparation> matches;
};
}  // namespace

void AddPlayerbotsBattlegroundSupplies() { new BattlegroundSupplies(); }
