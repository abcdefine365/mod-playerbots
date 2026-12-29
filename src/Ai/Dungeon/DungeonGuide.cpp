/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonGuide.h"

#include <algorithm>
#include <cmath>
#include <list>
#include <span>

#include "AiObjectContext.h"
#include "AreaDefines.h"
#include "AttackAction.h"
#include "AttackersValue.h"
#include "CellImpl.h"
#include "CombatManager.h"
#include "Corpse.h"
#include "Creature.h"
#include "DungeonDepths.h"
#include "DungeonDescent.h"
#include "DungeonEscape.h"
#include "DungeonEvent.h"
#include "DungeonFlight.h"
#include "DungeonKeys.h"
#include "DungeonMount.h"
#include "DungeonNav.h"
#include "DungeonPolicy.h"
#include "DungeonQuest.h"
#include "DungeonRegionMaps.h"
#include "DungeonRoute.h"
#include "Event.h"
#include "FoSActions.h"
#include "GameObject.h"
#include "GameTime.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "GridTerrainData.h"
#include "Group.h"
#include "HoRData.h"
#include "InstanceScript.h"
#include "LFG.h"
#include "Map.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "MovementTypedefs.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Opcodes.h"
#include "PathGenerator.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "PlayerbotAIConfig.h"
#include "PlayerbotTextMgr.h"
#include "Playerbots.h"
#include "PullActions.h"
#include "PullStrategy.h"
#include "Spell.h"
#include "SpellMgr.h"
#include "WorldSession.h"

namespace DungeonGuide
{
namespace
{
constexpr uint32 Keep = 574;
constexpr uint32 CheckInterval = 500;
constexpr uint32 MaxAttempts = 8;
constexpr float GatherRadius = 24.0f;
constexpr float MinMana = 35.0f;
constexpr float SearchRange = 23.0f;
constexpr float StepSize = 11.0f;
constexpr float Arrival = 5.0f;
// Pull the patrolling weaponsmith from the open aisle. A backstep beside the rack at (292, -51)
// can leave the healer inside its collision model and out of sight of the tank.
constexpr Landmark KeepRoute[] = {
    {208.0f, -67.0f, 24.0f},
    {262.0f, -59.0f, 24.0f},
    {278.0f, -45.0f, 24.68f},
    {290.0f, -40.0f, 24.68f},
    {309.0f, -39.5f, 24.68f},
    {348.0f, -56.0f, 23.0f},
    {349.0f, -39.0f, 24.0f},
    {385.0f, -16.0f, 24.0f},
    {347.0f, 4.0f, 24.0f},
    {373.0f, 48.0f, 25.0f},
    {362.0f, 102.0f, 30.0f},
    {345.0f, 155.0f, 30.0f},
    {338.0f, 210.0f, 30.0f},
    {326.0f, 251.0f, 30.0f},
    {217.0f, 203.0f, 40.0f},
    {193.0f, 197.0f, 40.0f, 23953},
    {174.6f, 234.3f, 42.4f},
    {150.0f, 278.0f, 42.0f},
    {95.0f, 265.0f, 42.0f},
    {70.0f, 216.0f, 49.0f},
    {101.0f, 189.0f, 49.0f},
    {108.0f, 88.0f, 65.0f},
    {110.0f, 50.0f, 65.0f},
    {90.0f, 98.0f, 87.0f},
    {108.0f, 56.0f, 109.0f},
    // Take the flat inside aisle. The raised lip at the old turn hid shorter tanks from their healer.
    {33.0f, 24.0f, 115.0f},
    {45.0f, -28.0f, 118.8f},
    {112.0f, -40.0f, 118.0f, 24201},
    {169.0f, -22.0f, 134.0f},
    {239.0f, 18.0f, 135.0f},
    {161.0f, -6.0f, 156.0f},
    {211.0f, 2.0f, 177.0f},
    {218.0f, -1.6f, 178.5f},
    {232.0f, -8.0f, 178.0f},
    {265.0f, -102.0f, 190.0f},
    {262.1f, -145.9f, 190.2f},
    {238.9f, -160.1f, 190.5f},
    {203.5f, -155.3f, 190.6f},
    {178.4f, -172.7f, 182.9f},
    {161.1f, -195.4f, 180.6f},
    {193.3f, -232.4f, 180.6f},
    {207.7f, -268.5f, 180.5f},
    {239.5f, -275.7f, 180.5f},
    {242.0f, -333.0f, 180.0f, 23954}};

std::span<Landmark const> Route(Player* player)
{
    // Clear the western patrols before Ick. Pursuit and Explosive Barrage can send the party
    // through both of these camps even when the direct approach to the boss looks clear.
    static constexpr Landmark pit[] = {{712.1f, -215.7f, 527.1f, 36494}, {805.9f, 73.9f, 510.0f},
                                       {777.2f, 88.1f, 512.5f},          {790.2f, 132.3f, 509.7f},
                                       {818.5f, 115.0f, 509.5f},         {852.8f, 123.5f, 510.0f, 36476},
                                       {1006.9f, 179.0f, 628.2f, 36658}};
    static constexpr Landmark halls[] = {{5236.7f, 1929.9f, 707.8f, 36954}};
    if (player->GetMapId() == 658)
        return pit;
    if (player->GetMapId() == 668)
        return halls;

    static constexpr Landmark drakes[] = {
        {1080.0f, 972.0f, 361.1f},         {1113.4f, 971.0f, 361.1f},        {1148.0f, 980.0f, 361.1f},
        {1174.0f, 1010.0f, 361.1f},        {1183.0f, 1037.3f, 361.1f},       {1180.0f, 1069.0f, 361.1f},
        {1165.0f, 1102.0f, 361.1f},        {1140.0f, 1121.7f, 361.1f},       {1105.0f, 1131.0f, 361.1f},
        {1073.7f, 1129.9f, 361.1f},        {1055.0f, 1110.0f, 361.1f},       {947.8f, 1045.8f, 360.05f, 27654},
        {1285.6f, 1070.4f, 439.5f, 27447}, {1177.5f, 937.7f, 527.4f, 27655}, {1077.0f, 1086.2f, 655.5f, 27656}};
    static constexpr Landmark trial[] = {{748.3f, 619.5f, 411.2f, 35451}};
    if (player->GetMapId() == 578)
        return drakes;
    if (player->GetMapId() == 650)
        return trial;

    if (auto events = DungeonEvent::Route(player); !events.empty())
        return events;

    if (player->GetMapId() == Keep)
        return KeepRoute;

    if (auto keys = DungeonKeys::Route(player); !keys.empty())
        return keys;

    return DungeonDepths::Route(player->GetMapId());
}

State& Progress(PlayerbotAI* ai) { return ai->GetAiObjectContext()->GetValue<State>("dungeon guide")->RefGet(); }

struct Party
{
    Player* Leader = nullptr;
    Player* Healer = nullptr;
    ObjectGuid Controller;
    uint32 HumanSlots = 0;
    std::array<Player*, 5> Members{};
    std::array<ObjectGuid, 5> Roster{};
    bool Human = false;
};

bool Inspect(Player* player, Party& party)
{
    Group* group = player->GetGroup();
    if (!group || group->isRaidGroup() || group->GetMembersCount() != party.Members.size())
        return false;

    Composition composition;
    bool const queued = group->isLFGGroup();
    size_t i = 0;
    for (auto const& slot : group->GetMemberSlots())
    {
        Player* member = ObjectAccessor::GetPlayer(*player, slot.guid);
        if (!member || !member->IsInWorld() || member->IsBeingTeleported() || member->GetGroup() != group ||
            member->GetMap() != player->GetMap() || i >= party.Members.size())
            return false;

        bool const human = IsRealPlayer(member) || IsSelfBot(member);
        if (human)
            party.HumanSlots |= 1u << i;
        party.Roster[i] = slot.guid;
        party.Members[i++] = member;
        Duties const assigned{(slot.roles & lfg::PLAYER_ROLE_TANK) != 0, (slot.roles & lfg::PLAYER_ROLE_HEALER) != 0};
        Duties const inferred = queued ? Duties{} : Duties{PlayerbotAI::IsTank(member), PlayerbotAI::IsHeal(member)};
        Duties const duties = ResolveDuties(queued, assigned, inferred);
        composition.Add(duties, human);
        if (duties.Tank)
            party.Leader = member;
        if (duties.Healer)
            party.Healer = member;
    }

    if (!composition.Valid())
        return false;

    // Keep movement history in roster order. Authority can change without a slot moving.
    PlayerbotAI* driver = GET_PLAYERBOT_AI(party.Leader);
    bool const controlled = driver && driver->HasGameClientMaster();
    party.Human = composition.NeedsConsent(controlled);
    if (controlled)
    {
        party.Controller = driver->GetMaster()->GetGUID();
        if (std::find(party.Roster.begin(), party.Roster.end(), party.Controller) == party.Roster.end())
            return false;
    }
    return true;
}

void Reset(State& state, Party const& party)
{
    Player* tank = party.Leader;
    uint32 const routeInstance = state.RouteInstance;
    uint32 const routeVariant = state.RouteVariant;
    state = {};
    if (routeInstance == tank->GetInstanceId() && tank->GetMapId() == MAP_GUNDRAK)
    {
        state.RouteInstance = routeInstance;
        state.RouteVariant = routeVariant;
    }
    state.Group = tank->GetGroup()->GetGUID();
    state.GroupLeader = tank->GetGroup()->GetLeaderGUID();
    state.Controller = party.Controller;
    state.Healer = party.Healer->GetGUID();
    state.HumanSlots = party.HumanSlots;
    state.Instance = tank->GetInstanceId();
    state.Map = tank->GetMapId();
    state.Roster = party.Roster;
    state.Human = party.Human;
    state.Control = party.Human ? Mode::Waiting : Mode::Active;
}

bool Current(State const& state, Party const& party)
{
    Player* tank = party.Leader;
    return state.Group == tank->GetGroup()->GetGUID() && state.Instance == tank->GetInstanceId() &&
           state.Map == tank->GetMapId() && state.Roster == party.Roster && state.Human == party.Human &&
           state.GroupLeader == tank->GetGroup()->GetLeaderGUID() && state.Controller == party.Controller &&
           state.Healer == party.Healer->GetGUID() && state.HumanSlots == party.HumanSlots;
}

bool Available(Player* player)
{
    if (!player->movespline->Finalized() &&
        player->GetMotionMaster()->GetCurrentMovementGeneratorType() == EFFECT_MOTION_TYPE)
        return false;

    return player->IsAlive() && !player->IsInCombat() && !player->IsCrowdControlled() && !player->IsFalling() &&
           !player->IsNonMeleeSpellCast(false) && !player->HasUnitState(UNIT_STATE_IN_FLIGHT) && !player->IsRooted();
}

bool GuidesMovement(Player const* bot)
{
    return bot->GetMapId() == MAP_PIT_OF_SARON || bot->GetMapId() == MAP_HALLS_OF_LIGHTNING;
}

bool Ready(Party const& party)
{
    Player* tank = party.Leader;
    for (Player* member : party.Members)
    {
        if (!Available(member) || member->GetHealthPct() < 65.0f || !member->IsStandState() ||
            !tank->IsWithinDistInMap(member, GatherRadius) ||
            (member != tank &&
             (!tank->IsWithinLOSInMap(member) || (GuidesMovement(tank) && !member->IsWithinLOSInMap(tank)))))
            return false;
    }

    Player* healer = party.Healer;
    return healer->GetPowerPct(POWER_MANA) >= MinMana &&
           DungeonFormation::SafePull(tank->GetExactDist(healer),
                                      healer->IsWithinLOSInMap(tank) && tank->IsWithinLOSInMap(healer),
                                      healer->IsNonMeleeSpellCast(false), healer->IsStandState());
}

GroundPoint Ground(Position const& point) { return {point.GetPositionX(), point.GetPositionY(), point.GetPositionZ()}; }
bool RedirectLoop(Player* player, Position const& goal, GroundPoint end);
bool BodyFits(Player* bot, Position const& point);
bool VoluntaryGround(Player* bot);

bool TryPath(Player* player, Position const& goal, bool crossing = false)
{
    if (player->isMoving())
        return true;

    // Assistance and resurrection can request a path without going through WalkRoute.
    // A closed or obstructed deck must hold the request instead of trying the river bed.
    if (DungeonKeys::OnGundrakBridge(player))
    {
        if (VoluntaryGround(player))
            DungeonKeys::WalkBridgeDeck(player, goal.GetPositionX());
        return true;
    }

    if (GuidesMovement(player) && Available(player))
        if (PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
            ai && Progress(ai).Projections.Waiting(getMSTime(), Ground(player->GetPosition()), Ground(goal)))
            return true;

    PathGenerator path(player);
    if (!path.CalculatePath(goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(), false) ||
        (path.GetPathType() != PATHFIND_NORMAL && path.GetPathType() != PATHFIND_INCOMPLETE))
        return false;

    Movement::PointsArray points = path.GetPath();
    bool const rock = player->GetMapId() == MAP_PIT_OF_SARON && player->GetExactDist(860.0f, 58.0f, 517.0f) < 24.0f;
    float length = 0.0f;
    for (size_t i = 1; i < points.size(); ++i)
    {
        auto const& a = points[i - 1];
        auto& b = points[i];
        float const segment = (b - a).length();
        // Reject vertical projections onto another floor. A fall or vehicle trip has its own controller.
        if (std::abs(b.z - a.z) > 1.5f + std::hypot(b.x - a.x, b.y - a.y))
        {
            points.resize(i);
            break;
        }
        if (segment > StepSize - length)
            b = a + (b - a) * ((StepSize - length) / segment);

        // A truncated spline at the Tribunal approach can leave a short tank below the stone lip.
        if (player->GetMapId() == MAP_HALLS_OF_STONE && std::hypot(b.x - 1035.1f, b.y - 671.4f) < 6.0f)
        {
            float const floor = player->GetMapHeight(b.x, b.y, b.z + 2.0f, true, 4.0f);
            if (floor > b.z && floor - b.z <= 1.5f)
            {
                float const height = player->GetCollisionHeight();
                if (!player->GetMap()->isInLineOfSight(a.x, a.y, a.z + height, b.x, b.y, floor + height,
                                                       player->GetPhaseMask(), LINEOFSIGHT_ALL_CHECKS,
                                                       VMAP::ModelIgnoreFlags::Nothing))
                {
                    points.resize(i);
                    break;
                }
                b.z = floor;
            }
        }

        auto clear = [&](float height)
        {
            return player->GetMap()->isInLineOfSight(
                a.x, a.y, a.z + height, b.x, b.y, b.z + height, player->GetPhaseMask(),
                rock || crossing ? LINEOFSIGHT_ALL_CHECKS : LINEOFSIGHT_CHECK_GOBJECT_ALL,
                VMAP::ModelIgnoreFlags::Nothing);
        };
        if (!clear(1.5f) || (player->GetMap()->IsNonRaidDungeon() && !clear(player->GetCollisionHeight())))
        {
            points.resize(i);
            break;
        }

        length += segment;
        if (length >= StepSize)
        {
            points.resize(i + 1);
            break;
        }
    }

    if (points.size() < 2 || (points.back() - points.front()).length() < 0.5f)
        return false;

    // A short approach can project above the requested stop into the model over the street.
    auto const& end = points.back();
    bool const raised = end.z > goal.GetPositionZ() + 1.5f && end.z > player->GetPositionZ() + 1.5f &&
                        goal.GetExactDist2d(end.x, end.y) < 1.0f;
    // The probe already starts above the path. GetMapHeight adds the actor's full height
    // again and can exhaust the search distance before reaching the tunnel floor.
    if (crossing &&
        !SupportedLeg(Ground(player->GetPosition()), {end.x, end.y, end.z}, Ground(goal),
                      player->GetMap()->GetHeight(player->GetPhaseMask(), end.x, end.y, end.z + 1.5f, true, 4.0f),
                      path.GetPathType() == PATHFIND_INCOMPLETE))
        return false;
    if ((rock || raised || crossing) && !BodyFits(player, Position(end.x, end.y, end.z)))
        return false;

    if (GuidesMovement(player) && RedirectLoop(player, goal, {points.back().x, points.back().y, points.back().z}))
        return true;

    // The Forge platform can be above the search origin of a descending projection.
    // Probe from the current floor, then walk only as far as the live surface allows.
    auto belowFloor = [&](G3D::Vector3 const& point)
    {
        float const height = player->GetPositionZ();
        return player->GetMapId() == MAP_THE_FORGE_OF_SOULS && point.z < height - 1.5f &&
               BelowPlatform(
                   height, point.z, goal.GetPositionZ(),
                   player->GetMap()->GetHeight(player->GetPhaseMask(), point.x, point.y, height + 1.5f, true, 4.0f));
    };
    if (belowFloor(end))
        return DungeonKeys::GroundedRendezvousStep(player, Position(end.x, end.y, player->GetPositionZ()));

    uint32 const previous = player->movespline->GetId();
    player->GetMotionMaster()->MoveSplinePath(&points, FORCED_MOVEMENT_RUN);
    // Escort can recompute a two-point path. Reject a different floor before the first update.
    if (points.size() == 2 && player->movespline->GetId() != previous && !player->movespline->Finalized() &&
        player->GetMotionMaster()->GetCurrentMovementGeneratorType() == ESCORT_MOTION_TYPE && !player->GetTransport() &&
        !player->GetVehicle() &&
        (std::abs(player->movespline->FinalDestination().z - points.back().z) > 3.0f ||
         belowFloor(player->movespline->FinalDestination())))
    {
        bool const useSurface = belowFloor(player->movespline->FinalDestination());
        player->StopMoving();
        if (useSurface)
            return DungeonKeys::GroundedRendezvousStep(player, Position(end.x, end.y, player->GetPositionZ()));
        return false;
    }
    return true;
}

bool Walk(Player* player, Position const& goal)
{
    if (DungeonKeys::WalkGundrakBank(player, goal) || DungeonKeys::WalkPitBend(player, goal))
        return true;

    if (TryPath(player, goal) || DungeonKeys::DescendGarfrostBank(player, goal))
        return true;

    // A truncated mesh path can stop on the entrance climb below the inn.
    // Follow the sampled slope only after the ordinary path failed.
    if (player->GetMapId() == MAP_THE_CULLING_OF_STRATHOLME &&
        player->GetExactDist(1474.0f, 514.6f, 39.3f) < 6.0f && goal.GetPositionX() > player->GetPositionX() &&
        goal.GetPositionZ() > player->GetPositionZ() && !player->IsInCombat() && !player->GetVehicle() &&
        !player->GetTransport() && DungeonKeys::GroundedRendezvousStep(player, goal))
        return true;

    // A fight can end beside a pillar or on a table. Try a short step back onto the route.
    float const bearing = player->GetAngle(&goal);
    for (float offset : {0.0f, 0.7f, -0.7f, 1.2f, -1.2f})
    {
        float const x = player->GetPositionX() + 4.0f * std::cos(bearing + offset);
        float const y = player->GetPositionY() + 4.0f * std::sin(bearing + offset);
        float const z = player->GetMapHeight(x, y, player->GetPositionZ() + 2.0f, true, 5.0f);
        if (std::abs(z - player->GetPositionZ()) > 2.0f || !player->IsWithinLOS(x, y, z + 1.0f))
            continue;

        if (TryPath(player, Position(x, y, z)))
            return true;
    }
    return false;
}

bool RegroupGroundedParty(Party const& party)
{
    Player* tank = party.Leader;
    if (party.Human || !tank->GetMap()->IsNonRaidDungeon() || tank->GetMapId() == 650 || tank->isMoving() ||
        !std::all_of(party.Members.begin(), party.Members.end(), [tank](Player* member)
        {
            return Available(member) && tank->IsWithinDistInMap(member, GatherRadius) && !member->GetVehicle() &&
                   !member->GetTransport() && !member->IsFlying() && !member->IsGravityDisabled() &&
                   !member->IsHovering() && !member->IsInWater() &&
                   !DungeonKeys::OnGundrakBridge(member);
        }) ||
        std::none_of(party.Members.begin(), party.Members.end(),
                     [tank](Player* member) { return !tank->IsWithinLOSInMap(member); }))
        return false;

    // A stacked healer cannot acquire sight while the tank stands inside the rock lip.
    // Retrace a visible party member's approach instead of walking towards the stacked healer.
    if (tank->GetMapId() == MAP_PIT_OF_SARON && tank->GetExactDist(860.0f, 58.0f, 517.0f) < 17.0f &&
        std::any_of(party.Members.begin(), party.Members.end(), [tank](Player* member)
        {
            return member != tank && tank->GetExactDist(member) < 2.0f && !tank->IsWithinLOSInMap(member);
        }))
    {
        Player* anchor = nullptr;
        for (Player* member : party.Members)
            if (member != tank && !member->isMoving() && tank->IsWithinLOSInMap(member) &&
                member->IsWithinLOSInMap(tank) && (!anchor || tank->GetExactDist(member) > tank->GetExactDist(anchor)))
                anchor = member;
        if (anchor && Walk(tank, anchor->GetPosition()))
            return true;

        // All four followers can end up against the same lip. Back out along the western lane
        // in checked steps instead of trying to walk to another body inside the obstruction.
        if (!anchor && std::all_of(party.Members.begin(), party.Members.end(), [tank](Player* member)
                                   { return !member->isMoving() && tank->GetExactDist(member) < 2.0f; }))
        {
            Position const lane(844.6f, 65.7f, 514.3f);
            if (tank->GetExactDist2d(lane) > 1.0f && DungeonKeys::GroundedRendezvousStep(tank, lane))
                return true;
        }
    }

    // Close followers can be separated by a pillar or a rocky lip.
    // Reassemble on checked ground with the same sight rays used by player-to-player checks.
    // The Trial has disabled pathfinding and keeps its own arena movement controller.
    for (float radius : {4.0f, 8.0f})
        for (int i = 0; i < 8; ++i)
        {
            float const angle = float(i) * float(M_PI / 4.0);
            float const x = tank->GetPositionX() + radius * std::cos(angle);
            float const y = tank->GetPositionY() + radius * std::sin(angle);
            float const z = tank->GetMap()->GetHeight(tank->GetPhaseMask(), x, y,
                                                     tank->GetPositionZ() + 3.0f, true, 6.0f);
            if (!std::isfinite(z) || std::abs(z - tank->GetPositionZ()) > 3.0f ||
                tank->GetMap()->IsInWater(tank->GetPhaseMask(), x, y, z, tank->GetCollisionHeight()) ||
                !tank->IsWithinLOS(x, y, z) ||
                !std::all_of(party.Members.begin(), party.Members.end(), [tank, x, y, z](Player* member)
                {
                    return member->GetExactDist(x, y, z) <= GatherRadius &&
                        tank->GetMap()->isInLineOfSight(x, y, z + tank->GetCollisionHeight(),
                        member->GetPositionX(), member->GetPositionY(),
                        member->GetPositionZ() + member->GetCollisionHeight(), tank->GetPhaseMask(),
                        LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing);
                }))
                continue;
            if (DungeonKeys::GroundedRendezvousStep(tank, Position(x, y, z)))
                return true;
        }
    return false;
}

bool ApproachStrandedMember(Party const& party)
{
    Player* tank = party.Leader;
    if (party.Human || !Available(tank) || tank->GetVehicle() || tank->GetTransport() ||
        tank->IsFlying() || tank->IsHovering() || tank->IsInWater())
        return false;

    Player* target = nullptr;
    float farthest = 0.0f;
    for (Player* member : party.Members)
    {
        if (member == tank || !Available(member) || member->GetVehicle() || member->GetTransport() ||
            member->IsFlying() || member->IsHovering() || member->IsInWater())
            continue;
        float const distance = tank->GetExactDist(member);
        if (distance > 60.0f || (tank->IsWithinDistInMap(member, GatherRadius) && tank->IsWithinLOSInMap(member)))
            continue;
        if (distance > farthest)
        {
            target = member;
            farthest = distance;
        }
    }
    return target && Walk(tank, target->GetPosition());
}

bool Eligible(Player* tank, Unit* unit)
{
    // Each forge master evades if the previous forge is active.
    if (unit && tank->GetMapId() == Keep && unit->GetEntry() == 24079 && unit->IsCreature())
    {
        InstanceScript* keep = tank->GetInstanceScript();
        Position const& home = unit->ToCreature()->GetHomePosition();
        if (!keep || (home.GetPositionY() > -35.0f && !keep->GetData(100)) ||
            (home.GetPositionY() > -12.0f && !keep->GetData(101)))
            return false;
    }

    return unit && unit->IsCreature() && unit->IsHostileTo(tank) && tank->IsValidAttackTarget(unit) &&
           std::abs(unit->GetPositionZ() - tank->GetPositionZ()) < 8.0f && tank->IsWithinDistInMap(unit, SearchRange) &&
           !unit->HasBreakableByDamageCrowdControlAura() && AttackersValue::IsPossibleTarget(unit, tank) &&
           tank->IsWithinLOSInMap(unit);
}

Unit* Target(Player* tank, Position const& next, bool autonomous)
{
    std::list<Unit*> units;
    Acore::AnyUnfriendlyUnitInObjectRangeCheck check(tank, tank, SearchRange);
    Acore::UnitListSearcher<Acore::AnyUnfriendlyUnitInObjectRangeCheck> searcher(tank, units, check);
    Cell::VisitObjects(tank, searcher, SearchRange);
    Unit* result = nullptr;
    float best = SearchRange + 1.0f;
    for (Unit* unit : units)
    {
        if (!Eligible(tank, unit))
            continue;

        if (tank->GetMapId() == MAP_AZJOL_NERUB)
        {
            // Both upper doors and the lower ramp send waves to Hadronox.
            Unit* victim = unit->GetVictim();
            bool const defending = victim && victim->IsControlledByPlayer();
            if (LeaveDoorWave(unit->GetEntry(), defending) ||
                WaitForClimb(unit->GetEntry(), unit->ToCreature()->HasReactState(REACT_PASSIVE), defending))
                continue;
            // A reset can put the first pack behind the party. Keep the usual sight and range gates.
            if (autonomous && unit->GetEntry() == 28922 && !unit->IsInCombat() && tank->GetInstanceScript() &&
                tank->GetInstanceScript()->GetBossState(1) == NOT_STARTED)
                return unit;
        }

        // A Plagueborn Horror can wander fifteen yards behind the current waypoint.
        bool const horror = tank->GetMapId() == MAP_PIT_OF_SARON && unit->GetEntry() == 36879;
        float distance = tank->GetDistance(unit);
        if (unit->IsInCombat())
            distance -= SearchRange;
        else if (!horror && unit->GetEntry() != 27641 && distance > 12.0f &&
                 unit->GetExactDist(next) > tank->GetExactDist(next) + 3.0f)
            continue;

        if (distance < best)
        {
            result = unit;
            best = distance;
        }
    }
    return result;
}

class Engage : public AttackAction
{
public:
    explicit Engage(PlayerbotAI* ai) : AttackAction(ai, "dungeon engagement") {}
    bool Start(Unit* target) { return Attack(target); }
};

bool Pull(PlayerbotAI* ai, Unit* unit)
{
    Player* tank = ai->GetBot();
    if (!Eligible(tank, unit))
        return false;

    if (tank->isMoving())
        tank->StopMoving();

    // Hadronox passes through pull range during the scripted climb. Once it arrives,
    // engage in melee before another door wave draws it back down the ramp.
    if (tank->GetMapId() == MAP_AZJOL_NERUB && unit->GetEntry() == 28921 && tank->IsWithinMeleeRange(unit))
        return Engage(ai).Start(unit);

    if (DungeonDepths::PullAtRange(ai, unit))
        return true;

    if (PullStrategy* pull = PullStrategy::Get(ai); pull && pull->CanDoPullAction(unit))
        return PullMyTargetAction(ai).Execute(Event("attack anything", unit->GetGUID()));

    return Engage(ai).Start(unit);
}

bool Done(Player* tank, Landmark const& point)
{
    InstanceScript* instance = tank->GetInstanceScript();
    if (!instance)
        return false;

    if (tank->GetMapId() == Keep)
    {
        // Dalronn can grant his bit before the other member of the pair dies.
        if (point.Boss == 23953)
            return instance->GetBossState(0) == DONE;

        return instance->GetData(point.Boss == 24201 ? 1 : 2) == DONE;
    }
    if (tank->GetMapId() == 658)
        return instance->GetData(point.Boss == 36494 ? 0 : point.Boss == 36476 ? 1 : 2) == DONE;

    if (tank->GetMapId() == 668)
        return (instance->GetCompletedEncounterMask() & 4u) != 0;

    if (tank->GetMapId() == 578)
    {
        uint32 const key = point.Boss == 27654 ? 0 : point.Boss == 27447 ? 1 : point.Boss == 27655 ? 2 : 3;
        return instance->GetData(key) == DONE;
    }

    if (tank->GetMapId() == 650)
        return (instance->GetCompletedEncounterMask() & 4u) != 0;

    if (tank->GetMapId() == 599)
    {
        if (point.Boss == 27978)
            return instance->GetBossState(3) == DONE;

        return instance->GetData(point.Boss == 27977 ? 0 : 1) == DONE;
    }
    if (tank->GetMapId() == 608 || tank->GetMapId() == 595)
        return (instance->GetCompletedEncounterMask() & (tank->GetMapId() == 608 ? 4u : 8u)) != 0;

    if (!DungeonKeys::Route(tank).empty())
        return DungeonKeys::Done(tank, point.Boss);

    // Boss keys follow the instance script and can differ from the encounter mask.
    static constexpr std::pair<uint32, uint32> bosses[] = {{28586, 0}, {28587, 3}, {28546, 1}, {28923, 2}, {36497, 0},
                                                           {36502, 1}, {28684, 0}, {28921, 1}, {29120, 2}, {26630, 0},
                                                           {26631, 1}, {27483, 3}, {26632, 4}};
    for (auto const& [entry, key] : bosses)
        if (entry == point.Boss)
            return instance->GetBossState(key) == DONE;

    return false;
}

void Notify(PlayerbotAI* ai, char const* key, char const* fallback)
{
    if (ai->HasGameClientMaster())
        ai->TellMaster(PlayerbotTextMgr::instance().GetBotTextOrDefault(key, fallback, {}));
}

void CancelOrder(PlayerbotAI* ai, State& state)
{
    state.Walks = {};
    state.Trails = {};
    state.LastRetreat = 0;
    state.Crossing = {};
    state.WaitingForBoss = 0;
    Player* tank = ai->GetBot();
    // PullRequestAction switches engines before the first shot. Never cancel an unrelated manual pull.
    if (!tank->IsInCombat() && state.Request && state.LastPull)
    {
        PullStrategy* pull = PullStrategy::Get(ai);
        Unit* target = pull ? pull->GetTarget() : nullptr;
        if (target && target->GetGUID() == state.Request)
        {
            pull->OnPullEnded();
            auto* current = ai->GetAiObjectContext()->GetValue<Unit*>("current target");
            if (current->Get() == target)
            {
                current->Set(nullptr);
                if (tank->IsAlive())
                    ai->ChangeEngine(BOT_STATE_NON_COMBAT);
            }
        }
    }

    state.Request.Clear();
    state.LastPull = 0;
    state.Attempts = 0;
    state.ReadyStep = 0;
    state.BossWait = false;
    state.Prompt = {};
}

void PromptForBoss(PlayerbotAI* ai)
{
    if (ai->HasGameClientMaster())
        ai->TellMasterNoFacing(PlayerbotTextMgr::instance().GetBotTextOrDefault(
            "dungeon_guide_boss", "Ready for the boss? Use guide ready or guide pause.", {}));
}

void Reply(PlayerbotAI* ai, Feedback& feedback, Signal reason, bool requested = true)
{
    if (!ai->HasGameClientMaster() || !ai->GetBot()->GetGroup() ||
        ai->GetBot()->GetGroup() != ai->GetMaster()->GetGroup() || !feedback.Send(reason, getMSTime(), requested))
        return;
    Message const message = Describe(reason);
    ai->TellMasterNoFacing(PlayerbotTextMgr::instance().GetBotTextOrDefault(message.Key, message.Text, {}));
}

Signal Readiness(Party const& party)
{
    Player* tank = party.Leader;
    for (Player* member : party.Members)
    {
        if (!member->IsAlive())
            return Signal::Revive;
        if (member->IsInCombat())
            return Signal::Combat;
        if (!tank->IsWithinDistInMap(member, GatherRadius))
            return Signal::Range;
        if (member != tank && (!tank->IsWithinLOSInMap(member) || !member->IsWithinLOSInMap(tank)))
            return Signal::Sight;
    }
    if (party.Healer->GetPowerPct(POWER_MANA) < MinMana)
        return Signal::Mana;
    return Ready(party) ? Signal::Ready : Signal::Recover;
}

Signal Status(PlayerbotAI* ai, State const& state, Party const& party)
{
    if (!Current(state, party))
        return Signal::Offer;
    if (state.BossWait)
        return Signal::Confirm;
    if (state.Request)
        return Signal::Pending;
    if (state.Control == Mode::Paused)
        return Signal::Paused;
    if (state.Control == Mode::Follow)
        return Signal::Follow;
    if (state.Control == Mode::Blocked)
        return Signal::Blocked;
    if (state.Control == Mode::Waiting)
        return Signal::Offer;
    if (ai->HasStrategy("stay", BOT_STATE_NON_COMBAT))
        return Signal::Hold;
    return Readiness(party);
}

void WarnController(PlayerbotAI* ai)
{
    if (!ai->HasGameClientMaster())
        return;
    Player* tank = ai->GetBot();
    State& state = Progress(ai);
    Player* owner = ai->GetMaster();
    if (!state.Human || state.Control != Mode::Active || state.Controller != owner->GetGUID() || !owner->IsAlive() ||
        !owner->IsInMap(tank) || !owner->IsWithinDistInMap(tank, 80.0f))
        return;
    Unit* focus = tank->GetVictim();
    Spell* cast = focus && focus->IsCreature() ? focus->GetCurrentSpell(CURRENT_GENERIC_SPELL) : nullptr;
    Signal const signal =
        Hazard(cast ? cast->GetSpellInfo()->Id : 0, owner->HasAura(68987), owner->HasAura(50833),
               owner->GetAuraCount(48095), std::max(owner->GetAuraCount(70336), owner->GetAuraCount(68786)));
    if (signal == Signal::None)
        return;
    Party party;
    if (Inspect(tank, party) && party.Leader == tank && Current(state, party))
        Reply(ai, state.Warning, signal, false);
}

// One landmark can contain several bosses or scripted starts. Bind the answer to the actual encounter.
bool Confirm(PlayerbotAI* ai, State& state, uint32 key)
{
    if (!state.Human || !key)
        return true;

    if (state.ReadyStep == key)
        return !state.BossWait;

    state.ReadyStep = key;
    state.BossWait = true;
    if (ai->GetBot()->isMoving() && !ai->GetBot()->GetVehicle())
        ai->GetBot()->StopMoving();

    state.Prompt = {getMSTime()};
    PromptForBoss(ai);
    return false;
}

// The lower bridge and the upper aisle can be close in plan view but disconnected by a long path.
bool FollowClearedRoute(Player* bot, Player* tank, uint32 leaderStep, uint32& cursor)
{
    auto const route = Route(bot);
    uint32 const limit = std::min(leaderStep, uint32(route.size()));
    float const distanceToTank = bot->GetExactDist(tank);
    bool const direct = distanceToTank < 50.0f || bot->IsWithinLOSInMap(tank);
    ReturnOrder const order = ChooseReturn(cursor, limit, distanceToTank < GatherRadius, direct, false);
    if (order == ReturnOrder::Reset)
    {
        cursor = 0;
        return false;
    }

    if (!cursor && order == ReturnOrder::Walk)
    {
        float nearest = GatherRadius;
        for (uint32 i = 0; i < limit; ++i)
        {
            Landmark const& point = route[i];
            float const distance = bot->GetExactDist(point.X, point.Y, point.Z);
            if (distance < nearest && std::abs(bot->GetPositionZ() - point.Z) < Arrival &&
                bot->IsWithinLOS(point.X, point.Y, point.Z))
            {
                nearest = distance;
                cursor = i + 1;
            }
        }
    }

    while (cursor && cursor <= limit)
    {
        Landmark const& point = route[cursor - 1];
        bool const arrived = bot->GetExactDist(point.X, point.Y, point.Z) <= Arrival;
        ReturnOrder const next = ChooseReturn(cursor, limit, false, direct, arrived);
        if (next != ReturnOrder::Advance)
            return next == ReturnOrder::Walk && Walk(bot, Position(point.X, point.Y, point.Z));
        ++cursor;
    }
    // Keep limit + 1 through temporary sight changes until the group has reunited.
    return false;
}

uint32 ClearedPrefix(Player* tank, std::span<Landmark const> route)
{
    uint32 limit = 0;
    for (uint32 i = 0; i < route.size(); ++i)
    {
        if (!route[i].Boss)
            continue;
        if (!Done(tank, route[i]))
            break;
        limit = i + 1;
    }
    return limit;
}

bool RejoinClearedRoute(Party const& party, State& state)
{
    Player* tank = party.Leader;
    bool const lightning = tank->GetMapId() == 602;
    bool const pit = tank->GetMapId() == MAP_PIT_OF_SARON;
    if (party.Human || (!lightning && !pit && tank->GetMapId() != MAP_DRAK_THARON_KEEP) || !Available(tank))
        return false;
    if (Ready(party))
    {
        state.Step = ResumeStep(state.Step, state.RejoinStep);
        state.RejoinStep = 0;
        return false;
    }

    // The upper rooms overlap the entrance. A direct regroup path can target the
    // wrong floor after release. Re-walk only the contiguous cleared route prefix.
    bool const atEntrance = lightning ? tank->GetExactDist(1332.0f, 259.0f, 53.0f) < 45.0f
                                      : tank->GetPositionZ() <= 15.0f &&
                                        tank->GetExactDist2d(-507.3f, -514.7f) <= 60.0f;
    // Garfrost is already credited when the Pit tank respawns at the portal after Ick.
    // Start from the first cleared point even if the guide advanced past the dead boss.
    if (pit && !state.RejoinStep)
    {
        if (tank->GetExactDist(435.0f, 212.0f, 528.0f) > 55.0f || !tank->GetInstanceScript() ||
            tank->GetInstanceScript()->GetData(1) != DONE || tank->GetInstanceScript()->GetData(2) == DONE)
            return false;

        state.RejoinStep = 1;
    }
    if (!state.RejoinStep && (state.Step || !atEntrance))
        return false;

    auto const route = Route(tank);
    uint32 const limit = ClearedPrefix(tank, route);
    if (!limit)
        return false;

    if (!state.RejoinStep)
    {
        float nearest = lightning ? 110.0f : 60.0f;
        for (size_t i = 0; i < limit; ++i)
        {
            Landmark const& point = route[i];
            float const distance = tank->GetExactDist(point.X, point.Y, point.Z);
            if (distance < nearest)
            {
                nearest = distance;
                state.RejoinStep = uint32(i + 1);
            }
        }
    }

    while (state.RejoinStep && state.RejoinStep <= limit)
    {
        Landmark const& point = route[state.RejoinStep - 1];
        if (tank->GetExactDist(point.X, point.Y, point.Z) > Arrival)
        {
            if (!Walk(tank, Position(point.X, point.Y, point.Z)) && pit)
            {
                state.RejoinStep = 0;
                return false;
            }
            return true;
        }
        ++state.RejoinStep;
    }
    // The tank can reach the last cleared landmark before the party regroups.
    state.Step = ResumeStep(state.Step, state.RejoinStep);
    state.RejoinStep = 0;
    return false;
}

uint32 EventKey(Player* tank)
{
    InstanceScript* instance = tank->GetInstanceScript();
    if (!instance)
        return 0;

    // Script keys use a separate range from creature entries.
    constexpr uint32 event = 0x80000000u;
    switch (tank->GetMapId())
    {
        case MAP_UTGARDE_PINNACLE:
            if (instance->GetData(0) == NOT_STARTED)
                return event + 1;
            if (instance->GetData(0) == DONE && instance->GetData(1) == NOT_STARTED)
                return event + 2;
            if (instance->GetData(1) == DONE && instance->GetData(2) == NOT_STARTED)
                return event + 3;
            break;
        case MAP_THE_NEXUS:
            if (instance->IsBossDone(0) && instance->IsBossDone(1) && instance->IsBossDone(2) &&
                (!instance->IsBossDone(5) || !instance->IsBossDone(6) || !instance->IsBossDone(7)))
                return event + 1;
            break;
        case MAP_THE_OCULUS:
            if (instance->GetData(2) == DONE && instance->GetData(3) == NOT_STARTED)
                return event + 1;
            break;
        case MAP_THE_CULLING_OF_STRATHOLME:
        {
            uint32 const stage = instance->GetData(0);
            if (stage == 1 || stage == 3 || (stage >= 7 && stage <= 10))
                return event + stage;
            break;
        }
        case MAP_HALLS_OF_STONE:
            if (instance->GetData(0) == DONE && instance->GetData(1) == DONE &&
                instance->GetBossState(2) != IN_PROGRESS && !instance->IsBossDone(2))
                return event + (instance->IsBossDone(4) ? 2 : 1);
            break;
        case MAP_AZJOL_NERUB:
            if (instance->IsBossDone(1) && !instance->IsBossDone(2) && tank->GetPositionZ() > 600.0f)
                return event + 1;
            break;
        case MAP_VIOLET_HOLD:
            if (instance->GetData(30) == NOT_STARTED)
                return event + 1;
            break;
        case MAP_AHN_KAHET_THE_OLD_KINGDOM:
            if (instance->IsBossDone(0) && !instance->IsBossDone(1) &&
                (instance->GetPersistentData(0) != DONE || instance->GetPersistentData(1) != DONE))
                return event + 1;
            break;
        case MAP_TRIAL_OF_THE_CHAMPION:
        {
            uint32 const stage = instance->GetData(4);
            if (stage <= 4 || stage == 6 || stage == 8)
                return event + (stage <= 4 ? 1 : stage);
            break;
        }
        case MAP_PIT_OF_SARON:
            if (instance->GetData(0) == DONE && instance->GetData(1) == DONE && instance->GetData(4) < 6)
                return event + (instance->GetData(4) < 5 ? 1 : 2);
            break;
        case MAP_HALLS_OF_REFLECTION:
            if (!instance->IsBossDone(1))
                return event + 1;
            if (instance->GetPersistentData(1) && instance->GetBossState(2) == NOT_STARTED)
                return event + 2;
            break;
    }
    return 0;
}

bool IssuePull(PlayerbotAI* ai, State& state, Unit* target, uint32 now)
{
    bool const boss = target->ToCreature()->IsDungeonBoss();
    bool const retry = state.LastPull && state.Request == target->GetGUID();
    if (boss && !retry && !Confirm(ai, state, target->GetEntry()))
        return true;

    if (state.LastPull && getMSTimeDiff(state.LastPull, now) < PullRetryMs)
        return true;

    ObjectGuid const guid = target->GetGUID();
    if (retry)
    {
        // A class pull can fail after dispatch, for example when a ranged spell is unavailable.
        Player* tank = ai->GetBot();
        if (!Eligible(tank, target))
            return false;

        if (tank->GetDistance(target) > 4.0f)
            return WalkStep(tank, target->GetPosition());

        if (!Engage(ai).Start(target))
            return false;
    }
    else if (!Pull(ai, target))
        return false;

    // The next combat tick confirms engagement and releases the pending target.
    state.LastPull = now;
    state.Request = guid;
    state.Attempts = 0;
    if (boss)
        state.ReadyStep = 0;

    return true;
}

bool GroundPartyBot(Player* bot);

bool CanRecover(PlayerbotAI* ai, State const& state, Party const& party)
{
    Player* bot = ai->GetBot();
    Player* tank = party.Leader;
    PlayerbotAI* driver = GET_PLAYERBOT_AI(tank);
    if (!driver || !MayRecover(state.Control == Mode::Active, state.BossWait || state.Request, GroundPartyBot(bot),
                               party.Human, driver->HasGameClientMaster(),
                               !ai->HasGameClientMaster() || ai->GetMaster() == driver->GetMaster()))
        return false;

    return bot->GetMapId() != 650 && Available(bot) && Available(tank) && bot->IsStandState() && ai->CanMove() &&
           !bot->IsInWater() && !tank->IsInWater() && !tank->IsFlying() && !tank->GetVehicle() &&
           !tank->GetTransport() && !DungeonKeys::OnGundrakBridge(bot) && !DungeonKeys::OnGundrakBridge(tank);
}

bool RedirectLoop(Player* player, Position const& goal, GroundPoint end)
{
    PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
    if (!ai || !GroundPartyBot(player) || !Available(player))
        return false;

    ProjectedSteps& steps = Progress(ai).Projections;
    WalkOrder const order = steps.Observe(getMSTime(), Ground(player->GetPosition()), end);
    if (order == WalkOrder::Continue)
        return false;

    Party party;
    PlayerbotAI* driver = Inspect(player, party) ? GET_PLAYERBOT_AI(party.Leader) : nullptr;
    if (!driver || !Current(Progress(driver), party) || !CanRecover(ai, Progress(driver), party) ||
        std::any_of(party.Members.begin(), party.Members.end(),
                    [](Player* member) { return member->IsInCombat() || !member->IsAlive(); }))
    {
        steps = {};
        return false;
    }

    steps.Goal = Ground(goal);
    if (order == WalkOrder::Recover)
        DungeonKeys::WalkRecoveryStep(player, goal, nullptr, &steps);
    else if (order == WalkOrder::Block && party.Human)
    {
        Progress(driver).Control = Mode::Blocked;
        Notify(driver, "dungeon_guide_regroup",
               "A party member cannot reach me. Use guide follow to regroup or guide resume to retry.");
    }
    return true;
}

void Remember(GroundTrail& trail, Player* bot, uint32 now)
{
    GroundPoint const here = Ground(bot->GetPosition());
    if (bot->isMoving() || !trail.NeedsSample(here, now))
        return;
    float const floor = bot->GetMap()->GetHeight(bot->GetPhaseMask(), here.X, here.Y, here.Z + 0.5f, true, 2.0f);
    if (std::abs(floor - here.Z) <= 0.6f && BodyFits(bot, bot->GetPosition()))
        trail.Add(here, now);
}

bool Retrace(Player* bot, GroundTrail const& trail, uint32 now, unsigned skip)
{
    GroundPoint const here = Ground(bot->GetPosition());
    for (unsigned i = 0; i < trail.Count; ++i)
    {
        auto const& sample = trail.Recent(i);
        auto const& point = sample.Point;
        if (getMSTimeDiff(sample.Time, now) > 3 * MINUTE * IN_MILLISECONDS || here.Near(point, 2.0f) ||
            !here.Near(point, 12.0f) || std::abs(point.Z - here.Z) > 4.0f)
            continue;
        if (skip)
        {
            --skip;
            continue;
        }
        // A door, rock or bridge may have changed since this step was recorded.
        Position const goal(point.X, point.Y, point.Z);
        float const floor = bot->GetMap()->GetHeight(bot->GetPhaseMask(), point.X, point.Y, point.Z + 0.5f, true, 2.0f);
        if (std::abs(floor - point.Z) <= 0.6f && BodyFits(bot, goal))
            return DungeonKeys::WalkRecoveryStep(bot, goal, nullptr);
    }
    return false;
}

// Reuse a nearby stop with sight to both roles. Consider at most eight samples and two checked walks.
bool SharedStep(PlayerbotAI* ai, State const& state, Party const& party, Player* separated, uint32 now)
{
    Player* bot = ai->GetBot();
    if (!GuidesMovement(bot) || bot->isMoving() || (party.Human && bot == party.Leader))
        return false;

    auto occupied = [&](GroundPoint point)
    {
        for (Player* member : party.Members)
        {
            if (member == bot)
                continue;
            float x, y, z;
            if (point.Near(Ground(member->GetPosition()), 1.5f) ||
                (member->isMoving() && member->GetMotionMaster()->GetDestination(x, y, z) &&
                 point.Near({x, y, z}, 1.5f)))
                return true;
        }
        return false;
    };
    auto visible = [&](GroundPoint point, Player* member)
    {
        if (member == bot)
            return true;
        GroundPoint const at = Ground(member->GetPosition());
        return point.Near(at, GatherRadius) && member->IsWithinLOS(point.X, point.Y, point.Z) &&
               bot->GetMap()->isInLineOfSight(point.X, point.Y, point.Z + bot->GetCollisionHeight(), at.X, at.Y,
                                              at.Z + member->GetCollisionHeight(), bot->GetPhaseMask(),
                                              LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing);
    };
    unsigned checked = 0;
    GroundPoint const here = Ground(bot->GetPosition());
    for (size_t i = 0; i < party.Members.size(); ++i)
    {
        if (party.Members[i] == bot)
            continue;
        GroundTrail const& trail = state.Trails[i];
        for (unsigned j = 0; j < 2 && j < trail.Count; ++j)
        {
            auto const& sample = trail.Recent(j);
            GroundPoint const point = sample.Point;
            if (!sample.Local(here, now) || Progress(ai).Projections.Rejected(point) || occupied(point) ||
                !visible(point, party.Leader) || !visible(point, party.Healer) ||
                (separated && !visible(point, separated)))
                continue;
            if (DungeonKeys::WalkSharedStep(bot, Position(point.X, point.Y, point.Z)))
                return true;
            if (++checked == 2)
                return false;
        }
    }
    return false;
}

bool AssistRegroup(PlayerbotAI* ai, State& state, Party const& party, uint32 now)
{
    Player* tank = party.Leader;
    // In a mixed party the guide stays put. Never make a client chase a moving rally point.
    if (party.Human || tank->isMoving() || !CanRecover(ai, state, party) ||
        (state.LastRetreat && getMSTimeDiff(state.LastRetreat, now) < 12 * IN_MILLISECONDS))
        return false;

    auto const slot = std::find(party.Roster.begin(), party.Roster.end(), tank->GetGUID());
    if (slot == party.Roster.end())
        return false;
    for (size_t i = 0; i < party.Members.size(); ++i)
    {
        Player* member = party.Members[i];
        WalkProgress const& walk = state.Walks[i];
        if (member == tank || walk.Attempts < 2 || walk.Together || walk.Step != state.Step ||
            getMSTimeDiff(walk.Observed, now) > 4 * IN_MILLISECONDS || !Available(member) ||
            !tank->IsWithinDistInMap(member, GatherRadius) ||
            (tank->IsWithinLOSInMap(member) && member->IsWithinLOSInMap(tank)))
            continue;

        state.LastRetreat = now;
        if (SharedStep(ai, state, party, member, now))
            return true;
        if (Retrace(tank, state.Trails[slot - party.Roster.begin()], now, 0))
            return true;
        return DungeonKeys::WalkRecoveryStep(tank, member->GetPosition(), member);
    }
    return false;
}

bool CheckWalk(PlayerbotAI* ai, State& state, Party const& party, Position const& goal, bool joined)
{
    Player* bot = ai->GetBot();
    Player* tank = party.Leader;
    auto const slot = std::find(party.Roster.begin(), party.Roster.end(), bot->GetGUID());
    if (slot == party.Roster.end())
        return false;

    WalkProgress& walk = state.Walks[slot - party.Roster.begin()];
    if (!CanRecover(ai, state, party))
    {
        walk = {};
        return false;
    }

    uint32 const now = getMSTime();
    GroundTrail& trail = state.Trails[slot - party.Roster.begin()];
    if (joined || (bot == tank && !walk.Attempts))
        Remember(trail, bot, now);

    switch (walk.Observe(now, state.Step, Ground(bot->GetPosition()), Ground(goal), bot->GetExactDist(goal),
                         bot->isMoving(), joined))
    {
        case WalkOrder::Continue:
            return false;
        case WalkOrder::Hold:
            return true;
        case WalkOrder::Recover:
            if (bot != tank && bot->IsWithinDistInMap(tank, GatherRadius) && SharedStep(ai, state, party, nullptr, now))
                return true;
            if (walk.Attempts % 2 == 0 && Retrace(bot, trail, now, walk.Attempts / 2 - 1))
                return true;
            if (!DungeonKeys::WalkRecoveryStep(bot, goal, bot == tank ? nullptr : tank))
                TryPath(bot, goal);
            return true;
        case WalkOrder::Block:
            // Temporary cover can outlast the fight. Stop sending paths while a live object
            // blocks an otherwise clear sight ray. Resume as soon as the obstruction clears.
            if (bot != tank && !party.Human && getMSTimeDiff(walk.Improved, now) < 6 * MINUTE * IN_MILLISECONDS &&
                bot->IsWithinLOSInMap(tank, VMAP::ModelIgnoreFlags::Nothing, LINEOFSIGHT_CHECK_VMAP) &&
                !bot->IsWithinLOSInMap(tank, VMAP::ModelIgnoreFlags::Nothing, LINEOFSIGHT_CHECK_GOBJECT_ALL))
            {
                walk.Obstructed = true;
                return true;
            }
            if (walk.Obstructed && bot->IsWithinLOSInMap(tank))
            {
                walk = {};
                return false;
            }
            state.Control = Mode::Blocked;
            Notify(GET_PLAYERBOT_AI(tank), "dungeon_guide_regroup",
                   "A party member cannot reach me. Use guide follow to regroup or guide resume to retry.");
            return true;
    }
    return false;
}

bool FollowLane(Player* bot, Party const& party, GroundPoint here, GroundPoint center)
{
    auto const& peers = party.Members;
    auto const slot = std::find(peers.begin(), peers.end(), bot);
    auto const leader = std::find(peers.begin(), peers.end(), party.Leader);
    float const lane =
        Regions::Lane(unsigned(slot - peers.begin()), unsigned(leader - peers.begin()), unsigned(peers.size()));
    if (lane == 0.0f || here.Near(center, 8.0f))
        return false;

    GroundPoint point = Regions::Approach(here, center, lane);
    point.Z = bot->GetMap()->GetHeight(bot->GetPhaseMask(), point.X, point.Y, center.Z + 1.5f, true, 3.0f);
    if (!point.Near(center, 2.3f) || std::abs(point.Z - center.Z) > 0.8f ||
        !bot->IsWithinLOS(point.X, point.Y, point.Z + 1.5f))
        return false;

    for (Player* peer : peers)
        if (peer != bot &&
            peer->GetExactDist(point.X, point.Y, point.Z) < (IsRealPlayer(peer) || IsSelfBot(peer) ? 2.5f : 1.0f))
            return false;

    Position const stop(point.X, point.Y, point.Z);
    return BodyFits(bot, stop) && TryPath(bot, stop, true);
}

bool WalkCrossing(PlayerbotAI* ai, GroundPoint here, Regions::Plan const& plan, uint32 stage, Party const* party)
{
    Player* bot = ai->GetBot();
    CrossingRetry& retry = Progress(ai).Crossing;
    uint32 const now = getMSTime();
    if (retry.Wait(now, bot->GetInstanceId(), stage, here, plan.Goal))
        return true;

    Position const center(plan.Goal.X, plan.Goal.Y, plan.Goal.Z);
    if (DungeonKeys::WalkPitBend(bot, center) || (party && FollowLane(bot, *party, here, plan.Goal)) ||
        TryPath(bot, center, true) ||
        (retry.Failures && DungeonKeys::WalkRecoveryStep(bot, center, nullptr, &Progress(ai).Projections)))
    {
        retry = {};
        return true;
    }
    retry.Reject(now);
    return false;
}

// The caller owns the objective and has already checked the party and its current controller.
// A region can only split that walk into smaller legs. It cannot grant a pull or advance a script.
bool WalkRoute(PlayerbotAI* ai, State const& state, Position const& goal, Party const* party = nullptr)
{
    Player* bot = ai->GetBot();
    bool const carried = bot->GetVehicle() || bot->GetTransport() || bot->IsFlying();
    bool const forced = bot->IsFalling() || bot->IsGravityDisabled() ||
                        (!bot->movespline->Finalized() &&
                         bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == EFFECT_MOTION_TYPE);
    auto const travel = Regions::SelectTravel(carried, forced, DungeonKeys::OnGundrakBridge(bot),
                                              bot->GetMapId() == MAP_TRIAL_OF_THE_CHAMPION,
                                              GuidesMovement(bot) && sPlayerbotAIConfig.DungeonRegionNavigation);
    if (travel == Regions::Travel::Hold)
        return true;
    if (travel == Regions::Travel::Deck)
    {
        // A missing or closed bridge must never fall through to a mesh route under the deck.
        if (!bot->isMoving())
            DungeonKeys::WalkBridgeDeck(bot, goal.GetPositionX());
        return true;
    }
    if (travel == Regions::Travel::Local || bot->isMoving() || bot->GetExactDist(goal) <= StepSize ||
        !bot->GetInstanceScript())
        return Walk(bot, goal);

    bool const controlled = ai->HasGameClientMaster();
    if (!MayRecover(state.Control == Mode::Active, state.BossWait || state.Request, VoluntaryGround(bot), state.Human,
                    !state.Controller.IsEmpty(), !controlled || ai->GetMaster()->GetGUID() == state.Controller) ||
        !Available(bot) || !ai->CanMove() || !bot->movespline->Finalized())
        return false;

    InstanceScript* instance = bot->GetInstanceScript();
    bool const pit = bot->GetMapId() == MAP_PIT_OF_SARON;
    constexpr uint32 garfrost = 0, ick = 1, progress = 4;
    constexpr uint32 bjarngrim = 0, volkhan = 3;
    if (pit && (instance->GetData(garfrost) != DONE || instance->GetData(ick) != DONE))
        return Walk(bot, goal);

    uint32 stage = Regions::Bridge;
    if (pit)
        stage = instance->GetData(progress);
    else if (instance->GetBossState(bjarngrim) == DONE)
        stage = instance->GetBossState(volkhan) == DONE ? Regions::Passage : Regions::Forge;

    GroundPoint const here = Ground(bot->GetPosition()), end = Ground(goal);
    bool const clear = here.Near(end, 45.0f) && bot->IsWithinLOS(end.X, end.Y, end.Z + 1.5f);
    Regions::Plan const plan =
        pit ? Regions::Mine.Route(here, end, stage, clear) : Regions::Foundry.Route(here, end, stage, clear);
    if (plan.Order == Regions::Action::Closed)
        return true;
    if (plan.Order == Regions::Action::Via)
        return WalkCrossing(ai, here, plan, stage, party);

    return Walk(bot, goal);
}

void Advance(PlayerbotAI* ai, State& state, Party const& party, uint32 now)
{
    Player* tank = party.Leader;
    auto route = Route(tank);
    if (!state.Step && !state.Return.Started && !DungeonKeys::OnGundrakStairs(tank))
    {
        // On re-entry skip only the contiguous set of encounters the instance still reports as done.
        state.Step = ClearedPrefix(tank, route);

        // An ambush wipe leaves both earlier bosses credited. A regroup on the lower road
        // still needs the approach through Ick before the switchback is reachable.
        if (tank->GetMapId() == MAP_PIT_OF_SARON && state.Step < route.size() && route[state.Step].Boss == 36658 &&
            tank->GetPositionX() < 760.0f && tank->GetPositionZ() < 540.0f)
            state.Step = 1;

        // A tank resurrected on the Forge road has lost its local step, but never returned to the portal.
        // Rejoin a visible landmark on this floor without passing the first unfinished encounter.
        if (tank->GetMapId() == MAP_THE_FORGE_OF_SOULS && !state.Human && !state.Step && !route.empty() &&
            tank->GetExactDist(route[0].X, route[0].Y, route[0].Z) > 60.0f)
        {
            float nearest = 28.0f;
            for (size_t i = 0; i < route.size() && !route[i].Boss; ++i)
            {
                Landmark const& candidate = route[i];
                float const distance = tank->GetExactDist(candidate.X, candidate.Y, candidate.Z);
                if (distance < nearest && std::abs(tank->GetPositionZ() - candidate.Z) < 5.0f &&
                    tank->IsWithinLOS(candidate.X, candidate.Y, candidate.Z + 1.5f))
                {
                    nearest = distance;
                    state.Step = uint32(i);
                }
            }
        }
    }

    // A portal return can reset the local cursor while Brann completes the Tribunal.
    // Only the instance can confirm that both side wings and the final door are clear.
    if (tank->GetMapId() == MAP_HALLS_OF_STONE && state.Step + 1 < route.size() && route.back().Boss == 27978)
    {
        constexpr uint32 krystallus = 0, maiden = 1, tribunal = 2, door = 5;
        InstanceScript* instance = tank->GetInstanceScript();
        if (instance && instance->GetData(krystallus) == DONE && instance->GetData(maiden) == DONE &&
            instance->IsBossDone(tribunal) && instance->IsBossDone(door))
        {
            state.Step = uint32(route.size() - 1);
            state.Attempts = 0;
        }
    }

    while (state.Step < route.size())
    {
        Landmark const& point = route[state.Step];
        bool const landed =
            (tank->GetMapId() == 601 && point.Z > 600.0f && tank->GetPositionZ() < 350.0f) ||
            (tank->GetMapId() == 578 && tank->GetPositionX() < 1000.0f && tank->GetPositionZ() > 340.0f);
        if (point.Boss ? !Done(tank, point) : !landed && tank->GetExactDist(point.X, point.Y, point.Z) > Arrival)
            break;

        ++state.Step;
        state.Attempts = 0;
        state.BossWait = false;
    }

    if (state.Step == route.size())
        return;

    Landmark const& point = route[state.Step];
    Position const next(point.X, point.Y, point.Z);
    if (point.Boss == 28921 && tank->GetInstanceScript())
    {
        EncounterState const phase = tank->GetInstanceScript()->GetBossState(1);
        bool const restart = RevisitCrusher(state.CrusherEvent, phase == NOT_STARTED, party.Human, state.Step);
        state.CrusherEvent = phase == IN_PROGRESS;
        if (restart)
        {
            // A fresh first pack starts the event. Return to its approach once per observed reset.
            CancelOrder(ai, state);
            --state.Step;
            return;
        }
    }
    // Let the rhino finish its scripted run and unload before anyone pulls it.
    // Intercepting the mounted group on the deck can strand a rider in the water.
    if (!party.Human && point.Boss == 29306 && DungeonKeys::OnGundrakBridge(tank) && tank->GetPositionX() < 1759.0f &&
        !state.Request)
    {
        if (!state.PatrolWait)
            state.PatrolWait = now;
        if (getMSTimeDiff(state.PatrolWait, now) < 30 * IN_MILLISECONDS)
        {
            Creature* rider = tank->FindNearestCreature(29982, 125.0f, true);
            Unit* rhino = rider ? rider->GetVehicleBase() : nullptr;
            if (rhino && rhino->GetEntry() == 29931 && !rhino->IsInCombat() && !rider->IsInCombat())
                return;
        }
    }
    bool const waiting = state.PatrolWait != 0;
    bool const hold = DungeonDepths::WaitForPatrol(tank, point, state.PatrolWait);
    if (state.Human && !waiting && state.PatrolWait)
        Notify(ai, "dungeon_guide_patrol", "I will intercept the patrol on this bridge. Use guide pause to wait.");
    if (hold)
        return;
    Unit* target = Target(tank, next, !party.Human);
    if (target && IssuePull(ai, state, target, now))
        return;

    // Another member can finish a pull before the tank gets a combat update. A stale
    // request would then keep every encounter walk on hold. Keep consent and pacing.
    if (!target && state.Request && state.Control == Mode::Active && state.LastPull)
    {
        Unit* prior = ai->GetUnit(state.Request);
        if (FinishedPull(state.LastPull, now, state.BossWait, tank->IsInCombat() || tank->GetVictim(),
                         prior && prior->IsAlive()))
            state.Request.Clear();
    }

    if (!target && state.Human && !Confirm(ai, state, EventKey(tank)))
        return;

    if (!target && tank->GetMapId() == 578 && tank->GetInstanceScript() &&
        tank->GetInstanceScript()->GetData(0) == DONE)
        return;

    // The instance keeps the ambush stage on a wipe. Let the returning guide finish the
    // lower road instead of ordering a path from the forge straight to the upper ledge.
    if (!target && (point.Boss || tank->GetMapId() != MAP_PIT_OF_SARON) && DungeonEscape::Update(ai))
        return;

    if (!target && DungeonEvent::Update(ai))
        return;

    if (!target && DungeonKeys::Update(ai))
        return;

    // On the steep bend below Taldaram a long path to Amanitar can project through the ledge.
    // Follow the lower side of the bend in short, collision-checked steps.
    if (!target && tank->GetMapId() == MAP_AHN_KAHET_THE_OLD_KINGDOM && point.Boss == 30258 &&
        tank->GetExactDist(456.0f, -870.0f, -46.0f) < 12.0f && tank->GetPositionZ() > -53.0f &&
        tank->GetPositionX() > 452.0f && TryPath(tank, Position(451.1f, -871.7f, -51.6f)))
    {
        state.Attempts = 0;
        return;
    }

    if (!target && tank->GetExactDist(next) > Arrival &&
        (CheckWalk(ai, state, party, next, false) || WalkRoute(ai, state, next)))
    {
        // Backoff consumes a tick without making progress. Keep the ordinary blocked-route budget.
        if (!state.Crossing.Failures)
            state.Attempts = 0;
        return;
    }

    // A waypoint patrol can be outside pull range when the group reaches its landmark.
    // Check once before declaring a blockage. Let the regular targeting and consent gates do the pull.
    if (!target && point.Boss && state.Attempts + 1 == MaxAttempts && tank->GetExactDist(next) <= Arrival)
    {
        constexpr float patrolRadius = 80.0f;
        constexpr uint32 patrolBudget = 2 * MINUTE * IN_MILLISECONDS;
        if (state.WaitingForBoss != point.Boss)
        {
            Creature* patrol = tank->FindNearestCreature(point.Boss, patrolRadius, true);
            if (patrol && patrol->GetDefaultMovementType() == WAYPOINT_MOTION_TYPE && patrol->GetWaypointPath() &&
                !patrol->IsInCombat())
            {
                state.WaitingForBoss = point.Boss;
                state.BossSeen = now;
            }
        }
        if (state.WaitingForBoss == point.Boss && getMSTimeDiff(state.BossSeen, now) < patrolBudget)
            return;
    }

    // The Hadronox event starts below the party. Wait for the spider to climb the tunnel.
    uint32 const limit = point.Boss == 28921 ? 240 : MaxAttempts;
    if (++state.Attempts >= limit)
    {
        state.Control = Mode::Blocked;
        Notify(ai, "dungeon_guide_blocked", "I cannot reach the next objective. Use guide follow or guide resume.");
    }
}
}  // namespace

bool WalkStep(Player* player, Position const& goal)
{
    return player && player->IsInWorld() && !player->IsBeingTeleported() && !player->IsInCombat() &&
           !player->GetVehicle() && Available(player) && Walk(player, goal);
}

bool WalkEncounterStep(PlayerbotAI* ai, Position const& goal)
{
    Player* bot = ai->GetBot();
    State const& state = Progress(ai);
    return state.Control == Mode::Active && !state.Request && !state.BossWait && Available(bot) &&
           VoluntaryGround(bot) && WalkRoute(ai, state, goal);
}

bool WalkGhostStep(Player* ghost, Position const& goal)
{
    return ghost && ghost->HasPlayerFlag(PLAYER_FLAGS_GHOST) && Walk(ghost, goal);
}

Player* Tank(Player* member)
{
    Party party;
    return member && Inspect(member, party) ? party.Leader : nullptr;
}

static Position EntranceApproach(Player* ghost, ReturnRoute& route, AreaTrigger const& portal)
{
    // The overland entrance to Ahn'kahet is at the bottom of a second, winding tunnel.
    // Stay on the switchback shared with the Azjol-Nerub return. The direct line ends on the lip above it.
    static Position const cavern[] = {{3764.6f, 2075.8f, 91.5f}, {3746.7f, 2094.9f, 91.0f}, {3724.1f, 2104.7f, 86.5f},
                                      {3711.4f, 2110.1f, 78.9f}, {3697.8f, 2111.2f, 70.1f}, {3697.6f, 2115.9f, 65.7f},
                                      {3707.9f, 2129.3f, 58.1f}, {3735.7f, 2143.0f, 51.6f}, {3743.7f, 2124.1f, 44.8f},
                                      {3721.0f, 2138.3f, 39.0f}, {3693.5f, 2136.8f, 33.0f}, {3679.8f, 2114.9f, 26.6f},
                                      {3656.5f, 2095.1f, 14.2f}, {3636.3f, 2069.8f, 3.1f},  {3642.0f, 2038.8f, 2.1f}};
    // Follow the inside street before turning toward the prison. The outside corner clips a stall.
    static Position const prison[] = {{5741.0f, 642.0f, 648.1f}, {5745.4f, 621.0f, 648.7f}, {5747.9f, 602.1f, 648.9f},
                                      {5749.2f, 581.2f, 650.1f}, {5741.4f, 569.5f, 651.8f}, {5725.6f, 544.4f, 653.1f},
                                      {5705.2f, 520.4f, 651.6f}, {5695.3f, 506.4f, 652.9f}, {5678.8f, 485.0f, 652.5f}};
    // Both returning mages followed the lower road. The upper terrain seam strands a wisp in place.
    static Position const stone[] = {{9012.8f, -1160.1f, 1059.3f}, {9004.0f, -1153.5f, 1059.0f},
                                     {8996.0f, -1146.4f, 1057.0f}, {8990.2f, -1127.0f, 1051.8f},
                                     {8985.4f, -1105.9f, 1047.6f}, {8955.2f, -1074.2f, 1045.4f},
                                     {8927.0f, -1041.6f, 1041.5f}, {8925.0f, -1008.9f, 1039.6f}};
    // The Caverns of Time entrance is around the north bend and below the graveyard.
    static Position const timeways[] = {
        {-8167.7f, -4617.8f, -128.3f}, {-8179.4f, -4599.6f, -134.4f}, {-8222.7f, -4595.7f, -148.1f},
        {-8266.7f, -4597.3f, -160.8f}, {-8309.3f, -4597.3f, -172.1f}, {-8350.0f, -4596.4f, -178.0f},
        {-8380.2f, -4613.7f, -187.1f}, {-8418.9f, -4626.3f, -194.3f}, {-8450.2f, -4628.0f, -202.3f},
        {-8471.1f, -4626.3f, -204.8f}, {-8504.3f, -4595.9f, -210.4f}, {-8525.4f, -4591.0f, -211.3f},
        {-8523.0f, -4553.5f, -210.9f}, {-8518.8f, -4524.4f, -210.5f}, {-8554.0f, -4491.2f, -212.8f},
        {-8585.8f, -4446.7f, -210.8f}, {-8614.6f, -4417.6f, -208.9f}, {-8630.4f, -4397.5f, -208.5f},
        {-8676.5f, -4405.3f, -206.2f}, {-8723.9f, -4410.8f, -203.8f}, {-8754.5f, -4448.1f, -200.0f}};
    // The direct line toward Gundrak runs into the outer wall. Approach the ramp from the north.
    static Position const gundrak[] = {
        {6624.0f, -4746.7f, 451.6f}, {6627.9f, -4724.5f, 452.7f}, {6624.7f, -4701.8f, 452.7f},
        {6621.2f, -4670.3f, 451.2f}, {6637.9f, -4653.4f, 452.6f}, {6657.5f, -4634.1f, 452.2f},
        {6672.4f, -4616.5f, 452.0f}, {6700.2f, -4616.5f, 453.9f}, {6716.9f, -4629.8f, 452.7f},
        {6707.1f, -4649.1f, 446.6f}, {6706.4f, -4657.4f, 444.4f}};
    std::span<Position const> approach;
    if (route.Portal == 5205)
        approach = gundrak;
    if (route.Portal == 5150)
        approach = timeways;
    if (route.Portal == 5010)
        approach = stone;
    if (route.Portal == 5215)
        approach = cavern;
    if (route.Portal == 5209)
        approach = prison;
    while (route.Approach < approach.size() && ghost->GetExactDist(approach[route.Approach]) < 5.0f)
        ++route.Approach;
    if (route.Approach < approach.size())
        return approach[route.Approach];

    // Enter the trigger on the connected side of the ramp. Its center sits on a separate mesh.
    if (route.Portal == 5205)
        return Position(6702.2f, -4664.3f, 441.8f);

    // A trigger's center may be high above the walkable floor of its box.
    float z = portal.z;
    if (portal.height > 0.0f)
    {
        float const floor = ghost->GetMapHeight(portal.x, portal.y, z, true, portal.height / 2.0f);
        if (std::abs(floor - z) < portal.height / 2.0f)
            z = floor;
    }
    return Position(portal.x, portal.y, z);
}

namespace
{
bool GroundPartyBot(Player* bot)
{
    return bot->IsAlive() && bot->GetMap()->IsNonRaidDungeon() && bot->GetGroup() && !bot->GetGroup()->isRaidGroup() &&
           bot->GetSession() && bot->GetSession()->IsHeadless() && !IsSelfBot(bot) && !bot->GetVehicle() &&
           !bot->GetTransport() && !bot->IsFlying() && !bot->IsGravityDisabled() && !bot->IsHovering();
}

bool VoluntaryGround(Player* bot)
{
    return GroundPartyBot(bot) && !bot->IsFalling() && !bot->IsInWater() && !bot->IsRooted() &&
           !bot->IsCrowdControlled() && !bot->IsNonMeleeSpellCast(false) && !bot->HasUnitState(UNIT_STATE_IN_FLIGHT);
}

bool LiveOrder(Player* bot, MoveOwner owner)
{
    auto const expected = owner == MoveOwner::Combat ? POINT_MOTION_TYPE : ESCORT_MOTION_TYPE;
    return !bot->movespline->Finalized() && bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == expected &&
           VoluntaryGround(bot);
}

void ReviewOrder(PlayerbotAI* ai, bool allowed, bool fighting)
{
    Player* bot = ai->GetBot();
    GroundOrder& order = Progress(ai).Order;
    if (order.Owner == MoveOwner::None)
        return;

    Handoff const action = order.Review(bot->GetInstanceId(), bot->movespline->GetId(), LiveOrder(bot, order.Owner),
                                        allowed, bot->IsInCombat(), fighting);
    if (action == Handoff::Keep)
        return;
    order = {};
    if (action == Handoff::Stop)
        bot->StopMoving();
}

void ClaimOrder(PlayerbotAI* ai, MoveOwner owner, uint32 previous)
{
    Player* bot = ai->GetBot();
    uint32 const spline = bot->movespline->GetId();
    if (spline == previous || !LiveOrder(bot, owner))
        return;

    Progress(ai).Order = {owner, bot->GetInstanceId(), spline};
}

bool BodyFits(Player* bot, Position const& point)
{
    float const x = point.GetPositionX();
    float const y = point.GetPositionY();
    float const z = point.GetPositionZ();
    return bot->GetMap()->isInLineOfSight(x, y, z + 0.2f, x, y, z + bot->GetCollisionHeight(), bot->GetPhaseMask(),
                                          LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing);
}

constexpr bool OwnsMotion(uint32 recorded, uint32 current, bool finalized, bool effect)
{
    return recorded == current && !finalized && effect;
}

static_assert(OwnsMotion(42, 42, false, true));
static_assert(!OwnsMotion(42, 43, false, true));
static_assert(!OwnsMotion(42, 42, true, true));
static_assert(!OwnsMotion(42, 42, false, false));
}  // namespace

float KnockbackSpeed(Player* bot, float dirX, float dirY, float speed, float vertical)
{
    if (vertical <= 0.0f || !GroundPartyBot(bot) || bot->GetMapId() == 650 || bot->IsFalling() || bot->IsInWater())
        return speed;

    // A ground ray can finish below a second surface that intersects the player's body.
    // Preserve the impulse unless the actual collision projection overlaps solid geometry.
    float const time = 2.0f * vertical / Movement::gravity;
    float const distance = time * speed;
    constexpr float stride = 0.5f;
    if (distance < stride)
        return speed;

    float const angle = bot->GetRelativeAngle(bot->GetPositionX() - dirX, bot->GetPositionY() - dirY) + float(M_PI);
    Position landing = bot->GetPosition();
    bot->MovePositionToFirstCollision(landing, distance, angle);
    if (BodyFits(bot, landing) || !BodyFits(bot, bot->GetPosition()))
        return speed;

    float const actual = std::min(distance, bot->GetExactDist2d(landing));
    for (unsigned i = 1; i <= 6; ++i)
    {
        float const shorter = actual - stride * i;
        if (shorter < stride || shorter / time <= 0.1f)
            break;

        Position candidate = bot->GetPosition();
        bot->MovePositionToFirstCollision(candidate, shorter, angle);
        if (bot->GetExactDist2d(candidate) >= stride && BodyFits(bot, candidate) &&
            std::abs(bot->GetMapHeight(candidate.GetPositionX(), candidate.GetPositionY(),
                                       candidate.GetPositionZ() + 0.5f, true, 2.0f) -
                     candidate.GetPositionZ()) < 0.75f)
            return shorter / time;
    }
    return speed;
}

void TrackKnockback(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if (!GroundPartyBot(bot))
        return;

    State& state = Progress(ai);
    state.KnockbackInstance = bot->GetInstanceId();
    state.KnockbackSpline = bot->movespline->GetId();
    state.KnockbackActive = !bot->movespline->Finalized();
    auto const end = bot->movespline->FinalDestination();
    state.Launch = {
        {end.x, end.y, end.z}, getMSTime(), state.KnockbackActive && bot->GetExactDist(end.x, end.y, end.z) <= 1.0f};
}

static bool ResumeDescent(Player* bot, State& state)
{
    if (!state.Launch.Pending || bot->isMoving() || !bot->movespline->Finalized() ||
        bot->GetMotionMaster()->GetCurrentMovementGeneratorType() != IDLE_MOTION_TYPE || !VoluntaryGround(bot) ||
        !Available(bot))
        return false;

    VerticalLanding const launch = state.Launch;
    state.Launch.Pending = false;
    GroundPoint const here = Ground(bot->GetPosition());
    if (state.KnockbackInstance != bot->GetInstanceId() || state.KnockbackSpline == bot->movespline->GetId() ||
        !launch.Suspended(getMSTime(), here) || DungeonKeys::OnGundrakBridge(bot))
        return false;

    float const floor = bot->GetMapHeight(here.X, here.Y, here.Z, true, MAX_FALL_DISTANCE);
    if (!std::isfinite(floor) || std::abs(floor - launch.End.Z) > 0.5f || !BodyFits(bot, {here.X, here.Y, floor}) ||
        !bot->IsWithinLOS(here.X, here.Y, floor + 1.0f))
        return false;

    bot->GetMotionMaster()->MoveFall();
    return !bot->movespline->Finalized();
}

bool MovingFromKnockback(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if (!bot->IsAlive() || !bot->GetMap()->IsNonRaidDungeon() || bot->GetVehicle() || bot->GetTransport())
        return false;

    State& state = Progress(ai);
    if (!state.KnockbackActive)
        return false;

    // MotionMaster can launch the same spline without replacing fear or confusion.
    auto const owner = bot->GetMotionMaster()->GetCurrentMovementGeneratorType();
    bool const effect = owner == EFFECT_MOTION_TYPE || owner == FLEEING_MOTION_TYPE || owner == CONFUSED_MOTION_TYPE;
    state.KnockbackActive =
        state.KnockbackInstance == bot->GetInstanceId() && GroundPartyBot(bot) &&
        OwnsMotion(state.KnockbackSpline, bot->movespline->GetId(), bot->movespline->Finalized(), effect);
    return state.KnockbackActive;
}

bool KeepGuideMove(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if (!GuidesMovement(bot) || bot->IsInCombat() || ai->HasGameClientMaster())
        return false;

    GroundOrder const& order = Progress(ai).Order;
    return order.Owner == MoveOwner::Travel && order.Instance == bot->GetInstanceId() &&
           order.Spline == bot->movespline->GetId() && LiveOrder(bot, order.Owner);
}

void TrackCombatPoint(PlayerbotAI* ai, uint32 previous)
{
    Player* bot = ai->GetBot();
    if (GuidesMovement(bot) && bot->IsInCombat() && HasActiveParty(ai))
        ClaimOrder(ai, MoveOwner::Combat, previous);
}

bool HasActiveParty(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    Group* group = bot->GetGroup();
    if (!group || group->isRaidGroup() || group->GetMembersCount() != 5 || ai->HasGameClientMaster() ||
        !bot->GetSession() || !bot->GetSession()->IsHeadless() || IsSelfBot(bot) ||
        (!bot->GetMap()->IsNonRaidDungeon() && (bot->IsAlive() || !bot->HasCorpse())))
        return false;

    ReturnRoute const& route = Progress(ai).Return;
    if (!route.Map || route.Group != group->GetGUID())
        return false;
    if (bot->GetMap()->Instanceable())
    {
        if (route.Map != bot->GetMapId() || route.Instance != bot->GetInstanceId())
            return false;
    }
    else if (route.Map != bot->GetCorpseLocation().GetMapId() ||
             (route.Started && route.Death != ai->GetAiObjectContext()->GetValue<uint32>("death count")->Get()))
        return false;

    for (auto const& slot : group->GetMemberSlots())
        if (std::find(route.Roster.begin(), route.Roster.end(), slot.guid) == route.Roster.end())
            return false;

    return true;
}

static bool ClosedEntrance(Player* ghost, AreaTrigger const& portal)
{
    if (ghost->GetExactDist2d(portal.x, portal.y) > 35.0f)
        return false;

    uint32 entry = 0;
    switch (portal.entry)
    {
        case 5209:
            entry = 193019;
            break;  // Violet Hold
        case 5635:
            entry = 201759;
            break;  // Forge of Souls
        case 5636:
            entry = 201760;
            break;  // Halls of Reflection
        case 5637:
            entry = 201761;
            break;  // Pit of Saron
        default:
            return false;
    }
    GameObject* door = ghost->FindNearestGameObject(entry, 10.0f, true);
    if (!door || door->GetGoState() != GO_STATE_READY)
        return false;

    // A gate may close behind the ghost on the last leg. Wait only on the outside.
    float const x = door->GetPositionX(), y = door->GetPositionY();
    return (ghost->GetPositionX() - x) * (portal.x - x) + (ghost->GetPositionY() - y) * (portal.y - y) <= 0.0f;
}

bool ReturnToDungeon(PlayerbotAI* ai)
{
    Player* ghost = ai->GetBot();
    ReturnRoute& route = Progress(ai).Return;
    if (!route.Group)
        return false;
    if (!ghost->HasPlayerFlag(PLAYER_FLAGS_GHOST) || !ghost->HasCorpse() || !HasActiveParty(ai))
    {
        route = {};
        return false;
    }

    // The guide owns movement for this ghost. A real pending party resurrection still takes precedence.
    if (ghost->IsBeingTeleported())
        return true;
    if (ghost->isResurrectRequested() && !ghost->HasPreventResurectionAura())
    {
        for (ObjectGuid const& caster : route.Roster)
        {
            if (!ghost->isResurrectRequestedBy(caster))
                continue;
            if (!ghost->HasResurrectRequestTimer() || !ghost->HasCorpseReclaimDelay())
            {
                WorldPacket response(CMSG_RESURRECT_RESPONSE);
                response << caster << uint8(1);
                ghost->GetSession()->HandleResurrectResponseOpcode(response);
            }
            return true;
        }
    }

    // Never pass a still-owned corpse to the outdoor teleport or free resurrection fallback.
    constexpr uint32 gatePoll = 2 * IN_MILLISECONDS;
    constexpr uint32 passivePoll = 30 * IN_MILLISECONDS;
    uint32 const now = getMSTime();
    if (ghost->IsFalling() || getMSTimeDiff(route.LastProbe, now) < route.ProbeDelay)
        return true;

    route.LastProbe = now;
    route.ProbeDelay = 0;
    if (!route.Started)
    {
        route.Started = now;
        route.Death = ai->GetAiObjectContext()->GetValue<uint32>("death count")->Get();
    }

    AreaTrigger const* at = route.Portal ? sObjectMgr->GetAreaTrigger(route.Portal) : nullptr;
    if (!at || at->map != ghost->GetMapId())
    {
        at = nullptr;
        route.Portal = 0;
        route.Approach = 0;
        route.WaitingAtGate = false;
        float distance = 2000.0f;
        for (auto const& [id, dest] : sObjectMgr->GetAllAreaTriggerTeleports())
        {
            if (dest.target_mapId != route.Map)
                continue;
            AreaTrigger const* candidate = sObjectMgr->GetAreaTrigger(id);
            if (!candidate || candidate->map != ghost->GetMapId())
                continue;
            float const d = ghost->GetExactDist(candidate->x, candidate->y, candidate->z);
            if (d < distance)
            {
                distance = d;
                route.Portal = id;
                at = candidate;
            }
        }
        if (!at)
        {
            route.ProbeDelay = passivePoll;
            return true;
        }
    }

    if (ghost->IsInAreaTriggerRadius(at))
    {
        // A denied entry is not a failed path. Opening a gate must never reset the opcode budget.
        route.ProbeDelay = passivePoll;
        if (route.Entries >= MaxAttempts)
            return true;
        ++route.Entries;
        WorldPacket packet(CMSG_AREATRIGGER);
        packet << route.Portal;
        ghost->GetSession()->HandleAreaTriggerOpcode(packet);
        return true;
    }

    if (ClosedEntrance(ghost, *at))
    {
        route.WaitingAtGate = true;
        route.ProbeDelay = gatePoll;
        return true;
    }

    // A closed gate costs no attempts. Once open, cross it before it closes again.
    if (route.WaitingAtGate)
    {
        route.WaitingAtGate = false;
        route.Started = now;
        route.Attempts = 0;
    }
    uint32 const previous = route.Approach;
    Position const approach = EntranceApproach(ghost, route, *at);
    if (route.Approach > previous)
        route.Attempts = 0;

    bool const passive =
        getMSTimeDiff(route.Started, now) >= 10 * MINUTE * IN_MILLISECONDS || route.Attempts >= MaxAttempts;
    if (!FlyToFrozenHalls(ghost, route.Portal, approach) && !Walk(ghost, approach) && route.Attempts < MaxAttempts)
    {
        ++route.Attempts;
        // The next bend can be reachable on foot despite a failed mesh projection. Stay on the
        // current leg, away from the entrance and its separate gate and entry budgets.
        if (!passive && route.Attempts >= 2 && ghost->GetExactDist(at->x, at->y, at->z) > 35.0f &&
            ghost->GetExactDist(approach) <= GatherRadius && !ghost->IsFlying() && !ghost->IsGravityDisabled() &&
            !ghost->IsInWater() && !ghost->GetVehicle() && !ghost->GetTransport() && !ghost->IsRooted() &&
            !ghost->IsCrowdControlled() && ghost->movespline->Finalized())
            DungeonKeys::WalkRecoveryStep(ghost, approach, nullptr);
    }
    if (passive || route.Attempts >= MaxAttempts)
        route.ProbeDelay = passivePoll;

    return true;
}

bool Command(PlayerbotAI* ai, Player* owner, std::string const& text)
{
    if (!owner || !text.starts_with("guide "))
        return false;

    Player* bot = ai->GetBot();
    if (!MayCommand(owner == ai->GetMaster(), ai->HasGameClientMaster(),
                    bot->GetGroup() && owner->GetGroup() == bot->GetGroup(), !Route(bot).empty(), IsSelfBot(bot)))
        return false;

    State& state = Progress(ai);
    // A status query must neither reset the guide nor acknowledge a pending encounter.
    if (text == "guide status")
    {
        Party current;
        if (!Inspect(bot, current))
        {
            if (!PlayerbotAI::IsTank(bot))
                return false;
            Reply(ai, state.Reply, Signal::Roster);
            return true;
        }
        if (current.Leader != bot)
            return false;
        Reply(ai, state.Reply, Status(ai, state, current));
        return true;
    }
    // A death, transfer or temporary disconnect must not prevent the controller from stopping the route.
    if ((text == "guide pause" || text == "guide follow") && state.Group == bot->GetGroup()->GetGUID())
    {
        bool const leading =
            state.Control == Mode::Active || state.Control == Mode::Blocked || state.Control == Mode::Paused;
        bool const moving = leading || state.Request;
        CancelOrder(ai, state);
        state.Control = text == "guide pause" && leading ? Mode::Paused : Mode::Follow;
        state.Warning = {};
        if (GuidesMovement(bot))
            ReviewOrder(ai, false, bot->IsInCombat());
        else if (moving && !bot->IsInCombat() && bot->IsAlive() && !bot->IsFalling() && !bot->GetVehicle())
            bot->StopMoving();

        return true;
    }

    Party party;
    if (!Inspect(bot, party) || party.Leader != bot)
        return false;

    if (!Current(state, party))
    {
        if (GuidesMovement(bot))
            ReviewOrder(ai, false, bot->IsInCombat());
        CancelOrder(ai, state);
        Reset(state, party);
    }

    if (text == "guide ready")
    {
        if (state.BossWait && (state.Control == Mode::Active || state.Request))
        {
            state.BossWait = false;
            state.Prompt = {};
        }

        return true;
    }

    if (text == "guide pull")
    {
        if (ai->HasStrategy("stay", BOT_STATE_NON_COMBAT))
        {
            Reply(ai, state.Reply, Signal::Hold);
            return true;
        }
        Unit* selected = owner->GetSelectedUnit();
        if (ai->GetState() != BOT_STATE_NON_COMBAT || !Ready(party) || !Eligible(bot, selected))
        {
            Signal const reason = Readiness(party);
            Reply(ai, state.Reply,
                  reason != Signal::Ready                  ? reason
                  : ai->GetState() != BOT_STATE_NON_COMBAT ? Signal::Combat
                                                           : Signal::Target);
            return true;
        }

        // This command authorizes the marked target only. Preserve the previous control mode.
        CancelOrder(ai, state);
        state.Request = selected->GetGUID();
        return true;
    }

    if (text == "guide resume" && state.Control != Mode::Paused && state.Control != Mode::Blocked)
        return true;

    if (text != "guide lead" && text != "guide resume")
        return false;

    if (state.Control == Mode::Active)
        return true;

    CancelOrder(ai, state);
    state.Control = Mode::Active;
    Notify(ai, "dungeon_guide_start",
           "I will pull when everyone is ready. Use guide pause to stop or guide follow to lead.");
    return true;
}

// The boulder can hide a body less than six yards away. Find a casting position
// beside the obstruction instead of repeatedly walking straight into it.
static bool StepAroundBoulder(Player* bot, WorldObject* body)
{
    if (bot->GetMapId() != MAP_PIT_OF_SARON || bot->GetExactDist(body) > 12.0f || bot->isMoving())
        return false;

    float const angle = body->GetAngle(bot);
    for (float offset : {1.2f, -1.2f, 2.2f, -2.2f})
    {
        float const x = body->GetPositionX() + 5.0f * std::cos(angle + offset);
        float const y = body->GetPositionY() + 5.0f * std::sin(angle + offset);
        float const z = bot->GetMapHeight(x, y, bot->GetPositionZ() + 2.0f, true, 6.0f);
        if (std::abs(z - bot->GetPositionZ()) <= 2.5f && body->IsWithinLOS(x, y, z + 1.5f) &&
            bot->IsWithinLOS(x, y, z + 1.5f) && TryPath(bot, Position(x, y, z)))
            return true;
    }
    return false;
}

bool PartyRebirth(Player* bot)
{
    return bot->IsInWorld() && bot->GetMap()->IsNonRaidDungeon() && bot->GetGroup() &&
           !bot->GetGroup()->isRaidGroup() && bot->GetGroup()->GetMembersCount() == 5 && !Route(bot).empty() &&
           bot->GetSession() && bot->GetSession()->IsHeadless() && !IsSelfBot(bot);
}

Player* RebirthTarget(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    Party party;
    if (!VoluntaryGround(bot) || bot->isMoving() || !bot->movespline->Finalized() || bot->IsMounted() ||
        !bot->IsStandState() || !Inspect(bot, party) || bot == party.Leader)
        return nullptr;

    BattleRecovery recovery;
    recovery.TankDown = !party.Leader->IsAlive();
    recovery.HealerDown = !party.Healer->IsAlive();
    Player* damage = nullptr;
    Unit* first = nullptr;
    bool multiple = false;
    float lowest = 100.0f;
    for (Player* member : party.Members)
    {
        // Yield to an outstanding offer or a cast already being made by a player or another bot.
        if (member->isResurrectRequested())
            return nullptr;
        if (Spell* cast = member->GetCurrentSpell(CURRENT_GENERIC_SPELL))
            if (cast->GetSpellInfo()->HasEffect(SPELL_EFFECT_RESURRECT) ||
                cast->GetSpellInfo()->HasEffect(SPELL_EFFECT_RESURRECT_NEW))
                return nullptr;

        if (!member->IsAlive())
        {
            if (member != party.Leader && member != party.Healer)
                ++recovery.DamageDown;
            if (member->getDeathState() != DeathState::Corpse || member->HasPreventResurectionAura() ||
                member->GetUInt32Value(PLAYER_SELF_RES_SPELL) || member->IsGameMaster() ||
                !bot->IsWithinDistInMap(member, 29.0f) || !bot->IsWithinLOSInMap(member))
                continue;
            if (member == party.Leader)
                recovery.TankEligible = true;
            else if (member == party.Healer)
                recovery.HealerEligible = true;
            else if (!damage || bot->GetExactDist(member) < bot->GetExactDist(damage))
                damage = member;
            continue;
        }

        lowest = std::min(lowest, member->GetHealthPct());
        for (auto const& ref : member->GetCombatManager().GetPvECombatRefs())
        {
            Unit* enemy = ref.second->GetOther(member);
            if (!enemy || !enemy->IsCreature() || !enemy->IsAlive() || !enemy->IsInCombat() ||
                !member->IsValidAttackTarget(enemy))
                continue;
            if (!first)
                first = enemy;
            multiple |= first != enemy;
            if (enemy->ToCreature()->IsDungeonBoss())
                recovery.BossHealth = std::max(recovery.BossHealth, enemy->GetHealthPct());
        }
    }

    // A resurrection returns the recipient to the caster. Keep that position safe and let urgent heals win.
    if (!SafeRebirth({bot == party.Leader, bot == party.Healer}, bot->GetHealthPct(), bot->GetPowerPct(POWER_MANA),
                     lowest, !bot->getAttackers().empty()) ||
        ai->GetAiObjectContext()->GetValue<Aura*>("area debuff")->Get())
        return nullptr;

    recovery.Opponent = first != nullptr;
    recovery.LastEnemyDying = first && !multiple && first->HealthBelowPct(10);
    switch (recovery.Choose())
    {
        case RevivalRole::Healer:
            return party.Healer;
        case RevivalRole::Tank:
            return party.Leader;
        case RevivalRole::Damage:
            return damage;
        default:
            return nullptr;
    }
}

static SpellInfo const* ResurrectionSpell(Player* bot)
{
    SpellInfo const* spell = nullptr;
    for (uint32 id : {2006u, 7328u, 2008u, 50769u})
        if (bot->HasSpell(id))
        {
            spell = sSpellMgr->GetSpellInfo(id);
            break;
        }
    if (!spell)
        return nullptr;
    while (spell->GetNextRankSpell() && bot->HasSpell(spell->GetNextRankSpell()->Id))
        spell = spell->GetNextRankSpell();
    return spell;
}

// The core rejects ordinary resurrection on a mount, even at melee distance.
static bool ReadyToRevive(Player* bot)
{
    if (bot->GetInstanceScript() && bot->GetInstanceScript()->IsEncounterInProgress())
        return false;
    if (!bot->IsMounted())
        return true;
    if (!VoluntaryGround(bot))
        return false;

    WorldPacket cancel(CMSG_CANCEL_MOUNT_AURA);
    bot->GetSession()->HandleCancelMountAuraOpcode(cancel);
    return !bot->IsMounted();
}

// A released player is outside the instance but the corpse remains a valid spell target.
static void ReviveAtCorpse(Player* bot, State& state, uint32 now)
{
    if (!Available(bot) || !bot->IsStandState() || bot->isMoving() ||
        getMSTimeDiff(state.NextCheck, now) < 2 * IN_MILLISECONDS)
        return;

    state.NextCheck = now;
    SpellInfo const* spell = ResurrectionSpell(bot);
    if (!spell)
        return;

    Map* map = bot->GetMap();
    Player* healer = nullptr;
    for (ObjectGuid const& guid : state.Return.Roster)
        if (Player* ally = ObjectAccessor::GetPlayer(*bot, guid))
        {
            if (ally->IsInCombat())
                return;
            if (ally != bot && ally->IsAlive() && PlayerbotAI::IsHeal(ally))
                healer = ally;
        }

    Corpse* approach = nullptr;
    for (ObjectGuid const& guid : state.Return.Roster)
    {
        Corpse* body = map->GetCorpseByPlayer(guid);
        if (!body || !body->IsInWorld() || body->GetType() == CORPSE_BONES || !bot->IsWithinDistInMap(body, 55.0f))
            continue;
        // The healer can be far down the road after Ick. Let the nearby tank cover the body.
        if (healer && (!PlayerbotAI::IsTank(bot) || healer->IsWithinDistInMap(body, 55.0f)))
            continue;
        if (!bot->IsWithinDistInMap(body, 29.0f) || !bot->IsWithinLOSInMap(body))
        {
            if (!approach || bot->GetExactDist(body) < bot->GetExactDist(approach))
                approach = body;
            continue;
        }

        if (!ReadyToRevive(bot))
            return;
        SpellCastTargets targets;
        targets.SetCorpseTarget(body);
        if (bot->CastSpell(targets, spell, nullptr, TRIGGERED_NONE) == SPELL_CAST_OK)
            return;
    }

    // Move only far enough to get a cast. A corpse can be inside the reset pack.
    if (approach && !StepAroundBoulder(bot, approach) && bot->GetExactDist(approach) > 12.0f)
        TryPath(bot, approach->GetPosition());
}

// Select once per body in roster order. Prefer an immediate cast, then the healer,
// then the nearest remaining reviver. A human is never assigned a destination.
static Player* Reviver(Party const& party, Player* member, uint32 now)
{
    Player* best = nullptr;
    bool inRange = false;
    for (Player* ally : party.Members)
    {
        if (!ally->IsAlive() || ally->IsInCombat() || ally->GetVehicle() || ally->GetTransport() ||
            !ResurrectionSpell(ally))
            continue;

        // A failed cast must not reserve a body forever when another caster can help.
        if (PlayerbotAI* helper = GET_PLAYERBOT_AI(ally))
        {
            State const& state = Progress(helper);
            if (state.FailedRevive == member->GetGUID() &&
                getMSTimeDiff(state.ReviveFailureTime, now) < 12 * IN_MILLISECONDS)
                continue;
        }

        bool const ready = ally->IsWithinDistInMap(member, 29.0f) && ally->IsWithinLOSInMap(member);
        if (!best || (ready && !inRange) ||
            (ready == inRange && best != party.Healer &&
             (ally == party.Healer || ally->GetExactDist(member) < best->GetExactDist(member))))
        {
            best = ally;
            inRange = ready;
        }
    }
    return best;
}

static bool RevivePartyMember(PlayerbotAI* ai, Party const& party)
{
    Player* bot = ai->GetBot();
    if (!Available(bot) || !bot->IsStandState() || !VoluntaryGround(bot) ||
        ai->HasStrategy("stay", BOT_STATE_NON_COMBAT))
        return false;

    SpellInfo const* spell = ResurrectionSpell(bot);
    InstanceScript* instance = bot->GetInstanceScript();
    if (!spell || (instance && (instance->IsEncounterInProgress() ||
                                (bot->GetMapId() == MAP_HALLS_OF_REFLECTION &&
                                 instance->GetBossState(HallsOfReflection::LichKing) == IN_PROGRESS))))
        return false;

    Player* approach = nullptr;
    uint32 const now = getMSTime();
    // Give healing first priority, but do not wait for a mounted tank to regenerate
    // by itself. Available still protects active casts and the next pull needs Ready.
    uint32& grace = Progress(ai).HealGraceStart;
    if (std::any_of(party.Members.begin(), party.Members.end(),
                    [](Player* ally) { return ally->IsAlive() && ally->HealthBelowPct(65); }))
    {
        if (!grace)
            grace = now;
        if (party.Human || getMSTimeDiff(grace, now) < 10 * IN_MILLISECONDS)
            return false;
    }
    uint32& last = Progress(ai).NextCheck;
    for (Player* member : party.Members)
    {
        if (member->getDeathState() != DeathState::Corpse || member->isResurrectRequested() ||
            member->HasPreventResurectionAura() || Reviver(party, member, now) != bot)
            continue;

        if (bot->IsWithinDistInMap(member, 29.0f) && bot->IsWithinLOSInMap(member))
        {
            if (!bot->isMoving() && getMSTimeDiff(last, now) >= 2 * IN_MILLISECONDS)
            {
                last = now;
                if (!ReadyToRevive(bot))
                    return false;
                SpellCastResult const result = bot->CastSpell(member, spell, TRIGGERED_NONE);
                if (result == SPELL_CAST_OK)
                {
                    Progress(ai).FailedRevive.Clear();
                    return true;
                }
                Progress(ai).FailedRevive = member->GetGUID();
                Progress(ai).ReviveFailureTime = now;
                if (!party.Human && result == SPELL_FAILED_NOT_SHAPESHIFT)
                    ai->RemoveShapeshift();
            }
            continue;
        }

        if (!approach || member == party.Healer ||
            (approach != party.Healer && bot->GetExactDist(member) < bot->GetExactDist(approach)))
            approach = member;
    }

    // Stay with a client-led group. Use ordinary checked steps in an autonomous party,
    // stopping as soon as a real cast is possible instead of standing on the body.
    if (!approach || party.Human || !ai->CanMove() || getMSTimeDiff(last, now) < 2 * IN_MILLISECONDS)
        return false;
    if (bot->isMoving())
        return true;
    // A healer back at the entrance cannot reach a body in the gauntlet through the locked exit.
    // Use the cleared approach until the caster reaches the harpoon corridor.
    if (bot->GetMapId() == MAP_UTGARDE_PINNACLE && instance && instance->GetData(1) == DONE &&
        instance->GetData(2) != DONE && approach->GetPositionY() < -495.0f && bot->GetPositionY() > -488.0f &&
        DungeonKeys::RejoinPinnacle(ai, approach))
        return true;
    // A released healer can return at the entrance while the tank stayed with the corpse.
    // Cross the cleared stairs before asking for the final short path to the body.
    if (bot->GetMapId() == MAP_AHN_KAHET_THE_OLD_KINGDOM && bot != party.Leader && party.Leader->IsAlive() &&
        party.Leader->IsWithinDistInMap(approach, GatherRadius) && bot->GetExactDist(party.Leader) > 65.0f &&
        DungeonKeys::FollowBridge(ai, party.Leader))
        return true;
    last = now;
    return StepAroundBoulder(bot, approach) || Walk(bot, approach->GetPosition());
}

// A late attack can leave a party member linked to the invisible pursuer.
// Do not clear combat or overlook another enemy while a free caster returns.
static bool OnlyFinishedPursuit(Party const& party)
{
    InstanceScript* instance = party.Leader->GetInstanceScript();
    if (!instance || !instance->IsBossDone(HallsOfReflection::LichKing))
        return false;

    Creature* pursuer = instance->GetCreature(HallsOfReflection::LichKing);
    if (!pursuer || pursuer->GetEntry() != HallsOfReflection::PursuerEntry || pursuer->IsVisible())
        return false;

    for (Player* ally : party.Members)
    {
        if (!ally->IsInCombat())
            continue;
        auto const& combat = ally->GetCombatManager();
        auto const& refs = combat.GetPvECombatRefs();
        if (ally->GetVictim() || !ally->getAttackers().empty() || !combat.GetPvPCombatRefs().empty() ||
            refs.size() != 1 || refs.begin()->second->GetOther(ally) != pursuer || ally->IsValidAttackTarget(pursuer))
            return false;
    }
    return true;
}

static bool AutonomousStep(PlayerbotAI* ai, Party& party)
{
    Player* bot = ai->GetBot();
    if (!VoluntaryGround(bot) || !bot->IsStandState() || bot->isMoving() || !bot->movespline->Finalized() ||
        ai->HasGameClientMaster() || ai->HasStrategy("stay", BOT_STATE_NON_COMBAT) || !ai->CanMove() ||
        !Inspect(bot, party) || party.Human || !party.Leader->IsAlive())
        return false;

    PlayerbotAI* driver = GET_PLAYERBOT_AI(party.Leader);
    return driver && Current(Progress(driver), party) && Progress(driver).Control == Mode::Active;
}

// The general puts the party in combat while Tyrannus is still riding Rimefang.
// Carry the approved approach through the speech, away from the tunnel reinforcements.
static bool StageForTyrannus(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if (bot->GetMapId() != MAP_PIT_OF_SARON || !bot->GetInstanceScript() || bot->GetInstanceScript()->GetData(4) != 6 ||
        bot->GetVictim() || bot->GetExactDist(1009.3f, 163.2f, 628.2f) > 90.0f ||
        std::abs(bot->GetPositionZ() - 628.2f) > 3.0f || ai->HasStrategy("stay", BOT_STATE_COMBAT))
        return false;

    auto const& threats = bot->GetCombatManager().GetPvECombatRefs();
    if (threats.size() != 1)
        return false;
    Unit* rider = threats.begin()->second->GetOther(bot);
    Unit* mount = rider ? rider->GetVehicleBase() : nullptr;
    if (!mount || !rider->IsAlive() ||
        !StagingRider(rider->GetEntry(), mount->GetEntry(), bot->IsValidAttackTarget(rider)))
        return false;

    Party party;
    if (!AutonomousStep(ai, party) || !party.Healer->IsAlive() ||
        std::any_of(party.Members.begin(), party.Members.end(),
                    [](Player* member) { return !member->IsAlive() || member->HealthBelowPct(65); }))
        return false;

    // Keep the tank adjacent to the landing and the healer in range on the far side.
    Position goal(1017.0f, 164.0f, 628.2f);
    if (bot == party.Healer)
        goal.Relocate(998.0f, 157.0f, 628.2f);
    else if (bot != party.Leader)
    {
        float const lane = static_cast<float>(ai->GetGroupSlotIndex(bot) - 2);
        goal.Relocate(PlayerbotAI::IsRanged(bot) ? 1002.0f : 1011.0f, 165.0f + lane * 4.0f, 628.2f);
    }
    return bot->GetExactDist(goal) <= 3.0f || TryPath(bot, goal, true);
}

static bool OnlySubmergedEnemies(Player* bot)
{
    auto const& combat = bot->GetCombatManager();
    auto const& refs = combat.GetPvECombatRefs();
    if (refs.empty() || !combat.GetPvPCombatRefs().empty() ||
        (bot->GetVictim() && bot->GetVictim()->GetEntry() != 29834))
        return false;

    for (auto const& reference : refs)
    {
        Unit* enemy = reference.second->GetOther(bot);
        if (!enemy || !enemy->IsAlive() || enemy->GetPositionZ() > bot->GetPositionZ() - 10.0f)
            return false;
        // A Drakkari Frenzy can be visible from the deck but cannot be chased on foot.
        if (enemy->GetEntry() != 29834 && (enemy->GetEntry() != 29982 || bot->IsWithinLOSInMap(enemy)))
            return false;
    }
    return true;
}

// Keep the party together when a single member still has a combat reference
// below the bridge. Any reachable enemy immediately returns control to combat.
static bool FinishCrossing(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if (bot->GetMapId() != MAP_GUNDRAK || ai->HasStrategy("stay", BOT_STATE_COMBAT))
        return false;
    Party party;
    if (!AutonomousStep(ai, party))
        return false;
    bool submerged = false;
    for (Player* member : party.Members)
    {
        if (!member->IsAlive() || member->HealthBelowPct(65) ||
            (bot == party.Leader && member->GetExactDist(party.Leader) > 18.0f))
            return false;
        if (!member->IsInCombat())
            continue;
        if (!OnlySubmergedEnemies(member))
            return false;
        submerged = true;
    }
    return submerged && DungeonKeys::LeaveBridgeDeck(bot, party.Leader);
}

// Observe the actual tank even when there is no bot guide. Combat support cannot grant a pull.
static bool AdjustFormation(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    // The escort sets the front line at each ice wall. A pack formation can put casters behind the tank.
    if (bot->GetMapId() == HallsOfReflection::MapId)
        if (InstanceScript* halls = bot->GetInstanceScript();
            halls && halls->GetBossState(HallsOfReflection::LichKing) == IN_PROGRESS)
            return false;

    auto& state = Progress(ai).Formation;
    uint32 const now = getMSTime();
    if (state.Checked && getMSTimeDiff(state.Checked, now) < 650)
        return false;
    state.Checked = now;
    if (!DungeonFormation::MayAdjust(
            !IsRealPlayer(bot) && !IsSelfBot(bot), VoluntaryGround(bot) && ai->CanMove(),
            ai->HasStrategy("stay", BOT_STATE_COMBAT) || ai->HasStrategy("stay", BOT_STATE_NON_COMBAT),
            bot->isMoving() || !bot->movespline->Finalized(), bot->IsNonMeleeSpellCast(false)))
        return false;

    Party party;
    if (!Inspect(bot, party))
        return false;
    if (PlayerbotAI* driver = GET_PLAYERBOT_AI(party.Leader); driver && Current(Progress(driver), party))
    {
        Mode const mode = Progress(driver).Control;
        if (party.Human && (mode == Mode::Paused || mode == Mode::Follow || mode == Mode::Blocked))
            return false;
    }
    return DungeonFormation::Adjust(ai, state, party.Leader, party.Healer, party.Members);
}

// The door waves keep the party in combat even after Hadronox evades.
// Only the first crusher pack starts a new climb. Do not chase the waves
// back to their spawn points while waiting for that pack.
static bool HoldCrusherLanding(PlayerbotAI* ai)
{
    Player* tank = ai->GetBot();
    State& state = Progress(ai);
    if (state.Human || state.Control != Mode::Active || tank->HealthBelowPct(65) || tank->GetPositionZ() < 725.0f ||
        tank->GetPositionZ() > 765.0f)
        return false;

    auto const route = Route(tank);
    if (state.Step >= route.size())
        return false;
    uint32 const spider = state.Step + (route[state.Step].Boss == 28921 ? 0 : 1);
    if (!spider || spider >= route.size() || route[spider].Boss != 28921)
        return false;

    uint32 const now = getMSTime();
    if (state.LastRallyDetour && getMSTimeDiff(state.LastRallyDetour, now) < 3 * IN_MILLISECONDS)
        return false;
    Party party;
    if (!AutonomousStep(ai, party) || party.Leader != tank || ai->HasStrategy("stay", BOT_STATE_COMBAT) ||
        !party.Healer->IsAlive() || !tank->IsWithinDistInMap(party.Healer, 32.0f) ||
        !tank->IsWithinLOSInMap(party.Healer))
        return false;
    InstanceScript* instance = tank->GetInstanceScript();
    if (!instance || instance->IsBossDone(1))
        return false;
    state.LastRallyDetour = now;
    Unit* victim = tank->GetVictim();
    if (victim && !LeaveDoorWave(victim->GetEntry(), false))
        return false;

    if (instance->GetBossState(1) == IN_PROGRESS)
    {
        Creature* boss = instance->GetCreature(1);
        if (boss && boss->GetEntry() == 28921 && !boss->HasReactState(REACT_PASSIVE) && Eligible(tank, boss))
            return Engage(ai).Start(boss);
    }
    else if (instance->GetBossState(1) == NOT_STARTED)
    {
        if (std::any_of(party.Members.begin(), party.Members.end(),
                        [](Player* member) { return !member->IsAlive() || member->HealthBelowPct(50); }))
            return false;
        Creature* crusher = tank->FindNearestCreature(28922, SearchRange, true);
        if (crusher && !crusher->IsInCombat() && Eligible(tank, crusher))
            return Engage(ai).Start(crusher);
    }
    else
        return false;

    Landmark const& landing = route[spider];
    Position const point(landing.X, landing.Y, landing.Z);
    float const distance = tank->GetExactDist(point);
    return distance > 17.0f && distance < 80.0f && party.Healer->GetExactDist(point) < distance + 12.0f &&
           TryPath(tank, point);
}

// Group and mount state can still change after the worldport acknowledgment.
// A headless player cannot send the final landing packet at the LFG entrance.
static void FinishEntranceFlight(Player* bot)
{
    if (!bot->GetGroup() || !bot->GetGroup()->isLFGGroup() || !bot->GetMap()->IsNonRaidDungeon() ||
        !bot->GetSession() || !bot->GetSession()->IsHeadless() || bot->IsBeingTeleported() || bot->IsInFlight() ||
        bot->GetTransport() || bot->GetVehicle() || bot->IsMounted() || bot->IsGravityDisabled() || bot->IsHovering() ||
        bot->Unit::IsFalling() || bot->HasFlyAura() || bot->HasIncreaseMountedFlightSpeedAura() ||
        !bot->movespline->Finalized() || bot->isMoving())
        return;

    AreaTriggerTeleport const* entry = sObjectMgr->GetMapEntranceTrigger(bot->GetMapId());
    if (!entry || entry->target_mapId != bot->GetMapId() ||
        bot->GetExactDist(entry->target_X, entry->target_Y, entry->target_Z) > 5.0f)
        return;

    float const floor = bot->GetMap()->GetHeight(bot->GetPhaseMask(), bot->GetPositionX(), bot->GetPositionY(),
                                                 bot->GetPositionZ() + 2.0f, true, 4.0f);
    if (std::abs(floor - bot->GetPositionZ()) < 0.75f)
    {
        bot->RemoveUnitMovementFlag(MOVEMENTFLAG_FLYING);
        bot->SendMovementFlagUpdate();
    }
}

// A periodic release trigger can miss the interval between a wipe and the first return.
// Ask the normal action to check the corpse while no member in the instance can recover.
static bool CheckWipeReturn(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if (bot->getDeathState() != DeathState::Corpse || bot->HasPlayerFlag(PLAYER_FLAGS_GHOST) ||
        bot->IsBeingTeleported() || !HasActiveParty(ai))
        return false;

    for (auto const& slot : bot->GetGroup()->GetMemberSlots())
    {
        Player* member = ObjectAccessor::GetPlayer(*bot, slot.guid);
        if (!member || !member->IsInWorld() || !member->IsInMap(bot))
            continue;
        if (member->IsAlive() || IsRealPlayer(member) || IsSelfBot(member) || member->isResurrectRequested() ||
            member->GetUInt32Value(PLAYER_SELF_RES_SPELL))
            return false;
    }
    return ai->DoSpecificAction("auto release", Event(), true);
}

static bool UpdateGuide(PlayerbotAI* ai, MoveOwner& intent)
{
    Player* bot = ai->GetBot();
    if (Route(bot).empty())
        return false;

    if (IsSelfBot(bot))
    {
        if (Progress(ai).Group)
            Progress(ai) = {};
        return false;
    }

    if (!bot->IsInCombat() && Progress(ai).Formation.Checked)
        DungeonFormation::Finish(bot, Progress(ai).Formation);

    if (!bot->IsAlive())
    {
        State& state = Progress(ai);
        state.Order = {};
        state.Formation = {};
        state.GravityWell = {};
        state.RejoinStep = 0;
        // A second death can occur before the tank leaves the first waypoint. Never reuse
        // the previous ghost's approach index, portal attempts or time budget for this run.
        ReturnRoute& trip = state.Return;
        if (trip.Started && trip.Map == bot->GetMapId() && !bot->HasPlayerFlag(PLAYER_FLAGS_GHOST))
            trip = {trip.Group, trip.Roster, trip.Map, trip.Instance};

        if (!state.Group && trip.Map == MAP_THE_FORGE_OF_SOULS)
            state.Step = 0;

        if (state.Group)
        {
            CancelOrder(ai, state);
            state.Step = 0;
            if (state.Human && state.Control == Mode::Active)
            {
                state.Control = Mode::Waiting;
                state.Offered = false;
            }
        }
        return CheckWipeReturn(ai);
    }

    if (bot->HasUnitMovementFlag(MOVEMENTFLAG_FLYING) && !bot->IsInCombat())
        FinishEntranceFlight(bot);

    // A combat point order at the tunnel exit can project a short chase onto the roof.
    if (bot->GetMapId() == MAP_PIT_OF_SARON && bot->GetExactDist(1017.0f, 99.0f, 633.0f) < 35.0f &&
        bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE &&
        !bot->GetVehicle() && !bot->GetTransport() && HasActiveParty(ai))
    {
        float x, y, z;
        if (bot->GetMotionMaster()->GetDestination(x, y, z) && z > 655.0f)
        {
            bot->StopMoving();
            return true;
        }
    }

    if (bot->IsInCombat())
    {
        WarnController(ai);
        if (bot->GetMapId() == MAP_AZJOL_NERUB && HoldCrusherLanding(ai))
        {
            intent = MoveOwner::Assist;
            return true;
        }
        if (StageForTyrannus(ai))
        {
            intent = MoveOwner::Assist;
            return true;
        }
        if (bot->GetMapId() == MAP_THE_NEXUS && bot->GetInstanceScript() &&
            bot->GetInstanceScript()->GetBossState(0) == IN_PROGRESS)
        {
            // Gravity Well launches from Telestra's current position, including after a long pull.
            for (auto const& reference : bot->GetCombatManager().GetPvECombatRefs())
            {
                Unit* caster = reference.second->GetOther(bot);
                if (caster && caster->GetEntry() == 26731 && caster->IsInMap(bot) && caster->IsAlive() &&
                    (caster->FindCurrentSpellBySpellId(47756) || bot->GetPositionZ() > caster->GetPositionZ() + 3.0f))
                {
                    Progress(ai).GravityWell = {Ground(caster->GetPosition()), bot->GetInstanceId(), getMSTime()};
                    break;
                }
            }
        }
        if (GuidesMovement(bot))
        {
            Progress(ai).Projections = {};
            ReviewOrder(ai, false, true);
        }
        Progress(ai).HealGraceStart = 0;
        Progress(ai).QuietSince = 0;
        if (PlayerbotAI::IsTank(bot))
            Progress(ai).Request.Clear();

        // A final Well of Souls can still pulse after the boss trigger has shut down.
        if (bot->GetMapId() == MAP_THE_FORGE_OF_SOULS && bot->GetInstanceScript() &&
            bot->GetInstanceScript()->IsBossDone(1) && !bot->isMoving() && VoluntaryGround(bot) && HasActiveParty(ai) &&
            ai->CanMove() && !ai->HasStrategy("stay", BOT_STATE_NON_COMBAT) && DevourerOfSoulsAction(ai).LeaveWell())
            return true;

        // The stasis generator puts the healer in zone combat even behind the doorway.
        // Restore sight of the tank between casts as the beasts wake up across the room.
        if (bot->GetMapId() == MAP_UTGARDE_PINNACLE && PlayerbotAI::IsHeal(bot) && bot->GetInstanceScript() &&
            bot->GetInstanceScript()->GetData(1) == IN_PROGRESS)
        {
            Party party;
            if (AutonomousStep(ai, party) && party.Healer == bot && party.Leader->IsInCombat() &&
                (!bot->IsWithinDistInMap(party.Leader, 32.0f) || !bot->IsWithinLOSInMap(party.Leader)))
                return TryPath(bot, party.Leader->GetPosition());
        }

        if (FinishCrossing(ai))
            return true;

        // A cleric can stay behind the corner after the commander dies. An idle survivor
        // must get back in range to finish that fight before anyone can revive the tank.
        if (bot->GetMapId() == MAP_THE_NEXUS && !bot->GetVictim() && bot->getAttackers().empty() && !bot->isMoving() &&
            bot->movespline->Finalized() && VoluntaryGround(bot) && HasActiveParty(ai) &&
            !ai->HasStrategy("stay", BOT_STATE_NON_COMBAT) && ai->CanMove())
        {
            auto const& refs = bot->GetCombatManager().GetPvECombatRefs();
            Unit* enemy = refs.size() == 1 ? refs.begin()->second->GetOther(bot) : nullptr;
            Party party;
            if (enemy && (enemy->GetEntry() == 26803 || enemy->GetEntry() == 26805) && enemy->IsAlive() &&
                bot->IsValidAttackTarget(enemy) && bot->IsWithinDistInMap(enemy, 90.0f) &&
                (!bot->IsWithinDistInMap(enemy, 24.0f) || !bot->IsWithinLOSInMap(enemy)) && Inspect(bot, party) &&
                !party.Human && !party.Leader->IsAlive())
            {
                PlayerbotAI* driver = GET_PLAYERBOT_AI(party.Leader);
                if (driver && Current(Progress(driver), party) && Progress(driver).Control == Mode::Active)
                    return TryPath(bot, enemy->GetPosition());
            }
        }

        // A passive caster or raider can retain real combat references without
        // appearing in the attacker's melee list. Recover a legal tank target.
        if ((bot->GetMapId() == MAP_THE_NEXUS || bot->GetMapId() == MAP_GUNDRAK) &&
            PlayerbotAI::IsTank(bot) && !bot->GetVictim() && !ai->HasGameClientMaster() &&
            Progress(ai).Control == Mode::Active && !bot->IsCrowdControlled() && !bot->IsNonMeleeSpellCast(false))
            for (auto const& reference : bot->GetCombatManager().GetPvECombatRefs())
            {
                Unit* enemy = reference.second->GetOther(bot);
                uint32 const entry = bot->GetMapId() == MAP_THE_NEXUS ? 26918 : 29982;
                // The bridge rhino can keep attacking the healer after the tank loses its target.
                bool const rhino = enemy && enemy->GetEntry() == 29931 && DungeonKeys::OnGundrakBridge(bot) &&
                                   bot->IsWithinDistInMap(enemy, 12.0f) &&
                                   !enemy->HasBreakableByDamageCrowdControlAura();
                if (enemy && (enemy->GetEntry() == entry || rhino) && enemy->IsAlive() && enemy->IsInMap(bot) &&
                    bot->IsValidAttackTarget(enemy) && bot->GetExactDist(enemy) < 60.0f && bot->IsWithinLOSInMap(enemy))
                    return Engage(ai).Start(enemy);
            }

        // Krick keeps the party in combat during his speech even after the combat engine has
        // lost its last target. Do not start outdoor travel while the ambush trigger is closed.
        if (bot->GetMapId() == MAP_PIT_OF_SARON && ai->GetState() == BOT_STATE_NON_COMBAT)
        {
            constexpr uint32 garfrost = 0, ick = 1, tyrannus = 2, progress = 4, krickScene = 2;
            InstanceScript* script = bot->GetInstanceScript();
            Party party;
            if (script && script->GetData(progress) == krickScene && script->GetData(garfrost) == DONE &&
                script->GetData(ick) == DONE && script->GetData(tyrannus) != DONE && Inspect(bot, party) &&
                !party.Human &&
                std::all_of(party.Members.begin(), party.Members.end(), [](Player* member)
                            { return member->IsAlive() && !member->GetVictim() && member->getAttackers().empty(); }))
            {
                PlayerbotAI* driver = GET_PLAYERBOT_AI(party.Leader);
                if (driver && Current(Progress(driver), party) && Progress(driver).Control == Mode::Active)
                {
                    if (bot->isMoving() && !bot->IsFalling() && !bot->GetVehicle())
                        bot->StopMoving();
                    return true;
                }
            }
        }

        if (bot->GetMapId() == MAP_THE_OCULUS && bot->GetVehicle())
        {
            Party landing;
            if (Inspect(bot, landing) && !landing.Human)
                if (PlayerbotAI* pilot = GET_PLAYERBOT_AI(landing.Leader);
                    pilot && Current(Progress(pilot), landing) && Progress(pilot).Control == Mode::Active)
                    return DungeonMount::FinishLanding(ai, true);
        }
        return AdjustFormation(ai);
    }

    if (ai->GetState() == BOT_STATE_COMBAT)
    {
        // A stale combat target can leave a healer in the old engine indefinitely after a pack dies.
        State& local = Progress(ai);
        Unit* victim = bot->GetVictim();
        // A follower can retain an auto-attack on an idle creature after the party has moved on.
        // Only let a healer drop a melee target to revive after checking the entire party below.
        bool const idleTarget = victim && PlayerbotAI::IsHeal(bot) && !bot->GetVehicle() && !bot->GetTransport() &&
                                IdleRevivalTarget(victim->IsCreature(), victim->IsFullHealth(), victim->IsInCombat(),
                                                  victim->GetVictim() != nullptr);
        bool const engaged = victim && (PlayerbotAI::IsTank(bot) || victim->IsInCombat() ||
                                        (!idleTarget && bot->IsWithinMeleeRange(victim)));
        if (!local.Return.Group || local.Request || engaged || !bot->getAttackers().empty() || !Available(bot) ||
            ai->HasGameClientMaster())
        {
            local.QuietSince = 0;
            return false;
        }

        uint32 const now = getMSTime();
        if (!local.QuietSince)
            local.QuietSince = now;
        // A combat engine can lag the server's combat flags. Check the party before retiring its last point.
        if (GuidesMovement(bot) && local.Order.Owner == MoveOwner::Combat)
        {
            Party allies;
            if (Inspect(bot, allies) && !allies.Human)
            {
                bool const fighting = std::any_of(allies.Members.begin(), allies.Members.end(),
                                                  [](Player* member) { return member->IsInCombat(); });
                ReviewOrder(ai, true, fighting);
            }
        }
        if (getMSTimeDiff(local.QuietSince, now) < 8 * IN_MILLISECONDS)
            return false;

        Party quiet;
        if (!Inspect(bot, quiet) || quiet.Human ||
            std::any_of(quiet.Members.begin(), quiet.Members.end(),
                        [](Player* member) { return member->IsInCombat(); }))
        {
            local.QuietSince = 0;
            return false;
        }
        if (victim)
        {
            PlayerbotAI* driver = GET_PLAYERBOT_AI(quiet.Leader);
            // A healer close to the tank can still be the only caster able to reach a body.
            bool const needsRevival = idleTarget && bot == quiet.Healer &&
                                      std::any_of(quiet.Members.begin(), quiet.Members.end(),
                                                  [](Player* member)
                                                  {
                                                      return member->getDeathState() == DeathState::Corpse &&
                                                             !member->isResurrectRequested() &&
                                                             !member->HasPreventResurectionAura();
                                                  });
            if (idleTarget && !needsRevival && bot->IsWithinMeleeRange(victim))
                return false;
            // A healer can see an idle creature around the corner long after losing the tank.
            bool const separatedHealer = bot == quiet.Healer &&
                                         (bot->GetMapId() == Keep || bot->GetMapId() == MAP_UTGARDE_PINNACLE ||
                                          bot->GetMapId() == MAP_HALLS_OF_STONE ||
                                          bot->GetMapId() == MAP_THE_NEXUS ||
                                          (bot->GetMapId() == MAP_PIT_OF_SARON && victim->GetEntry() == 37713)) &&
                                         bot->GetExactDist(quiet.Leader) > 12.0f &&
                                         !bot->IsWithinLOSInMap(quiet.Leader);
            // In the Old Kingdom the healer can still see the tank across the entrance ramp.
            bool const idleWinder = bot == quiet.Healer && bot->GetMapId() == MAP_AHN_KAHET_THE_OLD_KINGDOM &&
                                    victim->GetEntry() == 30276 && bot->GetExactDist(quiet.Leader) > 25.0f;
            bool const idleCullingTarget = bot == quiet.Healer &&
                                           bot->GetMapId() == MAP_THE_CULLING_OF_STRATHOLME &&
                                           bot->GetExactDist(quiet.Leader) > 6.0f;
            // A failed pull can outlive the pack. Keep manual and recent requests intact.
            bool const strandedHealer = driver && bot == quiet.Healer &&
                bot->GetMap()->IsNonRaidDungeon() && !bot->GetVehicle() && victim->IsFullHealth() &&
                bot->GetExactDist(quiet.Leader) > GatherRadius &&
                (!Progress(driver).Request || (Progress(driver).LastPull &&
                    getMSTimeDiff(Progress(driver).LastPull, now) > 30 * IN_MILLISECONDS));
            bool const idleSorceress = bot == quiet.Healer && bot->GetMapId() == MAP_THE_OCULUS &&
                                       victim->GetEntry() == 27639 && !bot->GetVehicle();
            // An idle airborne guardian is out of reach on foot. Let the normal flight
            // strategy remount and defend when the tank is already waiting on a drake.
            bool const waitingToBoard =
                bot->GetMapId() == MAP_THE_OCULUS && !bot->GetVehicle() && DungeonMount::Riding(quiet.Leader) &&
                (victim->GetEntry() == 27638 ||
                 (bot == quiet.Healer && std::all_of(quiet.Members.begin(), quiet.Members.end(),
                     [bot](Player* member) { return member == bot || DungeonMount::Riding(member); })));
            if (!driver || bot == quiet.Leader || !Current(Progress(driver), quiet) ||
                (!strandedHealer && Progress(driver).Request) ||
                (!needsRevival && !strandedHealer && !separatedHealer && !idleWinder && !idleCullingTarget &&
                 !idleSorceress && !waitingToBoard && bot->IsWithinLOSInMap(victim) &&
                 (bot->GetExactDist(quiet.Leader) <= 35.0f || bot->IsWithinLOSInMap(quiet.Leader))) ||
                Progress(driver).Control != Mode::Active)
                return false;
            bot->AttackStop();
        }
        ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Set(nullptr);
        bot->SetTarget(ObjectGuid::Empty);
        ai->ChangeEngine(BOT_STATE_NON_COMBAT);
        local.QuietSince = 0;
        return true;
    }
    if (ai->GetState() != BOT_STATE_NON_COMBAT)
        return false;

    Party party;
    if (!Inspect(bot, party))
    {
        State& state = Progress(ai);
        if (GuidesMovement(bot))
            ReviewOrder(ai, false, false);
        if (state.Group && state.Human)
        {
            CancelOrder(ai, state);
            state = {};
        }
        // A released member leaves the map. Do not start a solo trip across the Forge bridges
        // or the Pit ambush road while the same party is attempting to regroup.
        if ((bot->GetMapId() == MAP_THE_OCULUS || bot->GetMapId() == MAP_THE_FORGE_OF_SOULS ||
             bot->GetMapId() == MAP_PIT_OF_SARON || bot->GetMapId() == MAP_HALLS_OF_REFLECTION) &&
            HasActiveParty(ai))
        {
            uint32 const now = getMSTime();
            if (!state.RegroupSince)
                state.RegroupSince = now;
            if (getMSTimeDiff(state.RegroupSince, now) < 10 * MINUTE * IN_MILLISECONDS)
            {
                if (!bot->GetVehicle() && !bot->GetTransport() && !bot->IsFalling() && bot->isMoving() &&
                    (bot->GetMapId() == MAP_THE_OCULUS ||
                     bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE))
                    bot->StopMoving();
                else if (bot->GetMapId() != MAP_THE_OCULUS && !bot->GetVehicle() && !bot->GetTransport())
                    ReviveAtCorpse(bot, state, now);
                return true;
            }
        }
        // Do not roam out of the portal while the rest of the released party is still running back.
        return state.Return.Started && HasActiveParty(ai) &&
               getMSTimeDiff(state.Return.Started, getMSTime()) < 10 * MINUTE * IN_MILLISECONDS;
    }

    Progress(ai).QuietSince = 0;
    Progress(ai).RegroupSince = 0;
    Player* tank = party.Leader;
    if (bot != tank && Progress(ai).Group)
    {
        if (GuidesMovement(bot))
            ReviewOrder(ai, false, false);
        Progress(ai) = {};
    }

    PlayerbotAI* driver = GET_PLAYERBOT_AI(tank);
    if (!driver || IsSelfBot(tank) || !PlayerbotAI::IsTank(tank) || !PlayerbotAI::IsHeal(party.Healer))
    {
        if (GuidesMovement(bot))
            ReviewOrder(ai, false, false);
        return false;
    }

    State& state = Progress(driver);
    if (!Current(state, party))
    {
        if (GuidesMovement(tank))
            ReviewOrder(driver, false, tank->IsInCombat());
        CancelOrder(driver, state);
        Reset(state, party);
    }

    ReturnRoute& recovery = Progress(ai).Return;
    if (!party.Human && (state.Control == Mode::Active || state.Control == Mode::Blocked))
    {
        if (recovery.Map != bot->GetMapId() || recovery.Instance != bot->GetInstanceId() ||
            recovery.Group != state.Group || recovery.Roster != state.Roster)
            recovery = {state.Group, state.Roster, bot->GetMapId(), bot->GetInstanceId()};
        // Re-walk cleared corridors from the portal. A resurrection on the spot can resume at a boss.
        if (recovery.Started && (bot != tank || state.Step > 0))
            recovery = {state.Group, state.Roster, bot->GetMapId(), bot->GetInstanceId()};
    }
    else
        recovery = {};

    if (state.Human && !driver->HasGameClientMaster())
    {
        if (GuidesMovement(bot))
            ReviewOrder(ai, false, false);
        if (bot == tank)
            Reset(state, party);

        return false;
    }

    if (!party.Human && (state.Control == Mode::Active || state.Control == Mode::Blocked) &&
        !bot->IsStandState() && Available(bot) && bot->GetHealthPct() >= 90.0f &&
        (bot->getPowerType() != POWER_MANA || bot->GetPowerPct(POWER_MANA) >= 90.0f))
        bot->SetStandState(UNIT_STAND_STATE_STAND);

    // The lower side of the final temple ramp can hide a tank directly below its healer.
    // Back out onto the cleared stone before waiting for the party to see each other.
    if (!party.Human && bot == tank && state.Control == Mode::Active &&
        bot->GetMapId() == MAP_AHN_KAHET_THE_OLD_KINGDOM && Available(bot) && ai->CanMove() &&
        bot->GetPositionX() > 518.0f && bot->GetPositionX() < 543.0f &&
        bot->GetPositionY() > -739.0f && bot->GetPositionY() < -682.0f && bot->GetPositionZ() < -29.0f &&
        !bot->IsWithinLOSInMap(party.Healer) && DungeonKeys::FollowBridge(ai, tank))
        return true;

    bool const fighting =
        std::any_of(party.Members.begin(), party.Members.end(), [](Player* member) { return member->IsInCombat(); });
    bool const manual = party.Human && (ai->HasStrategy("stay", BOT_STATE_NON_COMBAT) ||
                                        driver->HasStrategy("stay", BOT_STATE_NON_COMBAT) ||
                                        (ai->HasGameClientMaster() && ai->GetMaster() != driver->GetMaster()));
    if (GuidesMovement(bot))
    {
        bool const allowed = !manual && (state.Control == Mode::Active || state.Control == Mode::Blocked);
        ReviewOrder(ai, allowed, fighting);
        if (fighting || !allowed || (party.Human && state.Control == Mode::Blocked))
        {
            Progress(ai).Projections = {};
            Progress(ai).Crossing = {};
        }
        if (manual)
        {
            state.Walks = {};
            state.Trails = {};
            return false;
        }
        if (state.Control == Mode::Paused && !state.Request)
            return !fighting && bot == tank;
        if (allowed)
            intent = fighting ? MoveOwner::Assist : MoveOwner::Travel;
    }

    if (fighting)
    {
        Progress(ai).HealGraceStart = 0;
        if (FinishCrossing(ai))
            return true;
        if (bot->GetMapId() == MAP_HALLS_OF_REFLECTION && !party.Human && state.Control == Mode::Active &&
            std::any_of(party.Members.begin(), party.Members.end(),
                        [](Player* member) { return !member->IsAlive(); }) &&
            OnlyFinishedPursuit(party))
            return RevivePartyMember(ai, party);

        if (bot->GetMapId() == MAP_THE_OCULUS && state.Control == Mode::Active && !party.Human &&
            DungeonMount::FinishLanding(ai, true))
            return true;

        // The healer or a damage dealer can be the first member on a patrol's threat list.
        if (bot == tank && state.Control == Mode::Active && Available(tank))
        {
            for (Player* ally : party.Members)
                for (Unit* attacker : ally->getAttackers())
                    if (Eligible(tank, attacker))
                        return Engage(ai).Start(attacker);

            // A returning healer can be fighting in the cleared corridor beyond pull range.
            Player* healer = party.Healer;
            if (tank->GetMapId() == MAP_HALLS_OF_LIGHTNING && !party.Human && healer->IsAlive() &&
                healer->IsInCombat() && !healer->getAttackers().empty() && !tank->GetVehicle() &&
                !tank->GetTransport() && ai->CanMove() && !tank->IsWithinDistInMap(healer, SearchRange) &&
                std::any_of(healer->getAttackers().begin(), healer->getAttackers().end(), [tank](Unit* enemy)
                            { return enemy->IsCreature() && enemy->IsAlive() && tank->IsValidAttackTarget(enemy); }))
            {
                uint32 const now = getMSTime();
                if (tank->isMoving() || getMSTimeDiff(state.NextCheck, now) < CheckInterval)
                    return true;

                state.NextCheck = now;
                return TryPath(tank, healer->GetPosition());
            }

            // A patrol can hold a follower in combat without staying in its melee attacker list.
            if (!party.Human && (tank->GetMapId() == MAP_GUNDRAK || tank->GetMapId() == MAP_PIT_OF_SARON))
                for (Player* ally : party.Members)
                    for (auto const& reference : ally->GetCombatManager().GetPvECombatRefs())
                    {
                        Unit* enemy = reference.second->GetOther(ally);
                        if (!enemy || !enemy->IsAlive())
                            continue;
                        bool const mine = tank->GetMapId() == MAP_PIT_OF_SARON;
                        if (mine && (enemy->GetEntry() != 36877 || !ally->IsAlive() || !ally->IsInCombat() ||
                                     enemy->HasBreakableByDamageCrowdControlAura()))
                            continue;
                        if (Eligible(tank, enemy))
                            return Engage(ai).Start(enemy);
                        // The ambush slope puts the skeleton above acquisition height. Walk to the
                        // engaged member before trying to attack. Never follow the mob into a new pack.
                        if (mine && enemy->IsInMap(ally) && ally->IsValidAttackTarget(enemy) &&
                            ally->IsWithinDistInMap(enemy, 24.0f) && tank->IsWithinDistInMap(ally, 45.0f) &&
                            tank->GetExactDist(ally) > 5.0f && VoluntaryGround(tank) && ai->CanMove() &&
                            !ai->HasStrategy("stay", BOT_STATE_NON_COMBAT))
                        {
                            uint32 const now = getMSTime();
                            if (tank->isMoving() || getMSTimeDiff(state.NextCheck, now) < CheckInterval)
                                return true;
                            state.NextCheck = now;
                            return TryPath(tank, ally->GetPosition(), true);
                        }
                    }
        }
        // A portal or a patrol can get the tank into combat around a corner before a follower has a target.
        if (bot != tank && state.Control == Mode::Active && tank->IsAlive() && tank->IsInCombat() &&
            !bot->GetVehicle() && !bot->IsInCombat() && !bot->GetVictim() && !bot->GetTarget() &&
            !bot->GetTransport() && bot->IsStandState() && Available(bot) &&
            (!bot->IsWithinDistInMap(tank, 22.0f) || !bot->IsWithinLOSInMap(tank)))
            return Walk(bot, tank->GetPosition());

        return false;
    }

    // The tank and healer can both return to the entrance while a body and
    // survivors remain below Taldaram. Cross the cleared stairs before trying
    // the last path to the body. Keep the tank's pull cursor intact.
    if (bot->GetMapId() == MAP_AHN_KAHET_THE_OLD_KINGDOM && !party.Human && !manual && state.Control == Mode::Active &&
        (bot == tank || bot == party.Healer) && bot->GetPositionZ() > 16.0f && Available(bot) && VoluntaryGround(bot) &&
        ai->CanMove() &&
        std::any_of(party.Members.begin(), party.Members.end(),
                    [bot](Player* member)
                    {
                        return member->GetPositionZ() < 16.0f && member->GetPositionY() > -905.0f &&
                               member->GetPositionY() < -700.0f && member->GetPositionX() > 455.0f &&
                               member->GetPositionX() < 705.0f && bot->GetExactDist(member) > 65.0f;
                    }) &&
        DungeonKeys::DescendClearedStairs(bot))
        return true;

    // Let the existing class engines heal and resurrect. Keep the tank from initiating another pull.
    if (std::any_of(party.Members.begin(), party.Members.end(), [](Player* member) { return !member->IsAlive(); }))
    {
        // Violet Hold locks ordinary resurrection for the entire defense, including the gaps
        // between waves. The tank must still reach the active portal and the final landing.
        if (!manual && !party.Human && state.Control == Mode::Active && bot == tank &&
            bot->GetMapId() == MAP_VIOLET_HOLD && bot->GetInstanceScript() &&
            bot->GetInstanceScript()->IsEncounterInProgress() && Available(bot) && bot->IsStandState() &&
            VoluntaryGround(bot) && ai->CanMove() && !ai->HasStrategy("stay", BOT_STATE_NON_COMBAT))
        {
            uint32 const now = getMSTime();
            if (getMSTimeDiff(state.NextCheck, now) < CheckInterval)
                return true;
            state.NextCheck = now;
            Advance(ai, state, party, now);
            return true;
        }

        if (bot == tank)
            CancelOrder(ai, state);

        if (!manual && state.Control == Mode::Active && RevivePartyMember(ai, party))
            return true;

        return bot == tank && state.Control == Mode::Active && party.Healer->IsAlive();
    }
    Progress(ai).HealGraceStart = 0;

    if (bot == tank && state.Human && state.BossWait && state.ReadyStep && state.Control == Mode::Active && !manual &&
        Available(bot) && !bot->GetVehicle() && !bot->GetTransport() && state.Prompt.Repeat(getMSTime()))
        PromptForBoss(ai);

    if (state.Request && !state.LastPull)
    {
        if (bot != tank)
            return false;

        if (manual)
        {
            CancelOrder(ai, state);
            Reply(ai, state.Reply, Signal::Hold);
            return false;
        }
        Unit* target = ai->GetUnit(state.Request);
        if (!Ready(party) || !Eligible(tank, target) || !IssuePull(ai, state, target, getMSTime()))
        {
            if (state.Human)
                Reply(ai, state.Reply, Ready(party) ? Signal::Target : Readiness(party));
            CancelOrder(ai, state);
            if (state.Control == Mode::Active)
                state.Control = Mode::Paused;
        }

        return true;
    }

    if (state.Control == Mode::Waiting && bot == tank && !state.Offered && ai->HasGameClientMaster())
    {
        state.Offered = true;
        Notify(ai, "dungeon_guide_offer",
               "I can lead this dungeon. Use guide lead to start or guide follow to take over.");
    }

    if (state.Control == Mode::Waiting || state.Control == Mode::Follow)
        return false;

    // An explicit stay or a separate owner takes priority over every automatic regroup path.
    if (manual)
    {
        state.Walks = {};
        state.Trails = {};
        return false;
    }

    if ((state.Control == Mode::Active || state.Control == Mode::Blocked) &&
        ((!manual && !party.Human && ResumeDescent(bot, Progress(ai))) ||
         DungeonKeys::RecoverLanding(bot, Progress(ai).Landing, Progress(ai).GravityWell)))
        return true;

    if (GuidesMovement(bot) && (!VoluntaryGround(bot) || !Available(bot) || !ai->CanMove()))
        return false;

    // Readiness gates the next pull. A credited final boss needs no further rally, even when
    // the group finished spread out in an arena without ordinary pathfinding.
    if (bot == tank && state.Control == Mode::Active && !state.Request)
    {
        auto const route = Route(tank);
        if (!route.empty() && state.Step + 1 == route.size() && route.back().Boss && Done(tank, route.back()))
        {
            ++state.Step;
            state.Attempts = 0;
            state.BossWait = false;
        }
    }

    // A cleared corridor can initially lead away from the party. Only compare with the tank
    // here for a local sight problem. Long returns keep their own objective until the last leg.
    bool const nearby = bot != tank && tank->IsWithinDistInMap(bot, GatherRadius);
    if (nearby && state.Step < Route(tank).size() &&
        CheckWalk(ai, state, party, tank->GetPosition(), tank->IsWithinLOSInMap(bot) && bot->IsWithinLOSInMap(tank)))
        return true;

    // A follower can reach the pool before the leader reaches the ledge.
    // Finish the one-way descent instead of waiting for that follower to climb back.
    if (!party.Human && bot->GetMapId() == MAP_AZJOL_NERUB &&
        (state.Control == Mode::Blocked || state.Control == Mode::Active) &&
        bot->GetExactDist(530.5f, 555.5f, 645.5f) < 40.0f && Available(bot) && ai->CanMove() &&
        !bot->GetVehicle() && !bot->GetTransport() && bot->GetInstanceScript() &&
        bot->GetInstanceScript()->IsBossDone(1) && !bot->GetInstanceScript()->IsBossDone(2) &&
        std::any_of(party.Members.begin(), party.Members.end(), [](Player* member)
        {
            return member->IsAlive() && member->GetPositionZ() < 350.0f;
        }))
    {
        if (DungeonDescent::Update(ai) || Walk(bot, Position(530.5f, 555.5f, 645.5f)))
            return true;
    }

    // Regroup on the cleared central aisle if the fight ended on opposite sides of a pillar.
    if (!party.Human && state.Control == Mode::Blocked && bot->GetMapId() == 602 &&
        tank->GetExactDist(1064.0f, -178.0f, 58.0f) < 16.0f && Available(bot) && ai->CanMove() &&
        !bot->GetVehicle() && !bot->GetTransport() && bot->GetExactDist(tank) < 30.0f &&
        (bot == tank || !bot->IsWithinLOSInMap(tank)) && !Ready(party))
    {
        Position const aisle(1055.8f, -178.0f, 56.7f);
        // Melee bots can end a chase on the raised east side of the aisle.
        if (bot->GetPositionX() > 1059.0f && bot->GetPositionX() < 1075.0f &&
            std::abs(bot->GetPositionY() + 178.0f) < 7.0f &&
            DungeonKeys::GroundedRendezvousStep(bot, aisle))
            return true;

        // A displaced follower may need to walk along the ledge before descending.
        if (bot != tank && bot->GetPositionZ() > 58.0f && !bot->isMoving() &&
            bot->GetExactDist2d(1060.0f, -178.0f) < 13.0f)
        {
            uint32 const now = getMSTime();
            uint32& last = Progress(ai).LastRallyDetour;
            if (!last || getMSTimeDiff(last, now) >= 10 * IN_MILLISECONDS)
            {
                last = now;
                if (DungeonKeys::WalkRallyDetour(bot, Position(1060.0f, -178.0f, 56.7f)))
                    return true;
            }
        }

        if (bot->GetExactDist2d(aisle) > 2.0f && Walk(bot, aisle))
            return true;
    }

    // Recheck both directions. The shortest actor can see the tank under a lip while a taller one cannot.
    GroundPoint rally;
    if (!party.Human && state.Control == Mode::Blocked && tank->GetMapId() == MAP_PIT_OF_SARON &&
        Regions::TunnelCenter(Ground(tank->GetPosition()), rally) && Available(bot) && ai->CanMove() &&
        !bot->GetVehicle() && !bot->GetTransport() &&
        std::all_of(party.Members.begin(), party.Members.end(),
                    [tank](Player* member) { return Available(member) && member->GetExactDist(tank) < 12.0f; }) &&
        std::any_of(party.Members.begin(), party.Members.end(), [tank](Player* member)
                    { return !member->IsWithinLOSInMap(tank) || !tank->IsWithinLOSInMap(member); }))
    {
        Position const center(rally.X, rally.Y, rally.Z);
        if (DungeonKeys::GroundedRendezvousStep(bot, center) || TryPath(bot, center, true))
            return true;
    }

    // The eastern sphere ramp overlaps a walkable lower floor. A direct path to the
    // tank can repeatedly end beneath the ramp. Rejoin at its foot before climbing.
    if (!party.Human && bot != tank && bot->GetMapId() == MAP_AHN_KAHET_THE_OLD_KINGDOM &&
        (state.Control == Mode::Active || state.Control == Mode::Blocked) && Available(bot) && VoluntaryGround(bot) &&
        ai->CanMove() && bot->GetPositionZ() < 0.0f && bot->GetPositionZ() > -5.0f &&
        bot->GetExactDist(633.0f, -751.0f, -3.5f) < 19.0f && tank->GetExactDist(640.0f, -744.0f, 11.0f) < 15.0f &&
        tank->GetPositionZ() > 5.0f && !bot->IsWithinLOSInMap(tank))
    {
        Position const foot(623.0f, -765.0f, -1.6f);
        if (TryPath(bot, bot->GetExactDist(foot) > 4.5f ? foot : Position(628.0f, -756.0f, 3.1f)))
            return true;
    }

    // One owner per local recovery. Hold a checked spline through arrival and keep the tank as the anchor.
    bool const bend = tank->GetMapId() == MAP_PIT_OF_SARON && tank->GetExactDist(860.0f, 58.0f, 517.0f) < 17.0f;
    bool const ledge = tank->GetMapId() == MAP_DRAK_THARON_KEEP &&
                       bot->GetExactDist(-497.4f, -584.0f, 6.4f) < 5.0f && tank->GetPositionZ() < 3.0f;
    bool const local = bend || ledge || tank->GetMapId() == MAP_AHN_KAHET_THE_OLD_KINGDOM ||
                       tank->GetMapId() == MAP_HALLS_OF_REFLECTION;
    bool const authorized =
        !state.BossWait && (state.Control == Mode::Active || (!party.Human && state.Control == Mode::Blocked));
    if (local && authorized && Available(tank) && !tank->isMoving() && !tank->GetVehicle() && !tank->GetTransport() &&
        !tank->IsInWater() && bot != tank && bot->GetExactDist(tank) < GatherRadius)
    {
        State& follower = Progress(ai);
        uint32 const now = getMSTime();
        bool const due =
            !follower.LastRallyDetour || getMSTimeDiff(follower.LastRallyDetour, now) >= 5 * IN_MILLISECONDS;
        bool const safe = Available(bot) && bot->IsStandState() && ai->CanMove() && !bot->GetVehicle() &&
                          !bot->GetTransport() && !bot->IsFlying() && !bot->IsInWater() && !bot->IsGravityDisabled() &&
                          !bot->IsHovering();
        bool const permitted = !IsSelfBot(bot) && !IsRealPlayer(bot) && (!party.Human || !state.Request);
        switch (ChooseRally(permitted, safe, bot->IsWithinLOSInMap(tank), bot->isMoving(), due))
        {
            case RallyOrder::Search:
                follower.LastRallyDetour = now;
                if (DungeonKeys::WalkIntoSight(bot, tank))
                    return true;
                // The bend can split the party across the rock. Prefer a mesh path
                // to a stationary peer on the tank side over another blind surface step.
                if (bend && !party.Human && state.Control == Mode::Blocked)
                {
                    for (Player* peer : party.Members)
                        if (peer != tank && peer != bot && Available(peer) && !peer->isMoving() &&
                            !peer->GetVehicle() && !peer->GetTransport() && !peer->IsInWater() &&
                            peer->GetExactDist(tank) < GatherRadius && tank->IsWithinLOSInMap(peer) &&
                            peer->IsWithinLOSInMap(tank) && TryPath(bot, peer->GetPosition()))
                            return true;
                }
                break;
            case RallyOrder::Hold:
                return true;
            case RallyOrder::Yield:
                break;
        }
    }

    // Casters finish the ambush north of the rock. Stay on the approach side until
    // the western lane opens up. Cutting directly south here strands them on the lip.
    if (!party.Human && bot != tank && bot->GetMapId() == MAP_PIT_OF_SARON &&
        (state.Control == Mode::Active || state.Control == Mode::Blocked) &&
        tank->GetExactDist(865.0f, 56.0f, 519.0f) < 22.0f &&
        bot->GetPositionY() > 61.0f && bot->GetPositionY() < 82.0f &&
        bot->GetPositionX() > 850.0f && bot->GetPositionX() < 866.0f &&
        bot->GetPositionZ() > 512.0f && bot->GetPositionZ() < 525.0f &&
        Available(bot) && !bot->GetTransport() && !bot->GetVehicle() && ai->CanMove() &&
        !bot->IsWithinLOSInMap(tank))
    {
        Position const west(847.0f, 63.0f, 515.5f);
        if (DungeonKeys::GroundedRendezvousStep(bot, west) || TryPath(bot, west))
            return true;
    }

    if (bot != tank && !party.Human && bot->GetMapId() == MAP_PIT_OF_SARON &&
        (state.Control == Mode::Active || state.Control == Mode::Blocked) && Available(bot) && ai->CanMove() &&
        !bot->GetVehicle() && !bot->GetTransport() && bot->GetExactDist2d(1024.0f, 104.0f) < 14.0f &&
        bot->GetPositionZ() > 632.0f && bot->GetPositionZ() < 655.0f &&
        tank->GetExactDist(1021.0f, 120.0f, 628.2f) < 35.0f && tank->GetPositionZ() < 632.0f)
    {
        Position const descent = bot->GetPositionY() < 104.0f ? Position(1024.2f, 104.7f, 637.8f)
                                                             : Position(1024.8f, 109.9f, 631.7f);
        if (DungeonKeys::GroundedRendezvousStep(bot, descent))
            return true;
    }

    // A melee follower can finish a pull on the raised edge of the first hall.
    // Retrace the slope before asking the mesh for a path to the lower floor.
    if (bot != tank && !party.Human && bot->GetMapId() == MAP_DRAK_THARON_KEEP &&
        (state.Control == Mode::Active || state.Control == Mode::Blocked) && Available(bot) &&
        !bot->GetVehicle() && !bot->GetTransport() && bot->GetExactDist(-497.4f, -584.0f, 6.4f) < 5.0f &&
        bot->GetPositionZ() > 3.0f && tank->GetPositionZ() < 3.0f && bot->GetExactDist(tank) < 25.0f &&
        !bot->IsWithinLOSInMap(tank) && DungeonKeys::GroundedRendezvousStep(bot, {-498.6f, -588.9f, 2.4f}))
        return true;

    if (bot != tank && !party.Human && bot->GetMapId() == MAP_HALLS_OF_LIGHTNING &&
        (state.Control == Mode::Active || state.Control == Mode::Blocked) && Available(bot) && ai->CanMove() &&
        !bot->GetTransport() && !bot->GetVehicle() &&
        FollowClearedRoute(bot, tank, state.Step, Progress(ai).RejoinStep))
        return true;

    if (bot == tank && (state.Control == Mode::Active || state.Control == Mode::Blocked) &&
        RejoinClearedRoute(party, state))
        return true;

    // A blocked leader must not send returning followers through the uncleared entrance camp.
    if (bot != tank && (state.Control == Mode::Active || state.Control == Mode::Blocked) && !party.Human &&
        bot->GetMapId() == MAP_PIT_OF_SARON && Available(bot) && !bot->GetVehicle() && !bot->GetTransport())
    {
        // A lone runner can meet a respawn at the entrance before reaching the cleared road.
        // Recover from the half-health portal resurrection before setting out.
        if (bot->GetExactDist(435.0f, 212.0f, 528.0f) < 22.0f && tank->GetPositionZ() > 580.0f &&
            bot->GetHealthPct() < 90.0f)
            return true;

        uint32& step = Progress(ai).RejoinStep;
        // Survivors on the ambush road must not run back through the uncleared entrance camp.
        if (bot->GetPositionX() > 760.0f && tank->GetPositionX() < 700.0f &&
            (state.RejoinStep || tank->GetExactDist(435.0f, 212.0f, 528.0f) < 55.0f) &&
            tank->GetInstanceScript() && tank->GetInstanceScript()->GetData(1) == DONE &&
            tank->GetInstanceScript()->GetData(2) != DONE)
            return true;

        if (bot->IsWithinDistInMap(tank, GatherRadius))
            step = 0;
        else if (step || (bot->GetExactDist(435.0f, 212.0f, 528.0f) < 45.0f && bot->GetExactDist(tank) > 60.0f))
        {
            if (!step)
                step = 1;
            auto const route = Route(bot);
            // Death clears the leader's cursor. A tank revived at the summit cannot gather
            // the party until the runner uses the cleared road from the portal.
            uint32 const limit = !state.Step && tank->GetPositionZ() > 580.0f
                                     ? ClearedPrefix(tank, route)
                                     : std::min(state.Step, uint32(route.size()));
            if (limit == route.size())
                return false;
            while (step <= limit)
            {
                Landmark const& point = route[step - 1];
                Position const next(point.X, point.Y, point.Z);
                if (bot->GetExactDist(next) > Arrival)
                    return Walk(bot, next) || state.Control == Mode::Blocked;
                ++step;
            }
            if (limit >= 6 && tank->GetPositionZ() > 580.0f)
            {
                static Position const cleared[] = {
                    {831.5f, 86.4f, 510.2f}, {843.1f, 68.8f, 514.5f}, {862.0f, 58.0f, 517.9f},
                    {880.0f, 55.0f, 528.0f}, {914.0f, 75.0f, 553.0f}, {937.8f, 21.2f, 574.6f},
                    {932.2f, -11.3f, 583.5f}, {926.1f, -46.63f, 591.2f}, {927.11f, -72.6f, 592.2f},
                    {999.66f, -137.53f, 616.74f}, {1045.06f, -116.86f, 628.81f},
                    {1060.01f, -71.27f, 633.75f}, {1069.47f, -39.89f, 633.69f},
                    {1068.65f, -9.91f, 633.79f}, {1070.0f, 27.0f, 631.0f},
                    {1071.36f, 71.42f, 631.02f}, {1064.38f, 99.1f, 631.0f}};
                while (step >= 7 && step - 7 < std::size(cleared))
                {
                    Position const& next = cleared[step - 7];
                    if (bot->GetExactDist(next) > Arrival)
                        return Walk(bot, next) || state.Control == Mode::Blocked;
                    ++step;
                }
            }
        }
    }

    if (state.Control == Mode::Blocked && !state.Human)
    {
        if (!bot->IsStandState())
            return false;
        auto const route = Route(bot);
        if (state.Step >= route.size() || !route[state.Step].Boss || !Done(tank, route[state.Step]))
        {
            uint32 const now = getMSTime();
            if (bot != tank)
            {
                if (Available(bot) && !bot->GetVehicle() && !bot->GetTransport() &&
                    (!bot->IsWithinDistInMap(tank, GatherRadius) || !bot->IsWithinLOSInMap(tank)))
                {
                    if ((bot->GetMapId() == MAP_THE_CULLING_OF_STRATHOLME && DungeonEvent::Rejoin(ai, tank)) ||
                        (bot->GetMapId() == 602 && DungeonDepths::RejoinBridge(bot, tank)) ||
                        ((bot->GetMapId() == MAP_AHN_KAHET_THE_OLD_KINGDOM ||
                          bot->GetMapId() == MAP_GUNDRAK) && DungeonKeys::FollowBridge(ai, tank)) ||
                        (bot->GetMapId() == MAP_UTGARDE_PINNACLE && DungeonKeys::RejoinPinnacle(ai, tank)))
                        return true;
                    Walk(bot, tank->GetPosition());
                }

                // A failed regrouping path must not hand this party to unrelated travel.
                return true;
            }
            if (!Available(bot) || getMSTimeDiff(state.NextCheck, now) < 30 * IN_MILLISECONDS)
                return true;

            state.NextCheck = now;
            if (!bot->IsWithinDistInMap(party.Healer, GatherRadius) || !bot->IsWithinLOSInMap(party.Healer))
            {
                if (!RegroupGroundedParty(party))
                    Walk(bot, party.Healer->GetPosition());
                return true;
            }

            if (!Ready(party))
            {
                if (!RegroupGroundedParty(party))
                    ApproachStrandedMember(party);
                return true;
            }
        }

        // A boss can die after the guide could not reach its previous position.
        state.Control = Mode::Active;
        state.Attempts = 0;
        state.BossWait = false;
        if (state.Step < route.size() && route[state.Step].Boss && Done(tank, route[state.Step]))
            ++state.Step;
    }

    if (state.Control == Mode::Paused || state.Control == Mode::Blocked || state.BossWait)
        return bot == tank;

    if (bot == party.Healer && std::any_of(party.Members.begin(), party.Members.end(),
                                           [](Player* member) { return member->GetHealthPct() < 65.0f; }))
        return false;

    if (state.Human && (bot->GetMapId() == 578 || bot->GetMapId() == 601 || bot->GetMapId() == 650))
    {
        uint32 const key = EventKey(tank);
        if (key && state.ReadyStep != key)
        {
            if (bot == tank)
                Confirm(ai, state, key);

            return bot == tank;
        }
    }

    if (state.Control == Mode::Active && !party.Human && DungeonQuest::Update(ai))
        return true;

    if (state.Control == Mode::Active && bot->GetMapId() == 578 && DungeonMount::Update(ai))
        return true;

    if (state.Control == Mode::Active && bot->GetMapId() == 650)
    {
        InstanceScript* script = bot->GetInstanceScript();
        if (!script)
            return false;

        uint32 const stage = script->GetData(4);
        if (stage == 0 || stage == 5 || stage == 6 || stage == 8)
            return DungeonMount::Update(ai);
        if (stage <= 4)
            return tank == bot && DungeonMount::Update(ai);
    }

    if (state.Control == Mode::Active && bot->GetMapId() == 601 && DungeonDescent::Update(ai))
        return true;

    if (state.Step >= Route(bot).size())
        return false;

    if (!Available(bot) || !tank->IsAlive() || tank->IsInCombat() || !bot->IsStandState())
        return false;

    if (bot != tank)
    {
        if (state.Control == Mode::Active && !party.Human && bot->GetMapId() == MAP_THE_NEXUS)
        {
            uint32& step = Progress(ai).RejoinStep;
            if (bot->IsWithinDistInMap(tank, GatherRadius))
                step = 0;
            else if (step || (bot->GetExactDist(152.2f, -8.2f, -16.6f) < 55.0f && bot->GetExactDist(tank) > 80.0f))
            {
                if (!step)
                    step = 1;
                auto const route = Route(bot);
                while (step <= std::min(state.Step, uint32(route.size())))
                {
                    Landmark const& point = route[step - 1];
                    Position const next(point.X, point.Y, point.Z);
                    if (bot->GetExactDist(next) > Arrival)
                        return Walk(bot, next);
                    ++step;
                }
            }
        }

        // The Forge bridges double back across several floors. A direct path from the
        // entrance to a distant tank can fail even when the whole road has been cleared.
        if (state.Control == Mode::Active && !party.Human && bot->GetMapId() == MAP_THE_FORGE_OF_SOULS)
        {
            auto const route = Route(bot);
            uint32& step = Progress(ai).Step;
            if (bot->IsWithinDistInMap(tank, GatherRadius))
                step = 0;
            else if (step || (bot->GetExactDist(4922.0f, 2184.0f, 638.0f) < 45.0f && bot->GetExactDist(tank) > 80.0f))
            {
                while (step < state.Step && step < route.size())
                {
                    Landmark const& point = route[step];
                    Position const next(point.X, point.Y, point.Z);
                    if (bot->GetExactDist(next) > Arrival)
                    {
                        if (Walk(bot, next))
                            return true;
                        break;
                    }
                    ++step;
                }
            }
        }

        // A stale point order can send a follower past the next camp during the prisoner rescues.
        // The guide and the quest route use short spline steps, not point orders.
        if (state.Control == Mode::Active && !party.Human && bot->GetMapId() == MAP_PIT_OF_SARON &&
            !bot->GetVehicle() && !bot->GetTransport() && bot->isMoving() &&
            bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
        {
            float x, y, z;
            if (bot->GetMotionMaster()->GetDestination(x, y, z) &&
                tank->GetExactDist(x, y, z) > bot->GetExactDist(tank) + GatherRadius)
            {
                bot->StopMoving();
                return true;
            }
        }

        // After a portal return the upper tunnel can be more than one path search away.
        // Follow the cleared switchback from Ick instead of projecting onto the upper ledge.
        if (state.Control == Mode::Active && !party.Human && bot->GetMapId() == MAP_PIT_OF_SARON &&
            !bot->GetVehicle() && !bot->GetTransport() && tank->GetPositionZ() > 580.0f &&
            bot->GetPositionX() > 835.0f && bot->GetPositionX() < 920.0f && bot->GetPositionY() > 45.0f &&
            bot->GetPositionY() < 100.0f && bot->GetPositionZ() < 560.0f)
        {
            static Position const climb[] = {{843.1f, 68.8f, 514.5f}, {862.0f, 58.0f, 517.9f},
                                             {880.0f, 55.0f, 528.0f}, {914.0f, 75.0f, 553.0f},
                                             {928.0f, 64.0f, 566.0f}};
            for (Position const& step : climb)
                if (step.GetPositionX() > bot->GetPositionX() + 3.0f && TryPath(bot, step))
                    return true;
        }

        // Move past the inside edge of the first ambush before climbing to the tank.
        if (state.Control == Mode::Active && !party.Human && bot->GetMapId() == MAP_PIT_OF_SARON &&
            tank->GetExactDist(866.4f, 55.0f, 520.3f) < 9.0f && bot->GetExactDist(860.4f, 66.1f, 518.3f) < 8.0f &&
            bot->GetPositionY() > 61.0f && !bot->IsWithinLOSInMap(tank) &&
            TryPath(bot, Position(862.0f, 58.0f, 517.9f)))
            return true;

        // The top of the web can project onto a different mesh from the far side of Hadronox's room.
        // Take the same ramp as the tank before trying to reach the far side directly.
        if (state.Control == Mode::Active && bot->GetMapId() == 601 && !bot->GetVehicle() &&
            bot->GetExactDist(524.5f, 525.3f, 748.3f) < 12.0f && bot->GetPositionZ() > 739.0f &&
            tank->GetExactDist(530.4f, 560.0f, 733.2f) < 25.0f && tank->GetPositionZ() < 738.0f &&
            TryPath(bot, Position(529.7f, 547.1f, 731.9f)))
            return true;

        if (state.Control == Mode::Active && bot->GetMapId() == 602 && DungeonDepths::RejoinBridge(bot, tank))
            return true;

        if (state.Control == Mode::Active && bot->GetMapId() == MAP_UTGARDE_PINNACLE &&
            DungeonKeys::RejoinPinnacle(ai, tank))
            return true;

        if (state.Control == Mode::Active && bot->GetMapId() == MAP_AZJOL_NERUB && !bot->GetVehicle() &&
            tank->GetExactDist(507.2f, 559.2f, 665.0f) < 10.0f && bot->GetExactDist(520.4f, 570.2f, 667.2f) < 9.0f &&
            !bot->IsWithinLOSInMap(tank) && bot->GetPositionX() > 516.5f &&
            TryPath(bot, Position(515.3f, 569.3f, 672.0f)))
            return true;

        // The last platform before Volazj has two floors at the same ledge. Approach from
        // the southern ramp when a follower is below the tank and the edge blocks sight.
        if (state.Control == Mode::Active && !party.Human && bot->GetMapId() == MAP_AHN_KAHET_THE_OLD_KINGDOM &&
            !bot->GetVehicle() && bot->GetExactDist(541.0f, -535.0f, 26.5f) < 7.0f &&
            tank->GetExactDist(543.0f, -538.0f, 29.0f) < 9.0f && bot->GetPositionZ() + 1.5f < tank->GetPositionZ() &&
            !bot->IsWithinLOSInMap(tank) && TryPath(bot, Position(535.7f, -547.5f, 28.7f)))
            return true;

        if (state.Control == Mode::Active && (bot->GetMapId() == 604 || bot->GetMapId() == 619) &&
            DungeonKeys::FollowBridge(ai, tank))
            return true;

        if (state.Control == Mode::Active && bot->GetMapId() == MAP_THE_CULLING_OF_STRATHOLME &&
            DungeonEvent::Rejoin(ai, tank))
            return true;

        // Near Market Row the mesh can project a follower onto the opposite side of the street clutter.
        // Rejoin on the road instead of repeatedly asking for the tank's obstructed position.
        if (bot->GetMapId() == MAP_THE_CULLING_OF_STRATHOLME && !bot->GetVehicle() &&
            tank->GetExactDist(2252.0f, 1187.5f, 139.0f) < 7.0f && bot->GetExactDist(tank) < 5.0f &&
            (!bot->IsWithinLOSInMap(tank) || !tank->IsWithinLOSInMap(bot)))
        {
            for (Position const& roadside : {Position(2257.3f, 1183.5f, 138.2f), Position(2245.8f, 1189.3f, 137.7f)})
                if (tank->IsWithinLOS(roadside.GetPositionX(), roadside.GetPositionY(),
                                      roadside.GetPositionZ() + 1.5f) &&
                    TryPath(bot, roadside))
                    return true;
        }

        if (!nearby && state.Step < Route(tank).size() && CheckWalk(ai, state, party, tank->GetPosition(), false))
            return true;

        bool const separated = !bot->GetVehicle() && (!bot->IsWithinDistInMap(tank, GatherRadius) ||
                                                      !tank->IsWithinLOSInMap(bot) || !bot->IsWithinLOSInMap(tank));
        bool const close = GuidesMovement(bot) && !tank->isMoving()
                               ? AtFormationStop(Ground(bot->GetPosition()), Ground(tank->GetPosition()))
                               : bot->GetExactDist(tank) <= 4.0f;
        if (!bot->GetVehicle() && (!close || separated))
        {
            if (WalkRoute(ai, state, tank->GetPosition(), &party))
                return true;

            // The descending web overlaps the next turn. A visible tank can still be on a
            // different mesh. Trace supported ground after a rejected path, never across the shaft.
            if (bot->GetMapId() == MAP_AZJOL_NERUB && !party.Human && state.Control == Mode::Active &&
                bot->GetPositionZ() > tank->GetPositionZ() + 5.0f && bot->GetPositionZ() < 685.0f &&
                tank->GetPositionZ() > 645.0f && bot->GetExactDist(tank) < 40.0f && VoluntaryGround(bot) &&
                !bot->isMoving() && ai->CanMove() && bot->GetInstanceScript() &&
                bot->GetInstanceScript()->IsBossDone(1))
            {
                uint32& last = Progress(ai).LastRallyDetour;
                uint32 const now = getMSTime();
                if (!last || getMSTimeDiff(last, now) >= 5 * IN_MILLISECONDS)
                {
                    last = now;
                    DungeonKeys::WalkRecoveryStep(bot, tank->GetPosition(), tank);
                }
            }
        }
        else if ((bot == party.Healer && bot->GetPowerPct(POWER_MANA) < MinMana) || bot->GetHealthPct() < 65.0f)
            return false;

        return true;
    }

    uint32 const now = getMSTime();
    if (state.Control == Mode::Active && getMSTimeDiff(state.NextCheck, now) >= CheckInterval)
    {
        state.NextCheck = now;
        if (Ready(party))
            Advance(ai, state, party, now);
        else if (tank->GetHealthPct() < 65.0f)
            return false;
        else if (AssistRegroup(ai, state, party, now) || RegroupGroundedParty(party))
            return true;
        else if (!party.Human && tank->GetMapId() == MAP_THE_CULLING_OF_STRATHOLME && !tank->isMoving() &&
                 tank->GetExactDist(2249.0f, 1188.5f, 139.3f) < 5.0f &&
                 std::all_of(party.Members.begin(), party.Members.end(),
                             [tank](Player* member) { return tank->GetExactDist(member) <= 10.0f; }) &&
                 std::any_of(party.Members.begin(), party.Members.end(),
                             [tank](Player* member) { return member != tank && !tank->IsWithinLOSInMap(member); }))
        {
            // The top and the base of the Market Row cart project onto the same coordinates.
            // Step off the cart before asking the party to gather again.
            for (Position const& edge : {Position(2248.6f, 1182.0f, 137.4f), Position(2257.3f, 1183.5f, 138.2f),
                                         Position(2242.0f, 1190.0f, 137.4f)})
                if (TryPath(tank, edge))
                    break;
        }
    }
    return true;
}

bool Update(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    MoveOwner intent = MoveOwner::None;
    uint32 const previous = GuidesMovement(bot) ? bot->movespline->GetId() : 0;
    bool const handled = UpdateGuide(ai, intent);
    if (intent != MoveOwner::None)
        ClaimOrder(ai, intent, previous);
    return handled;
}
}  // namespace DungeonGuide
