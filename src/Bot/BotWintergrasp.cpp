/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "BotWintergrasp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <vector>

#include "Battlefield.h"
#include "BattlefieldMgr.h"
#include "Battleground.h"
#include "ChooseTargetActions.h"
#include "Config.h"
#include "Creature.h"
#include "Event.h"
#include "GameTime.h"
#include "GossipDef.h"
#include "Group.h"
#include "Log.h"
#include "Map.h"
#include "MotionMaster.h"
#include "Opcodes.h"
#include "PathGenerator.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "PlayerbotAIConfig.h"
#include "Playerbots.h"
#include "RandomPlayerbotMgr.h"
#include "ScriptedGossip.h"
#include "WintergraspSeats.h"
#include "World.h"
#include "WorldPacket.h"
#include "WorldSession.h"

namespace
{
constexpr uint32 WintergraspZone = 4197;
constexpr uint32 MaxVolunteers = 120;
constexpr uint32 DefaultReserve = 20;
constexpr uint32 OpeningSeconds = 30;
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
    std::map<ObjectGuid, time_t> leaving;
    std::map<ObjectGuid, time_t> nextMove;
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

// The group and the invitation list are core-owned. Wait for actual removal before reusing a seat.
bool MakeRoom(Battlefield& field, TeamId team, std::vector<ObjectGuid> const& roster, time_t now)
{
    uint32 leaving = 0;
    for (ObjectGuid guid : roster)
        if (war.leaving.contains(guid))
            ++leaving;

    uint32 const count = field.GetPlayersInWarCount(team);
    BotWintergrasp::Seats const seats{field.GetMaxPlayersPerTeam(), reserve, count, uint32(roster.size()), leaving};
    uint32 needed = std::min(seats.Releases(), 4u);
    if (!needed)
        return leaving || count > seats.Capacity();

    for (ObjectGuid guid : roster)
    {
        if (war.leaving.contains(guid))
            continue;

        Player* player = sRandomPlayerbotMgr.GetPlayerBot(guid);
        if (!Ready(player) || !BotWintergrasp::IsVolunteer(player) || !player->IsAlive() || player->IsInCombat() ||
            player->IsInFlight() || player->GetVehicle() || player->GetTransport() ||
            player->IsNonMeleeSpellCast(false))
            continue;

        // Use the same homebind departure as a client. It may take another update to leave the roster.
        war.leaving[guid] = now + TravelSeconds;
        war.retryAfter[guid] = now + RetrySeconds;
        field.PlayerAskToLeave(player);
        if (!--needed)
            break;
    }
    return true;
}

// The four outdoor banners use the same order as their graveyards. The keep workshops have no flag.
std::array<Position, 4> const WorkshopFlags = {{
    {4949.34f, 2432.59f, 320.177f},
    {4948.52f, 3342.34f, 376.875f},
    {4398.08f, 2356.5f, 376.19f},
    {4390.78f, 3304.09f, 372.429f},
}};

struct Front
{
    uint32 main;
    std::array<TeamId, 4> owners;

    explicit Front(Battlefield& field) : main(field.GetAttackerTeam() == TEAM_ALLIANCE ? 0u : 1u)
    {
        for (uint32 i = 0; i < owners.size(); ++i)
        {
            BfGraveyard* graveyard = field.GetGraveyardById(i);
            owners[i] = graveyard ? graveyard->GetControlTeamId() : TEAM_NEUTRAL;
        }
    }

    uint32 Objective(TeamId team, bool attacking, uint32 slot) const
    {
        // Protect the closer workshop with a majority. Reinforce the other flank once the main flag is secure.
        uint32 const other = 1 - main;
        if (slot % 5 < 3)
            return main;
        if (slot % 5 == 3 && owners[main] != team)
            return main;
        if (attacking && owners[main + 2] != team)
            return main + 2;
        if (!attacking && owners[main] == team && owners[other] == team)
            return main + 2;
        return other;
    }
};

// Long outdoor paths can exceed the core's point limit. Use bounded sections of the actual mesh.
// Do not dispatch a shortcut or force an unreachable destination through a destructible wall.
bool Advance(Player* player, Position const& flag)
{
    float const distance = player->GetExactDist2d(flag);
    if (distance < 1.0f)
        return false;

    Map* map = player->GetMap();
    float const scale = std::min(1.0f, 175.0f / distance);
    float const x = player->GetPositionX() + scale * (flag.GetPositionX() - player->GetPositionX());
    float const y = player->GetPositionY() + scale * (flag.GetPositionY() - player->GetPositionY());
    float const z = scale < 1.0f
                        ? map->GetHeight(player->GetPhaseMask(), x, y, player->GetPositionZ() + 80.0f, true, 180.0f)
                        : flag.GetPositionZ();
    if (z <= INVALID_HEIGHT)
        return false;

    PathGenerator path(player);
    if (!path.CalculatePath(x, y, z, false) ||
        (path.GetPathType() != PATHFIND_NORMAL && path.GetPathType() != PATHFIND_INCOMPLETE))
        return false;

    Movement::PointsArray points = path.GetPath();
    for (std::size_t i = 1; i < points.size(); ++i)
    {
        auto const& a = points[i - 1];
        auto const& b = points[i];
        if (!map->isInLineOfSight(a.x, a.y, a.z + 1.5f, b.x, b.y, b.z + 1.5f, player->GetPhaseMask(),
                                  LINEOFSIGHT_CHECK_GOBJECT_ALL, VMAP::ModelIgnoreFlags::Nothing))
        {
            points.resize(i);
            break;
        }
    }
    if (points.size() < 2 || (points.back() - points.front()).length() < 1.0f)
        return false;

    player->GetMotionMaster()->MoveSplinePath(&points, FORCED_MOVEMENT_RUN);
    return true;
}

// The southern gate stays closed. The eastern stair beside it passes over the wall to the cannon platform.
// The navmesh only includes the static floor below it. Validate the stair and landing against live geometry.
bool ExitKeep(Player* player)
{
    Position const arch(5261.0f, 2841.0f, 409.3f);
    Position const foot(5172.0f, 2834.0f, 409.16f);
    Position const lip(5150.0f, 2822.0f, 421.62f);
    if (player->GetExactDist(lip) < 2.0f)
    {
        float const x = 5150.0f;
        float const y = 2831.0f;
        float const z = player->GetMap()->GetHeight(player->GetPhaseMask(), x, y, 414.0f, true, 10.0f);
        if (z < 408.0f || z > 411.0f || !player->IsWithinLOS(x, y, z + 1.5f))
            return false;

        // A running jump onto the bridge. Keep horizontal speed within the player's run speed.
        float const flight = 1.5f;
        if (player->GetExactDist2d(x, y) > flight * player->GetSpeed(MOVE_RUN))
            return false;
        player->GetMotionMaster()->MoveJump(x, y, z, player->GetExactDist(x, y, z) / flight, 14.47f, 1);
        return true;
    }

    // A defender returning from the keep graveyard can enter either side courtyard.
    float const x = player->GetPositionX();
    float const y = player->GetPositionY();
    if (x >= 5286.0f && (y <= 2778.0f || y >= 2902.0f))
    {
        bool const east = y <= 2778.0f;
        if (std::abs(x - 5342.0f) > 3.0f)
            return Advance(player, Position(5342.0f, east ? 2759.0f : 2921.0f, 409.3f));
        return Advance(player, Position(5342.0f, east ? 2794.0f : 2887.0f, 409.3f));
    }
    if (x >= 5290.0f && std::abs(y - 2841.0f) > 6.0f)
        return Advance(player, Position(5325.0f, 2841.0f, 409.3f));
    if (x >= 5265.0f)
        return Advance(player, arch);
    if (player->GetExactDist(foot) > 2.5f && player->GetPositionZ() < 410.0f)
        return Advance(player, foot);

    Movement::PointsArray stairs = {{5172.0f, 2834.0f, 409.16f}, {5172.0f, 2830.0f, 410.03f},
                                    {5172.0f, 2826.0f, 412.99f}, {5172.0f, 2822.0f, 414.93f},
                                    {5170.0f, 2822.0f, 414.98f}, {5166.0f, 2822.0f, 417.01f},
                                    {5162.0f, 2822.0f, 419.04f}, {5158.0f, 2822.0f, 421.04f},
                                    {5156.0f, 2822.0f, 421.62f}, {5150.0f, 2822.0f, 421.62f}};
    auto distance = [player](auto const& p) { return player->GetExactDist(p.x, p.y, p.z); };
    auto const nearest = std::min_element(stairs.begin(), stairs.end(),
                                          [&](auto const& a, auto const& b) { return distance(a) < distance(b); });
    if (distance(*nearest) > 4.0f)
        return Advance(player, foot);

    stairs.erase(stairs.begin(), nearest);
    stairs.front() = {player->GetPositionX(), player->GetPositionY(), player->GetPositionZ()};
    for (std::size_t i = 1; i < stairs.size(); ++i)
    {
        auto const& a = stairs[i - 1];
        auto const& b = stairs[i];
        Map* map = player->GetMap();
        float const height = map->GetHeight(player->GetPhaseMask(), b.x, b.y, b.z + 0.8f, true, 2.0f);
        if (std::abs(height - b.z) > 0.8f ||
            !map->isInLineOfSight(a.x, a.y, a.z + 1.4f, b.x, b.y, b.z + 1.4f, player->GetPhaseMask(),
                                  LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing))
            return false;
    }
    if (stairs.size() < 2)
        return false;
    player->GetMotionMaster()->MoveSplinePath(&stairs, FORCED_MOVEMENT_RUN);
    return true;
}

void Contest(Battlefield& field, Player* player, Position const& flag, time_t now)
{
    PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
    if (player->IsInCombat() || player->GetVehicle() || player->GetTransport() || player->IsInFlight() ||
        player->IsNonMeleeSpellCast(false) || ai->GetState() != BOT_STATE_NON_COMBAT || !ai->CanMove())
        return;

    // The normal AI cache already restricts candidates to the local grid. Never scan the opposing roster.
    AttackEnemyPlayerAction engage(ai);
    Unit* target = engage.GetTarget();
    if (target && target->IsPlayer() && field.IsPlayerInBattlefield(target->GetGUID()) &&
        player->IsWithinDistInMap(target, 32.0f) && player->CanSeeOrDetect(target) && engage.isUseful() &&
        engage.Execute(Event()))
        return;

    if (player->GetExactDist(flag) < 8.0f)
        return;
    if (player->isMoving())
        return;

    time_t& retry = war.nextMove[player->GetGUID()];
    if (now >= retry)
    {
        float const x = player->GetPositionX();
        float const y = player->GetPositionY();
        bool const courtyard = x >= 5286.0f && x < 5405.0f && y > 2634.0f && y < 3040.0f;
        bool const gate = x < 5397.0f && y > 2771.0f && y < 2909.0f &&
                          (x >= 5165.0f || (x > 5146.0f && player->GetPositionZ() > 415.0f));
        if (field.GetDefenderTeam() == player->GetTeamId() && (courtyard || gate))
            retry = now + (ExitKeep(player) ? 2 : 6);
        else if (x > 5100.0f && x < 5165.0f && y > 2800.0f && y < 2935.0f && flag.GetPositionY() > 3000.0f)
        {
            float const z = player->GetMap()->GetHeight(player->GetPhaseMask(), 5075.0f, 2880.0f, 430.0f, true, 120.0f);
            retry = now + (Advance(player, Position(5075.0f, 2880.0f, z)) ? 2 : 6);
        }
        else
            retry = now + (Advance(player, flag) ? 2 : 6);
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
    return targetPerTeam && Ready(player) && player->GetGroup() && player->GetGroup()->isBFGroup() &&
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
    std::erase_if(war.leaving, [field, now](auto const& pair)
                  { return pair.second <= now || !field->IsPlayerInBattlefield(pair.first); });
    std::erase_if(war.traveling, [field, now](auto const& pair)
                  { return pair.second.deadline <= now || field->IsPlayerInBattlefield(pair.first); });

    Front const front(*field);
    uint32 const limit = field->GetMaxPlayersPerTeam();
    std::array<uint32, PVP_TEAMS_COUNT> counts{};
    std::array<std::vector<ObjectGuid>, PVP_TEAMS_COUNT> offersToAccept;
    for (TeamId team : {TEAM_ALLIANCE, TEAM_HORDE})
    {
        auto const& roster = field->GetPlayersInWarSet(team);
        std::vector<ObjectGuid> volunteers;
        volunteers.reserve(roster.size());
        for (ObjectGuid guid : roster)
        {
            Player* player = GetPlayerBot(guid);
            if (war.leaving.contains(guid) || BotWintergrasp::IsVolunteer(player))
                volunteers.push_back(guid);
        }
        counts[team] = uint32(volunteers.size());

        // A teleport or release can change membership. Only iterate the local snapshot here.
        bool waiting = !field->GetPlayersQueueSet(team).empty();
        for (auto const& [guid, expiry] : field->GetInvitedPlayersMap(team))
        {
            Player* player = GetPlayerBot(guid);
            if (!Ready(player) || !Autonomous(player))
                waiting = true;
            else if (expiry > now && !war.retryAfter.contains(guid))
                offersToAccept[team].push_back(guid);
        }
        if (MakeRoom(*field, team, volunteers, now) || waiting)
            war.recruitAfter = now + OpeningSeconds;

        // Stable assignments survive death and the unordered roster's iteration order.
        std::sort(volunteers.begin(), volunteers.end());
        for (uint32 slot = 0; slot < volunteers.size(); ++slot)
        {
            ObjectGuid const guid = volunteers[slot];
            Player* player = GetPlayerBot(guid);
            if (war.leaving.contains(guid) || !BotWintergrasp::IsVolunteer(player))
                continue;

            if (player->isDead())
            {
                ReleaseSpirit(*field, player);
                continue;
            }

            uint32 const index = front.Objective(team, field->GetAttackerTeam() == team, slot);
            Contest(*field, player, WorkshopFlags[index], now);
        }
    }

    // Release places for humans until the end. The last two minutes only restrict new bots.
    for (TeamId team : {TEAM_ALLIANCE, TEAM_HORDE})
    {
        auto const& offers = field->GetInvitedPlayersMap(team);
        uint32 const target = std::min(targetPerTeam, counts[field->GetOtherTeam(team)] + 2);
        BotWintergrasp::Seats const seats{limit, reserve, field->GetPlayersInWarCount(team), counts[team],
                                          uint32(war.leaving.size())};
        if (counts[team] >= target || !seats.CanEnter(now >= war.recruitAfter, field->GetTimer(), true))
            continue;

        auto const& candidates = offersToAccept[team];
        for (ObjectGuid guid : candidates)
        {
            if (counts[team] >= target)
                break;

            Player* player = GetPlayerBot(guid);
            if (player && AcceptOffer(*field, player, team, now))
                ++counts[team];
        }

        if (!seats.CanEnter(now >= war.recruitAfter, field->GetTimer(), false))
            continue;

        uint32 const capacity = seats.Capacity();
        Recruiter const& npc = Recruiters[team];
        for (auto it = war.traveling.begin(); it != war.traveling.end();)
        {
            if (it->second.team != team)
            {
                ++it;
                continue;
            }

            Player* player = GetPlayerBot(it->first);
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

        // Count a trip until arrival, cancellation or expiry. A slow teleport must not start a second batch.
        if (std::any_of(war.traveling.begin(), war.traveling.end(),
                        [team](auto const& pair) { return pair.second.team == team; }))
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
