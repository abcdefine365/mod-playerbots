/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_DEPTHS_H
#define PLAYERBOTS_DUNGEON_DEPTHS_H

#include <span>

#include "DungeonNav.h"
#include "DungeonRoute.h"
#include "InstanceScript.h"
#include "Map.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Timer.h"

namespace DungeonDepths
{
inline constexpr Landmark WestApproach = {1317.6f, 108.5f, 40.3f};
inline constexpr Landmark WestTurn = {1280.5f, 95.7f, 33.6f};
inline constexpr Landmark PatrolBridge = {1264.8f, 32.0f, 33.6f};
inline constexpr Landmark BridgeExit = {1262.0f, -26.9f, 33.5f};

inline bool RejoinBridge(Player* bot, Player* tank)
{
    if (!bot || !tank || bot == tank || bot->GetMapId() != 602 || !bot->IsInMap(tank) || !bot->GetGroup() ||
        bot->GetGroup() != tank->GetGroup() || bot->IsInCombat() || bot->GetVehicle() ||
        bot->GetExactDist(tank) < 50.0f)
        return false;

    // The shortest path back from the portal crosses an uncleared patrol on the east bridge.
    // Reuse the west crossing only after the group has cleared it and continued to the forge.
    constexpr float arrival = 6.0f;
    float const x = bot->GetPositionX();
    float const y = bot->GetPositionY();
    if (x < 1230.0f || x > 1380.0f || y <= BridgeExit.Y + arrival || (y < 125.0f && bot->GetPositionZ() > 47.0f))
        return false;

    InstanceScript* instance = bot->GetInstanceScript();
    constexpr uint32 bjarngrim = 0;
    constexpr uint32 volkhan = 3;
    if (!instance || instance->GetBossState(bjarngrim) != DONE ||
        (tank->GetPositionY() > BridgeExit.Y && instance->GetBossState(volkhan) != DONE))
        return false;

    Landmark goal = BridgeExit;
    if (y > WestApproach.Y + arrival)
        goal = WestApproach;
    else if (x > WestTurn.X + arrival && y > PatrolBridge.Y)
        goal = WestTurn;
    else if (y > PatrolBridge.Y + arrival)
        goal = PatrolBridge;
    return DungeonGuide::WalkStep(bot, Position(goal.X, goal.Y, goal.Z));
}

inline bool PullAtRange(PlayerbotAI* ai, Unit* target)
{
    Player* tank = ai ? ai->GetBot() : nullptr;
    if (!tank || !target || !tank->GetMap()->IsHeroic() || tank->IsInCombat())
        return false;

    // Pull one formation back to the entrance side instead of charging between adjacent packs.
    bool const ghouls = tank->GetMapId() == 600 && tank->GetPositionX() >= -355.0f && tank->GetPositionX() <= -295.0f &&
                        tank->GetPositionY() <= -620.0f && tank->GetPositionY() >= -655.0f &&
                        tank->GetPositionZ() <= 15.0f && target->EntryEquals(26621, 26624, 26635, 26636, 27871);
    bool const watchers = tank->GetMapId() == 601 && tank->GetPositionY() >= 680.0f && tank->GetPositionY() <= 706.0f &&
                          tank->GetPositionZ() > 770.0f && target->GetPositionY() < 675.0f &&
                          target->EntryEquals(28729, 28730, 28731, 28732, 28733, 28734);
    if ((!ghouls && !watchers) || !target->IsInMap(tank) || !target->IsAlive() || target->IsInCombat() ||
        !tank->IsValidAttackTarget(target) || target->HasBreakableByDamageCrowdControlAura() ||
        tank->GetDistance(target) < 8.0f || !tank->IsWithinLOSInMap(target))
        return false;

    auto cast = [ai, target](char const* spell)
    { return ai->CanCastSpell(spell, target) && ai->CastSpell(spell, target); };
    switch (tank->getClass())
    {
        case CLASS_WARRIOR:
            return cast("heroic throw") || cast("taunt");
        case CLASS_PALADIN:
            return cast("hand of reckoning");
        case CLASS_DEATH_KNIGHT:
            return cast("death grip") || cast("dark command") || cast("icy touch");
        case CLASS_DRUID:
            return cast("faerie fire (feral)") || cast("growl");
        default:
            return false;
    }
}

inline bool WaitForPatrol(Player* tank, Landmark const& point, uint32& wait)
{
    constexpr uint32 bjarngrim = 28586;
    constexpr uint32 patrolCycleMs = 240000;
    if (point.Boss != bjarngrim || !tank || tank->GetMapId() != 602 ||
        tank->GetExactDist(PatrolBridge.X, PatrolBridge.Y, PatrolBridge.Z) > 18.0f)
        return false;

    // Intercept the general and his two lieutenants on the bridge before pulling the corner pack.
    // His seven waypoints include four ten-second stops. Give him at most one patrol circuit.
    uint32 const now = getMSTime();
    if (!wait)
        wait = now;
    if (getMSTimeDiff(wait, now) >= patrolCycleMs || tank->FindNearestCreature(bjarngrim, 18.0f, true))
        return false;

    if (tank->isMoving())
        tank->StopMoving();
    return true;
}

// Boss entries follow the world spawns. Intermediate positions follow connected polygons in the local map tiles.
inline std::span<Landmark const> Route(uint32 mapId)
{
    static constexpr Landmark hallsOfLightning[] = {
        {1332.1f, 179.5f, 53.7f},
        {1331.9f, 138.7f, 48.0f},
        WestApproach,
        WestTurn,
        {1264.8f, 53.3f, 33.6f},
        PatrolBridge,
        {BridgeExit.X, BridgeExit.Y, BridgeExit.Z, 28586},
        // Bjarngrim patrols. Clear the Stormforged pack at the corner even after an early kill.
        BridgeExit,
        {1280.7f, -31.1f, 33.5f},
        // The forge has two floors. Cross the lower hall and climb the far ramp to Volkhan.
        {1309.5f, -28.5f, 39.1f},
        {1320.5f, -33.4f, 40.2f},
        {1332.0f, -55.2f, 37.2f},
        {1332.1f, -88.2f, 25.5f},
        {1338.1f, -126.2f, 23.4f},
        {1332.9f, -197.1f, 23.4f},
        {1332.9f, -232.1f, 38.0f},
        {1354.1f, -201.6f, 51.8f},
        {1355.4f, -162.8f, 52.2f},
        {1332.4f, -102.1f, 56.8f, 28587},
        // Passage doors use boss state 3 for Volkhan and 1 for Ionar.
        {1311.5f, -126.8f, 56.1f},
        {1292.1f, -161.3f, 52.2f},
        {1207.9f, -160.5f, 52.4f},
        {1182.0f, -182.6f, 52.5f},
        {1187.2f, -218.5f, 52.6f},
        {1167.7f, -246.5f, 52.4f},
        {1131.0f, -262.1f, 58.6f},
        {1082.0f, -261.8f, 61.3f, 28546},
        {1065.6f, -226.6f, 61.3f},
        {1055.8f, -193.7f, 60.9f},
        {1056.0f, -140.1f, 60.8f},
        {1056.8f, -97.7f, 58.7f},
        {1058.7f, -22.3f, 61.3f},
        {1033.3f, 5.7f, 61.3f},
        {1067.7f, 32.0f, 53.6f},
        {1096.9f, 9.2f, 53.6f},
        {1139.5f, 30.6f, 59.5f},
        {1186.5f, 33.8f, 60.8f, 28923},
    };

    static constexpr Landmark forgeOfSouls[] = {
        {4913.9f, 2210.8f, 638.9f},
        {4947.6f, 2231.7f, 639.0f},
        {4992.8f, 2220.4f, 639.1f},
        {5003.1f, 2185.8f, 639.1f},
        {5025.7f, 2159.1f, 641.3f},
        {5088.5f, 2124.4f, 652.4f},
        {5162.6f, 2145.1f, 652.7f},
        {5197.8f, 2160.7f, 652.7f},
        {5201.4f, 2200.9f, 655.8f},
        {5194.8f, 2243.6f, 662.2f},
        {5148.9f, 2294.9f, 665.5f},
        {5125.5f, 2322.9f, 668.0f},
        {5157.5f, 2357.7f, 668.2f},
        {5196.8f, 2349.8f, 668.2f},
        {5234.3f, 2409.8f, 671.9f},
        {5258.0f, 2445.8f, 675.1f},
        {5258.9f, 2481.8f, 678.0f},
        // Cover both halves of the Watchmen patrol before turning onto Bronjahm's ramp.
        {5248.0f, 2501.7f, 678.0f},
        {5248.9f, 2519.1f, 678.0f},
        {5248.0f, 2501.7f, 678.0f},
        {5297.3f, 2506.5f, 686.2f, 36497},
        {5341.9f, 2512.7f, 678.3f},
        {5344.6f, 2470.8f, 685.6f},
        {5407.8f, 2442.7f, 697.8f},
        {5438.4f, 2476.3f, 706.0f},
        {5472.5f, 2490.9f, 706.0f},
        {5539.8f, 2458.0f, 706.0f},
        {5563.1f, 2428.2f, 706.0f},
        {5603.7f, 2429.4f, 706.0f},
        {5632.8f, 2452.7f, 706.1f},
        {5661.8f, 2507.4f, 708.9f, 36502},
    };

    static constexpr Landmark azjolNerub[] = {
        {423.6f, 764.4f, 826.2f},
        {466.9f, 746.8f, 820.8f},
        {521.5f, 739.8f, 796.7f},
        {540.4f, 741.6f, 786.8f},
        {546.4f, 715.0f, 777.2f},
        // Approach Silthik from the entrance side before crossing the other two formations.
        {544.0f, 693.3f, 775.6f},
        {546.0f, 679.9f, 774.6f},
        {522.7f, 672.0f, 776.1f},
        {529.6f, 646.2f, 777.4f, 28684},
        {524.6f, 597.1f, 777.4f},
        {530.3f, 541.7f, 767.5f},
        {529.8f, 516.1f, 755.8f},
        // Pull the first crusher (28922). Wait here for Hadronox to climb after all three packs.
        {529.7f, 547.1f, 731.9f},
        {530.4f, 560.0f, 733.2f, 28921},
        {571.5f, 577.0f, 727.6f},
        {606.8f, 564.6f, 720.4f},
        {608.3f, 536.1f, 708.7f},
        {598.9f, 516.4f, 697.4f},
        {567.9f, 516.3f, 697.3f},
        {532.8f, 535.2f, 681.1f},
        {520.5f, 572.9f, 669.2f},
        {502.9f, 554.8f, 661.8f},
        {505.7f, 541.9f, 655.3f},
        {522.5f, 544.1f, 648.9f},
        // Separate navigation meshes. The party must descend into the pool before it can resume the route.
        {530.5f, 555.5f, 645.5f},
        {544.0f, 544.0f, 288.6f},
        {548.7f, 493.2f, 289.1f},
        {549.8f, 433.9f, 285.2f},
        {547.9f, 373.3f, 251.0f},
        {548.3f, 328.3f, 238.6f},
        {548.4f, 288.0f, 226.8f},
        {551.0f, 248.3f, 224.0f, 29120},
    };

    static constexpr Landmark drakTharonKeep[] = {
        {-507.3f, -514.7f, 11.1f},  {-530.5f, -545.7f, 5.1f},          {-531.4f, -581.9f, 2.6f},
        {-470.6f, -594.9f, 2.1f},   {-395.1f, -604.2f, 1.5f},          {-363.9f, -611.9f, 5.5f},
        {-334.5f, -634.7f, 11.7f},  {-308.4f, -648.7f, 11.3f},         {-266.2f, -660.1f, 26.5f, 26630},
        {-260.1f, -687.7f, 26.7f},  {-290.0f, -717.5f, 27.4f},         {-322.3f, -705.5f, 27.5f},
        {-353.9f, -721.9f, 28.7f},  {-379.3f, -737.7f, 27.3f, 26631},  {-409.0f, -732.8f, 28.7f},
        {-422.0f, -703.3f, 28.7f},  {-415.6f, -667.6f, 26.9f},         {-480.0f, -651.6f, 28.7f},
        {-497.9f, -683.8f, 30.7f},  {-497.2f, -716.9f, 30.4f},         {-544.9f, -697.0f, 30.3f, 27483},
        {-524.7f, -718.8f, 30.6f},  {-484.0f, -717.8f, 30.3f},         {-479.2f, -688.6f, 41.1f},
        {-479.2f, -656.1f, 60.9f},  {-475.3f, -616.1f, 73.0f},         {-403.4f, -606.4f, 72.7f},
        {-332.1f, -608.4f, 72.7f},  {-303.4f, -630.3f, 75.7f},         {-302.6f, -663.2f, 94.5f},
        {-288.0f, -693.3f, 102.0f}, {-274.5f, -724.3f, 102.1f},        {-247.1f, -735.7f, 116.7f},
        {-238.9f, -706.1f, 128.3f}, {-236.8f, -675.4f, 131.9f, 26632},
    };

    switch (mapId)
    {
        case 602:
            return hallsOfLightning;
        case 632:
            return forgeOfSouls;
        case 601:
            return azjolNerub;
        case 600:
            return drakTharonKeep;
        default:
            return {};
    }
}
}  // namespace DungeonDepths

#endif
