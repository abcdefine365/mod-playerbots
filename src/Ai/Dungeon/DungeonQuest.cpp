/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonQuest.h"

#include <algorithm>
#include <array>
#include <list>
#include <vector>

#include "AreaDefines.h"
#include "AttackAction.h"
#include "Creature.h"
#include "DungeonGuide.h"
#include "DungeonNav.h"
#include "GameObject.h"
#include "Group.h"
#include "InstanceScript.h"
#include "Map.h"
#include "ObjectMgr.h"
#include "Opcodes.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "QuestDef.h"
#include "SpellMgr.h"
#include "WorldSession.h"

namespace DungeonQuest
{
namespace
{
struct Chain
{
    uint32 intro;
    uint32 echoes;
    uint32 pit;
    uint32 path;
    uint32 deliverance;
    uint32 forgeEntrance;
    uint32 forgeExit;
    uint32 pitEntrance;
    uint32 general;
    uint32 pitExit;
    uint32 prisoner;
};

constexpr Chain Alliance = {24510, 24499, 24683, 24498, 24710, 37597, 38160, 36993, 37591, 38188, 36764};
constexpr Chain Horde = {24506, 24511, 24682, 24507, 24712, 37596, 38161, 36990, 37592, 38189, 36770};
constexpr uint32 BallAndChain = 201969;
constexpr uint32 QuickOpen = 6247;
constexpr uint32 RequiredPrisoners = 15;
constexpr uint32 Devourer = 1;
constexpr uint32 Garfrost = 0;
constexpr uint32 Tyrannus = 2;
constexpr uint32 PitProgress = 4;
constexpr uint32 FirstNecrolyte = 7;
constexpr uint32 SecondNecrolyte = 8;
constexpr uint32 PitLeader = 11;

using Members = std::array<Player*, 5>;

bool HasQuestOrReward(Player* player, uint32 id)
{
    QuestStatus status = player->GetQuestStatus(id);
    return status == QUEST_STATUS_INCOMPLETE || status == QUEST_STATUS_COMPLETE || status == QUEST_STATUS_REWARDED;
}

bool AllStarted(Members const& members, uint32 id)
{
    return std::all_of(members.begin(), members.end(), [id](Player* player) { return HasQuestOrReward(player, id); });
}

class QuestRoute final : public AttackAction
{
public:
    explicit QuestRoute(PlayerbotAI* ai) : AttackAction(ai, "dungeon quest") {}

    bool Update(Chain const& chain, Members const& members, InstanceScript* instance)
    {
        if (bot->GetMapId() == MAP_THE_FORGE_OF_SOULS)
        {
            if (!AllStarted(members, chain.intro))
                return false;

            if (!AllStarted(members, chain.echoes))
                return Visit(chain.forgeEntrance, chain.intro, chain.echoes);

            if (instance->GetBossState(Devourer) == DONE && !AllStarted(members, chain.pit))
                return Visit(chain.forgeExit, chain.echoes, chain.pit);

            return false;
        }

        if (!AllStarted(members, chain.pit))
            return false;

        if (!AllStarted(members, chain.path))
        {
            // The first player can arrive before the leader's grid is loaded. Engaging an entrance
            // necrolyte also starts the introduction. Follow the tank until the questgiver appears.
            if (!instance->GetData(PitProgress))
            {
                Creature* leader = bot->GetMap()->GetCreature(instance->GetGuidData(PitLeader));
                if (!leader || !leader->IsVisible())
                    return ApproachNecrolyte(members, instance);
            }
            return Visit(chain.pitEntrance, chain.pit, chain.path);
        }

        if (!AllStarted(members, chain.deliverance))
        {
            for (Player* member : members)
            {
                if (member->GetQuestStatus(chain.path) == QUEST_STATUS_INCOMPLETE &&
                    member->GetReqKillOrCastCurrentCount(chain.path, chain.prisoner) < RequiredPrisoners)
                    return Rescue(members);
            }

            // Do not leave the Garfrost platform before everyone has the Tyrannus objective.
            if (instance->GetData(Garfrost) == DONE)
                return Visit(chain.general, chain.path, chain.deliverance);
        }

        if (instance->GetData(Tyrannus) == DONE && !bot->GetQuestRewardStatus(chain.deliverance))
            return Visit(chain.pitExit, chain.deliverance, 0);

        return false;
    }

private:
    bool Visit(uint32 entry, uint32 turnIn, uint32 next)
    {
        if (next && HasQuestOrReward(bot, next))
            return true;

        // The two outro NPCs are not available until their scripted walks finish.
        botAI->SetNextCheckDelay(500);
        Creature* npc = bot->FindNearestCreature(entry, 145.0f);
        if (!npc || !npc->IsVisible() || !npc->IsQuestGiver())
        {
            // A party that finished its rescues after Garfrost must return to his platform.
            Position const platform(695.03f, -149.86f, 527.89f);
            if (!npc && (entry == Alliance.general || entry == Horde.general) && bot->GetExactDist(platform) > 80.0f)
                DungeonGuide::WalkStep(bot, platform);
            return true;
        }

        ObjectGuid guid = npc->GetGUID();
        if (!bot->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_QUESTGIVER) || !bot->IsWithinLOSInMap(npc))
        {
            if (!bot->isMoving() && botAI->CanMove())
                DungeonGuide::WalkStep(bot, npc->GetPosition());
            return true;
        }

        bot->StopMoving();
        if (!bot->GetQuestRewardStatus(turnIn))
        {
            if (!npc->hasInvolvedQuest(turnIn))
                return false;

            WorldPacket request(CMSG_QUESTGIVER_REQUEST_REWARD);
            request << guid << turnIn;
            bot->GetSession()->HandleQuestgiverRequestRewardOpcode(request);
            Quest const* quest = sObjectMgr->GetQuestTemplate(turnIn);
            if (!quest || bot->GetQuestStatus(turnIn) != QUEST_STATUS_COMPLETE || !bot->CanRewardQuest(quest, 0, false))
                return false;

            // None of these quests offers a choice of rewards.
            WorldPacket reward(CMSG_QUESTGIVER_CHOOSE_REWARD);
            reward << guid << turnIn << uint32(0);
            bot->GetSession()->HandleQuestgiverChooseRewardOpcode(reward);
            return true;
        }

        Quest const* quest = next ? sObjectMgr->GetQuestTemplate(next) : nullptr;
        if (!quest || !npc->hasQuest(next) || !bot->CanTakeQuest(quest, false) || !bot->CanAddQuest(quest, false))
            return false;

        WorldPacket accept(CMSG_QUESTGIVER_ACCEPT_QUEST);
        accept << guid << next << uint32(0);
        bot->GetSession()->HandleQuestgiverAcceptQuestOpcode(accept);
        return true;
    }

    bool CanLead(Members const& members) const
    {
        if (DungeonGuide::Tank(bot) != bot || !botAI->CanMove())
            return false;

        for (Player* member : members)
            if (member->GetHealthPct() < 65.0f || !member->IsStandState() ||
                (PlayerbotAI::IsHeal(member) && member->GetPowerPct(POWER_MANA) < 35.0f))
                return false;

        return true;
    }

    bool WaitForParty(Members const& members) const
    {
        return bot->isMoving() || std::any_of(members.begin(), members.end(),
                                              [this](Player* member) { return bot->GetExactDist(member) > 24.0f; });
    }

    bool ApproachNecrolyte(Members const& members, InstanceScript* instance)
    {
        if (!CanLead(members))
            return false;
        if (WaitForParty(members))
            return true;

        for (uint32 slot : {FirstNecrolyte, SecondNecrolyte})
        {
            Creature* enemy = bot->GetMap()->GetCreature(instance->GetGuidData(slot));
            if (!enemy || !enemy->IsAlive() || !bot->IsValidAttackTarget(enemy))
                continue;

            // The channeling necrolytes ignore proximity. A normal attack starts their encounter.
            if (bot->IsWithinMeleeRange(enemy) && bot->IsWithinLOSInMap(enemy))
                return Attack(enemy);

            return DungeonGuide::WalkStep(bot, enemy->GetPosition());
        }

        return false;
    }

    bool Rescue(Members const& members)
    {
        // The instance credits nearby group members. One opener keeps the party together.
        if (!CanLead(members))
            return false;
        if (WaitForParty(members))
            return true;

        botAI->SetNextCheckDelay(500);
        std::list<GameObject*> candidates;
        bot->GetGameObjectListWithEntryInGrid(candidates, BallAndChain, 155.0f);
        // Some chains have no prisoner. The rescue spell ignores prisoners whose emote was already cleared.
        static std::vector<uint32> const prisonerEntries = {36764, 36765, 36766, 36767, 36770, 36771, 36772, 36773};
        candidates.sort([this](GameObject* a, GameObject* b)
                        { return bot->GetExactDistSq(a) < bot->GetExactDistSq(b); });
        GameObject* closest = nullptr;
        for (GameObject* object : candidates)
        {
            if (!object->isSpawned() || object->getLootState() != GO_READY || object->GetGoState() != GO_STATE_READY ||
                object->HasGameObjectFlag(GO_FLAG_IN_USE) || object->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE))
                continue;

            std::list<Creature*> prisoners;
            object->GetCreatureListWithEntryInGrid(prisoners, prisonerEntries, 4.0f);
            if (std::any_of(prisoners.begin(), prisoners.end(),
                            [](Creature* npc) { return npc->IsAlive() && npc->GetUInt32Value(UNIT_NPC_EMOTESTATE); }))
            {
                closest = object;
                break;
            }
        }

        if (!closest)
            return false;

        SpellInfo const* spell = sSpellMgr->GetSpellInfo(QuickOpen);
        if (!spell)
            return false;

        // The triggered spell selects the nearest prisoner to its caster, not to the chain.
        if (!closest->IsAtInteractDistance(bot, spell) || bot->GetExactDist(closest) > 2.5f)
            return DungeonGuide::WalkStep(bot, closest->GetPosition());

        // Lock 86 uses Quick Open. The object casts its own rescue spell and awards credit.
        botAI->RemoveShapeshift();
        bot->StopMoving();
        if (bot->CastSpell(closest, QuickOpen, false) != SPELL_CAST_OK)
            return false;

        botAI->SetNextCheckDelay(1000);
        return true;
    }
};
}  // namespace

bool Update(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if ((bot->GetMapId() != MAP_THE_FORGE_OF_SOULS && bot->GetMapId() != MAP_PIT_OF_SARON) ||
        !bot->GetInstanceScript() || !bot->GetGroup() || bot->IsInCombat() || bot->GetVehicle() ||
        bot->IsNonMeleeSpellCast(false))
        return false;

    Members members{};
    size_t count = 0;
    TeamId team = bot->GetTeamId(true);
    for (GroupReference* ref = bot->GetGroup()->GetFirstMember(); ref; ref = ref->next())
    {
        Player* player = ref->GetSource();
        if (count == members.size() || !player || !player->IsInWorld() || !player->IsInMap(bot) || !player->IsAlive() ||
            player->IsInCombat() || !player->GetSession() || !player->GetSession()->IsHeadless() ||
            player->GetTeamId(true) != team)
            return false;

        members[count++] = player;
    }

    return count == members.size() &&
           QuestRoute(ai).Update(team == TEAM_ALLIANCE ? Alliance : Horde, members, bot->GetInstanceScript());
}
}  // namespace DungeonQuest
