/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonFlight.h"

#include <cmath>

#include "MotionMaster.h"
#include "MoveSplineInit.h"
#include "Player.h"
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
        ghost->IsRooted() || ghost->IsFalling() || !HasGhostFlight(ghost))
        return false;

    // Icecrown graveyard 1682 is below the citadel walls. Approach from the open side of the balcony.
    float const x = ghost->GetPositionX();
    float const y = ghost->GetPositionY();
    float const z = ghost->GetPositionZ();
    if (x < 5745.0f || x > 6500.0f || y < 1990.0f || y > 2360.0f || ghost->GetExactDist(goal) > 1100.0f)
        return false;

    Position const landing(5750.5f, 2293.2f, 798.2f);
    if (ghost->GetExactDist(landing) < 2.0f || (x < 5755.0f && std::abs(z - landing.GetPositionZ()) < 2.0f))
        return false;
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
