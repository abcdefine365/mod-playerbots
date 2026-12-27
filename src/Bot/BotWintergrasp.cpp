/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "BotWintergrasp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <list>
#include <map>
#include <vector>

#include "Battlefield.h"
#include "BattlefieldMgr.h"
#include "BattlefieldWG.h"
#include "Battleground.h"
#include "ChooseTargetActions.h"
#include "Config.h"
#include "Creature.h"
#include "Event.h"
#include "GameObject.h"
#include "GameTime.h"
#include "GossipDef.h"
#include "Group.h"
#include "Log.h"
#include "Map.h"
#include "MapMgr.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "MoveSplineInit.h"
#include "Opcodes.h"
#include "PathGenerator.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "PlayerbotAIConfig.h"
#include "Playerbots.h"
#include "PositionValue.h"
#include "RandomPlayerbotMgr.h"
#include "ScriptedGossip.h"
#include "SpellHistory.h"
#include "SpellMgr.h"
#include "Vehicle.h"
#include "WintergraspSeats.h"
#include "World.h"
#include "WorldPacket.h"
#include "WorldSession.h"
#include "WorldStatePackets.h"

namespace
{
constexpr uint32 WintergraspZone = 4197;
constexpr uint32 MaxVolunteers = 120;
constexpr uint32 DefaultVolunteers = 40;
constexpr uint32 DefaultReserve = 20;
constexpr uint32 OpeningSeconds = 30;
constexpr uint32 TravelSeconds = 15;
constexpr uint32 BuildOrderSeconds = 24;
constexpr uint32 RetrySeconds = 60;
constexpr uint32 SouthGate = 190375;
constexpr uint32 RelicDoor = 191810;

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

struct WorkshopOrder
{
    ObjectGuid builder;
    ObjectGuid engineer;
    time_t deadline = 0;
    time_t next = 0;
};

struct War
{
    time_t recruitAfter = 0;
    time_t escortUntil = 0;
    std::map<ObjectGuid, uint32> assaultSlots;
    std::map<ObjectGuid, Trip> traveling;
    std::map<ObjectGuid, time_t> retryAfter;
    std::map<ObjectGuid, time_t> leaving;
    std::map<ObjectGuid, time_t> nextMove;
    std::map<ObjectGuid, time_t> buildRetry;
    std::map<ObjectGuid, time_t> lastDeath;
    std::array<WorkshopOrder, PVP_TEAMS_COUNT> orders{};
    std::array<std::map<ObjectGuid, time_t>, PVP_TEAMS_COUNT> vehicles;
    std::array<ObjectGuid, 2> doors{};
    std::array<bool, WG_MAX_ATTACKTOWERS> lost{};
    std::array<ObjectGuid, WG_MAX_ATTACKTOWERS> raiders{};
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

bool SelectOption(Player* player, ObjectGuid guid, uint32 action)
{
    if (!player->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_GOSSIP))
        return false;

    WorldPacket hello(CMSG_GOSSIP_HELLO);
    hello << guid;
    player->GetSession()->HandleGossipHelloOpcode(hello);

    GossipMenu const& menu = player->PlayerTalkClass->GetGossipMenu();
    if (menu.GetSenderGUID() != guid)
        return false;

    // Selection can clear the menu. Copy the chosen index before calling the session.
    auto const& choices = menu.GetMenuItems();
    auto const it = std::find_if(choices.begin(), choices.end(),
                                 [action](auto const& option)
                                 {
                                     auto const& item = option.second;
                                     return item.Sender == GOSSIP_SENDER_MAIN && item.OptionType == action &&
                                            !item.IsCoded && !item.BoxMoney;
                                 });
    if (it == choices.end())
        return false;

    WorldPacket select(CMSG_GOSSIP_SELECT_OPTION);
    select << guid << menu.GetMenuId() << uint32(it->first);
    player->GetSession()->HandleGossipSelectOptionOpcode(select);
    return true;
}

bool AskRecruiter(Player* player, Recruiter const& npc)
{
    if (player->GetMapId() != MAP_NORTHREND)
        return false;

    Creature* recruiter = player->FindNearestCreature(npc.entry, INTERACTION_DISTANCE);
    return recruiter && SelectOption(player, recruiter->GetGUID(), GOSSIP_ACTION_INFO_DEF);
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
        // If both northern graveyards are lost, recover the one farther from the attacking camp first.
        // Leave a screen on the main road and restore the normal split as soon as either flag returns.
        if (!attacking && owners[main] != team && owners[other] != team)
            return slot % 5 < 2 ? main : other;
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
bool Advance(Unit* player, Position const& flag)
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
bool ExitKeep(Player* player, bool coverBridge, bool withdraw = false)
{
    Position const arch(5261.0f, 2841.0f, 409.3f);
    Position const foot(5172.0f, 2834.0f, 409.16f);
    Position const lip(5150.0f, 2822.0f, 421.62f);
    if (!withdraw && player->GetExactDist(lip) < 2.0f)
    {
        // The east gun is beside the top step. Do not move a volunteer past a free seat.
        if (coverBridge)
        {
            Creature* gun = player->FindNearestCreature(NPC_WINTERGRASP_TOWER_CANNON, INTERACTION_DISTANCE);
            if (gun && gun->GetVehicleKit() && gun->GetVehicleKit()->HasEmptySeat(0) &&
                gun->HasNpcFlag(UNIT_NPC_FLAG_SPELLCLICK) && !player->IsHostileTo(gun) &&
                player->GetExactDist(gun) <= INTERACTION_DISTANCE && player->CanSeeOrDetect(gun) &&
                player->IsWithinLOSInMap(gun))
            {
                if (player->IsMounted())
                {
                    WorldPacket cancel(CMSG_CANCEL_MOUNT_AURA);
                    player->GetSession()->HandleCancelMountAuraOpcode(cancel);
                    return true;
                }
                if (gun->HandleSpellClick(player))
                    return true;
            }
        }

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
    if (x >= 5286.0f && std::abs(y - 2841.0f) > 6.0f)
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
    if (withdraw)
        std::reverse(stairs.begin(), stairs.end());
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

struct Fleet
{
    uint32 catapults = 0;
    uint32 demolishers = 0;
    uint32 engines = 0;
    uint32 catapultLimit = 1;
    static constexpr float NoColumn = 1000.0f;
    float frontDistance = NoColumn;
    Position vanguard;

    void Count(Player* player, time_t now)
    {
        Unit* base = player->GetVehicleBase();
        if (!base || player->GetVehicle()->GetPassenger(0) != player)
            return;

        switch (base->GetEntry())
        {
            case NPC_WINTERGRASP_CATAPULT:
                ++catapults;
                break;
            case NPC_WINTERGRASP_DEMOLISHER:
                ++demolishers;
                break;
            case NPC_WINTERGRASP_SIEGE_ENGINE_ALLIANCE:
            case NPC_WINTERGRASP_SIEGE_ENGINE_HORDE:
                ++engines;
                break;
            default:
                return;
        }
        if (base->GetEntry() != NPC_WINTERGRASP_CATAPULT && base->IsAlive())
        {
            float const distance = base->GetExactDist2d(5163.0f, 2841.0f);
            if (distance < frontDistance)
            {
                frontDistance = distance;
                vanguard = base->GetPosition();
            }
        }
        auto& tracked = war.vehicles[player->GetTeamId()];
        if (base->GetCreatorGUID() == player->GetGUID() || tracked.contains(base->GetGUID()))
            tracked[base->GetGUID()] = now;
    }

    bool CanBuild(Battlefield& field, TeamId team, uint32 volunteers) const
    {
        bool const alliance = team == TEAM_ALLIANCE;
        uint32 const used = field.GetData(alliance ? BATTLEFIELD_WG_DATA_VEHICLE_A : BATTLEFIELD_WG_DATA_VEHICLE_H);
        uint32 const limit =
            field.GetData(alliance ? BATTLEFIELD_WG_DATA_MAX_VEHICLE_A : BATTLEFIELD_WG_DATA_MAX_VEHICLE_H);
        // Keep infantry at the flags and leave the last build slot available to a human.
        return used + 1 < limit && used < std::min(6u, volunteers / 3) && field.GetTimer() > 90000;
    }

    uint32 Option(Player* player) const
    {
        if (player->HasAura(SPELL_LIEUTENANT))
        {
            if (!demolishers)
                return GOSSIP_ACTION_INFO_DEF + 1;
            if (!engines)
                return GOSSIP_ACTION_INFO_DEF + 2;
            if (catapults)
                return GOSSIP_ACTION_INFO_DEF + (demolishers <= engines ? 1 : 2);
        }
        else if (catapults >= catapultLimit || !player->HasAura(SPELL_CORPORAL))
            return 0;
        return GOSSIP_ACTION_INFO_DEF;
    }
};

// All six workshops use the same model at different rotations. Its floors and ramps
// are absent from the static navigation mesh.
GameObject* WorkshopNear(Unit* unit)
{
    static std::vector<uint32> const entries = {192028, 192029, 192030, 192031, 192032, 192033};
    std::list<GameObject*> buildings;
    unit->GetGameObjectListWithEntryInGrid(buildings, entries, 30.0f);
    for (GameObject* building : buildings)
        if (building->isSpawned() && building->GetDestructibleState() != GO_DESTRUCTIBLE_DESTROYED)
            return building;
    return nullptr;
}

enum class RampRoute
{
    Engineer,
    Return,
    Vehicle
};

bool FollowRamp(Unit* unit, GameObject* building, RampRoute direction)
{
    static std::array<Position, 9> const stairs = {{
        {-6.5f, 23.0f, -0.35f},
        {-6.5f, 20.0f, 0.5f},
        {-6.5f, 16.0f, 2.3f},
        {-6.5f, 12.0f, 3.9f},
        {-6.5f, 8.0f, 4.8f},
        {-6.5f, 4.0f, 5.5f},
        {-6.5f, 0.0f, 5.5f},
        {-6.5f, -3.5f, 5.5f},
        {-4.7f, -3.5f, 5.5f},
    }};
    static std::array<Position, 9> const road = {{
        {8.0f, 0.0f, 3.6f},
        {8.0f, 4.0f, 3.4f},
        {8.0f, 8.0f, 3.4f},
        {8.0f, 12.0f, 3.4f},
        {8.0f, 15.0f, 2.6f},
        {8.0f, 18.0f, 1.4f},
        {8.0f, 20.0f, 0.5f},
        {8.0f, 22.0f, -0.35f},
        {8.0f, 25.0f, -0.35f},
    }};

    Position local;
    building->GetPositionOffsetTo(unit->GetPosition(), local);
    auto route = direction == RampRoute::Vehicle ? road : stairs;
    if (direction == RampRoute::Return)
        std::reverse(route.begin(), route.end());
    auto const start = std::min_element(route.begin(), route.end(), [&local](Position const& a, Position const& b)
                                        { return local.GetExactDist(a) < local.GetExactDist(b); });
    auto toWorld = [building](Position const& offset)
    {
        Position point = building->GetPosition();
        point.RelocateOffset(offset);
        return point;
    };
    if (local.GetExactDist(*start) > 3.5f)
        return direction == RampRoute::Engineer && Advance(unit, toWorld(route.front()));

    Map* map = unit->GetMap();
    uint32 const phase = unit->GetPhaseMask();
    Movement::PointsArray path = {{unit->GetPositionX(), unit->GetPositionY(), unit->GetPositionZ()}};
    for (auto it = start; it != route.end(); ++it)
    {
        Position const point = toWorld(*it);
        float const x = point.GetPositionX();
        float const y = point.GetPositionY();
        float const z = map->GetHeight(phase, x, y, point.GetPositionZ() + 0.6f, true, 2.0f);
        if (std::abs(z - point.GetPositionZ()) > 0.85f)
            return false;

        auto const& prev = path.back();
        if (!map->isInLineOfSight(prev.x, prev.y, prev.z + 1.4f, x, y, z + 1.4f, phase, LINEOFSIGHT_ALL_CHECKS,
                                  VMAP::ModelIgnoreFlags::Nothing))
            return false;

        if ((G3D::Vector3(x, y, z) - prev).length() > 0.4f)
            path.emplace_back(x, y, z);
    }
    if (path.size() < 2)
        return false;

    unit->GetMotionMaster()->MoveSplinePath(&path, FORCED_MOVEMENT_RUN);
    return true;
}

// Only one volunteer per team can be on the way to an engineer or waiting for a summon.
// An order expires if combat interrupts the trip or the workshop changes hands.
bool BuildVehicle(Player* player, Fleet const& fleet, time_t now)
{
    TeamId const team = player->GetTeamId();
    WorkshopOrder& order = war.orders[team];
    if (order.next > now || (!order.builder.IsEmpty() && order.builder != player->GetGUID()) || player->GetVehicle() ||
        player->GetTransport() || player->IsInCombat() || player->IsInFlight() || player->IsNonMeleeSpellCast(false) ||
        player->IsRooted())
        return false;

    uint32 const action = fleet.Option(player);
    if (!action || war.buildRetry.contains(player->GetGUID()))
        return false;

    constexpr uint32 gnomishEngineer = 30499;
    constexpr uint32 goblinMechanic = 30400;
    uint32 const entry = team == TEAM_ALLIANCE ? gnomishEngineer : goblinMechanic;
    Creature* engineer = order.engineer.IsEmpty() ? player->FindNearestCreature(entry, 80.0f)
                                                  : player->GetMap()->GetCreature(order.engineer);
    if (!engineer || !engineer->IsAlive() || !engineer->InSamePhase(player) || !engineer->IsFriendlyTo(player) ||
        !player->CanSeeOrDetect(engineer))
        return false;

    if (order.builder.IsEmpty())
        order = {player->GetGUID(), engineer->GetGUID(), now + BuildOrderSeconds, now};

    if (player->IsMounted())
    {
        WorldPacket cancel(CMSG_CANCEL_MOUNT_AURA);
        player->GetSession()->HandleCancelMountAuraOpcode(cancel);
        return true;
    }

    if (player->GetExactDist(engineer) > INTERACTION_DISTANCE - 1.0f || !player->IsWithinLOSInMap(engineer))
    {
        if (player->isMoving())
            return true;
        if (GameObject* workshop = WorkshopNear(engineer))
            if (FollowRamp(player, workshop, RampRoute::Engineer))
                return true;

        // A bad approach must not let the first volunteer in GUID order block every other builder.
        war.buildRetry[player->GetGUID()] = now + BuildOrderSeconds;
        order = {};
        order.next = now + 3;
        return false;
    }

    player->GetMotionMaster()->Clear();
    player->StopMoving();
    order = {};
    order.next = now + 12;
    // The engineer checks the slot count again. Its spell creates the vehicle and assigns the driver.
    return SelectOption(player, engineer->GetGUID(), action);
}

// A turret has its own seat. Its volunteer gunner can stay while a new driver approaches.
// Leave all other passengers and unresolved seats alone.
bool VolunteerCrew(Vehicle* kit, TeamId team, Unit* turret = nullptr)
{
    for (auto const& [index, seat] : kit->Seats)
    {
        if (seat.IsEmpty())
            continue;

        Unit* passenger = kit->GetPassenger(index);
        if (!passenger)
            return false;
        if (index == 7 && passenger == turret)
            continue;
        Player* rider = passenger->ToPlayer();
        if (index != 0 || !rider || rider->GetTeamId() != team || !BotWintergrasp::IsVolunteer(rider))
            return false;
    }
    return true;
}

// Keep only the vehicles observed under volunteer control. Give an empty driver seat a grace period.
ObjectGuid StaffVehicle(TeamId team, std::vector<ObjectGuid> const& volunteers, time_t now)
{
    Map* map = sMapMgr->FindBaseMap(MAP_NORTHREND);
    if (!map)
        return {};

    auto& fleet = war.vehicles[team];
    std::erase_if(fleet,
                  [map, now](auto const& pair)
                  {
                      Creature* base = map->GetCreature(pair.first);
                      return now > pair.second + 120 || !base || !base->IsAlive() || !base->GetVehicleKit();
                  });

    for (auto const& [guid, last] : fleet)
    {
        Creature* base = map->GetCreature(guid);
        if (!base || !base->IsInWorld() || base->isMoving() || !base->GetVehicleKit())
            continue;

        Vehicle* kit = base->GetVehicleKit();
        Unit* driver = kit->GetPassenger(0);
        if (!driver && now < last + 6)
            continue;

        Unit* turret = kit->GetPassenger(7);
        if (turret)
        {
            bool const alliance = team == TEAM_ALLIANCE;
            if (base->GetEntry() !=
                    (alliance ? NPC_WINTERGRASP_SIEGE_ENGINE_ALLIANCE : NPC_WINTERGRASP_SIEGE_ENGINE_HORDE) ||
                turret->GetEntry() != (alliance ? NPC_WINTERGRASP_SIEGE_ENGINE_TURRET_ALLIANCE
                                                : NPC_WINTERGRASP_SIEGE_ENGINE_TURRET_HORDE) ||
                !turret->GetVehicleKit() || !VolunteerCrew(turret->GetVehicleKit(), team))
                continue;
        }
        Unit* seat = driver ? turret : base;
        if (!seat || !VolunteerCrew(kit, team, turret))
            continue;

        if (!seat->IsAlive() || !seat->GetVehicleKit() || !seat->GetVehicleKit()->HasEmptySeat(0) ||
            !seat->HasNpcFlag(UNIT_NPC_FLAG_SPELLCLICK))
            continue;

        Player* candidate = nullptr;
        float distance = 25.0f;
        for (ObjectGuid volunteer : volunteers)
        {
            if (war.leaving.contains(volunteer) || war.orders[team].builder == volunteer)
                continue;

            Player* player = sRandomPlayerbotMgr.GetPlayerBot(volunteer);
            if (!BotWintergrasp::IsVolunteer(player) || player->GetVehicle() || player->GetTransport() ||
                !player->IsAlive() || player->IsInCombat() || player->IsNonMeleeSpellCast(false) ||
                player->IsRooted() || !player->InSamePhase(seat) || player->IsHostileTo(seat))
                continue;

            if (!driver && !player->HasAura(SPELL_LIEUTENANT) &&
                (base->GetEntry() != NPC_WINTERGRASP_CATAPULT || !player->HasAura(SPELL_CORPORAL)))
                continue;

            float const range = player->GetExactDist2d(base);
            if (range < distance && player->CanSeeOrDetect(seat) && player->IsWithinLOSInMap(seat))
            {
                distance = range;
                candidate = player;
            }
        }
        if (!candidate)
            continue;

        ObjectGuid const chosen = candidate->GetGUID();
        if (distance > INTERACTION_DISTANCE)
        {
            if (!candidate->isMoving() && !Advance(candidate, base->GetPosition()))
                continue;
            return chosen;
        }

        if (candidate->IsMounted())
        {
            WorldPacket cancel(CMSG_CANCEL_MOUNT_AURA);
            candidate->GetSession()->HandleCancelMountAuraOpcode(cancel);
            return chosen;
        }
        candidate->GetMotionMaster()->Clear();
        candidate->StopMoving();
        if (seat->HandleSpellClick(candidate))
            return chosen;
    }
    return {};
}

// The middle arch is open. Use the live gates on either side of it, in order.
// Resolve the shared route once per update. No object pointer survives the update.
GameObject* SiegeObjective(BattlefieldWG& field)
{
    GameObject* relic = field.GetRelic();
    if (!relic || !relic->IsInWorld())
        return nullptr;

    constexpr std::array<uint32, 2> entries = {SouthGate, RelicDoor};
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        ObjectGuid& guid = war.doors[i];
        GameObject* door = guid.IsEmpty() ? nullptr : relic->GetMap()->GetGameObject(guid);
        if (!door)
        {
            door = relic->FindNearestGameObject(entries[i], 310.0f, true);
            if (!door)
                return nullptr;
            guid = door->GetGUID();
        }
        if (!door->IsInWorld() || !door->isSpawned() || !door->IsDestructibleBuilding())
            return nullptr;
        if (door->GetDestructibleState() != GO_DESTRUCTIBLE_DESTROYED)
            return door;
    }
    if (field.CanInteractWithRelic() && !relic->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE))
        return relic;
    return nullptr;
}

// Look for occupied siege vehicles only in the gun's local grid.
Creature* SiegeThreat(Battlefield& field, Player* player, Unit* weapon, float range)
{
    static std::vector<uint32> const entries = {NPC_WINTERGRASP_DEMOLISHER, NPC_WINTERGRASP_SIEGE_ENGINE_ALLIANCE,
                                                NPC_WINTERGRASP_SIEGE_ENGINE_HORDE, NPC_WINTERGRASP_CATAPULT};
    std::list<Creature*> vehicles;
    weapon->GetCreatureListWithEntryInGrid(vehicles, entries, range);
    Creature* best = nullptr;
    for (Creature* base : vehicles)
    {
        Vehicle* kit = base->GetVehicleKit();
        Unit* driver = kit ? kit->GetPassenger(0) : nullptr;
        if (!driver || !driver->IsPlayer() || !driver->IsAlive() ||
            driver->ToPlayer()->GetTeamId() == player->GetTeamId() || !field.IsPlayerInBattlefield(driver->GetGUID()) ||
            !base->IsAlive() || !weapon->IsValidAttackTarget(base))
            continue;

        float const distance = weapon->GetExactDist(base);
        if ((!weapon->IsPlayer() && distance < 11.0f) || distance > range || !player->CanSeeOrDetect(base) ||
            !weapon->IsWithinLOSInMap(base))
            continue;
        best = base;
        range = distance;
    }
    return best;
}

void FireVehicleWeapon(Battlefield& field, Player* player, GameObject* door)
{
    Unit* vehicle = player->GetVehicleBase();
    if (!vehicle || !vehicle->IsCreature() || !vehicle->IsAlive() || vehicle->isMoving() ||
        player->GetVehicle()->GetPassenger(0) != player || vehicle->IsNonMeleeSpellCast(false))
        return;

    constexpr uint32 plagueBarrel = 57606;
    constexpr uint32 hurlBoulder = 50896;
    constexpr uint32 fireCannon = 57609;
    constexpr uint32 ram = 54109;
    constexpr uint32 towerShot = 51421;
    uint32 spell;
    switch (vehicle->GetEntry())
    {
        case NPC_WINTERGRASP_TOWER_CANNON:
            spell = towerShot;
            break;
        case NPC_WINTERGRASP_CATAPULT:
            spell = plagueBarrel;
            break;
        case NPC_WINTERGRASP_DEMOLISHER:
            spell = hurlBoulder;
            break;
        case NPC_WINTERGRASP_SIEGE_ENGINE_TURRET_ALLIANCE:
        case NPC_WINTERGRASP_SIEGE_ENGINE_TURRET_HORDE:
            spell = fireCannon;
            break;
        case NPC_WINTERGRASP_SIEGE_ENGINE_ALLIANCE:
        case NPC_WINTERGRASP_SIEGE_ENGINE_HORDE:
            spell = ram;
            break;
        default:
            return;
    }

    if (!vehicle->HasSpell(spell) || vehicle->GetSpellHistory()->HasCooldown(spell))
        return;

    PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
    if (door && (spell != plagueBarrel || field.GetDefenderTeam() == player->GetTeamId()) && vehicle->InSamePhase(door))
    {
        float const range = vehicle->GetExactDist2d(door);
        if (spell == ram ? range < 14.0f : (range > 10.0f && range < 55.0f))
        {
            // Share the normal vehicle spell checks. Do not leave a goal for an unrelated cast.
            auto& siege = ai->GetAiObjectContext()->GetValue<PositionMap&>("position")->Get()["bg siege"];
            PositionInfo const saved = siege;
            siege.Set(door->GetPositionX(), door->GetPositionY(), door->GetPositionZ(), player->GetMapId());
            if (ai->CanCastVehicleSpell(spell, nullptr))
                ai->CastVehicleSpell(spell, nullptr);
            siege = saved;
            return;
        }
    }

    // Let the vehicle's local grid and the ordinary spell path enforce detection, range and trajectory.
    if (spell != ram && field.GetDefenderTeam() == player->GetTeamId())
        if (Creature* threat = SiegeThreat(field, player, vehicle, 66.0f))
            if (ai->CanCastVehicleSpell(spell, threat) && ai->CastVehicleSpell(spell, threat))
                return;

    Unit* target = vehicle->ToCreature()->SelectNearestTarget(spell == ram ? 7.0f : 45.0f, true);
    if (!target || !target->IsPlayer() || !field.IsPlayerInBattlefield(target->GetGUID()) ||
        target->ToPlayer()->GetTeamId() == player->GetTeamId() || !player->CanSeeOrDetect(target) ||
        !vehicle->IsWithinLOSInMap(target))
        return;

    if (ai->CanCastVehicleSpell(spell, target))
        ai->CastVehicleSpell(spell, target);
}

bool InKeepCourtyard(Unit const* unit)
{
    float const x = unit->GetPositionX();
    float const y = unit->GetPositionY();
    return x >= 5286.0f && x < 5405.0f && y > 2634.0f && y < 3040.0f;
}

// A diagonal path to either door can hit the outer wall of a bastion.
bool GetBridgeApproach(Unit* unit, Position& next)
{
    float const x = unit->GetPositionX();
    float const y = unit->GetPositionY();
    float const offset = std::abs(y - 2841.0f);
    if (x >= 5166.0f || (x >= 5120.0f && offset <= 10.0f))
        return false;

    // Infantry returning from the east graveyard need the road above the workshop.
    // A straight bridge approach from the flag below it also ends at the bank.
    if (unit->IsPlayer() && x > 5050.0f && y > 2100.0f && y < 2400.0f)
        next.Relocate(5025.0f, 2389.0f, 359.0f);
    else if (unit->IsPlayer() && x > 4870.0f && x < 5010.0f && y > 2350.0f && y < 2540.0f &&
             unit->GetPositionZ() < 350.0f)
        next.Relocate(4972.0f, 2561.0f, 359.0f);
    else if (offset > 55.0f)
    {
        float const side = y < 2841.0f ? 2805.0f : 2878.0f;
        float const z = unit->GetMap()->GetHeight(unit->GetPhaseMask(), 5060.0f, side, 430.0f, true, 150.0f);
        next.Relocate(5060.0f, side, z);
    }
    else
        next.Relocate(5128.0f, 2841.0f, 407.0f);

    return true;
}

Position const WestWorkshopBend(5056.0f, 3260.0f, 361.0f);
Position const WestBastionBend(5062.0f, 3124.0f, 360.0f);

// The direct route from the west workshop crosses deep water. Use the high bank until the road turns east.
bool GetSiegeApproach(Unit* unit, Position& next)
{
    float const x = unit->GetPositionX();
    float const y = unit->GetPositionY();
    if (x >= 4900.0f && x < 5100.0f && y > 3150.0f)
    {
        next = y > 3275.0f && x < 5040.0f ? WestWorkshopBend : WestBastionBend;
        return true;
    }

    // Cut south of the bastion. The direct route doubles back along the west wall.
    if (x >= 4930.0f && x < 5100.0f && y > 3040.0f && y <= 3150.0f)
    {
        next.Relocate(5010.0f, 3020.0f, 365.0f);
        return true;
    }

    // Vehicles from the southwest workshop must clear the ridge above the lake.
    if (x > 4750.0f && x < 4930.0f && y > 2930.0f && y < 3120.0f)
    {
        next.Relocate(4940.0f, 3048.0f, 357.0f);
        return true;
    }
    return GetBridgeApproach(unit, next);
}

struct TowerRoute
{
    uint32 entry;
    int32 worldState;
    Position aim;
    Position approach;
};

std::array<TowerRoute, WG_MAX_ATTACKTOWERS> const SouthernTowers = {{
    {GO_WINTERGRASP_SHADOWSIGHT_TOWER, 3704, {4557.0f, 3588.0f, 395.42f}, {4559.91f, 3536.51f, 380.17f}},
    {GO_WINTERGRASP_WINTER_S_EDGE_TOWER, 3705, {4434.0f, 2822.5f, 406.01f}, {4452.86f, 2808.87f, 402.6f}},
    {GO_WINTERGRASP_FLAMEWATCH_TOWER, 3706, {4461.0f, 1980.0f, 434.63f}, {4463.83f, 2015.18f, 430.30f}},
}};

// Cross the lake and the steep banks on the roads. Advance still checks each path on the live mesh.
Position TowerWaypoint(Unit* base, TowerRoute const& tower)
{
    if (base->GetExactDist2d(tower.aim) <= 65.0f)
        return tower.aim;

    float const x = base->GetPositionX();
    float const y = base->GetPositionY();
    auto road = [base, &tower](std::initializer_list<Position> points)
    {
        auto point = std::min_element(points.begin(), points.end(), [base](Position const& a, Position const& b)
                                      { return base->GetExactDist2d(a) < base->GetExactDist2d(b); });
        if (point != points.end() && base->GetExactDist2d(*point) < 30.0f)
            ++point;
        return point != points.end() ? *point : tower.approach;
    };
    // When the opposite wing is the only target left, take the middle road first.
    // Projecting a long diagonal from the southern workshops ends on the lake bank.
    bool const crossWest = tower.entry == GO_WINTERGRASP_SHADOWSIGHT_TOWER && y < 2780.0f;
    bool const crossEast = tower.entry == GO_WINTERGRASP_FLAMEWATCH_TOWER && y > 2860.0f;
    if (tower.entry == GO_WINTERGRASP_WINTER_S_EDGE_TOWER || (x < 4640.0f && (crossWest || crossEast)))
    {
        if (x > 4700.0f && y < 2900.0f)
            return road({{4939.0f, 2656.0f, 357.0f},
                         {4853.0f, 2677.0f, 359.0f},
                         {4811.0f, 2763.0f, 357.0f},
                         {4766.0f, 2844.0f, 362.0f},
                         {4681.0f, 2849.0f, 390.0f}});
        if (x > 4700.0f)
            return road({{4989.0f, 2970.0f, 372.0f}, {4920.0f, 2908.0f, 384.0f}, {4832.0f, 2891.0f, 373.0f}});
        if (y < 2690.0f)
            return road({{4511.0f, 2145.0f, 383.0f},
                         {4470.0f, 2315.0f, 366.0f},
                         {4469.0f, 2470.0f, 358.0f},
                         {4469.0f, 2620.0f, 363.0f},
                         {4448.0f, 2741.0f, 390.0f}});
        if (y > 2960.0f)
            return road({{4533.0f, 3424.0f, 358.0f},
                         {4456.0f, 3253.0f, 358.0f},
                         {4427.0f, 3083.0f, 358.0f},
                         {4427.0f, 2912.0f, 389.0f}});
        if (crossWest || crossEast)
            return SouthernTowers[1].aim;
    }
    else if (tower.entry == GO_WINTERGRASP_FLAMEWATCH_TOWER)
    {
        if (x > 4600.0f)
            return road({{4917.0f, 2571.0f, 360.0f},
                         {4860.0f, 2503.0f, 359.0f},
                         {4768.0f, 2464.0f, 357.0f},
                         {4703.0f, 2402.0f, 367.0f},
                         {4618.0f, 2381.0f, 378.0f},
                         {4554.0f, 2322.0f, 373.0f}});
        return road({{4448.0f, 2741.0f, 390.0f},
                     {4469.0f, 2620.0f, 363.0f},
                     {4469.0f, 2470.0f, 358.0f},
                     {4470.0f, 2315.0f, 366.0f},
                     {4532.0f, 2229.0f, 359.0f},
                     {4533.0f, 2144.0f, 379.0f},
                     {4512.0f, 2059.0f, 409.0f}});
    }
    else
    {
        if (x > 4640.0f)
            return road({{4939.0f, 3147.0f, 355.0f},
                         {4876.0f, 3207.0f, 352.0f},
                         {4811.0f, 3275.0f, 360.0f},
                         {4736.0f, 3316.0f, 369.0f},
                         {4610.0f, 3360.0f, 365.0f}});
        return road({{4427.0f, 2912.0f, 389.0f},
                     {4427.0f, 3083.0f, 358.0f},
                     {4456.0f, 3253.0f, 358.0f},
                     {4512.0f, 3339.0f, 359.0f},
                     {4555.0f, 3467.0f, 363.0f}});
    }
    return tower.approach;
}

// Read the map icons only after a tower falls. A vehicle resolves its target in its own grid.
struct Counterattack
{
    std::array<ObjectGuid, WG_MAX_ATTACKTOWERS> previous{};

    void Refresh(BattlefieldWG& field)
    {
        // Hold each route for its driver. A lost vehicle frees its slot on the following update.
        previous = war.raiders;
        war.raiders = {};
        uint32 const fallen = field.GetData(BATTLEFIELD_WG_DATA_BROKEN_TOWER_ATT);
        if (fallen == uint32(std::count(war.lost.begin(), war.lost.end(), true)))
            return;

        WorldPackets::WorldState::InitWorldStates packet;
        field.FillInitialWorldStates(packet);
        for (auto const& state : packet.Worldstates)
            for (std::size_t i = 0; i < SouthernTowers.size(); ++i)
                if (state.VariableID == SouthernTowers[i].worldState)
                    war.lost[i] = state.Value == BATTLEFIELD_WG_OBJECTSTATE_ALLIANCE_DESTROY ||
                                  state.Value == BATTLEFIELD_WG_OBJECTSTATE_HORDE_DESTROY;
    }

    TowerRoute const* Assign(Unit* base)
    {
        if (!base || (base->GetEntry() != NPC_WINTERGRASP_CATAPULT && base->GetEntry() != NPC_WINTERGRASP_DEMOLISHER))
            return nullptr;

        std::size_t best = SouthernTowers.size();
        for (std::size_t i = 0; i < SouthernTowers.size(); ++i)
        {
            if (war.lost[i] || !war.raiders[i].IsEmpty())
                continue;
            if (previous[i] == base->GetGUID())
            {
                best = i;
                break;
            }
            if (!previous[i].IsEmpty())
                continue;
            if (best == SouthernTowers.size() ||
                base->GetExactDist2d(SouthernTowers[i].aim) < base->GetExactDist2d(SouthernTowers[best].aim))
                best = i;
        }
        if (best == SouthernTowers.size())
            return nullptr;

        war.raiders[best] = base->GetGUID();
        return &SouthernTowers[best];
    }
};

enum class Alarm
{
    None,
    Bridge,
    Breach,
    Relic
};

// A dismounted driver must use the same road out of the western lake as a returning vehicle.
bool LeaveWesternBank(Unit* unit, Position& next)
{
    if (unit->GetPositionX() >= 4690.0f || unit->GetPositionY() <= 3390.0f)
        return false;
    if (unit->GetPositionY() > 3560.0f)
        next = SouthernTowers[0].approach;
    else if (unit->GetPositionY() > 3460.0f)
        next.Relocate(4610.0f, 3360.0f, 365.0f);
    else
        next.Relocate(4736.0f, 3316.0f, 369.0f);
    return true;
}

Position BastionRoad(Unit* unit)
{
    float const y = unit->GetPositionY() < 2841.0f ? 2580.0f : 3102.0f;
    float const z = unit->GetMap()->GetHeight(unit->GetPhaseMask(), 5100.0f, y, 430.0f, true, 160.0f);
    return Position(5100.0f, y, z);
}

// Intercept at the bridge, then fall back through the open arch to the relic stairs.
Position GuardPoint(Unit* unit, Alarm alarm)
{
    Position approach;
    float const x = unit->GetPositionX();
    if (x > 5105.0f && x < 5286.0f && std::abs(unit->GetPositionY() - 2841.0f) > 95.0f)
        return BastionRoad(unit);
    if (LeaveWesternBank(unit, approach) || GetBridgeApproach(unit, approach))
        return approach;
    if (alarm == Alarm::Bridge)
        return Position(5128.0f, 2841.0f, 407.0f);
    if (x < 5252.0f)
        return Position(5262.0f, 2841.0f, 409.2f);
    if (x < 5286.0f && std::abs(unit->GetPositionY() - 2841.0f) > 2.0f)
        return Position(5269.0f, 2841.0f, 409.2f);
    return Position(alarm == Alarm::Relic ? 5378.0f : 5354.0f, 2841.0f, 409.3f);
}

void DriveVehicle(Battlefield const& field, Player* player, time_t now, GameObject* objective, TowerRoute const* tower,
                  Alarm alarm)
{
    Unit* base = player->GetVehicleBase();
    if (!base || !base->IsAlive() || base->isMoving() || base->IsRooted() ||
        player->GetVehicle()->GetPassenger(0) != player)
        return;

    switch (base->GetEntry())
    {
        case NPC_WINTERGRASP_CATAPULT:
        case NPC_WINTERGRASP_DEMOLISHER:
        case NPC_WINTERGRASP_SIEGE_ENGINE_ALLIANCE:
        case NPC_WINTERGRASP_SIEGE_ENGINE_HORDE:
            break;
        default:
            return;
    }

    time_t& retry = war.nextMove[player->GetGUID()];
    if (now < retry)
        return;

    retry = now + 2;
    if (GameObject* workshop = WorkshopNear(base))
    {
        Position local;
        workshop->GetPositionOffsetTo(base->GetPosition(), local);
        if (std::abs(local.GetPositionX() - 8.0f) < 4.0f && local.GetPositionY() >= -3.0f &&
            local.GetPositionY() < 22.0f)
        {
            // The construction spell places the vehicle on the control arms. A siege engine's collision
            // height reaches the roof, so probe down from the chassis instead of above its turret.
            if (local.GetPositionZ() > 4.5f)
            {
                if (local.GetPositionZ() > 11.0f || std::abs(local.GetPositionY()) > 2.0f ||
                    base->HasUnitFlag(UNIT_FLAG_DISABLE_MOVE))
                    return;

                float const x = base->GetPositionX();
                float const y = base->GetPositionY();
                float const floor =
                    base->GetMap()->GetHeight(base->GetPhaseMask(), x, y, base->GetPositionZ(), true, 9.0f);
                if (std::abs(floor - workshop->GetPositionZ() - 3.6f) > 0.6f || floor >= base->GetPositionZ())
                    return;

                Movement::MoveSplineInit lower(base);
                lower.MoveTo(x, y, floor);
                lower.SetFall();
                lower.Launch();
            }
            else
                FollowRamp(base, workshop, RampRoute::Vehicle);
            return;
        }
    }

    // The normal route to a flag misses the pad for small vehicles and ends at the outer wall.
    // Stop on the pad and let the defender teleporter check the driver and transport the crew.
    constexpr uint32 vehicleTeleporter = 192951;
    bool const defending = field.GetDefenderTeam() == player->GetTeamId();
    float const offset = std::abs(base->GetPositionY() - 2841.0f);
    if (defending && InKeepCourtyard(base) && (alarm == Alarm::None || tower || offset > 60.0f))
        if (GameObject* pad = base->FindNearestGameObject(vehicleTeleporter, 100.0f, true))
        {
            if (base->GetExactDist2d(pad) > 1.5f && !Advance(base, pad->GetPosition()))
                retry = now + 6;
            return;
        }

    // Leave the bastion on the outer road. The diagonal to the middle tower cuts across the wall.
    if (defending && base->GetPositionX() > 5105.0f && base->GetPositionX() < 5286.0f && offset > 95.0f)
    {
        Position const road = BastionRoad(base);
        if (road.GetPositionZ() <= INVALID_HEIGHT || !Advance(base, road))
            retry = now + 6;
        return;
    }

    // A recall must still clear the bastion. A direct path from the pad runs into its wall.
    if (alarm != Alarm::None && !tower)
    {
        Position const next = GuardPoint(base, alarm);
        if (next.GetPositionZ() > INVALID_HEIGHT && base->GetExactDist2d(next) > 2.0f && !Advance(base, next))
            retry = now + 6;
        return;
    }

    if (tower)
    {
        if (base->GetExactDist2d(tower->aim) > 4.0f)
        {
            Position const next = TowerWaypoint(base, *tower);
            if (!Advance(base, next))
                retry = now + 6;
        }
        return;
    }

    if (objective && base->GetEntry() != NPC_WINTERGRASP_CATAPULT)
    {
        // Cover the runners from the inner courtyard once the relic is available.
        if (objective->GetEntry() == GO_WINTERGRASP_TITAN_S_RELIC)
            return;

        bool const ranged = base->GetEntry() == NPC_WINTERGRASP_DEMOLISHER;
        bool const outer = objective->GetEntry() == SouthGate;
        // Use the final straight from the bridge mouth. Keep demolishers behind the melee line.
        bool const straight = outer && base->GetPositionX() >= 5040.0f && offset <= 55.0f;
        Position approach;
        if (!straight && GetSiegeApproach(base, approach))
        {
            if (approach.GetPositionZ() <= INVALID_HEIGHT || !Advance(base, approach))
                retry = now + 6;
            return;
        }

        float const standOff = outer ? 47.0f : 35.0f;
        float const x = objective->GetPositionX() - (ranged ? standOff : 9.0f);
        float const y = objective->GetPositionY();
        Position const aim(x, y, outer ? (ranged ? 404.8f : 409.1f) : (ranged ? 409.3f : 418.7f));
        if (base->GetExactDist2d(aim) > (ranged ? 4.0f : 1.5f))
            retry = now + (Advance(base, aim) ? 2 : 6);
        return;
    }

    auto const flag =
        std::min_element(WorkshopFlags.begin(), WorkshopFlags.end(), [base](Position const& a, Position const& b)
                         { return base->GetExactDist2d(a) < base->GetExactDist2d(b); });
    if (base->GetExactDist2d(*flag) > 12.0f)
        retry = now + (Advance(base, *flag) ? 2 : 6);
}

enum class Duty
{
    Workshop,
    Cannon,
    Bridge,
    Guard
};

// Use the normal infantry attack path for a vehicle with an enemy driver.
class GuardAttack final : public AttackEnemyPlayerAction
{
public:
    using AttackAction::Attack;
    using AttackEnemyPlayerAction::AttackEnemyPlayerAction;
};

bool UnsafeGateMove(Player* player, bool coverBridge)
{
    float const x = player->GetPositionX();
    float const y = player->GetPositionY();
    if (x < 5100.0f || x > 5420.0f || y < 2770.0f || y > 3180.0f || player->GetPositionZ() > 425.0f ||
        player->movespline->Finalized() || player->HasUnitMovementFlag(MOVEMENTFLAG_FALLING))
        return false;

    // A retreat can reach the stairs before combat ends. Reject only point paths
    // that run into the closed gate or its gun pockets. Guard orders use spline paths.
    auto const& spline = player->movespline->_Spline();
    if (coverBridge && x < 5250.0f && y < 2912.0f &&
        player->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
    {
        for (int32 i = player->movespline->_currentSplineIdx() + 1; i <= spline.last(); ++i)
        {
            auto const& point = spline.getPoint(i);
            // A chase from the courtyard can enter the same pocket from behind the gate.
            bool const entersGate = x >= 5167.0f ? point.x < 5167.0f : point.x > 5151.0f && point.x > x;
            if (player->GetPositionZ() < 415.0f && entersGate && std::abs(point.y - 2841.0f) < 71.0f)
                return true;
            // A retreat down the back of the east stair can end on the bastion ledge above the mesh.
            if (x >= 5167.0f && point.x >= 5167.0f && point.x < 5180.0f && point.y < 2780.0f && point.y < y)
                return true;
        }
    }

    if (player->IsInCombat() || x < 5140.0f || y < 2870.0f)
        return false;

    // Chase generators can issue short segments without exposing the complete detour.
    // On the low west road all valid guard and workshop orders turn back toward the keep or south.
    auto const next = player->movespline->CurrentDestination();
    if (x > 5250.0f && y > 2970.0f && next.x > x && next.y > y)
        return true;

    for (int32 i = player->movespline->_currentSplineIdx() + 1; i <= spline.last(); ++i)
    {
        auto const& point = spline.getPoint(i);
        if (point.x > 5340.0f && point.y > 3100.0f && point.z < 425.0f && point.x > x && point.y > y)
            return true;
    }
    return false;
}

// The mesh can snap to the stair above the player. Only take a short step across the lower
// floor if every yard has support and the live collision geometry permits the whole move.
bool LeaveCannonWall(Player* player)
{
    Map* map = player->GetMap();
    uint32 const phase = player->GetPhaseMask();
    float const towardBridge = player->GetPositionY() < 2841.0f ? 1.0f : -1.0f;
    for (float dy : {0.5f, 0.0f, 1.0f})
    {
        Movement::PointsArray path = {{player->GetPositionX(), player->GetPositionY(), player->GetPositionZ()}};
        for (uint32 i = 0; i < 16 && path.back().x > 5152.0f; ++i)
        {
            auto const& a = path.back();
            float const x = a.x - 1.0f;
            float const y = a.y + dy * towardBridge;
            float const z = map->GetHeight(phase, x, y, a.z + 0.8f, true, 2.0f);
            if (std::abs(z - a.z) > 0.8f || std::abs(z - 409.0f) > 1.0f ||
                !map->isInLineOfSight(a.x, a.y, a.z + 1.4f, x, y, z + 1.4f, phase, LINEOFSIGHT_ALL_CHECKS,
                                      VMAP::ModelIgnoreFlags::Nothing))
                break;
            path.emplace_back(x, y, z);
        }
        if (path.back().x <= 5152.0f)
        {
            player->GetMotionMaster()->MoveSplinePath(&path, FORCED_MOVEMENT_RUN);
            return true;
        }
    }
    return false;
}

void Contest(Battlefield& field, Player* player, Position const& flag, time_t now, Duty duty = Duty::Workshop)
{
    PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
    if (player->IsInCombat() || player->GetVehicle() || player->GetTransport() || player->IsInFlight() ||
        player->IsNonMeleeSpellCast(false) || ai->GetState() != BOT_STATE_NON_COMBAT || !ai->CanMove())
        return;

    bool const defending = field.GetDefenderTeam() == player->GetTeamId();
    // The normal AI cache already restricts candidates to the local grid. Never scan the opposing roster.
    GuardAttack engage(ai);
    bool const guard = duty == Duty::Guard || duty == Duty::Bridge;
    if (guard && player->GetExactDist2d(flag) < 45.0f && now % 3 == player->GetGUID().GetCounter() % 3 &&
        engage.isUseful())
        if (Creature* threat = SiegeThreat(field, player, player, 32.0f))
            if (engage.Attack(threat))
                return;

    Unit* target = engage.GetTarget();
    if (target && target->IsPlayer() && field.IsPlayerInBattlefield(target->GetGUID()) &&
        player->IsWithinDistInMap(target, 32.0f) && player->CanSeeOrDetect(target) && engage.isUseful() &&
        engage.Execute(Event()))
        return;

    if (player->GetExactDist(flag) < (guard ? 1.5f : 8.0f))
        return;
    if (player->isMoving())
        return;

    time_t& retry = war.nextMove[player->GetGUID()];
    if (now >= retry)
    {
        float const x = player->GetPositionX();
        float const y = player->GetPositionY();
        bool const gate = x < 5397.0f && y > 2771.0f && y < 2909.0f &&
                          (x >= 5165.0f || (x > 5146.0f && player->GetPositionZ() > 415.0f));
        Position road;
        // A cancelled build can leave infantry on a workshop floor outside the static mesh.
        if (!defending &&
            std::any_of(
                WorkshopFlags.begin(), WorkshopFlags.end(), [player](Position const& pad)
                { return player->GetPositionZ() > pad.GetPositionZ() + 1.0f && player->GetExactDist2d(pad) < 70.0f; }))
            if (GameObject* workshop = WorkshopNear(player))
                if (player->GetPositionZ() > workshop->GetPositionZ() + 1.0f &&
                    FollowRamp(player, workshop, RampRoute::Return))
                {
                    retry = now + 2;
                    return;
                }
        // A chase can end below either gun. Follow the inside edge of the stair before
        // turning across the bridge. A diagonal from the back of the pocket hits the wall.
        float const offset = std::abs(y - 2841.0f);
        if (defending && x > 5153.0f && x < 5167.0f && offset > 14.0f && offset < 46.0f &&
            player->GetPositionZ() > 407.0f && player->GetPositionZ() < 410.0f)
        {
            bool const east = y < 2841.0f;
            Position const bend(5161.7f, east ? 2823.0f : 2859.0f, 409.19f);
            Position const bridge(5145.9f, east ? 2835.5f : 2846.5f, 409.0f);
            bool const moved =
                LeaveCannonWall(player) || (offset > 21.0f && Advance(player, bend)) || Advance(player, bridge);
            if (moved)
                LOG_DEBUG("playerbots", "Wintergrasp: retrace {} gun approach for {}", east ? "east" : "west",
                          player->GetGUID().ToString());
            retry = now + (moved ? 2 : 6);
        }
        else if (!defending && x < 4860.0f && y > 2930.0f && y < 3350.0f && flag.GetPositionX() > 4900.0f)
        {
            // A long diagonal from the southwest graveyard ends in deep water. Rejoin the northern road in stages.
            if (x < 4520.0f)
                road.Relocate(4563.0f, 3182.0f, 358.7f);
            else if (x < 4710.0f)
                road.Relocate(4740.0f, 3064.0f, 357.0f);
            else
                road.Relocate(4875.0f, 3080.0f, 358.0f);
            bool moved = Advance(player, road);
            if (!moved && x < 4400.0f && y > 3150.0f && y < 3225.0f)
                moved = Advance(player, Position(4355.7f, 3218.7f, 382.5f));
            retry = now + (moved ? 2 : 6);
        }
        else if (defending && !guard && flag.GetPositionX() > 4800.0f && LeaveWesternBank(player, road))
            retry = now + (Advance(player, road) ? 2 : 6);
        // Recovery after combat can start on the cliff above the west yard. Retrace the ridge
        // to the graveyard road instead of repeatedly trying to descend the face of the wall.
        else if (defending && x > 5400.0f && y >= 2960.0f && y < 3150.0f && player->GetPositionZ() > 460.0f)
        {
            Position const turn =
                y > 3030.0f ? Position(5495.42f, 3002.92f, 475.72f) : Position(5537.46f, 2904.91f, 517.66f);
            retry = now + (Advance(player, turn) ? 2 : 6);
        }
        // A fight on the ridge can interrupt the descent and leave a volunteer behind the workshop.
        // Rejoin the bend on its north side before approaching the ramp again.
        else if (defending && x > 5408.0f && x < 5440.0f && y > 2700.0f && y < 2740.0f)
            retry = now + (Advance(player, Position(5430.57f, 2756.51f, 417.84f)) ? 2 : 6);
        // Follow the east workshop road from the high graveyard, even for a westbound volunteer.
        else if (defending && x > 5410.0f && y < 2960.0f && player->GetPositionZ() > 410.0f)
            retry = now + (Advance(player, WorkshopFlags[0]) ? 2 : 6);
        else if (duty == Duty::Guard && player->GetPositionZ() > 410.0f && x > 5144.0f && x < 5175.0f && y > 2815.0f &&
                 y < 2835.0f)
            retry = now + (ExitKeep(player, false, true) ? 2 : 6);
        else if (defending && ((duty != Duty::Guard && (InKeepCourtyard(player) || gate)) ||
                               (InKeepCourtyard(player) && std::abs(y - 2841.0f) > 6.0f)))
            retry = now + (ExitKeep(player, duty == Duty::Cannon) ? 2 : 6);
        else if (x > 4870.0f && x < 5140.0f && y > 3357.0f && y < 3750.0f && flag.GetPositionY() < 3357.0f)
        {
            // The northwest workshop blocks the direct route from the camp and its graveyard.
            // Follow the road around the back of the building before turning toward the banner.
            float const nextY = y > 3400.0f && x < 5000.0f ? 3420.0f : 3347.0f;
            float const z = player->GetMap()->GetHeight(player->GetPhaseMask(), 5014.0f, nextY, 420.0f, true, 130.0f);
            retry = now + (z > INVALID_HEIGHT && Advance(player, Position(5014.0f, nextY, z)) ? 2 : 6);
        }
        else if (x > 5100.0f && x < 5165.0f && y > 2800.0f && y < 2935.0f && flag.GetPositionY() > 3000.0f)
        {
            float const z = player->GetMap()->GetHeight(player->GetPhaseMask(), 5075.0f, 2880.0f, 430.0f, true, 120.0f);
            retry = now + (Advance(player, Position(5075.0f, 2880.0f, z)) ? 2 : 6);
        }
        // When the northern flags change hands, the cross-map trip cuts through the same lake as the siege route.
        else if (!defending && duty == Duty::Workshop && x >= 4900.0f && x < 5100.0f && y > 3040.0f &&
                 flag.GetPositionY() < 2900.0f && GetSiegeApproach(player, road))
            retry = now + (road.GetPositionZ() > INVALID_HEIGHT && Advance(player, road) ? 2 : 6);
        else if (!defending && duty == Duty::Workshop && x >= 4860.0f && x < 5100.0f && y > 2870.0f && y < 3240.0f &&
                 flag.GetPositionX() > 4900.0f && flag.GetPositionY() > 3300.0f)
        {
            Position const& turn = y < 3100.0f ? WestBastionBend : WestWorkshopBend;
            retry = now + (Advance(player, turn) ? 2 : 6);
        }
        else
            retry = now + (Advance(player, flag) ? 2 : 6);
    }
}

// A resurrection teleport can hide a volunteer for one update. Only a roster exit frees that slot.
void AssignAssaultSlots(GuidUnorderedSet const& roster, std::vector<ObjectGuid> const& volunteers)
{
    auto& slots = war.assaultSlots;
    std::erase_if(slots, [&roster](auto const& pair) { return !roster.contains(pair.first); });
    std::array<bool, MaxVolunteers> used{};
    for (auto const& pair : slots)
        used[pair.second] = true;

    uint32 next = 0;
    for (ObjectGuid guid : volunteers)
    {
        if (slots.contains(guid))
            continue;
        while (next < used.size() && used[next])
            ++next;
        if (next == used.size())
            break;
        slots.emplace(guid, next++);
    }
}

// One intact tower preserves ten minutes. Hold the middle road, then protect the surviving flank.
TowerRoute const* RallyTower(Front const& front)
{
    for (uint32 index : {1u, front.main * 2, (1u - front.main) * 2})
        if (!war.lost[index])
            return &SouthernTowers[index];
    return nullptr;
}

void ProtectTower(Battlefield& field, Player* player, TowerRoute const& tower, time_t now)
{
    Position next;
    float const x = player->GetPositionX();
    float const y = player->GetPositionY();
    // Clear the steep banks above the two camps before the turn to the lake.
    if ((x > 4870.0f && y < 2540.0f) || (x >= 4900.0f && y > 3150.0f))
    {
        if (!GetSiegeApproach(player, next))
            return;
    }
    else
        next = TowerWaypoint(player, tower);
    if (next.GetPositionZ() > INVALID_HEIGHT)
        Contest(field, player, next, now, Duty::Bridge);
}

// Screen the lead vehicle on the road. Hold the bridge for the next crew after a loss.
void EscortSiege(Battlefield& field, Player* player, Fleet const& fleet, time_t now)
{
    Position next;
    if (!GetSiegeApproach(player, next))
        next.Relocate(5138.0f, 2841.0f, 408.5f);

    // Let the column catch up before the final push.
    if (fleet.frontDistance > 155.0f && fleet.frontDistance < Fleet::NoColumn &&
        player->GetExactDist2d(5163.0f, 2841.0f) + 30.0f < fleet.frontDistance &&
        player->GetExactDist2d(fleet.vanguard) < 70.0f)
        next = player->GetPosition();
    if (next.GetPositionZ() > INVALID_HEIGHT)
        Contest(field, player, next, now, Duty::Bridge);
}

// The static mesh connects the lower floor to the wrong level. Trace the actual stairs from the courtyard.
bool ClimbToRelic(Player* player, GameObject* relic)
{
    float const end = relic->GetPositionX();
    float const y = relic->GetPositionY();
    if (player->GetPositionX() < 5364.0f || std::abs(player->GetPositionY() - y) > 2.5f)
    {
        if (player->GetPositionX() > 5370.0f)
            return Advance(player, Position(player->GetPositionX(), y, player->GetPositionZ()));
        return Advance(player, Position(5366.0f, y, 409.24f));
    }

    Map* map = player->GetMap();
    uint32 const phase = player->GetPhaseMask();
    Movement::PointsArray path = {{player->GetPositionX(), player->GetPositionY(), player->GetPositionZ()}};
    while (path.back().x < end - 0.4f && path.size() < 90)
    {
        auto const& a = path.back();
        float const x = std::min(end, a.x + 1.0f);
        float const z = map->GetHeight(phase, x, y, a.z + 1.3f, true, 2.5f);
        if (std::abs(z - a.z) > 1.1f || !map->isInLineOfSight(a.x, a.y, a.z + 1.4f, x, y, z + 1.4f, phase,
                                                              LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing))
            break;
        path.emplace_back(x, y, z);
    }
    if (path.size() < 2)
        return false;
    player->GetMotionMaster()->MoveSplinePath(&path, FORCED_MOVEMENT_RUN);
    return true;
}

// Follow the bridge through the south gate. The keep has a second level above the hallway.
void StormKeep(Battlefield& field, Player* player, GameObject* objective, time_t now)
{
    bool const unlocked = objective->GetEntry() == GO_WINTERGRASP_TITAN_S_RELIC;
    float const x = player->GetPositionX();
    float const offset = std::abs(player->GetPositionY() - 2841.0f);
    Position approach;
    if (GetBridgeApproach(player, approach))
    {
        if (approach.GetPositionZ() > INVALID_HEIGHT)
            Contest(field, player, approach, now);
        return;
    }
    if (x < 5252.0f)
    {
        Contest(field, player, Position(5262.0f, 2841.0f, 409.2f), now);
        return;
    }
    if (x < 5286.0f && offset > 1.5f && !player->IsInCombat() && !player->isMoving() &&
        !player->IsNonMeleeSpellCast(false) && GET_PLAYERBOT_AI(player)->CanMove())
    {
        time_t& retry = war.nextMove[player->GetGUID()];
        if (now >= retry)
            retry = now + (Advance(player, Position(5269.0f, 2841.0f, 409.2f)) ? 2 : 6);
        return;
    }
    if (!unlocked || x < 5350.0f)
    {
        Contest(field, player, Position(5366.0f, 2841.0f, 409.3f), now);
        return;
    }

    PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
    if (player->IsInCombat() || player->GetTransport() || player->IsInFlight() || player->IsNonMeleeSpellCast(false) ||
        !ai->CanMove() || !player->InSamePhase(objective))
        return;

    constexpr uint32 openRelic = 6247;
    SpellInfo const* spell = sSpellMgr->GetSpellInfo(openRelic);
    time_t& retry = war.nextMove[player->GetGUID()];
    if (!spell || now < retry)
        return;

    retry = now + 2;
    if (!objective->IsAtInteractDistance(player, spell))
    {
        if (!player->isMoving() && !ClimbToRelic(player, objective))
            retry = now + 6;
        return;
    }

    if (player->IsMounted())
    {
        WorldPacket cancel(CMSG_CANCEL_MOUNT_AURA);
        player->GetSession()->HandleCancelMountAuraOpcode(cancel);
        return;
    }
    player->GetMotionMaster()->Clear();
    player->StopMoving();
    player->CastSpell(objective, openRelic, false);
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

    targetPerTeam = ReadCount("Playerbots.WintergraspBotsPerTeam", 0, DefaultVolunteers);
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
    std::erase_if(war.buildRetry, [now](auto const& pair) { return pair.second <= now; });
    std::erase_if(war.leaving, [field, now](auto const& pair)
                  { return pair.second <= now || !field->IsPlayerInBattlefield(pair.first); });
    std::erase_if(war.traveling, [field, now](auto const& pair)
                  { return pair.second.deadline <= now || field->IsPlayerInBattlefield(pair.first); });

    Front const front(*field);
    // Both teams need the same tower icons, even if only the attackers have volunteers.
    Counterattack counter;
    counter.Refresh(*static_cast<BattlefieldWG*>(field));
    uint32 const limit = field->GetMaxPlayersPerTeam();
    std::array<uint32, PVP_TEAMS_COUNT> counts{};
    std::array<std::vector<ObjectGuid>, PVP_TEAMS_COUNT> offersToAccept;
    for (TeamId team : {TEAM_ALLIANCE, TEAM_HORDE})
    {
        auto const& roster = field->GetPlayersInWarSet(team);
        std::vector<ObjectGuid> volunteers;
        Fleet fleet;
        volunteers.reserve(roster.size());
        for (ObjectGuid guid : roster)
        {
            Player* player = GetPlayerBot(guid);
            // A registered bot still occupies its place during resurrection, a teleport or a raid transition.
            // Only a ready volunteer may be assigned work or asked to leave.
            if (player || war.leaving.contains(guid))
                ++counts[team];

            if (war.leaving.contains(guid) || BotWintergrasp::IsVolunteer(player))
            {
                volunteers.push_back(guid);
                if (Ready(player))
                    fleet.Count(player, now);
            }
        }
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
        WorkshopOrder& order = war.orders[team];
        bool const production =
            !waiting && war.leaving.empty() && fleet.CanBuild(*field, team, uint32(volunteers.size()));
        if (!order.builder.IsEmpty() && (!production || order.deadline <= now || !roster.contains(order.builder)))
        {
            if (order.deadline <= now)
                war.buildRetry[order.builder] = now + BuildOrderSeconds;
            order = {};
        }
        ObjectGuid const crew =
            !waiting && war.leaving.empty() ? StaffVehicle(team, volunteers, now) : ObjectGuid::Empty;
        bool const defending = team == field->GetDefenderTeam();
        GameObject* keep = volunteers.empty() ? nullptr : SiegeObjective(*static_cast<BattlefieldWG*>(field));
        bool const coverBridge = defending && keep && keep->GetEntry() == SouthGate && volunteers.size() >= 6;
        Alarm alarm = Alarm::None;
        if (defending && keep)
        {
            if (keep->GetEntry() == GO_WINTERGRASP_TITAN_S_RELIC)
                alarm = Alarm::Relic;
            else if (keep->GetEntry() == RelicDoor)
            {
                auto const& door = keep->GetGOValue()->Building;
                alarm = door.Health < door.MaxHealth ? Alarm::Relic : Alarm::Breach;
            }
            else
            {
                auto const& gate = keep->GetGOValue()->Building;
                if (gate.Health < gate.MaxHealth)
                    alarm = Alarm::Bridge;
            }
        }
        GameObject* objective = defending ? nullptr : keep;
        bool const unlocked = objective && objective->GetEntry() == GO_WINTERGRASP_TITAN_S_RELIC;
        GameObject* door = unlocked ? nullptr : objective;
        bool const assault = door && door->GetEntry() == SouthGate;
        if (assault)
            AssignAssaultSlots(roster, volunteers);
        TowerRoute const* rally = assault && volunteers.size() >= 12 ? RallyTower(front) : nullptr;
        uint32 const guards = std::min(10u, uint32(volunteers.size() + 7) / 8);
        if (assault && (fleet.engines || fleet.demolishers))
            war.escortUntil = now + 30;
        if (coverBridge)
        {
            // Two corporals can split the southern front before the first lieutenant is available.
            if (volunteers.size() >= 12 && !fleet.demolishers &&
                std::count(war.lost.begin(), war.lost.end(), false) > 1)
                fleet.catapultLimit = 2;
        }
        uint32 runners = unlocked ? uint32(volunteers.size()) : uint32(volunteers.size() / 3);
        for (uint32 slot = 0; slot < volunteers.size(); ++slot)
        {
            ObjectGuid const guid = volunteers[slot];
            Player* player = GetPlayerBot(guid);
            if (guid == crew || war.leaving.contains(guid) || !BotWintergrasp::IsVolunteer(player))
                continue;

            if (player->isDead())
            {
                if (!defending)
                    war.lastDeath[guid] = now;
                if (order.builder == guid)
                    order = {};
                ReleaseSpirit(*field, player);
                continue;
            }

            if (player->GetVehicle())
            {
                if (defending && !coverBridge && player->GetVehicleBase() &&
                    player->GetVehicleBase()->GetEntry() == NPC_WINTERGRASP_TOWER_CANNON)
                {
                    WorldPacket exit(CMSG_REQUEST_VEHICLE_EXIT);
                    player->GetSession()->HandleRequestVehicleExit(exit);
                    continue;
                }
                Unit* base = player->GetVehicleBase();
                TowerRoute const* tower =
                    coverBridge && player->GetVehicle()->GetPassenger(0) == player ? counter.Assign(base) : nullptr;
                GameObject* target = door;
                if (tower && base && base->GetExactDist2d(tower->aim) < 24.0f)
                {
                    target = base->FindNearestGameObject(tower->entry, 75.0f, true);
                    if (target && (!target->IsDestructibleBuilding() ||
                                   target->GetDestructibleState() == GO_DESTRUCTIBLE_DESTROYED))
                        target = nullptr;
                }
                DriveVehicle(*field, player, now, objective, tower, alarm);
                FireVehicleWeapon(*field, player, target);
                continue;
            }
            // A point path can outlive combat and take an escort far off the road. Orders use spline paths.
            // Combat flags can linger through resurrection at either graveyard.
            auto const death = war.lastDeath.find(guid);
            bool const leavingGraveyard = death != war.lastDeath.end() && now < death->second + 15;
            if (!leavingGraveyard && death != war.lastDeath.end())
                war.lastDeath.erase(death);
            bool const stalePursuit =
                !defending && (!player->IsInCombat() || leavingGraveyard) && !player->movespline->Finalized() &&
                !player->HasUnitMovementFlag(MOVEMENTFLAG_FALLING) &&
                player->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE &&
                GET_PLAYERBOT_AI(player)->GetState() == BOT_STATE_NON_COMBAT;
            if (!player->IsInFlight() && !player->GetTransport() && !player->IsNonMeleeSpellCast(false) &&
                (stalePursuit || (defending && UnsafeGateMove(player, coverBridge))))
            {
                PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
                if (ai->CanMove())
                {
                    LOG_DEBUG("playerbots", "Wintergrasp: cancel {} for {}",
                              stalePursuit ? "stale pursuit" : "unsafe gate move", guid.ToString());
                    if (!player->IsInCombat() && ai->GetState() == BOT_STATE_COMBAT)
                        DropTargetAction(ai).Execute(Event());
                    player->GetMotionMaster()->Clear();
                    player->StopMoving();
                    war.nextMove.erase(guid);
                }
            }
            // Keep the bridge screen on the breach even if rear volunteers have filled the initial wave.
            bool const atBreach = door && !assault && player->GetPositionX() >= 5050.0f &&
                                  std::abs(player->GetPositionY() - 2841.0f) <= 60.0f;
            if (objective && !assault && (runners || atBreach) && (unlocked || order.builder != guid))
            {
                if (runners)
                    --runners;
                StormKeep(*field, player, objective, now);
                if (!field->IsWarTime())
                    return;
                continue;
            }
            if (alarm == Alarm::Relic || (alarm == Alarm::Breach && slot % 4 != 3) ||
                (alarm == Alarm::Bridge && slot % 3 == 0))
            {
                if (order.builder == guid)
                    order = {};
                Position const point = GuardPoint(player, alarm);
                if (point.GetPositionZ() > INVALID_HEIGHT)
                    Contest(*field, player, point, now, alarm == Alarm::Bridge ? Duty::Bridge : Duty::Guard);
                continue;
            }
            if (production && BuildVehicle(player, fleet, now))
                continue;
            if (order.builder == guid)
                order = {};

            auto const assignment = assault ? war.assaultSlots.find(guid) : war.assaultSlots.end();
            uint32 const dutySlot = assignment != war.assaultSlots.end() ? assignment->second : slot;
            if (rally && dutySlot % 5 == 0 && dutySlot / 5 < guards)
            {
                ProtectTower(*field, player, *rally, now);
                continue;
            }
            if (assault && now < war.escortUntil && (dutySlot % 5 == 1 || dutySlot % 5 == 4))
            {
                EscortSiege(*field, player, fleet, now);
                continue;
            }
            uint32 const index = front.Objective(team, field->GetAttackerTeam() == team, dutySlot);
            Contest(*field, player, WorkshopFlags[index], now, coverBridge && !waiting ? Duty::Cannon : Duty::Workshop);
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
