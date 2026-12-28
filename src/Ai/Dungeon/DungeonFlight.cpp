/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonFlight.h"

#include <cmath>
#include <span>

#include "DungeonGuide.h"
#include "MotionMaster.h"
#include "MoveSplineInit.h"
#include "Player.h"
#include "Playerbots.h"
#include "WorldSession.h"

namespace DungeonGuide
{
namespace
{
constexpr uint32 Northrend = 571;
constexpr uint32 Ghost = 8326;
constexpr uint32 SpectralGryphon = 55164;
constexpr uint32 FlyingWisp = 55173;

bool MatchesPortal(uint32 portal, uint32 dungeon)
{
    return (portal == 5635 && dungeon == 632) || (portal == 5637 && dungeon == 658) ||
           (portal == 5636 && dungeon == 668);
}

bool WalkBalcony(Player* ghost, uint32 portal)
{
    // Cross the balcony before turning south. The direct path runs along the raised outer wall.
    static Position const corridor[] = {
        {5720.0f, 2293.0f, 798.13f}, {5696.0f, 2280.0f, 798.13f}, {5696.0f, 2250.0f, 798.13f},
        {5696.0f, 2220.0f, 798.13f}, {5696.0f, 2190.0f, 798.13f}, {5693.0f, 2160.0f, 798.13f},
        {5688.0f, 2130.0f, 798.05f}, {5685.0f, 2098.0f, 798.05f}, {5655.0f, 2099.0f, 798.05f},
        {5637.0f, 2082.0f, 798.05f}, {5636.0f, 2053.0f, 798.05f}, {5634.0f, 2032.0f, 798.27f}};
    // Approach the Forge along the west side of the frame and enter the near end of its rotated trigger.
    static Position const forge[] = {{5653.0f, 2023.0f, 798.04f},
                                     {5667.0f, 2007.0f, 798.04f},
                                     {5667.5f, 2003.2f, 798.20f},
                                     {5670.8f, 2000.0f, 798.20f},
                                     {5672.8f, 1996.6f, 798.20f}};
    // Follow the north edge around the portal frame into the rotated Pit trigger.
    static Position const pit[] = {{5615.0f, 2027.0f, 798.04f},
                                   {5596.0f, 2013.0f, 798.04f},
                                   {5588.0f, 2010.0f, 798.18f},
                                   {5584.9f, 2008.7f, 798.04f}};
    // Keep to the Forge side of the central landing before turning onto the Halls stairs.
    // The trigger center is well above the floor. Cross the gate at walking height.
    static Position const halls[] = {{5644.0f, 2026.0f, 798.05f},
                                     {5642.0f, 2013.0f, 798.05f},
                                     {5630.0f, 2001.0f, 798.05f},
                                     {5629.0f, 1978.0f, 802.38f},
                                     {5628.0f, 1962.0f, 803.02f}};

    PlayerbotAI* ai = GET_PLAYERBOT_AI(ghost);
    if (!ai)
        return false;

    ReturnRoute& route = ai->GetAiObjectContext()->GetValue<State>("dungeon guide")->RefGet().Return;
    if (route.Portal != portal)
        return false;

    std::span<Position const> branch = halls;
    if (portal == 5635)
        branch = forge;
    else if (portal == 5637)
        branch = pit;
    while (route.Approach < std::size(corridor) + branch.size())
    {
        Position const& next = route.Approach < std::size(corridor) ? corridor[route.Approach]
                                                                    : branch[route.Approach - std::size(corridor)];
        float const tolerance = route.Approach + 1 == std::size(corridor) + branch.size() ? 1.0f : 3.0f;
        if (ghost->GetExactDist(next) > tolerance)
            return WalkGhostStep(ghost, next);
        ++route.Approach;
    }
    return false;
}

bool HasGhostFlight(Player* player)
{
    if (!player->HasAura(Ghost) ||
        !((player->HasAura(SpectralGryphon) && player->HasIncreaseMountedFlightSpeedAura()) ||
          (player->HasAura(FlyingWisp) && player->HasFlyAura())))
        return false;

    // A player-controlled mover waits for the client to acknowledge the server flight order.
    // Headless sessions may still have that order pending. Never change the player's flight flags.
    return player->CanFly() || (player->IsClientControlled(player) &&
                                player->GetPendingFlightChange() > player->GetMapChangeOrderCounter());
}
}  // namespace

bool FlyToFrozenHalls(Player* ghost, uint32 portal, Position const& goal)
{
    if (!ghost || !ghost->IsInWorld() || ghost->GetMapId() != Northrend || !ghost->GetSession() ||
        !ghost->GetSession()->IsHeadless() || ghost->IsAlive() || !ghost->HasPlayerFlag(PLAYER_FLAGS_GHOST) ||
        !ghost->HasCorpse() || !MatchesPortal(portal, ghost->GetCorpseLocation().GetMapId()) ||
        ghost->IsBeingTeleported() || ghost->IsInFlight() || ghost->GetVehicle() || ghost->GetTransport() ||
        ghost->IsRooted() || ghost->IsFalling())
        return false;

    // Icecrown graveyard 1682 is below the citadel walls. Approach from the open side of the balcony.
    float const x = ghost->GetPositionX();
    float const y = ghost->GetPositionY();
    float const z = ghost->GetPositionZ();
    if (x >= 5570.0f && x < 5755.0f && y >= 1950.0f && y <= 2320.0f && z >= 795.0f && z < 805.0f)
        return WalkBalcony(ghost, portal);
    if (x < 5745.0f || x > 6500.0f || y < 1990.0f || y > 2360.0f || ghost->GetExactDist(goal) > 1100.0f ||
        !HasGhostFlight(ghost))
        return false;

    Position const landing(5750.5f, 2293.2f, 798.2f);
    if (ghost->isMoving())
        return true;

    Position next = landing;
    if (x > 5835.0f)
        next = z < 845.0f ? Position(x, y, 850.0f) : Position(5825.0f, 2293.2f, 850.0f);
    else if (x > 5778.0f)
        next = Position(5770.0f, 2293.2f, 806.0f);

    // Bound every spline and recheck the aura and line of sight on each leg.
    constexpr float maxStep = 40.0f;
    float const distance = ghost->GetExactDist(next);
    if (distance > maxStep)
    {
        float const fraction = maxStep / distance;
        next.Relocate(x + (next.GetPositionX() - x) * fraction, y + (next.GetPositionY() - y) * fraction,
                      z + (next.GetPositionZ() - z) * fraction);
    }
    if (!ghost->IsWithinLOS(next.GetPositionX(), next.GetPositionY(), next.GetPositionZ() + 1.0f))
        return false;

    ghost->GetMotionMaster()->Clear();
    Movement::MoveSplineInit flight(ghost);
    flight.SetFly();
    flight.SetVelocity(ghost->GetSpeed(MOVE_FLIGHT));
    flight.MoveTo(next.GetPositionX(), next.GetPositionY(), next.GetPositionZ(), false);
    return flight.Launch() > 0;
}
}  // namespace DungeonGuide
