/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "BotWintergrasp.h"

#include <algorithm>
#include <array>
#include <map>
#include <vector>

#include "Battlefield.h"
#include "BattlefieldMgr.h"
#include "Battleground.h"
#include "Config.h"
#include "Creature.h"
#include "GameTime.h"
#include "GossipDef.h"
#include "Group.h"
#include "Log.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "Opcodes.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "PlayerbotAIConfig.h"
#include "Playerbots.h"
#include "RandomPlayerbotMgr.h"
#include "ScriptedGossip.h"
#include "World.h"
#include "WorldPacket.h"
#include "WorldSession.h"

namespace
{
constexpr uint32 WintergraspZone = 4197;
constexpr uint32 MaxVolunteers = 120;
constexpr uint32 DefaultReserve = 20;
constexpr uint32 OpeningSeconds = 30;
constexpr uint32 StopRecruitmentMs = 120000;
constexpr uint32 TravelSeconds = 15;
constexpr uint32 RetrySeconds = 60;

struct Recruiter
{
    uint32 entry;
    float x;
    float y;
    float z;
};

// Faction queue NPCs in Dalaran, outside the battlefield.
constexpr std::array<Recruiter, PVP_TEAMS_COUNT> Recruiters = {{
    {32169, 5688.8f, 775.686f, 648.353f},
    {32170, 5925.7f, 573.607f, 661.17f},
}};

struct Trip
{
    TeamId team;
    time_t deadline;
};

struct War
{
    time_t recruitAfter = 0;
    std::map<ObjectGuid, Trip> traveling;
    std::map<ObjectGuid, time_t> retryAfter;
};

uint32 targetPerTeam = 0;
uint32 reserve = DefaultReserve;
War war;

bool Ready(Player* player)
{
    return player && player->GetSession() && !player->GetSession()->IsLoggingOut() && player->IsInWorld() &&
           !player->IsDuringRemoveFromWorld() && !player->IsBeingTeleported();
}

bool Autonomous(Player* player)
{
    PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
    return ai && !ai->GetMaster() && !player->GetOriginalGroup() && sRandomPlayerbotMgr.IsRandomBot(player);
}

bool CanVolunteer(Player* player)
{
    return Ready(player) && player->GetLevel() >= sWorld->getIntConfig(CONFIG_WINTERGRASP_PLR_MIN_LVL) &&
           !player->GetGroup() && !player->GetGroupInvite() && !player->IsGameMaster() && player->IsAlive() &&
           !player->IsInCombat() && !player->IsInFlight() && !player->IsFlying() && !player->IsRooted() &&
           !player->GetVehicle() && !player->GetTransport() && !player->GetMap()->Instanceable() &&
           !player->InBattlegroundQueue() && !player->IsUsingLfg() && !player->duel &&
           !player->IsNonMeleeSpellCast(false) && Autonomous(player);
}

bool AskRecruiter(Player* player, Recruiter const& npc)
{
    if (player->GetMapId() != MAP_NORTHREND)
        return false;

    Creature* recruiter = player->FindNearestCreature(npc.entry, INTERACTION_DISTANCE);
    if (!recruiter || !player->GetNPCIfCanInteractWith(recruiter->GetGUID(), UNIT_NPC_FLAG_GOSSIP))
        return false;

    ObjectGuid const guid = recruiter->GetGUID();
    WorldPacket hello(CMSG_GOSSIP_HELLO);
    hello << guid;
    player->GetSession()->HandleGossipHelloOpcode(hello);

    GossipMenu const& menu = player->PlayerTalkClass->GetGossipMenu();
    if (menu.GetSenderGUID() != guid)
        return false;

    // Selection can clear the menu. Copy the chosen index before calling the session.
    auto const& choices = menu.GetMenuItems();
    auto const it = std::find_if(choices.begin(), choices.end(),
                                 [](auto const& option)
                                 {
                                     auto const& item = option.second;
                                     return item.Sender == GOSSIP_SENDER_MAIN &&
                                            item.OptionType == GOSSIP_ACTION_INFO_DEF && !item.IsCoded &&
                                            !item.BoxMoney;
                                 });
    if (it == choices.end())
        return false;

    WorldPacket select(CMSG_GOSSIP_SELECT_OPTION);
    select << guid << menu.GetMenuId() << uint32(it->first);
    player->GetSession()->HandleGossipSelectOptionOpcode(select);
    return true;
}

bool AcceptOffer(Battlefield& field, Player* player, TeamId team, time_t now)
{
    auto const& offered = field.GetInvitedPlayersMap(team);
    auto const it = offered.find(player->GetGUID());
    if (it == offered.end() || it->second <= now || !field.IsWarTime() || !CanVolunteer(player))
        return false;

    WorldPacket accept(CMSG_BATTLEFIELD_MGR_ENTRY_INVITE_RESPONSE);
    accept << field.GetBattleId() << uint8(1);
    player->GetSession()->HandleBfEntryInviteResponse(accept);
    return field.IsPlayerInBattlefield(player->GetGUID()) && player->GetGroup() && player->GetGroup()->isBFGroup();
}

void ReleaseSpirit(Battlefield& field, Player* player)
{
    if (!player->HasPlayerFlag(PLAYER_FLAGS_GHOST))
    {
        WorldPacket release(CMSG_REPOP_REQUEST);
        release << uint8(0);
        player->GetSession()->HandleRepopRequestOpcode(release);
        return;
    }

    if (player->HasAura(SPELL_WAITING_FOR_RESURRECT))
        return;

    TeamId const team = player->GetTeamId();
    for (BfGraveyard* graveyard : field.GetGraveyardVector())
    {
        if (!graveyard || graveyard->GetControlTeamId() != team)
            continue;

        ObjectGuid const guid = graveyard->GetSpiritGuide(team);
        Creature* guide = player->GetMap()->GetCreature(guid);
        if (!guide || !guide->IsWithinDistInMap(player, AREA_SPIRIT_HEALER_RANGE))
            continue;

        WorldPacket queue(CMSG_AREA_SPIRIT_HEALER_QUEUE);
        queue << guid;
        player->GetSession()->HandleAreaSpiritHealerQueueOpcode(queue);
        return;
    }
}

uint32 ReadCount(char const* name, int32 minimum, int32 fallback)
{
    int32 const value = sConfigMgr->GetOption<int32>(name, fallback);
    if (value >= minimum && value <= int32(MaxVolunteers))
        return uint32(value);

    LOG_ERROR("playerbots", "Invalid {} value {}. Using {}.", name, value, fallback);
    return uint32(fallback);
}
}  // namespace

void BotWintergrasp::Configure()
{
    if (!sPlayerbotAIConfig.Enabled || !sPlayerbotAIConfig.RandomBotAutologin)
        return;

    targetPerTeam = ReadCount("Playerbots.WintergraspBotsPerTeam", 0, 0);
    reserve = ReadCount("Playerbots.WintergraspReserve", 1, DefaultReserve);
    if (targetPerTeam)
        LOG_INFO("playerbots", "Wintergrasp volunteers per faction: {}. Reserved places: {}.", targetPerTeam, reserve);
}

bool BotWintergrasp::IsVolunteer(Player* player)
{
    return targetPerTeam && player && player->GetGroup() && player->GetGroup()->isBFGroup() &&
           player->GetZoneId() == WintergraspZone && Autonomous(player);
}

bool BotWintergrasp::SkipRandomDestination(uint32 zoneId)
{
    if (!targetPerTeam || zoneId != WintergraspZone)
        return false;

    Battlefield* field = sBattlefieldMgr->GetBattlefieldByBattleId(BATTLEFIELD_BATTLEID_WG);
    return field && field->IsEnabled() && (field->IsWarTime() || field->GetTimer() <= 900000);
}

// Run on the world thread, after the map workers and the session queues. Only GUIDs survive an update.
void RandomPlayerbotMgr::UpdateWintergrasp(uint32 diff)
{
    static uint32 remaining = 0;
    if (!targetPerTeam)
        return;
    if (diff < remaining)
    {
        remaining -= diff;
        return;
    }
    remaining = IN_MILLISECONDS;

    Battlefield* field = sBattlefieldMgr->GetBattlefieldByBattleId(BATTLEFIELD_BATTLEID_WG);
    if (!field || !field->IsEnabled() || !field->IsWarTime())
    {
        if (war.recruitAfter)
            war = {};
        return;
    }

    time_t const now = GameTime::GetGameTime().count();
    if (!war.recruitAfter)
        war.recruitAfter = now + OpeningSeconds;

    std::erase_if(war.retryAfter, [now](auto const& pair) { return pair.second <= now; });
    uint32 const limit = field->GetMaxPlayersPerTeam();
    uint32 const capacity = limit > reserve ? limit - reserve : 0;
    std::array<uint32, PVP_TEAMS_COUNT> counts{};
    for (TeamId team : {TEAM_ALLIANCE, TEAM_HORDE})
    {
        auto const& roster = field->GetPlayersInWarSet(team);
        for (ObjectGuid guid : roster)
        {
            Player* player = GetPlayerBot(guid);
            if (!Ready(player) || !BotWintergrasp::IsVolunteer(player))
                continue;

            ++counts[team];
            if (player->isDead())
                ReleaseSpirit(*field, player);
        }
    }

    // Do not compete with the opening queue, or add new commitments during the last two minutes.
    if (now < war.recruitAfter || field->GetTimer() <= StopRecruitmentMs)
        return;

    for (TeamId team : {TEAM_ALLIANCE, TEAM_HORDE})
    {
        auto const& offers = field->GetInvitedPlayersMap(team);
        auto const& queued = field->GetPlayersQueueSet(team);
        uint32 const target = std::min(targetPerTeam, counts[field->GetOtherTeam(team)] + 2);
        if (counts[team] >= target || !queued.empty() || field->GetPlayersInWarCount(team) > capacity)
            continue;

        // An entrant may have obtained an invitation through the zone instead of a recruiter.
        std::vector<ObjectGuid> candidates;
        bool humanPending = false;
        for (auto const& [guid, expiry] : offers)
        {
            Player* player = GetPlayerBot(guid);
            if (!player || !Autonomous(player))
                humanPending = true;
            else if (expiry > now && !war.retryAfter.contains(guid))
                candidates.push_back(guid);
        }
        if (humanPending)
            continue;

        for (ObjectGuid guid : candidates)
        {
            if (counts[team] >= target)
                break;

            Player* player = GetPlayerBot(guid);
            if (player && AcceptOffer(*field, player, team, now))
                ++counts[team];
        }

        Recruiter const& npc = Recruiters[team];
        for (auto it = war.traveling.begin(); it != war.traveling.end();)
        {
            if (it->second.team != team)
            {
                ++it;
                continue;
            }

            Player* player = GetPlayerBot(it->first);
            if (!player || it->second.deadline <= now || field->IsPlayerInBattlefield(it->first))
            {
                it = war.traveling.erase(it);
                continue;
            }
            if (!Ready(player))
            {
                ++it;
                continue;
            }

            it = war.traveling.erase(it);
            if (counts[team] >= target || field->GetPlayersInWarCount(team) >= capacity ||
                player->GetTeamId() != team || !CanVolunteer(player))
                continue;

            if (AskRecruiter(player, npc) && AcceptOffer(*field, player, team, now))
                ++counts[team];
        }

        if (counts[team] >= target || field->GetPlayersInWarCount(team) >= capacity)
            continue;

        // Limit travel to one free bot per side per second. Use normal random-bot travel checks.
        for (auto const& [guid, player] : playerBots)
        {
            if (!player || player->GetTeamId() != team || war.traveling.contains(guid) ||
                war.retryAfter.contains(guid) || offers.contains(guid) || field->IsPlayerInBattlefield(guid) ||
                !CanVolunteer(player) || player->GetZoneId() == WintergraspZone)
                continue;

            war.retryAfter[guid] = now + RetrySeconds;
            if (AskRecruiter(player, npc))
            {
                AcceptOffer(*field, player, team, now);
                break;
            }

            std::vector<WorldLocation> locations;
            locations.emplace_back(MAP_NORTHREND, npc.x + 1.5f, npc.y, npc.z, 3.14f);
            RandomTeleport(player, locations);
            if (player->IsBeingTeleported())
                war.traveling[guid] = {team, now + TravelSeconds};
            break;
        }
    }
}
