/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonKeys.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "AiObjectContext.h"
#include "AreaDefines.h"
#include "Creature.h"
#include "DungeonGuide.h"
#include "DungeonNav.h"
#include "GameObject.h"
#include "InstanceScript.h"
#include "Map.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "MoveSplineInit.h"
#include "MovementTypedefs.h"
#include "ObjectMgr.h"
#include "Opcodes.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "Timer.h"
#include "WorldPacket.h"
#include "WorldSession.h"

namespace DungeonKeys
{
namespace
{
// A point order may be issued independently of the route, including during combat.
// Keep the route constraints identical for requested and projected destinations.
struct GroundPoint
{
    float X, Y, Z;
};

constexpr bool LeavesRoute(uint32 map, GroundPoint from, GroundPoint to)
{
    if (map == MAP_TRIAL_OF_THE_CHAMPION)
    {
        // Match ArenaStep's outer rail. A ranged retreat can otherwise cross it on this
        // pathfinding-disabled map, leaving the party unable to regroup for the next round.
        auto radiusSq = [](GroundPoint p)
        {
            float const dx = p.X - 748.309f;
            float const dy = p.Y - 619.448f;
            return dx * dx + dy * dy;
        };
        return radiusSq(to) > 45.0f * 45.0f && radiusSq(to) >= radiusSq(from);
    }

    if (map == MAP_HALLS_OF_LIGHTNING)
        return from.Z < 61.0f && to.Z > 61.0f && to.X > 1066.0f && to.X < 1078.0f &&
               to.Y > -186.0f && to.Y < -165.0f;

    if (map != MAP_PIT_OF_SARON)
        return false;

    // Preserve movement out of the pocket and along the road below it.
    auto pocket = [](GroundPoint p)
    {
        return p.X > 856.0f && p.X < 863.0f && p.Y >= 60.0f && p.Y < 65.0f &&
               p.Z > 516.0f && p.Z < 525.0f;
    };
    return !pocket(from) && pocket(to);
}

// Replay observed failures alongside valid approaches and escape directions.
constexpr GroundPoint road{864.4f, 59.2f, 518.4f};
constexpr GroundPoint rock{859.5f, 60.4f, 518.4f};
constexpr GroundPoint aisle{1065.0f, -184.6f, 56.6f};
constexpr GroundPoint northRail{740.9f, 664.3f, 412.4f};
constexpr GroundPoint stands{739.1f, 669.0f, 412.4f};
static_assert(LeavesRoute(MAP_TRIAL_OF_THE_CHAMPION, northRail, stands));
static_assert(!LeavesRoute(MAP_TRIAL_OF_THE_CHAMPION, stands, northRail));
static_assert(!LeavesRoute(MAP_TRIAL_OF_THE_CHAMPION, northRail, {746.0f, 662.0f, 412.4f}));
static_assert(LeavesRoute(MAP_PIT_OF_SARON, road, rock));
static_assert(!LeavesRoute(MAP_PIT_OF_SARON, rock, road));
static_assert(!LeavesRoute(MAP_PIT_OF_SARON, road, {859.2f, 57.3f, 517.2f}));
static_assert(!LeavesRoute(MAP_HALLS_OF_LIGHTNING, road, rock));
static_assert(LeavesRoute(MAP_HALLS_OF_LIGHTNING, aisle, {1073.6f, -177.1f, 62.6f}));
static_assert(!LeavesRoute(MAP_HALLS_OF_LIGHTNING, aisle, {1073.6f, -177.1f, 56.6f}));

constexpr uint32 Stoutbeard = 26796;
constexpr uint32 Kolurg = 26798;
constexpr uint32 BridgeCollision = 192633;
constexpr float BridgeY = 743.60f;
constexpr float BridgeEntry = 1751.0f;
constexpr float BridgeExit = 1800.0f;

constexpr bool OnSpiral(float x, float y, float z)
{
    return x > 1800.0f && x < 1920.0f && z > 132.0f && z < 180.0f &&
           ((y > 600.0f && y < 680.0f) || (y > 815.0f && y < 875.0f));
}

static_assert(OnSpiral(1888.5f, 833.3f, 176.7f));
static_assert(OnSpiral(1842.7f, 622.9f, 148.3f));
static_assert(!OnSpiral(1825.6f, 843.7f, 129.3f));
static_assert(!OnSpiral(1914.75f, 743.65f, 136.58f));
constexpr float TempleRampEnd = -682.0f;

constexpr auto NexusRoute(uint32 commander)
{
    // Split the long winding paths into the upper galleries, Anomalus' platforms and the crystal grove.
    return std::to_array<Landmark>({{424.55f, 185.96f, -34.94f, commander},
                                    {494.73f, 89.13f, -16.04f, 26731},
                                    {609.5f, 101.9f, -17.5f},
                                    {637.9f, -35.7f, -5.9f},
                                    {608.6f, -123.6f, -28.8f},
                                    {679.6f, -175.6f, -28.8f},
                                    {637.67f, -289.12f, -9.13f, 26763},
                                    {679.6f, -175.6f, -28.8f},
                                    {543.2f, -202.1f, -20.8f},
                                    {417.3f, -222.4f, -13.9f},
                                    {392.2f, -316.1f, -13.9f},
                                    {264.96f, -225.42f, -9.02f, 26794},
                                    {392.2f, -316.1f, -13.9f},
                                    {402.5f, -240.1f, -13.9f},
                                    {302.5f, -139.9f, -16.0f},
                                    {301.45f, -5.46f, -15.48f, 26723}});
}

// Taldaram and Jedoga start in the air. Aim for the floor where each lands.
constexpr Landmark Nadox{679.89f, -905.47f, 25.70f, 29309};
constexpr Landmark Taldaram{528.73f, -846.00f, 11.20f, 29308};
constexpr Landmark Amanitar{340.17f, -878.59f, -74.86f, 30258};
constexpr Landmark Jedoga{372.33f, -705.28f, -16.18f, 29310};
constexpr Landmark Volazj{519.91f, -441.81f, 26.44f, 29311};
constexpr Landmark SladRan{1775.13f, 674.98f, 129.30f, 29304};
constexpr Landmark Colossus{1672.96f, 743.49f, 143.34f, 29307};
constexpr Landmark Moorabi{1772.47f, 809.54f, 129.30f, 29305};
constexpr Landmark Eck{1645.0f, 938.0f, 107.3f, 29932};
constexpr Landmark GalDarah{1914.75f, 743.65f, 136.58f, 29306};
constexpr Landmark Svala{296.63f, -346.08f, 90.63f, 26668};
constexpr Landmark Gortok{320.79f, -453.15f, 104.81f, 26687};
constexpr Landmark Skadi{343.02f, -507.33f, 104.57f, 26693};
constexpr Landmark Ymiron{392.84f, -286.81f, 109.28f, 26861};

// Both entrances spiral down over the same floor twice. Keep each path query on the next flight of stairs.
template <bool Heroic>
constexpr auto GundrakRoute(bool north)
{
    constexpr Landmark northStairs[] = {{1881.9f, 631.3f, 176.8f}, {1831.7f, 639.7f, 161.3f}, {1842.7f, 622.9f, 148.3f},
                                        {1851.9f, 642.0f, 136.3f}, {1812.9f, 634.5f, 129.3f}, SladRan};
    constexpr Landmark southStairs[] = {{1880.9f, 852.0f, 176.8f}, {1831.4f, 842.2f, 162.1f}, {1828.3f, 861.0f, 152.4f},
                                        {1849.1f, 860.0f, 145.1f}, {1825.6f, 843.7f, 129.3f}, Moorabi};
    constexpr Landmark northWing[] = {
        {1742.9f, 632.9f, 129.2f}, {1694.5f, 628.7f, 126.6f}, {1653.0f, 652.6f, 125.6f}, {1627.0f, 702.8f, 142.9f}};
    constexpr Landmark southWing[] = {
        {1742.6f, 864.1f, 129.3f}, {1692.1f, 890.5f, 132.9f}, {1588.3f, 865.8f, 154.3f}, {1609.4f, 800.8f, 145.4f}};
    // Retrace the middle of the doorway after Eck. The direct western turn clips the frame.
    constexpr Landmark sideRoom[] = {
        {1708.0f, 935.0f, 116.0f}, Eck, {1773.0f, 892.0f, 124.0f}, {1770.0f, 866.0f, 124.0f}};
    static_assert(std::size(northStairs) == std::size(southStairs) && std::size(northWing) == std::size(southWing));
    constexpr size_t count = std::size(northStairs) + std::size(northWing) * 2 + 3 + (Heroic ? std::size(sideRoom) : 0);
    std::array<Landmark, count> path{};
    size_t i = 0;
    for (auto const& step : north ? northStairs : southStairs)
        path[i++] = step;
    // The side room opens at Moorabi. Enter it now instead of walking back around the entire central pit.
    if (Heroic && !north)
        for (auto const& step : sideRoom)
            path[i++] = step;
    for (auto const& step : north ? northWing : southWing)
        path[i++] = step;
    path[i++] = Colossus;
    for (size_t remaining = std::size(northWing); remaining; --remaining)
        path[i++] = (north ? southWing : northWing)[remaining - 1];
    path[i++] = north ? Moorabi : SladRan;
    if (Heroic && north)
        for (auto const& step : sideRoom)
            path[i++] = step;
    path[i] = GalDarah;
    return path;
}

constexpr bool OnDeck(float x, float y, float z)
{
    return x >= BridgeEntry - 2.0f && x < BridgeExit - 0.5f && y >= BridgeY - 4.0f && y <= BridgeY + 4.0f &&
           z >= 119.4f - 3.0f && z <= 119.4f + 3.0f;
}

static_assert(OnDeck(1757.0f, 743.6f, 119.1f) && OnDeck(1779.2f, 742.7f, 119.4f));
static_assert(!OnDeck(1782.7f, 738.9f, 112.3f) && !OnDeck(1779.2f, 742.7f, 108.6f));

bool OnBridge(Player* player) { return OnDeck(player->GetPositionX(), player->GetPositionY(), player->GetPositionZ()); }

bool BridgeOpen(Player* player)
{
    GameObject* collision = player->FindNearestGameObject(BridgeCollision, 120.0f, true);
    return collision && collision->GetGoState() == GO_STATE_ACTIVE_ALTERNATIVE;
}

constexpr bool DeckOffset(float z, float ground)
{
    return ground >= 119.1f && ground <= 119.7f && z < ground && ground - z <= 1.5f;
}

static_assert(DeckOffset(118.2f, 119.4f));
static_assert(!DeckOffset(116.7f, 119.4f));
static_assert(!DeckOffset(118.2f, 118.6f));

// Use the live floor where the static mesh has a gap. Check every yard of the proposed step.
bool SurfaceStep(Player* player, float endX, float endY, float maxRise = 1.0f, Position const* stop = nullptr,
                 float ceiling = std::numeric_limits<float>::max())
{
    float const x = player->GetPositionX();
    float const y = player->GetPositionY();
    float const z = player->GetPositionZ();
    if (player->isMoving() || player->GetExactDist2d(endX, endY) < 0.5f)
        return true;

    Map* map = player->GetMap();
    float floor = z;
    // A knockback can finish slightly below the active bridge. Measure the first
    // slope from the deck without changing the actual starting point of the spline.
    if (player->GetMapId() == MAP_GUNDRAK && OnBridge(player) && z < 119.3f && BridgeOpen(player))
    {
        float const ground = map->GetHeight(player->GetPhaseMask(), x, y, z + 2.0f, true, 4.0f);
        if (DeckOffset(z, ground))
            floor = ground;
    }
    // MovePoint and two-point splines ask the static mesh to recalculate the route through the water.
    // Send the actual validated deck points so a follower taking a shorter step stays on the bridge.
    int const samples = std::max(2, int(std::ceil(std::hypot(endX - x, endY - y))));
    Movement::PointsArray path;
    path.reserve(samples + 1);
    path.emplace_back(x, y, z);
    for (int i = 1; i <= samples; ++i)
    {
        float const fraction = float(i) / float(samples);
        float const sampleX = x + fraction * (endX - x);
        float const sampleY = y + fraction * (endY - y);
        float const height = map->GetHeight(player->GetPhaseMask(), sampleX, sampleY, floor + 2.0f, true, 4.0f);
        if (!std::isfinite(height) || height > ceiling || std::abs(height - floor) > maxRise ||
            !map->isInLineOfSight(path.back().x, path.back().y, floor + 1.5f, sampleX, sampleY, height + 1.5f,
                                  player->GetPhaseMask(), LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing))
            return false;

        if (stop || (player->GetMapId() == MAP_PIT_OF_SARON && player->GetExactDist(860.0f, 58.0f, 517.0f) < 24.0f))
        {
            auto clear = [&](float level)
            {
                return map->isInLineOfSight(path.back().x, path.back().y, floor + level, sampleX, sampleY,
                                            height + level, player->GetPhaseMask(), LINEOFSIGHT_ALL_CHECKS,
                                            VMAP::ModelIgnoreFlags::Nothing);
            };
            float const top = player->GetCollisionHeight();
            if (!clear(0.6f) || !clear(top) ||
                !map->isInLineOfSight(sampleX, sampleY, height + 0.2f, sampleX, sampleY, height + top,
                                      player->GetPhaseMask(), LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing))
                return false;
        }
        floor = height;
        path.emplace_back(sampleX, sampleY, floor);
    }

    if (stop && std::abs(stop->GetPositionZ() - floor) > 0.3f)
        return false;

    // IsWithinLOS adds the player's collision height to the destination.
    if (!player->IsWithinLOS(endX, endY, player->GetMapId() == MAP_PIT_OF_SARON ? floor : floor + 1.5f))
        return false;

    // A speed change can leave an escort with just its last segment. It then asks the static
    // mesh for another path, which can put the endpoint in the water underneath the movable deck.
    // Launch only the short, already checked deck step directly from idle ground movement.
    if (player->GetMapId() == MAP_GUNDRAK && OnBridge(player) && endY == BridgeY && std::abs(endX - x) <= 6.0f &&
        player->GetMotionMaster()->GetCurrentMovementGeneratorType() == IDLE_MOTION_TYPE)
    {
        if (!player->movespline->Finalized() || player->HasUnitState(UNIT_STATE_NOT_MOVE) ||
            player->HasUnitFlag(UNIT_FLAG_DISABLE_MOVE) || player->IsMovementPreventedByCasting() ||
            player->GetTransport() || player->GetVehicle() || player->IsFalling() || !BridgeOpen(player))
            return false;

        Movement::MoveSplineInit step(player);
        step.MovebyPath(path);
        step.SetWalk(false);
        return step.Launch() > 0;
    }

    player->GetMotionMaster()->MoveSplinePath(&path, FORCED_MOVEMENT_RUN);
    return true;
}

// The mesh projects the inner bend several yards below the actual cave floor.
// Probe the same stone in both directions after the party turns back from Amanitar.
bool CaveStep(Player* player, bool climbing)
{
    float const x = player->GetPositionX();
    if (player->GetExactDist(455.0f, -870.4f, -47.0f) > 14.0f || player->GetPositionZ() < -56.0f ||
        (climbing ? (x >= 459.0f || player->GetPositionZ() > -42.0f) : x <= 446.0f))
        return false;

    float const endX = x + (climbing ? 3.0f : -3.0f);
    float const y = player->GetPositionY();
    for (float lane : {-872.0f, -869.0f, -875.0f})
        if (SurfaceStep(player, endX, std::clamp(lane, y - 2.0f, y + 2.0f), 1.6f))
            return true;
    return false;
}

bool CrossBridge(Player* player, float limit)
{
    float const x = player->GetPositionX();
    return OnBridge(player) && x < limit - 0.5f && BridgeOpen(player) &&
           SurfaceStep(player, std::min({x + 6.0f, limit, BridgeExit}), BridgeY);
}

// The cleared stairs connect the entrance ramp to both the device platforms and the cave.
// A released follower needs the same route even when the tank survived beyond Taldaram.
bool EasternStairs(Player* bot)
{
    if (bot->GetPositionZ() <= 16.0f || bot->GetPositionY() <= -943.0f || bot->GetPositionY() >= -865.0f)
        return false;

    if (bot->GetPositionX() < 558.0f)
        return DungeonGuide::WalkStep(bot, {568.0f, -907.5f, 22.7f});
    if (bot->GetPositionX() < 618.0f)
        return DungeonGuide::WalkStep(bot, {623.8f, -899.9f, 22.7f});
    if (bot->GetPositionX() < 673.0f)
        return DungeonGuide::WalkStep(bot, {678.1f, -866.5f, 10.2f});
    return false;
}

uint32 EntranceStair(Player* bot, std::span<Landmark const> route)
{
    uint32 step = 0;
    while (step < 2 && (bot->GetPositionX() >= route[step].X - 4.0f || bot->GetPositionY() > route[step].Y + 6.0f))
        ++step;
    while (step >= 2 && step < 4 && bot->GetPositionY() >= route[step].Y - 4.0f)
        ++step;
    return step;
}

bool RejoinOldKingdom(PlayerbotAI* ai, Player* tank)
{
    Player* bot = ai->GetBot();
    if (!bot->GetMap()->IsHeroic() || bot == tank || !bot->IsAlive() || bot->GetVehicle() || bot->GetTransport() ||
        bot->IsFalling() || bot->IsBeingTeleported() || !tank->IsAlive() || tank->IsInCombat() ||
        !Done(bot, Nadox.Boss) || !DungeonGuide::HasActiveParty(ai))
        return false;

    // A ranged player can end combat just below the eastern lip of the last web.
    // Return to the flat approach before taking the regular route to the tank.
    if (bot->GetExactDist(538.0f, -574.9f, 25.8f) < 5.0f && bot->GetPositionZ() < 27.0f &&
        bot->GetPositionX() > 534.0f && tank->GetExactDist(527.0f, -570.0f, 27.0f) < 16.0f &&
        !bot->IsWithinLOSInMap(tank) && Done(bot, Jedoga.Boss))
        for (float lane : {-575.2f, -578.0f, -572.0f})
            if (SurfaceStep(bot, 533.3f, lane))
                return true;

    // If the tank released first, survivors on the device platforms have to take the return stairs.
    // Use the cleared bends in reverse to keep each path request within the navigation mesh budget.
    float const x = bot->GetPositionX(), y = bot->GetPositionY();
    bool const eastPlatform = x > 600.0f && y >= -760.0f && y < -700.0f;
    if (tank->GetExactDist(333.4f, -1109.9f, 69.8f) < 35.0f && x > 440.0f && x < 705.0f && y > -1040.0f &&
        (y < -760.0f || eastPlatform) && bot->GetPositionZ() > -6.0f && bot->GetPositionZ() < 45.0f)
    {
        if (eastPlatform)
            return DungeonGuide::WalkStep(bot, {628.9f, -784.7f, -1.6f});
        if (y > -865.0f || (x > 665.0f && bot->GetPositionZ() < 18.0f))
            return DungeonGuide::WalkStep(bot, {655.7f, -872.7f, 21.7f});
        if (y > -903.0f && x > 565.0f)
            return DungeonGuide::WalkStep(bot, {549.8f, -912.7f, 23.2f});
        if (y > -984.0f)
            return DungeonGuide::WalkStep(bot, {546.6f, -989.5f, 38.2f});
        return DungeonGuide::WalkStep(bot, {424.0f, -1052.2f, 30.1f});
    }

    bool const lowerApproach = Done(bot, Taldaram.Boss) && tank->GetPositionY() > -905.0f &&
                               tank->GetPositionZ() < 16.0f;
    if (Done(bot, Taldaram.Boss) && (tank->GetPositionY() > -865.0f || lowerApproach) &&
        tank->GetPositionZ() < 16.0f && bot->GetExactDist(tank) > 65.0f && EasternStairs(bot))
        return true;

    if ((tank->GetPositionY() < -865.0f && !lowerApproach) || tank->GetPositionZ() > 30.0f ||
        bot->GetPositionX() < 320.0f || bot->GetPositionX() > 575.0f || bot->GetPositionY() < -1125.0f || bot->GetPositionY() > -905.0f ||
        bot->GetPositionZ() < 18.0f)
        return false;

    // A surviving tank at Taldaram's spheres can be over 700 yards away by road. Retrace the same
    // landing, bend and two flights of stairs the tank took before asking for a path to its feet.
    auto const route = Route(bot);
    if (route.size() < 4)
        return false;

    uint32 const step = EntranceStair(bot, route);
    if (step == 4)
        return false;

    auto* value = ai->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide");
    if (!value || value->RefGet().Group)
        return false;

    // Keep retries on the follower. The guide handles failed probes and blocks after eight failures.
    DungeonGuide::State& follower = value->RefGet();
    uint32 const now = getMSTime();
    if (follower.Step != step + 1)
    {
        follower.Step = step + 1;
        follower.NextCheck = now;
        follower.Attempts = 0;
    }
    uint32 const elapsed = getMSTimeDiff(follower.NextCheck, now);
    if (follower.Attempts && elapsed < 4 * IN_MILLISECONDS)
        return true;

    Landmark const& goal = route[step];
    if (elapsed >= 2 * MINUTE * IN_MILLISECONDS || !DungeonGuide::WalkStep(bot, {goal.X, goal.Y, goal.Z}))
        return false;

    follower.Attempts = 0;
    return true;
}

// The web to Volazj and the stone directly underneath it are separate walkable surfaces.
// Take the left entrance to the web before aiming up the middle of the ramp.
bool ClimbTempleRamp(Player* player, float limit)
{
    float const x = player->GetPositionX();
    float const y = player->GetPositionY();
    float const z = player->GetPositionZ();
    if (limit < -739.0f || y >= TempleRampEnd - 0.5f || z < -33.0f || z > -4.0f)
        return false;

    if (x < 520.0f || x > 543.0f || y < -739.0f || z < -29.0f)
    {
        Position const bank{514.3f, -742.1f, -31.7f};
        if (player->GetExactDist(bank) > 38.0f)
            return false;

        // A follower approaching from the right can walk under the web and lose sight of the tank.
        // Back out on the stone floor before rejoining by the same entrance as the leader.
        if (x > 518.0f && z < -29.0f && y > -739.0f)
            return DungeonGuide::WalkStep(player, {x, -741.5f, -31.7f});

        if (z < -29.0f && player->GetExactDist(bank) > 1.0f)
            return DungeonGuide::WalkStep(player, bank);

        // Use the same short path toward the upper hall as the leader if the surface probe misses the lip.
        // A path to the tank's feet on the slope can end under the web instead.
        return SurfaceStep(player, 521.5f, -738.1f) || SurfaceStep(player, 521.1f, -736.1f) ||
               DungeonGuide::WalkStep(player, {Volazj.X, Volazj.Y, Volazj.Z});
    }

    float const endX = std::clamp(529.0f, x - 4.0f, x + 4.0f);
    float const endY = std::max(y, std::min({y + 6.0f, limit, TempleRampEnd}));
    return SurfaceStep(player, endX, endY) ||
           (limit - y >= 11.0f && DungeonGuide::WalkStep(player, {Volazj.X, Volazj.Y, Volazj.Z}));
}

// Re-entering players must take the balcony and descend the stairs. The mesh treats the shortcut
// to Ymiron's room as the shortest path to the rest of the dungeon even when the door is closed.
bool PinnacleDetour(Player* player, InstanceScript& instance)
{
    float const x = player->GetPositionX(), y = player->GetPositionY();
    bool returning = false;
    if (instance.GetData(2) == DONE)
    {
        PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
        if (!ai)
            return false;
        auto& state = ai->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide")->RefGet();
        if (!state.RejoinStep && player->GetExactDist(584.1f, -328.0f, 110.1f) < 35.0f)
            state.RejoinStep = 1;
        if (!state.RejoinStep)
            return false;
        if (player->GetExactDist(Skadi.X, Skadi.Y, Skadi.Z) < 8.0f)
        {
            state.RejoinStep = 0;
            return false;
        }
        returning = true;
    }
    if (x > 440.0f && y > -365.0f && y < -275.0f)
        return DungeonGuide::WalkStep(player, {480.6f, -264.7f, 104.9f});

    if (x > 338.0f && y >= -275.0f)
        return DungeonGuide::WalkStep(player, {327.7f, -246.0f, 105.0f});

    if (x > 284.0f && x < 345.0f && y > -295.0f)
        return DungeonGuide::WalkStep(player, {273.8f, -303.7f, 100.6f});

    // After a wipe on Ymiron the exit is still locked. Keep the party on the long route
    // through Svala's stairs and Gortok until it reaches the cleared gauntlet. The return
    // stairs from Skadi are east of this wing and must never send players back here.
    if (returning && x < 345.0f)
        return DungeonGuide::WalkStep(player, {Skadi.X, Skadi.Y, Skadi.Z});

    return false;
}

struct Device
{
    uint32 Entry;
    Position Location;
};

Device const FirstPrisonSphere{193094, {692.47f, -783.91f, 18.03f}};
Device const SecondPrisonSphere{193093, {655.73f, -719.05f, 18.03f}};

bool InReach(Player* player, GameObject* object)
{
    if (!object->IsWithinDistInMap(player, object->GetInteractionDistance()))
        return false;

    if (player->IsWithinLOSInMap(object))
        return true;

    // A solid altar or sphere can hide its own base. Check the control at eye level from next to it,
    // keeping the map and structural collision checks. The session validates the click and the object's state.
    constexpr auto checks = LineOfSightChecks(LINEOFSIGHT_CHECK_VMAP | LINEOFSIGHT_CHECK_GOBJECT_WMO);
    bool const control = object->GetEntry() == 192518 || object->GetEntry() == 192519 ||
                         object->GetEntry() == 192520 || object->GetEntry() == 188526 ||
                         object->GetEntry() == 188527 || object->GetEntry() == 188528;
    float const controlHeight = control ? 1.5f : 0.0f;
    return player->GetExactDist(object) < 4.0f &&
           player->IsWithinLOS(object->GetPositionX(), object->GetPositionY(), object->GetPositionZ() + controlHeight,
                               VMAP::ModelIgnoreFlags::Nothing, checks);
}

class KeyRoute final
{
public:
    explicit KeyRoute(PlayerbotAI* ai) : botAI(ai), bot(ai->GetBot()) {}

    bool Nexus(InstanceScript& instance)
    {
        if (instance.GetBossState(3) == DONE || instance.GetBossState(0) != DONE || instance.GetBossState(1) != DONE ||
            instance.GetBossState(2) != DONE || bot->GetExactDist2d(301.45f, -5.46f) > 100.0f)
            return false;

        static std::array<Device, 3> const spheres = {{{188526, {281.92f, -25.45f, -16.94f}},
                                                       {188527, {322.15f, 14.68f, -16.80f}},
                                                       {188528, {281.78f, 15.21f, -16.62f}}}};
        constexpr uint32 firstOrb = 5;
        for (uint32 i = 0; i < spheres.size(); ++i)
            if (instance.GetBossState(firstOrb + i) != DONE)
                return Activate(spheres[i]);

        return false;
    }

    bool WaitForPlagueWalker()
    {
        // Intercept the Plague Walker and its two escorts at the entrance end of their patrol.
        // Further in, the next Web Winder can drag the healer straight into another pack.
        if (!bot->GetMap()->IsHeroic() || botAI->HasGameClientMaster() ||
            bot->GetExactDist(508.41f, -1009.82f, 37.56f) >= 8.0f)
            return false;

        Creature* patrol = bot->FindNearestCreature(30283, 90.0f, true);
        if (!patrol || patrol->GetSpawnId() != 131901 || patrol->IsInCombat())
            return false;

        auto* value = botAI->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide");
        if (!value || value->RefGet().Human || value->RefGet().Control != DungeonGuide::Mode::Active)
            return false;

        uint32& wait = value->RefGet().PatrolWait;
        uint32 const now = getMSTime();
        if (!wait)
            wait = now;
        if (getMSTimeDiff(wait, now) >= 120 * IN_MILLISECONDS)
            return false;

        if (bot->isMoving())
            bot->StopMoving();
        return true;
    }

    bool OldKingdom(InstanceScript& instance)
    {
        if (instance.IsBossDone(1) && bot->GetMap()->IsHeroic() && !instance.IsBossDone(2) &&
            EasternStairs(bot))
            return true;

        if (instance.IsBossDone(1) && bot->GetMap()->IsHeroic() && !instance.IsBossDone(2) &&
            CaveStep(bot, instance.IsBossDone(4)))
            return true;

        if (instance.IsBossDone(2) && !instance.IsBossDone(3))
            return ClimbTempleRamp(bot, TempleRampEnd);

        if (!instance.IsBossDone(0) && WaitForPlagueWalker())
            return true;

        if (instance.GetBossState(0) != DONE || instance.GetBossState(1) == DONE)
            return false;

        // After a release Nadox is still dead, but the party must descend the entrance stairs again.
        auto* value = botAI->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide");
        auto const route = Route(bot);
        if (!value || value->RefGet().Step >= route.size() || route[value->RefGet().Step].Boss != Taldaram.Boss)
            return false;

        // The devices are saved separately from the prince. Read the saved flags after a wipe or handover.
        if (instance.GetPersistentData(1) != DONE)
            return Activate(FirstPrisonSphere);

        if (instance.GetPersistentData(0) != DONE)
            return Activate(SecondPrisonSphere);

        return false;
    }

    bool Gundrak(InstanceScript& instance)
    {
        // A tank can die as the last altar unlocks. Finish the entrance spiral
        // before asking the mesh for a path to a device or the bridge below.
        if (instance.GetBossState(3) == DONE || OnGundrakStairs(bot))
            return false;

        static std::array<Device, 3> const altars = {{{192518, {1775.29f, 679.68f, 129.24f}},
                                                      {192519, {1772.22f, 804.96f, 129.24f}},
                                                      {192520, {1693.51f, 743.60f, 142.79f}}}};
        bool allDefeated = true;
        for (uint32 i = 0; i < altars.size(); ++i)
        {
            if (instance.GetBossState(i) != DONE)
            {
                allDefeated = false;
                continue;
            }

            if (bot->GetExactDist(altars[i].Location) > 120.0f)
                continue;

            GameObject* altar = bot->FindNearestGameObject(altars[i].Entry, 125.0f, true);
            if (altar && altar->GetGoState() == GO_STATE_READY && !altar->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE))
            {
                // A path to the center of Moorabi's altar can strand the tank on top of the model.
                // Use the floor on the entrance side and let the session validate the click.
                if (i == 1 && !InReach(bot, altar))
                {
                    Approach({1772.6f, 807.4f, 129.2f}, 0.7f);
                    return true;
                }
                return Activate(altars[i]);
            }
        }

        if (bot->GetMap()->IsHeroic() && !instance.IsBossDone(4))
        {
            // The last dweller summons Eck underwater. Wait until he swims up and springs onto the platform.
            if (bot->GetExactDist(Eck.X, Eck.Y, Eck.Z) < 20.0f)
                if (Creature* eck = bot->FindNearestCreature(Eck.Boss, 75.0f))
                    return eck->HasReactState(REACT_PASSIVE);

            return false;
        }

        if (!allDefeated)
            return false;

        if (bot->GetPositionX() >= BridgeExit - 0.5f && bot->GetPositionZ() < 150.0f)
            return false;

        if (CrossBridge(bot, BridgeExit))
            return true;

        // Wait on the west bank until the altar scripts finish moving the statues and collision.
        if (bot->GetPositionX() < BridgeEntry - 2.0f || std::abs(bot->GetPositionY() - BridgeY) > 4.0f ||
            std::abs(bot->GetPositionZ() - 119.4f) > 3.0f)
            Approach({BridgeEntry, BridgeY, 119.40f}, 1.5f);

        return true;
    }

    bool Pinnacle(InstanceScript& instance)
    {
        if (instance.GetData(0) == NOT_STARTED)
        {
            // Svala remains transformed after an evade, so the original area trigger cannot restart her scene.
            if (bot->FindNearestCreature(Svala.Boss, 100.0f))
                return false;

            return EnterArea(5140);
        }

        if (instance.GetData(0) != DONE)
        {
            // The trigger is on the balcony, over 60 yards from the altar. Descend before the first sacrifice.
            Creature* svala = bot->FindNearestCreature(Svala.Boss, 100.0f);
            if (instance.GetData(0) != IN_PROGRESS || (svala && !svala->IsImmuneToPC()))
                return false;

            Approach({293.2f, -352.6f, 90.3f}, 5.0f);
            return true;
        }

        if (instance.GetData(3) != DONE && PinnacleDetour(bot, instance))
            return true;

        if (instance.GetData(1) == NOT_STARTED)
            return Activate({188593, {238.52f, -460.83f, 105.48f}});

        if (instance.GetData(1) == DONE && instance.GetData(2) == NOT_STARTED)
            return EnterArea(4991);

        // Between waves Skadi is still airborne. His spawn point is behind the group.
        // Keep progressing toward the launchers instead of walking back or failing the route.
        if (instance.GetData(2) == IN_PROGRESS)
        {
            Creature* grauf = bot->GetMap()->GetCreature(instance.GetGuidData(4));
            if (grauf && grauf->IsAlive())
            {
                if (bot->GetPositionX() < 474.0f)
                    Approach({std::min(476.0f, bot->GetPositionX() + 10.0f), -511.0f, 104.75f});
                return true;
            }
        }

        return false;
    }

private:
    PlayerbotAI* const botAI;
    Player* const bot;

    void Approach(Position const& point, float radius = 2.5f)
    {
        if (!bot->isMoving() && botAI->CanMove() && bot->GetExactDist(point) > radius)
            DungeonGuide::WalkStep(bot, point);
    }

    bool Activate(Device const& device)
    {
        GameObject* object = bot->FindNearestGameObject(device.Entry, 45.0f, true);
        if (!object)
            Approach(device.Location);
        else if (!InReach(bot, object))
            Approach(*object, 1.5f);
        else if (object->GetGoState() == GO_STATE_READY)
            UseObject(bot, object);

        return true;
    }

    bool EnterArea(uint32 id)
    {
        AreaTrigger const* trigger = sObjectMgr->GetAreaTrigger(id);
        if (!trigger || trigger->map != bot->GetMapId())
            return false;

        if (!bot->IsInAreaTriggerRadius(trigger))
            Approach({trigger->x, trigger->y, trigger->z});
        else
        {
            WorldPacket packet(CMSG_AREATRIGGER);
            packet << id;
            bot->GetSession()->HandleAreaTriggerOpcode(packet);
        }
        return true;
    }
};
}  // namespace

std::span<Landmark const> Route(Player* player)
{
    static constexpr auto nexus = NexusRoute(0);
    static constexpr auto alliance = NexusRoute(Kolurg);
    static constexpr auto horde = NexusRoute(Stoutbeard);
    // Take the near side of the landing. The path across its middle pulls two patrols and the swarmers together.
    static constexpr Landmark landing{526.0f, -1002.0f, 38.1f};
    static constexpr Landmark bend{544.5f, -996.7f, 38.1f};
    static constexpr Landmark ramp{551.0f, -944.3f, 38.3f};
    static constexpr Landmark bottom{568.0f, -907.5f, 22.7f};
    static constexpr Landmark kingdom[] = {landing, bend, ramp, bottom, Nadox, Taldaram, Jedoga, Volazj};
    static constexpr Landmark heroicKingdom[] = {landing,  bend,     ramp,   bottom, Nadox,
                                                 Taldaram, Amanitar, Jedoga, Volazj};
    static constexpr auto northGundrak = GundrakRoute<false>(true);
    static constexpr auto southGundrak = GundrakRoute<false>(false);
    static constexpr auto heroicNorth = GundrakRoute<true>(true);
    static constexpr auto heroicSouth = GundrakRoute<true>(false);
    // The post-Skadi spiral overlaps three floors. Keep queries on the observed
    // stairs rather than asking for a single path across the upper and lower halls.
    static constexpr Landmark pinnacle[] = {
        Svala, Gortok, Skadi, {478.7f, -495.3f, 104.7f}, {478.8f, -456.4f, 104.7f},
        {472.1f, -423.6f, 90.9f}, {490.5f, -438.2f, 79.9f}, {474.0f, -450.2f, 75.1f},
        {435.1f, -456.4f, 75.1f}, {403.6f, -430.6f, 75.1f}, {396.4f, -412.3f, 78.1f},
        {395.8f, -392.6f, 88.8f}, {395.2f, -373.2f, 99.3f}, {394.6f, -352.5f, 103.9f},
        {393.9f, -331.0f, 103.9f}, {392.3f, -305.8f, 103.9f}, Ymiron};
    switch (player->GetMapId())
    {
        case MAP_THE_NEXUS:
            if (!player->GetMap()->IsHeroic())
                return nexus;

            if (InstanceScript* instance = player->GetInstanceScript())
                return instance->GetTeamIdInInstance() == TEAM_ALLIANCE ? alliance : horde;

            return {};
        case MAP_AHN_KAHET_THE_OLD_KINGDOM:
            if (player->GetMap()->IsHeroic())
                return heroicKingdom;

            return kingdom;
        case MAP_GUNDRAK:
        {
            // Keep the entry side stable when the party crosses the center after the first boss.
            InstanceScript* instance = player->GetInstanceScript();
            bool north =
                instance && !instance->IsBossDone(1) && (instance->IsBossDone(0) || player->GetPositionY() < BridgeY);
            if (PlayerbotAI* ai = GET_PLAYERBOT_AI(player))
            {
                auto& state = ai->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide")->RefGet();
                bool const entrance = OnGundrakStairs(player) && player->GetPositionZ() > 170.0f;
                if (entrance)
                    north = player->GetPositionY() < BridgeY;
                if (entrance || state.RouteInstance != player->GetInstanceId() || !state.RouteVariant)
                {
                    state.RouteInstance = player->GetInstanceId();
                    state.RouteVariant = north ? 1 : 2;
                }
                north = state.RouteVariant == 1;
            }
            if (player->GetMap()->IsHeroic())
                return north ? heroicNorth : heroicSouth;

            return north ? northGundrak : southGundrak;
        }
        case MAP_UTGARDE_PINNACLE:
            return pinnacle;
        default:
            return {};
    }
}

bool Done(Player* player, uint32 bossEntry)
{
    InstanceScript* instance = player->GetInstanceScript();
    if (!instance)
        return false;

    // The four instances number their bosses independently of their visiting order.
    switch (bossEntry)
    {
        case Svala.Boss:
            return instance->GetData(0) == DONE;
        case Gortok.Boss:
            return instance->GetData(1) == DONE;
        case Skadi.Boss:
            return instance->GetData(2) == DONE;
        case Ymiron.Boss:
            return instance->GetData(3) == DONE;
        case 26731:
        case Nadox.Boss:
        case SladRan.Boss:
            return instance->GetBossState(0) == DONE;
        case 26763:
        case Taldaram.Boss:
        case Moorabi.Boss:
            return instance->GetBossState(1) == DONE;
        case 26794:
        case Jedoga.Boss:
        case Colossus.Boss:
            return instance->GetBossState(2) == DONE;
        case 26723:
        case Volazj.Boss:
        case GalDarah.Boss:
            return instance->GetBossState(3) == DONE;
        case Kolurg:
        case Stoutbeard:
        case Amanitar.Boss:
        case Eck.Boss:
            return instance->GetBossState(4) == DONE;
        default:
            return false;
    }
}

bool Update(PlayerbotAI* ai)
{
    Player* bot = ai ? ai->GetBot() : nullptr;
    if (!bot || !bot->IsInWorld() || !bot->IsAlive() || bot->IsBeingTeleported() || bot->IsInCombat() ||
        !bot->GetSession() || !bot->GetGroup())
        return false;

    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance)
        return false;

    switch (bot->GetMapId())
    {
        case MAP_THE_NEXUS:
            return KeyRoute(ai).Nexus(*instance);
        case MAP_AHN_KAHET_THE_OLD_KINGDOM:
            return KeyRoute(ai).OldKingdom(*instance);
        case MAP_GUNDRAK:
            return KeyRoute(ai).Gundrak(*instance);
        case MAP_UTGARDE_PINNACLE:
            return KeyRoute(ai).Pinnacle(*instance);
        default:
            return false;
    }
}

bool GroundedRendezvousStep(Player* player, Position const& goal)
{
    float const distance = std::min(4.0f, player->GetExactDist2d(goal));
    if (distance < 0.5f)
        return false;
    float const bearing = player->GetAngle(&goal);
    // Retrace the steep bank below the tunnel exit in short, checked steps.
    if (player->GetMapId() == MAP_PIT_OF_SARON && player->GetExactDist2d(1024.0f, 104.0f) < 14.0f &&
        player->GetPositionZ() > 631.0f && goal.GetPositionZ() < player->GetPositionZ())
    {
        float const stride = std::min(distance, 2.0f);
        return SurfaceStep(player, player->GetPositionX() + stride * std::cos(bearing),
                           player->GetPositionY() + stride * std::sin(bearing), 1.95f);
    }

    return SurfaceStep(player, player->GetPositionX() + distance * std::cos(bearing),
                       player->GetPositionY() + distance * std::sin(bearing), 1.8f);
}

// Search reachable ground before testing the goal. A visible point across a wall is not a route.
static bool SearchRally(Player* player, Position const& goal, Player const* anchor, bool recovering = false,
                        DungeonGuide::ProjectedSteps const* avoid = nullptr)
{
    float const initial = player->GetExactDist(goal);
    if (player->isMoving() || (!recovering && initial > 24.0f))
        return false;

    constexpr int width = 25;
    constexpr int count = width * width;
    constexpr int start = count / 2;
    std::array<int, count> parent;
    parent.fill(-1);
    std::array<int, count> queue;
    std::array<float, count> floor;
    queue[0] = start;
    parent[start] = start;
    floor[start] = player->GetPositionZ();
    int size = 1;
    Map* map = player->GetMap();
    uint32 const phase = player->GetPhaseMask();
    float const height = player->GetCollisionHeight();
    auto x = [player](int index) { return player->GetPositionX() + (index % width - width / 2); };
    auto y = [player](int index) { return player->GetPositionY() + (index / width - width / 2); };
    float const range = anchor ? 18.0f : 2.0f;
    float const sightHeight = anchor ? anchor->GetCollisionHeight() : height;
    for (int head = 0; head < size; ++head)
    {
        int const from = queue[head];
        float const remaining = goal.GetExactDist(x(from), y(from), floor[from]);
        bool const advance = recovering && initial > 24.0f && remaining + 6.0f < initial;
        if (from != start &&
            (advance || (remaining < range && (!anchor || std::abs(floor[from] - goal.GetPositionZ()) < 4.0f) &&
                         map->isInLineOfSight(x(from), y(from), floor[from] + height, goal.GetPositionX(),
                                              goal.GetPositionY(), goal.GetPositionZ() + sightHeight, phase,
                                              LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing))))
        {
            Movement::PointsArray path;
            for (int i = from; i != start; i = parent[i])
                path.emplace_back(x(i), y(i), floor[i]);
            path.emplace_back(x(start), y(start), floor[start]);
            std::reverse(path.begin(), path.end());
            // Recheck the next turn from the new floor before committing to a longer detour.
            if (recovering && path.size() > 9)
                path.resize(9);
            if (avoid && avoid->Rejected({path.back().x, path.back().y, path.back().z}))
                return false;
            if (path.size() < 3)
                return SurfaceStep(player, x(from), y(from), 1.8f);

            player->GetMotionMaster()->MoveSplinePath(&path, FORCED_MOVEMENT_RUN);
            return true;
        }

        for (int delta : {1, -1, width, -width})
        {
            int const next = from + delta;
            if (next < 0 || next >= count || parent[next] != -1 || std::abs(next % width - from % width) > 1)
                continue;

            float const z = map->GetHeight(phase, x(next), y(next), floor[from] + 2.0f, true, 4.0f);
            if (!std::isfinite(z) || std::abs(z - floor[from]) > 1.8f ||
                map->IsInWater(phase, x(next), y(next), z, height))
                continue;

            auto clear = [&](float lift)
            {
                return map->isInLineOfSight(x(from), y(from), floor[from] + lift, x(next), y(next), z + lift, phase,
                                            LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing);
            };
            if (!clear(1.5f) || !clear(height))
                continue;

            if (recovering &&
                (!clear(0.6f) || !map->isInLineOfSight(x(next), y(next), z + 0.2f, x(next), y(next), z + height, phase,
                                                       LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing)))
                continue;

            parent[next] = from;
            floor[next] = z;
            queue[size++] = next;
        }
    }
    return false;
}

bool WalkRallyDetour(Player* player, Position const& goal)
{
    return (player->GetMapId() == MAP_PIT_OF_SARON || player->GetMapId() == MAP_HALLS_OF_LIGHTNING) &&
           SearchRally(player, goal, nullptr);
}

bool WalkIntoSight(Player* player, Player* anchor)
{
    return player->IsInMap(anchor) && SearchRally(player, anchor->GetPosition(), anchor);
}

bool WalkSharedStep(Player* player, Position const& goal)
{
    return !player->isMoving() && player->GetExactDist2d(goal) > 1.0f &&
           SurfaceStep(player, goal.GetPositionX(), goal.GetPositionY(), 1.0f, &goal);
}

bool WalkRecoveryStep(Player* player, Position const& goal, Player const* anchor,
                      DungeonGuide::ProjectedSteps const* avoid)
{
    return (!anchor || player->IsInMap(anchor)) && SearchRally(player, goal, anchor, true, avoid);
}

// Several individually valid rises can climb the rock above the intended shore.
// Allow one step above the goal, or a level traverse when already higher.
static constexpr float BankCeiling(float start, float goal, float rise) { return std::max(start, goal + rise); }

static_assert(BankCeiling(125.1f, 126.4f, 1.8f) < 131.8f);
static_assert(BankCeiling(125.1f, 126.4f, 1.8f) >= 127.7f);
static_assert(BankCeiling(131.8f, 126.4f, 1.8f) == 131.8f);
static_assert(BankCeiling(125.1f, 142.9f, 1.8f) >= 131.8f);

bool WalkGundrakBank(Player* player, Position const& goal)
{
    if (player->GetMapId() != MAP_GUNDRAK || player->GetPositionX() < 1600.0f ||
        player->GetPositionX() > 1710.0f || player->GetPositionY() < 610.0f ||
        player->GetPositionY() > 710.0f || player->GetPositionZ() < 120.0f ||
        player->GetPositionZ() > 146.0f || goal.GetPositionY() > 675.0f ||
        std::abs(goal.GetPositionZ() - player->GetPositionZ()) > 25.0f)
        return false;

    // The reverse mesh path crosses the edge of the bank. Check each step against the visible floor.
    constexpr float rise = 1.8f;
    float const ceiling = BankCeiling(player->GetPositionZ(), goal.GetPositionZ(), rise);
    float const bearing = player->GetAngle(&goal);
    float const distance = std::min(4.0f, player->GetExactDist2d(goal));
    if (distance < 0.5f)
        return false;

    for (float offset : {0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 1.4f, -1.4f})
        if (SurfaceStep(player, player->GetPositionX() + distance * std::cos(bearing + offset),
                        player->GetPositionY() + distance * std::sin(bearing + offset), rise, nullptr, ceiling))
            return true;

    // Allow the normal checked path when every surface probe fails at the bank.
    return false;
}

bool WalkPitBend(Player* player, Position const& goal)
{
    if (player->GetMapId() != MAP_PIT_OF_SARON || player->GetPositionX() < 838.0f ||
        player->GetPositionX() > 870.0f || player->GetPositionY() < 50.0f ||
        player->GetPositionY() > 82.0f || player->GetPositionZ() < 510.0f ||
        player->GetPositionZ() > 526.0f || player->IsInCombat())
        return false;

    float const distance = std::min(4.0f, player->GetExactDist2d(goal));
    if (distance < 0.5f)
        return false;
    Position const bend(862.0f, 58.0f, 517.9f);
    Position const& step = player->GetPositionY() > 58.0f && goal.GetPositionY() < 59.0f &&
                                   player->GetExactDist2d(bend) > 1.0f &&
                                   !player->IsWithinLOS(goal.GetPositionX(), goal.GetPositionY(),
                                                        goal.GetPositionZ() + 1.5f)
                               ? bend : goal;
    float const bearing = player->GetAngle(&step);
    float const stride = std::min(distance, player->GetExactDist2d(step));
    for (float offset : {0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 1.4f, -1.4f})
        if (SurfaceStep(player, player->GetPositionX() + stride * std::cos(bearing + offset),
                        player->GetPositionY() + stride * std::sin(bearing + offset), 1.8f))
            return true;

    return false;
}

bool DescendGarfrostBank(Player* player, Position const& goal)
{
    if (player->GetMapId() != MAP_PIT_OF_SARON || player->IsInCombat() ||
        player->GetPositionX() < 650.0f || player->GetPositionX() > 740.0f ||
        player->GetPositionY() < -280.0f || player->GetPositionY() > -180.0f ||
        player->GetPositionZ() < 535.0f || player->GetPositionZ() > 580.0f ||
        goal.GetPositionZ() > 535.0f || !Done(player, 36494))
        return false;

    // A combat retreat can finish on the western bank, beyond the mesh search.
    // Sample each yard down the actual slope rather than projecting to the arena.
    float const bearing = player->GetAngle(&goal);
    for (float offset : {0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 1.4f, -1.4f})
        if (SurfaceStep(player, player->GetPositionX() + 4.0f * std::cos(bearing + offset),
                        player->GetPositionY() + 4.0f * std::sin(bearing + offset), 1.8f))
            return true;
    return false;
}

bool UnsafePoint(PlayerbotAI* ai, uint32 map, float x, float y, float z)
{
    if (map != MAP_PIT_OF_SARON && map != MAP_HALLS_OF_LIGHTNING && map != MAP_TRIAL_OF_THE_CHAMPION)
        return false;

    Player* bot = ai->GetBot();
    return bot->GetMapId() == map && !bot->GetVehicle() && !bot->GetTransport() &&
           LeavesRoute(map, {bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()}, {x, y, z}) &&
           (map == MAP_TRIAL_OF_THE_CHAMPION ? bot->IsInCombat() && !IsSelfBot(bot) && !ai->HasGameClientMaster()
                                             : DungeonGuide::HasActiveParty(ai));
}

static bool FinishLanding(Player* player)
{
    MovementInfo landing = player->m_movementInfo;
    landing.pos.Relocate(player->GetPosition());
    player->HandleFall(landing);
    player->RemoveAurasWithInterruptFlags(AURA_INTERRUPT_FLAG_LANDING);
    player->RemoveUnitMovementFlag(MOVEMENTFLAG_FALLING | MOVEMENTFLAG_FALLING_FAR);
    player->m_movementInfo.SetFallTime(0);
    player->SetFallInformation(0, player->GetPositionZ());
    return true;
}

static bool AboveKnownFloor(Player* player, float platform, float maxGap)
{
    float const x = player->GetPositionX(), y = player->GetPositionY(), z = player->GetPositionZ();
    if (z < platform + 1.25f || z > platform + maxGap + 0.5f)
        return false;

    float const support = player->GetMap()->GetHeight(player->GetPhaseMask(), x, y, z + 0.5f, true, maxGap + 1.0f);
    float const landing = player->GetMapHeight(x, y, z, true, MAX_FALL_DISTANCE);
    return DungeonGuide::AbovePlatform(z, platform, support, landing, maxGap) &&
           player->GetMap()->isInLineOfSight(x, y, landing + 0.2f, x, y, z + player->GetCollisionHeight(),
                                             player->GetPhaseMask(), LINEOFSIGHT_ALL_CHECKS,
                                             VMAP::ModelIgnoreFlags::Nothing);
}

constexpr uint32 UtgardeKeep = 574;

static bool AboveEncounterFloor(Player* player)
{
    if (player->isMoving() || player->IsNonMeleeSpellCast(false) ||
        player->GetMotionMaster()->GetCurrentMovementGeneratorType() != IDLE_MOTION_TYPE)
        return false;

    // A second launch in the dragon pens can interrupt the descent above the lower floor.
    if (player->GetMapId() == UtgardeKeep)
        return player->GetExactDist2d(349.6f, 175.3f) < 16.0f && AboveKnownFloor(player, 30.8f, 10.0f);

    // The sphere itself is suspended above the walkable surface.
    for (Device const* sphere : {&FirstPrisonSphere, &SecondPrisonSphere})
        if (player->GetExactDist2d(sphere->Location) <= 7.0f &&
            AboveKnownFloor(player, sphere->Location.GetPositionZ(), 4.0f))
            return true;
    return false;
}

bool RecoverLanding(Player* player, DungeonGuide::LandingCheck& check, DungeonGuide::LaunchArea const& gravity)
{
    if (!player || !player->IsInWorld() || !player->GetSession() || !player->GetSession()->IsHeadless() ||
        !player->GetMap()->IsNonRaidDungeon() || player->IsBeingTeleported() || !player->IsAlive() ||
        player->IsInCombat() || IsRealPlayer(player) || IsSelfBot(player) || player->GetVehicle() ||
        player->GetTransport() || player->IsFlying() || player->IsGravityDisabled() || player->IsHovering() ||
        player->IsInWater() || player->IsCrowdControlled() || player->IsRooted() ||
        player->HasUnitState(UNIT_STATE_IN_FLIGHT) || !player->movespline->Finalized())
    {
        check = {};
        return false;
    }

    float const z = player->GetPositionZ();
    if ((player->GetMapId() == MAP_AHN_KAHET_THE_OLD_KINGDOM || player->GetMapId() == UtgardeKeep) &&
        !player->Unit::IsFalling())
    {
        if (!check.Observe(getMSTime(), player->GetInstanceId(), player->movespline->GetId(),
                           {player->GetPositionX(), player->GetPositionY(), z}, AboveEncounterFloor(player)))
            return false;

        player->GetMotionMaster()->MoveFall();
        return !player->movespline->Finalized();
    }

    if (player->Unit::IsFalling() && player->GetMotionMaster()->GetCurrentMovementGeneratorType() == IDLE_MOTION_TYPE &&
        !player->IsNonMeleeSpellCast(false) && !OnGundrakBridge(player))
    {
        float const x = player->GetPositionX(), y = player->GetPositionY();
        float const support = player->GetMap()->GetHeight(player->GetPhaseMask(), x, y, z + 0.5f, true, 2.0f);
        bool const grounded = std::abs(z - support) < 0.3f &&
                              player->GetMap()->isInLineOfSight(x, y, z + 0.2f, x, y, z + player->GetCollisionHeight(),
                                                                player->GetPhaseMask(), LINEOFSIGHT_ALL_CHECKS,
                                                                VMAP::ModelIgnoreFlags::Nothing);
        if (check.Observe(getMSTime(), player->GetInstanceId(), player->movespline->GetId(), {x, y, z}, grounded))
            return FinishLanding(player);
    }
    else
        check = {};

    // Only known encounter surfaces can trigger a new descent from above the ground.
    if (player->GetMapId() != MAP_THE_NEXUS && player->GetMapId() != MAP_AZJOL_NERUB &&
        player->GetMapId() != MAP_PIT_OF_SARON && player->GetMapId() != 602)
        return false;

    bool const ramp = player->GetMapId() == MAP_AZJOL_NERUB;
    bool const forge = player->GetMapId() == MAP_PIT_OF_SARON;
    bool const lightning = player->GetMapId() == 602;
    // Crystal Spikes can leave a headless caster suspended after Ormorok dies.
    bool const spikes = player->GetMapId() == MAP_THE_NEXUS &&
                        player->GetExactDist2d(264.96f, -225.42f) < 30.0f && Done(player, 26794);
    if (lightning)
    {
        if (player->GetExactDist2d(1047.0f, 26.0f) > 28.0f || !Done(player, 28546))
            return false;
    }
    else if (forge)
    {
        if (z < 520.0f || z > 580.0f || player->GetExactDist2d(712.0f, -215.0f) > 80.0f ||
            !Done(player, 36494))
            return false;
    }
    else if (ramp)
    {
        // The crusher pack can launch a player before Hadronox has climbed the tunnel.
        if (z < 730.0f || z > 753.0f || (player->GetExactDist2d(525.0f, 527.8f) > 40.0f &&
            player->GetExactDist2d(550.0f, 564.0f) > 10.0f) ||
            !player->GetInstanceScript() || !player->GetInstanceScript()->IsBossDone(0) ||
            player->GetInstanceScript()->IsBossDone(2))
            return false;
    }
    else if (!spikes)
    {
        if (!Done(player, 26731))
            return false;
        if (player->GetExactDist2d(494.73f, 89.13f) > 40.0f &&
            !gravity.Contains(getMSTime(), player->GetInstanceId(),
                              {player->GetPositionX(), player->GetPositionY(), z}))
            return false;
    }

    float const floor = (forge || lightning)
        ? player->GetMap()->GetHeight(player->GetPhaseMask(), player->GetPositionX(), player->GetPositionY(),
                                      z + 2.0f, true, 50.0f)
        : player->GetMapHeight(player->GetPositionX(), player->GetPositionY(), z, true, 20.0f);
    if (!std::isfinite(floor) || (forge ? floor < 520.0f || floor > 535.0f :
                                 lightning ? floor < 50.0f || floor > 62.0f :
                                 spikes ? floor < -11.0f || floor > -7.0f :
                                 ramp ? floor < 730.0f || floor > 745.0f : std::abs(floor + 16.04f) > 2.0f))
        return false;

    // Complete only a finished falling spline on the floor. Keep the normal damage calculation.
    if (player->HasUnitMovementFlag(MOVEMENTFLAG_FALLING) && player->movespline->isFalling() &&
        std::abs(z - floor) < 0.5f)
        return FinishLanding(player);

    if (player->isMoving() || player->Unit::IsFalling() || player->IsNonMeleeSpellCast(false) || z - floor < 3.0f ||
        z - floor > (forge ? 45.0f : 18.0f) ||
        !player->IsWithinLOS(player->GetPositionX(), player->GetPositionY(), floor + 1.0f))
        return false;

    player->GetMotionMaster()->MoveFall();
    return true;
}

bool RejoinPinnacle(PlayerbotAI* ai, Player* tank)
{
    Player* bot = ai ? ai->GetBot() : nullptr;
    if (!bot || !tank || bot == tank || bot->GetMapId() != MAP_UTGARDE_PINNACLE || !bot->IsInMap(tank) ||
        !bot->GetGroup() || bot->GetGroup() != tank->GetGroup() || !ai->CanMove() || bot->GetExactDist(tank) < 40.0f)
        return false;

    InstanceScript* instance = bot->GetInstanceScript();
    // The entrance hall and Svala's altar overlap in Y. A patrol can separate the group
    // before the tank has left the entrance. Never send a straggler ahead to the altar.
    if (!instance || instance->GetData(3) == DONE ||
        (instance->GetData(0) != DONE && (tank->GetPositionX() > 420.0f || tank->GetPositionY() > -305.0f)))
        return false;

    // A survivor can be halfway up Svala's stairs when the tank returns from a wipe.
    // Retrace the entrance corridor until the tank is close enough for normal following.
    if (tank->GetExactDist(584.1f, -328.0f, 110.1f) < 32.0f && bot->GetPositionY() > -470.0f)
    {
        if (bot->GetPositionX() < 318.0f)
            return DungeonGuide::WalkStep(bot, {327.7f, -246.0f, 105.0f});
        if (bot->GetPositionX() < 460.0f)
            return DungeonGuide::WalkStep(bot, {467.4f, -256.9f, 104.9f});
        return false;
    }

    if (PinnacleDetour(bot, *instance))
        return true;
    if (!tank->IsAlive() && instance->GetData(1) == DONE && instance->GetData(2) != DONE &&
        tank->GetPositionY() < -495.0f && bot->GetPositionY() > -488.0f && bot->GetPositionX() < 345.0f)
    {
        if (bot->GetPositionY() > -340.0f)
            return DungeonGuide::WalkStep(bot, {Svala.X, Svala.Y, Svala.Z});
        if (bot->GetPositionY() > -440.0f)
            return DungeonGuide::WalkStep(bot, {254.0f, -448.0f, 104.6f});
        return DungeonGuide::WalkStep(bot, {Skadi.X, Skadi.Y, Skadi.Z});
    }
    return false;
}

bool OnGundrakStairs(Player* player)
{
    return player->GetMapId() == MAP_GUNDRAK &&
           OnSpiral(player->GetPositionX(), player->GetPositionY(), player->GetPositionZ());
}

bool OnGundrakBridge(Player* player) { return player && player->GetMapId() == MAP_GUNDRAK && OnBridge(player); }

// Starfall keeps selecting targets as the caster moves off the deck. Include both approaches,
// but leave the altar wings and the final room available for ordinary area damage.
constexpr bool NearDeck(float x, float y, float z)
{
    return x > BridgeEntry - 36.0f && x < BridgeExit + 40.0f && y > BridgeY - 15.0f && y < BridgeY + 15.0f &&
           z > 116.0f && z < 135.0f;
}

static_assert(NearDeck(1778.4f, 743.6f, 119.1f) && NearDeck(1831.0f, 743.6f, 126.7f));
static_assert(!NearDeck(1775.3f, 679.7f, 129.2f) && !NearDeck(1856.9f, 744.7f, 136.1f));

bool NearGundrakDeck(Player const* player)
{
    return player && player->GetMapId() == MAP_GUNDRAK &&
           NearDeck(player->GetPositionX(), player->GetPositionY(), player->GetPositionZ());
}

bool WalkBridgeDeck(Player* player, float targetX)
{
    if (!OnGundrakBridge(player) || !BridgeOpen(player) || player->IsRooted() || player->IsFalling())
        return false;

    float const x = player->GetPositionX();
    float const end = std::clamp(targetX, BridgeEntry, BridgeExit);
    return SurfaceStep(player, std::clamp(end, x - 6.0f, x + 6.0f), BridgeY);
}

// Combat with a submerged Frenzy can persist at the end of the movable deck.
// Continue up the east approach, stopping short of the next patrol.
constexpr bool EastBank(float x, float y, float z)
{
    return x >= BridgeExit - 10.0f && x < 1831.0f && y > BridgeY - 6.0f && y < BridgeY + 6.0f && z > 117.0f &&
           z < 129.0f;
}

static_assert(EastBank(1796.6f, 748.1f, 119.1f));
static_assert(EastBank(1800.0f, 743.6f, 119.2f));
static_assert(!EastBank(1800.0f, 743.6f, 107.6f));
static_assert(!EastBank(1840.0f, 743.6f, 133.0f));

bool LeaveBridgeDeck(Player* player, Player* tank)
{
    float const x = player->GetPositionX();
    if (player->GetMapId() != MAP_GUNDRAK ||
        (!OnBridge(player) && !EastBank(x, player->GetPositionY(), player->GetPositionZ())) || !BridgeOpen(player) ||
        player->IsRooted() || player->IsFalling())
        return false;

    float const limit = player == tank ? 1831.0f : std::min(1831.0f, tank->GetPositionX() + 3.0f);
    if (x >= limit - 0.5f)
        return false;
    return SurfaceStep(player, std::min(x + 6.0f, limit), BridgeY);
}

bool DescendClearedStairs(Player* bot)
{
    if (bot->GetMapId() != MAP_AHN_KAHET_THE_OLD_KINGDOM || !Done(bot, Nadox.Boss) || !Done(bot, Taldaram.Boss) ||
        bot->GetPositionZ() <= 16.0f)
        return false;
    if (EasternStairs(bot))
        return true;
    if (bot->GetPositionX() < 320.0f || bot->GetPositionX() > 575.0f || bot->GetPositionY() < -1125.0f ||
        bot->GetPositionY() > -905.0f)
        return false;

    auto const route = Route(bot);
    if (route.size() < 4)
        return false;
    uint32 const step = EntranceStair(bot, route);
    if (step == 4)
        return false;
    Landmark const& goal = route[step];
    return DungeonGuide::WalkStep(bot, {goal.X, goal.Y, goal.Z});
}

bool FollowBridge(PlayerbotAI* ai, Player* tank)
{
    Player* bot = ai ? ai->GetBot() : nullptr;
    if (!bot || !tank || !bot->IsInMap(tank) || !bot->GetGroup() || bot->GetGroup() != tank->GetGroup() ||
        bot->IsInCombat() || !ai->CanMove())
        return false;

    if (bot->GetMapId() == MAP_AHN_KAHET_THE_OLD_KINGDOM)
        return (bot->GetMap()->IsHeroic() && tank->GetPositionX() < bot->GetPositionX() - 3.0f &&
                tank->GetPositionZ() < bot->GetPositionZ() && CaveStep(bot, false)) ||
               (bot->GetMap()->IsHeroic() && tank->GetPositionX() > bot->GetPositionX() + 3.0f &&
                tank->GetPositionZ() > bot->GetPositionZ() && Done(bot, Amanitar.Boss) && CaveStep(bot, true)) ||
               RejoinOldKingdom(ai, tank) ||
               (Done(bot, Jedoga.Boss) && !Done(bot, Volazj.Boss) && ClimbTempleRamp(bot, tank->GetPositionY()));

    // A release at the colossus can return followers to the top of the southern spiral.
    // Reuse the cleared entrance steps before aiming across the instance at the surviving tank.
    if (bot->GetMapId() == MAP_GUNDRAK && tank->GetPositionX() < 1730.0f && tank->GetPositionZ() < 151.0f &&
        bot->GetPositionX() > 1780.0f && bot->GetPositionY() > 815.0f && bot->GetPositionY() < 875.0f &&
        bot->GetPositionZ() > 126.0f && bot->GetPositionZ() < 180.0f && Done(bot, Moorabi.Boss) &&
        DungeonGuide::HasActiveParty(ai))
    {
        static constexpr auto approach = GundrakRoute<false>(false);
        float const z = bot->GetPositionZ();
        size_t index = 5;
        if (bot->GetPositionX() > 1870.0f && bot->GetPositionY() < 847.0f)
            index = 0;
        else if (z > 165.0f)
            index = 1;
        else if (z > 155.0f)
            index = 2;
        else if (z > 148.0f)
            index = 3;
        else if (z > 132.0f)
            index = 4;
        Landmark const& next = approach[index];
        return DungeonGuide::WalkStep(bot, {next.X, next.Y, next.Z});
    }

    if (bot->GetMapId() != MAP_GUNDRAK || tank->GetPositionX() < BridgeEntry || !Done(bot, SladRan.Boss) ||
        !Done(bot, Moorabi.Boss) || !Done(bot, Colossus.Boss))
        return false;

    // Catch up via the west bank before targeting a leader already over the water.
    if (bot->GetPositionX() < BridgeEntry - 2.0f && bot->GetExactDist(BridgeEntry, BridgeY, 119.4f) < 45.0f)
        return DungeonGuide::WalkStep(bot, {BridgeEntry, BridgeY, 119.4f});

    if (!OnBridge(bot))
        return false;

    // Hold on the deck if a sample fails or the tank is waiting for the party.
    CrossBridge(bot, tank->GetPositionX());
    return true;
}

bool UseObject(Player* player, GameObject* object)
{
    if (!player || !object || !player->GetSession() || !player->CanUseGameObjectNow() || !object->isSpawned() ||
        !InReach(player, object) || !object->CanBeUsedDirectlyBy(player))
        return false;

    WorldPacket use(CMSG_GAMEOBJ_USE);
    use << object->GetGUID();
    player->GetSession()->HandleGameObjectUseOpcode(use);
    return true;
}
}  // namespace DungeonKeys
