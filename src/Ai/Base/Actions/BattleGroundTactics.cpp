/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "BattleGroundTactics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <optional>
#include <span>
#include <tuple>

#include "ArenaTeam.h"
#include "ArenaTeamMgr.h"
#include "BattleGroundJoinAction.h"
#include "Battleground.h"
#include "BattlegroundAB.h"
#include "BattlegroundAV.h"
#include "BattlegroundBE.h"
#include "BattlegroundDS.h"
#include "BattlegroundEY.h"
#include "BattlegroundIC.h"
#include "BattlegroundMgr.h"
#include "BattlegroundNA.h"
#include "BattlegroundRL.h"
#include "BattlegroundRV.h"
#include "BattlegroundSA.h"
#include "BattlegroundWS.h"
#include "DataMap.h"
#include "Event.h"
#include "GameGraveyard.h"
#include "GameObject.h"
#include "IVMapMgr.h"
#include "LastMovementValue.h"
#include "ObjectMgr.h"
#include "PathGenerator.h"
#include "PerfMonitor.h"
#include "Playerbots.h"
#include "PositionValue.h"
#include "PvpTriggers.h"
#include "PvpValues.h"
#include "Random.h"
#include "ServerFacade.h"
#include "TargetedMovementGenerator.h"
#include "Timer.h"
#include "Vehicle.h"
#include "VehicleActions.h"
#include "World.h"

// common bg positions
constexpr float BG_OBJECTIVE_REACHED_DISTANCE = 4.0f;  // The bot is at the point when it is nearer than this distance

Position const WS_WAITING_POS_HORDE_1 = {944.981f, 1423.478f, 345.434f, 6.18f};
Position const WS_WAITING_POS_HORDE_2 = {948.488f, 1459.834f, 343.066f, 6.27f};
Position const WS_WAITING_POS_HORDE_3 = {933.484f, 1433.726f, 345.535f, 0.08f};
Position const WS_WAITING_POS_ALLIANCE_1 = {1510.502f, 1493.385f, 351.995f, 3.1f};
Position const WS_WAITING_POS_ALLIANCE_2 = {1496.578f, 1457.900f, 344.442f, 3.1f};
Position const WS_WAITING_POS_ALLIANCE_3 = {1521.235f, 1480.951f, 352.007f, 3.2f};
Position const WS_FLAG_POS_HORDE = {915.958f, 1433.925f, 346.193f, 0.0f};
Position const WS_FLAG_POS_ALLIANCE = {1539.219f, 1481.747f, 352.458f, 0.0f};
Position const WS_FLAG_HIDE_HORDE_1 = {926.142f, 1460.641f, 346.116f, 4.84f};
Position const WS_FLAG_HIDE_HORDE_2 = {925.166f, 1458.084f, 355.966f, 0.00f};
Position const WS_FLAG_HIDE_HORDE_3 = {924.922f, 1423.672f, 345.524f, 0.82f};
Position const WS_FLAG_HIDE_ALLIANCE_1 = {1529.249f, 1456.470f, 353.04f, 1.25f};
Position const WS_FLAG_HIDE_ALLIANCE_2 = {1540.286f, 1476.026f, 352.692f, 2.91f};
Position const WS_FLAG_HIDE_ALLIANCE_3 = {1495.807f, 1466.774f, 352.350f, 1.50f};
Position const WS_ROAM_POS = {1227.446f, 1476.235f, 307.484f, 1.50f};
std::vector<Position> const WS_FLAG_HIDE_HORDE = {WS_FLAG_HIDE_HORDE_1, WS_FLAG_HIDE_HORDE_2, WS_FLAG_HIDE_HORDE_3};
std::vector<Position> const WS_FLAG_HIDE_ALLIANCE = {WS_FLAG_HIDE_ALLIANCE_1, WS_FLAG_HIDE_ALLIANCE_2,
                                                     WS_FLAG_HIDE_ALLIANCE_3};
Position const WS_FLAG_FRONT_HORDE = WS_WAITING_POS_HORDE_3;
Position const WS_FLAG_FRONT_ALLIANCE = {1531.44f, 1481.79f, 351.959f, 0.0f};

Position const AB_WAITING_POS_HORDE = {702.884f, 703.045f, -16.115f, 0.77f};
Position const AB_WAITING_POS_ALLIANCE = {1286.054f, 1282.500f, -15.697f, 3.95f};
Position const AB_GY_CAMPING_HORDE = {723.513f, 725.924f, -28.265f, 3.99f};
Position const AB_GY_CAMPING_ALLIANCE = {1262.627f, 1256.341f, -27.289f, 0.64f};

// the captains aren't the actual creatures but invisible trigger creatures - they still have correct death state and
// location (unless they move)
uint32 const AV_CREATURE_A_CAPTAIN = AV_CPLACE_A_CAPTAIN;
uint32 const AV_CREATURE_A_BOSS = AV_CPLACE_A_BOSS;
uint32 const AV_CREATURE_H_CAPTAIN = AV_CPLACE_H_CAPTAIN;
uint32 const AV_CREATURE_H_BOSS = AV_CPLACE_H_BOSS;

Position const AV_CAVE_SPAWN_ALLIANCE = {872.460f, -491.571f, 96.546f, 0.0f};
Position const AV_CAVE_SPAWN_HORDE = {-1437.127f, -608.382f, 51.185f, 0.0f};
Position const AV_WAITING_POS_ALLIANCE = {793.627f, -493.814f, 99.689f, 3.09f};
Position const AV_WAITING_POS_HORDE = {-1381.865f, -544.872f, 54.773f, 0.76f};
Position const AV_ICEBLOOD_GARRISON_WAITING_ALLIANCE = {-523.105f, -182.178f, 57.956f, 0.0f};
Position const AV_ICEBLOOD_GARRISON_ATTACKING_ALLIANCE = {-545.288f, -167.932f, 57.012f, 0.0f};
Position const AV_STONEHEARTH_WAITING_HORDE = {-36.399f, -306.403f, 15.565f, 0.0f};
Position const AV_STONEHEARTH_ATTACKING_HORDE = {-55.210f, -288.546f, 15.578f, 0.0f};
Position const AV_BOSS_WAIT_H = {689.210f, -20.173f, 50.620f, 0.0f};
Position const AV_BOSS_WAIT_A = {-1361.773f, -248.977f, 99.369f, 0.0f};
Position const AV_MINE_SOUTH_1 = {-860.159f, -12.780f, 70.817f, 0.0f};
Position const AV_MINE_SOUTH_2 = {-827.639f, -147.314f, 62.565f, 0.0f};
Position const AV_MINE_SOUTH_3 = {-920.228f, -134.594f, 61.478f, 0.0f};
Position const AV_MINE_NORTH_1 = {822.477f, -456.782f, 48.569f, 0.0f};
Position const AV_MINE_NORTH_2 = {966.362f, -446.570f, 56.641f, 0.0f};
Position const AV_MINE_NORTH_3 = {952.081f, -335.073f, 63.579f, 0.0f};
Position const EY_WAITING_POS_HORDE = {1809.102f, 1540.854f, 1267.142f, 0.0f};
Position const EY_WAITING_POS_ALLIANCE = {2523.827f, 1596.915f, 1270.204f, 0.0f};
Position const EY_GY_CAMPING_HORDE = {1874.854f, 1530.405f, 1207.432f, 0.0f};
Position const EY_GY_CAMPING_ALLIANCE = {2456.887f, 1599.025f, 1206.280f, 0.0f};

Position const IC_WAITING_POS_HORDE = {1166.322f, -762.402f, 48.628f};
Position const IC_WEST_WAITING_POS_HORDE = {1217.666f, -685.449f, 48.915f};
Position const IC_EAST_WAITING_POS_HORDE = {1219.068f, -838.791f, 48.916f};

Position const IC_WAITING_POS_ALLIANCE = {387.893f, -833.384f, 48.714f};
Position const IC_WEST_WAITING_POS_ALLIANCE = {352.129f, -788.029f, 48.916f};
Position const IC_EAST_WAITING_POS_ALLIANCE = {351.517f, -882.477f, 48.916f};

Position const IC_CANNON_POS_HORDE1 = {1140.938f, -838.685f, 88.124f, 2.30f};
Position const IC_CANNON_POS_HORDE2 = {1139.695f, -686.574f, 88.173f, 3.95f};
Position const IC_CANNON_POS_ALLIANCE1 = {424.860f, -855.795f, 87.96f, 0.44f};
Position const IC_CANNON_POS_ALLIANCE2 = {425.525f, -779.538f, 87.717f, 5.88f};

constexpr uint8 WSG_DEFENDER_ROLES_VS_DEFENSIVE = 2;
constexpr float WSG_CLIFF_HEIGHT_TOLERANCE = 10.0f;
constexpr float WSG_ROOF_LOCATION_RADIUS = 100.0f;
constexpr float WSG_ROOF_HEIGHT_TOLERANCE = 10.0f;

enum BattleBotWsgWaitSpot
{
    BB_WSG_WAIT_SPOT_SPAWN,
    BB_WSG_WAIT_SPOT_LEFT,
    BB_WSG_WAIT_SPOT_RIGHT
};

static std::unordered_map<uint32, BGStrategyData> bgStrategies;
static std::mutex bgStrategiesMutex;

std::vector<uint32> const vFlagsAV = {
    BG_AV_OBJECTID_BANNER_H_B,      BG_AV_OBJECTID_BANNER_H,      BG_AV_OBJECTID_BANNER_A_B,
    BG_AV_OBJECTID_BANNER_A,        BG_AV_OBJECTID_BANNER_CONT_A, BG_AV_OBJECTID_BANNER_CONT_A_B,
    BG_AV_OBJECTID_BANNER_CONT_H_B, BG_AV_OBJECTID_BANNER_CONT_H, BG_AV_OBJECTID_BANNER_SNOWFALL_N};

std::vector<uint32> const vFlagsAB = {
    BG_AB_OBJECTID_BANNER_A,
    BG_AB_OBJECTID_BANNER_CONT_A,
    BG_AB_OBJECTID_BANNER_H,
    BG_AB_OBJECTID_BANNER_CONT_H,
    BG_AB_OBJECTID_NODE_BANNER_0,
    BG_AB_OBJECTID_NODE_BANNER_1,
    BG_AB_OBJECTID_NODE_BANNER_2,
    BG_AB_OBJECTID_NODE_BANNER_3,
    BG_AB_OBJECTID_NODE_BANNER_4
};

std::vector<uint32> const vFlagsWS = {BG_OBJECT_A_FLAG_WS_ENTRY, BG_OBJECT_H_FLAG_WS_ENTRY,
                                      BG_OBJECT_A_FLAG_GROUND_WS_ENTRY, BG_OBJECT_H_FLAG_GROUND_WS_ENTRY};

std::vector<uint32> const vFlagsEY = {BG_OBJECT_FLAG2_EY_ENTRY, BG_OBJECT_FLAG3_EY_ENTRY};

std::vector<uint32> const vFlagsIC = {GO_HORDE_BANNER,
                                      GO_ALLIANCE_BANNER,
                                      GO_WORKSHOP_BANNER,
                                      GO_DOCKS_BANNER,
                                      GO_HANGAR_BANNER,
                                      GO_QUARRY_BANNER,
                                      GO_REFINERY_BANNER,
                                      GO_ALLIANCE_BANNER_DOCK,
                                      GO_ALLIANCE_BANNER_DOCK_CONT,
                                      GO_HORDE_BANNER_DOCK,
                                      GO_HORDE_BANNER_DOCK_CONT,
                                      GO_HORDE_BANNER_HANGAR,
                                      GO_HORDE_BANNER_HANGAR_CONT,
                                      GO_ALLIANCE_BANNER_HANGAR,
                                      GO_ALLIANCE_BANNER_HANGAR_CONT,
                                      GO_ALLIANCE_BANNER_QUARRY,
                                      GO_ALLIANCE_BANNER_QUARRY_CONT,
                                      GO_HORDE_BANNER_QUARRY,
                                      GO_HORDE_BANNER_QUARRY_CONT,
                                      GO_ALLIANCE_BANNER_REFINERY,
                                      GO_ALLIANCE_BANNER_REFINERY_CONT,
                                      GO_HORDE_BANNER_REFINERY,
                                      GO_HORDE_BANNER_REFINERY_CONT,
                                      GO_ALLIANCE_BANNER_WORKSHOP,
                                      GO_ALLIANCE_BANNER_WORKSHOP_CONT,
                                      GO_HORDE_BANNER_WORKSHOP,
                                      GO_HORDE_BANNER_WORKSHOP_CONT,
                                      GO_ALLIANCE_BANNER_GRAVEYARD_A,
                                      GO_ALLIANCE_BANNER_GRAVEYARD_A_CONT,
                                      GO_HORDE_BANNER_GRAVEYARD_A,
                                      GO_HORDE_BANNER_GRAVEYARD_A_CONT,
                                      GO_ALLIANCE_BANNER_GRAVEYARD_H,
                                      GO_ALLIANCE_BANNER_GRAVEYARD_H_CONT,
                                      GO_HORDE_BANNER_GRAVEYARD_H,
                                      GO_HORDE_BANNER_GRAVEYARD_H_CONT};

// BG Waypoints (vmangos)

// Horde Flag Room to Horde Graveyard
BattleBotPath vPath_WSG_HordeFlagRoom_to_HordeGraveyard = {
    {933.331f, 1433.72f, 345.536f, nullptr}, {944.859f, 1423.05f, 345.437f, nullptr},
    {966.691f, 1422.53f, 345.223f, nullptr}, {979.588f, 1422.84f, 345.46f, nullptr},
    {997.806f, 1422.52f, 344.623f, nullptr}, {1008.53f, 1417.02f, 343.206f, nullptr},
    {1016.42f, 1402.33f, 341.352f, nullptr}, {1029.14f, 1387.49f, 340.836f, nullptr},
};

// Horde Graveyard to Horde Tunnel
BattleBotPath vPath_WSG_HordeGraveyard_to_HordeTunnel = {
    {1029.14f, 1387.49f, 340.836f, nullptr}, {1034.95f, 1392.62f, 340.856f, nullptr},
    {1038.21f, 1406.43f, 341.562f, nullptr}, {1043.87f, 1426.9f, 339.197f, nullptr},
    {1054.53f, 1441.47f, 339.725f, nullptr}, {1056.33f, 1456.03f, 341.463f, nullptr},
    {1057.39f, 1469.98f, 342.148f, nullptr}, {1057.67f, 1487.55f, 342.537f, nullptr},
    {1048.7f, 1505.37f, 341.117f, nullptr},  {1042.19f, 1521.69f, 338.003f, nullptr},
    {1050.01f, 1538.22f, 332.43f, nullptr},  {1068.15f, 1548.1f, 321.446f, nullptr},
    {1088.14f, 1538.45f, 316.398f, nullptr}, {1101.26f, 1522.79f, 314.918f, nullptr},
    {1114.67f, 1503.18f, 312.947f, nullptr}, {1126.45f, 1487.4f, 314.136f, nullptr},
    {1124.37f, 1462.28f, 315.853f, nullptr},
};

// Horde Tunnel to Horde Flag Room
BattleBotPath vPath_WSG_HordeTunnel_to_HordeFlagRoom = {
    {1124.37f, 1462.28f, 315.853f, nullptr}, {1106.87f, 1462.13f, 316.558f, nullptr},
    {1089.44f, 1461.04f, 316.332f, nullptr}, {1072.07f, 1459.46f, 317.449f, nullptr},
    {1051.09f, 1459.89f, 323.126f, nullptr}, {1030.1f, 1459.58f, 330.204f, nullptr},
    {1010.76f, 1457.49f, 334.896f, nullptr}, {1005.47f, 1448.19f, 335.864f, nullptr},
    {999.974f, 1458.49f, 335.632f, nullptr}, {982.632f, 1459.18f, 336.127f, nullptr},
    {965.049f, 1459.15f, 338.076f, nullptr}, {944.526f, 1459.0f, 344.207f, nullptr},
    {937.479f, 1451.12f, 345.553f, nullptr}, {933.331f, 1433.72f, 345.536f, nullptr},
};

// Alliance Flag Room to Alliance Graveyard
BattleBotPath vPath_WSG_AllianceFlagRoom_to_AllianceGraveyard = {
    {1519.53f, 1481.87f, 352.024f, nullptr}, {1508.27f, 1493.17f, 352.005f, nullptr},
    {1490.78f, 1493.51f, 352.141f, nullptr}, {1469.79f, 1494.13f, 351.774f, nullptr},
    {1453.65f, 1494.39f, 350.614f, nullptr}, {1443.51f, 1501.75f, 348.317f, nullptr},
    {1443.33f, 1517.78f, 345.534f, nullptr}, {1443.55f, 1533.4f, 343.148f, nullptr},
    {1441.47f, 1548.12f, 342.752f, nullptr}, {1433.79f, 1552.67f, 342.763f, nullptr},
    {1422.88f, 1552.37f, 342.751f, nullptr}, {1415.33f, 1554.79f, 343.156f, nullptr},
};

// Alliance Graveyard to Alliance Tunnel
BattleBotPath vPath_WSG_AllianceGraveyard_to_AllianceTunnel = {
    {1415.33f, 1554.79f, 343.156f, nullptr}, {1428.29f, 1551.79f, 342.751f, nullptr},
    {1441.51f, 1545.79f, 342.757f, nullptr}, {1441.15f, 1530.35f, 343.712f, nullptr},
    {1435.53f, 1517.29f, 346.698f, nullptr}, {1424.81f, 1499.24f, 349.486f, nullptr},
    {1416.31f, 1483.94f, 348.536f, nullptr}, {1408.83f, 1468.4f, 347.648f, nullptr},
    {1404.64f, 1449.79f, 347.279f, nullptr}, {1405.34f, 1432.33f, 345.792f, nullptr},
    {1406.38f, 1416.18f, 344.755f, nullptr}, {1400.22f, 1401.87f, 340.496f, nullptr},
    {1385.96f, 1394.15f, 333.829f, nullptr}, {1372.38f, 1390.75f, 328.722f, nullptr},
    {1362.93f, 1390.02f, 327.034f, nullptr}, {1357.91f, 1398.07f, 325.674f, nullptr},
    {1354.17f, 1411.56f, 324.327f, nullptr}, {1351.44f, 1430.38f, 323.506f, nullptr},
    {1350.36f, 1444.43f, 323.388f, nullptr}, {1348.02f, 1461.06f, 323.167f, nullptr},
};

// Alliance Tunnel to Alliance Flag Room
BattleBotPath vPath_WSG_AllianceTunnel_to_AllianceFlagRoom = {
    {1348.02f, 1461.06f, 323.167f, nullptr}, {1359.8f, 1461.49f, 324.527f, nullptr},
    {1372.47f, 1461.61f, 324.354f, nullptr}, {1389.08f, 1461.12f, 325.913f, nullptr},
    {1406.57f, 1460.48f, 330.615f, nullptr}, {1424.04f, 1459.57f, 336.029f, nullptr},
    {1442.5f, 1459.7f, 342.024f, nullptr},   {1449.59f, 1469.14f, 342.65f, nullptr},
    {1458.03f, 1458.43f, 342.746f, nullptr}, {1469.4f, 1458.14f, 342.794f, nullptr},
    {1489.06f, 1457.86f, 342.794f, nullptr}, {1502.27f, 1457.52f, 347.589f, nullptr},
    {1512.87f, 1457.81f, 352.039f, nullptr}, {1517.53f, 1468.79f, 352.033f, nullptr},
    {1519.53f, 1481.87f, 352.024f, nullptr},
};

// Horde Tunnel to Horde Base Roof
BattleBotPath vPath_WSG_HordeTunnel_to_HordeBaseRoof = {
    {1124.37f, 1462.28f, 315.853f, nullptr}, {1106.87f, 1462.13f, 316.558f, nullptr},
    {1089.44f, 1461.04f, 316.332f, nullptr}, {1072.07f, 1459.46f, 317.449f, nullptr},
    {1051.09f, 1459.89f, 323.126f, nullptr}, {1030.1f, 1459.58f, 330.204f, nullptr},
    {1010.76f, 1457.49f, 334.896f, nullptr}, {981.948f, 1459.07f, 336.154f, nullptr},
    {981.768f, 1480.46f, 335.976f, nullptr}, {974.664f, 1495.9f, 340.837f, nullptr},
    {964.661f, 1510.21f, 347.509f, nullptr}, {951.188f, 1520.99f, 356.377f, nullptr},
    {937.37f, 1513.27f, 362.589f, nullptr},  {935.947f, 1499.58f, 364.199f, nullptr},
    {935.9f, 1482.08f, 366.396f, nullptr},   {937.564f, 1462.81f, 367.287f, nullptr},
    {945.871f, 1458.65f, 367.287f, nullptr}, {956.972f, 1459.48f, 367.291f, nullptr},
    {968.317f, 1459.71f, 367.291f, nullptr}, {979.934f, 1454.58f, 367.078f, nullptr},
    {979.99f, 1442.87f, 367.093f, nullptr},  {978.632f, 1430.71f, 367.125f, nullptr},
    {970.395f, 1422.32f, 367.289f, nullptr}, {956.338f, 1425.09f, 367.293f, nullptr},
    {952.778f, 1433.0f, 367.604f, nullptr},  {952.708f, 1445.01f, 367.604f, nullptr},
};

// Alliance Tunnel to Alliance Base Roof
BattleBotPath vPath_WSG_AllianceTunnel_to_AllianceBaseRoof = {
    {1348.02f, 1461.06f, 323.167f, nullptr}, {1359.8f, 1461.49f, 324.527f, nullptr},
    {1372.47f, 1461.61f, 324.354f, nullptr}, {1389.08f, 1461.12f, 325.913f, nullptr},
    {1406.57f, 1460.48f, 330.615f, nullptr}, {1424.04f, 1459.57f, 336.029f, nullptr},
    {1442.5f, 1459.7f, 342.024f, nullptr},   {1471.86f, 1456.65f, 342.794f, nullptr},
    {1470.93f, 1440.5f, 342.794f, nullptr},  {1472.24f, 1427.49f, 342.06f, nullptr},
    {1476.86f, 1412.46f, 341.426f, nullptr}, {1484.42f, 1396.69f, 346.117f, nullptr},
    {1490.7f, 1387.59f, 351.861f, nullptr},  {1500.79f, 1382.98f, 357.784f, nullptr},
    {1511.08f, 1391.29f, 364.444f, nullptr}, {1517.85f, 1403.18f, 370.336f, nullptr},
    {1517.99f, 1417.59f, 371.636f, nullptr}, {1517.07f, 1431.56f, 372.106f, nullptr},
    {1516.66f, 1445.55f, 372.939f, nullptr}, {1514.23f, 1457.37f, 373.689f, nullptr},
    {1503.73f, 1457.67f, 373.684f, nullptr}, {1486.24f, 1457.8f, 373.718f, nullptr},
    {1476.78f, 1460.35f, 373.711f, nullptr}, {1477.37f, 1470.83f, 373.709f, nullptr},
    {1477.5f, 1484.83f, 373.715f, nullptr},  {1480.53f, 1495.26f, 373.721f, nullptr},
    {1492.61f, 1494.72f, 373.721f, nullptr}, {1499.37f, 1489.02f, 373.718f, nullptr},
    {1500.63f, 1472.89f, 373.707f, nullptr},
};

// Alliance Tunnel to Horde Tunnel
BattleBotPath vPath_WSG_AllianceTunnel_to_HordeTunnel = {
    {1129.30f, 1461.03f, 315.206f, nullptr},
    {1149.55f, 1466.57f, 311.031f, nullptr},
    {1196.39f, 1477.25f, 305.697f, nullptr},
    {1227.73f, 1478.38f, 307.418f, nullptr},
    {1267.06f, 1463.40f, 312.227f, nullptr},
    {1303.42f, 1460.18f, 317.257f, nullptr},
};

// Alliance Graveyard (lower) to Horde Flag room
BattleBotPath vPath_WSG_AllianceGraveyardLower_to_HordeFlagRoom = {
    //{1370.71f, 1543.55f, 321.585f, nullptr},
    //{1339.41f, 1533.42f, 313.336f, nullptr},
    {1316.07f, 1533.53f, 315.700f, nullptr},
    {1276.17f, 1533.72f, 311.722f, nullptr},
    {1246.25f, 1533.86f, 307.072f, nullptr},
    {1206.84f, 1528.22f, 307.677f, nullptr},
    {1172.28f, 1523.28f, 301.958f, nullptr},
    {1135.93f, 1505.27f, 308.085f, nullptr},
    {1103.54f, 1521.89f, 314.583f, nullptr},
    {1073.49f, 1551.19f, 319.418f, nullptr},
    {1042.92f, 1530.49f, 336.667f, nullptr},
    {1052.11f, 1493.52f, 342.176f, nullptr},
    {1057.42f, 1452.75f, 341.131f, nullptr},
    {1037.96f, 1422.27f, 339.919f, nullptr},
    {966.01f, 1422.84f, 345.223f, nullptr},
    {942.74f, 1423.10f, 345.467f, nullptr},
    {929.39f, 1434.75f, 345.535f, nullptr},
};

// Horde Graveyard (lower) to Alliance Flag room
BattleBotPath vPath_WSG_HordeGraveyardLower_to_AllianceFlagRoom = {
    //{1096.59f, 1395.07f, 317.016f, nullptr},
    //{1134.38f, 1370.13f, 312.741f, nullptr},
    {1164.96f, 1356.91f, 313.884f, nullptr},
    {1208.32f, 1346.27f, 313.816f, nullptr},
    {1245.06f, 1346.12f, 312.112f, nullptr},
    {1291.43f, 1394.60f, 314.359f, nullptr},
    {1329.33f, 1411.13f, 318.399f, nullptr},
    {1361.57f, 1391.21f, 326.756f, nullptr},
    {1382.19f, 1381.03f, 332.314f, nullptr},
    {1408.06f, 1412.93f, 344.565f, nullptr},
    {1407.88f, 1458.76f, 347.346f, nullptr},
    {1430.40f, 1489.34f, 348.658f, nullptr},
    {1466.64f, 1493.50f, 351.869f, nullptr},
    {1511.51f, 1493.75f, 352.009f, nullptr},
    {1531.44f, 1481.79f, 351.959f, nullptr},
};

// Horde Graveyard (lower) to Horde Tunnel
BattleBotPath vPath_WSG_HordeGraveyardLower_to_HordeTunnel = {
    {1164.96f, 1356.91f, 313.884f, nullptr}, {1155.38f, 1378.91f, 311.360f, nullptr},
    {1148.72f, 1397.70f, 311.160f, nullptr}, {1144.07f, 1417.15f, 311.140f, nullptr},
    {1139.53f, 1432.42f, 311.060f, nullptr}, {1132.54f, 1446.81f, 313.040f, nullptr},
    {1124.37f, 1462.28f, 315.853f, nullptr},
};

// Alliance Graveyard (lower) to Alliance Tunnel
BattleBotPath vPath_WSG_AllianceGraveyardLower_to_AllianceTunnel = {
    {1316.07f, 1533.53f, 315.700f, nullptr}, {1322.52f, 1518.89f, 315.800f, nullptr},
    {1328.98f, 1504.25f, 316.630f, nullptr}, {1335.43f, 1489.61f, 322.550f, nullptr},
    {1341.89f, 1474.97f, 324.010f, nullptr}, {1348.02f, 1461.06f, 323.167f, nullptr},
};

// Alliance Graveyard Jump
BattleBotPath vPath_WSG_AllianceGraveyardJump = {
    {1420.08f, 1552.84f, 342.878f, nullptr},
    {1404.06f, 1551.37f, 342.850f, nullptr},
    {1386.24f, 1543.37f, 321.944f, nullptr},
};

// Horde Graveyard Jump
BattleBotPath vPath_WSG_HordeGraveyardJump = {
    {1045.70f, 1389.15f, 340.638f, nullptr},
    {1057.43f, 1390.12f, 339.869f, nullptr},
    {1074.59f, 1400.67f, 323.811f, nullptr},
    {1092.85f, 1399.38f, 317.429f, nullptr},
};

// Alliance Base to Stables
BattleBotPath vPath_AB_AllianceBase_to_Stables = {
    {1285.67f, 1282.14f, -15.8466f, nullptr}, {1272.52f, 1267.83f, -21.7811f, nullptr},
    {1250.44f, 1248.09f, -33.3028f, nullptr}, {1232.56f, 1233.05f, -41.5241f, nullptr},
    {1213.25f, 1224.93f, -47.5513f, nullptr}, {1189.29f, 1219.49f, -53.119f, nullptr},
    {1177.17f, 1210.21f, -56.4593f, nullptr}, {1167.98f, 1202.9f, -56.4743f, nullptr},
};

// Blacksmith to Lumber Mill
BattleBotPath vPath_AB_Blacksmith_to_LumberMill = {
    {967.04f, 1039.03f, -45.091f, nullptr},  {933.67f, 1016.49f, -50.5154f, nullptr},
    {904.02f, 996.63f, -62.3461f, nullptr},  {841.74f, 985.23f, -58.8920f, nullptr},
    {796.25f, 1009.93f, -44.3286f, nullptr}, {781.29f, 1034.49f, -32.887f, nullptr},
    {793.17f, 1107.21f, 5.5663f, nullptr},   {848.98f, 1155.9f, 11.3453f, nullptr},
};

// Blacksmith to GoldMine
BattleBotPath vPath_AB_Blacksmith_to_GoldMine = {
    {1035.98f, 1015.66f, -46.0278f, nullptr}, {1096.86f, 1002.05f, -60.8013f, nullptr},
    {1159.93f, 1003.69f, -63.8378f, nullptr}, {1198.03f, 1064.09f, -65.8385f, nullptr},
    {1218.58f, 1016.96f, -76.9848f, nullptr}, {1192.83f, 956.25f, -93.6974f, nullptr},
    {1162.93f, 908.92f, -108.6703f, nullptr}, {1144.94f, 860.09f, -111.2100f, nullptr},
};

// Farm to Stables
BattleBotPath vPath_AB_Farm_to_Stable = {
    {749.88f, 878.23f, -55.1523f, nullptr},   {819.77f, 931.13f, -57.5882f, nullptr},
    {842.34f, 984.76f, -59.0333f, nullptr},   {863.03f, 1051.47f, -58.0495f, nullptr},
    {899.28f, 1098.27f, -57.4149f, nullptr},  {949.22f, 1153.27f, -54.4464f, nullptr},
    {999.07f, 1189.47f, -49.9125f, nullptr},  {1063.11f, 1211.55f, -53.4164f, nullptr},
    {1098.45f, 1225.47f, -53.1301f, nullptr}, {1146.02f, 1226.34f, -53.8979f, nullptr},
    {1167.10f, 1204.31f, -56.55f, nullptr},
};

// Alliance Base to Gold Mine
BattleBotPath vPath_AB_AllianceBase_to_GoldMine = {
    {1285.67f, 1282.14f, -15.8466f, nullptr}, {1276.41f, 1267.11f, -20.775f, nullptr},
    {1261.34f, 1241.52f, -31.2971f, nullptr}, {1244.91f, 1219.03f, -41.9658f, nullptr},
    {1232.25f, 1184.41f, -50.3348f, nullptr}, {1226.89f, 1150.82f, -55.7935f, nullptr},
    {1224.09f, 1120.38f, -57.0633f, nullptr}, {1220.03f, 1092.72f, -59.1744f, nullptr},
    {1216.05f, 1060.86f, -67.2771f, nullptr}, {1213.77f, 1027.96f, -74.429f, nullptr},
    {1208.56f, 998.394f, -81.9493f, nullptr}, {1197.42f, 969.73f, -89.9385f, nullptr},
    {1185.23f, 944.531f, -97.2433f, nullptr}, {1166.29f, 913.945f, -107.214f, nullptr},
    {1153.17f, 887.863f, -112.34f, nullptr},  {1148.89f, 871.391f, -111.96f, nullptr},
    {1145.24f, 850.82f, -110.514f, nullptr},
};

// Alliance Base to Lumber Mill
BattleBotPath vPath_AB_AllianceBase_to_LumberMill = {
    {1285.67f, 1282.14f, -15.8466f, nullptr}, {1269.13f, 1267.89f, -22.7764f, nullptr},
    {1247.79f, 1249.77f, -33.2518f, nullptr}, {1226.29f, 1232.02f, -43.9193f, nullptr},
    {1196.68f, 1230.15f, -50.4644f, nullptr}, {1168.72f, 1228.98f, -53.9329f, nullptr},
    {1140.82f, 1226.7f, -53.6318f, nullptr},  {1126.85f, 1225.77f, -47.98f, nullptr},
    {1096.5f, 1226.57f, -53.1769f, nullptr},  {1054.52f, 1226.14f, -49.2011f, nullptr},
    {1033.52f, 1226.08f, -45.5968f, nullptr}, {1005.52f, 1226.08f, -43.2912f, nullptr},
    {977.53f, 1226.68f, -40.16f, nullptr},    {957.242f, 1227.94f, -34.1487f, nullptr},
    {930.689f, 1221.57f, -18.9588f, nullptr}, {918.202f, 1211.98f, -12.2494f, nullptr},
    {880.329f, 1192.63f, 7.61168f, nullptr},  {869.965f, 1178.52f, 10.9678f, nullptr},
    {864.74f, 1163.78f, 12.385f, nullptr},    {859.165f, 1148.84f, 11.5289f, nullptr},
};

// Stables to Blacksmith
BattleBotPath vPath_AB_Stables_to_Blacksmith = {
    {1169.52f, 1198.71f, -56.2742f, nullptr}, {1166.93f, 1185.2f, -56.3634f, nullptr},
    {1173.84f, 1170.6f, -56.4094f, nullptr},  {1186.7f, 1163.92f, -56.3961f, nullptr},
    {1189.7f, 1150.68f, -55.8664f, nullptr},  {1185.18f, 1129.31f, -58.1044f, nullptr},
    {1181.7f, 1108.6f, -62.1797f, nullptr},   {1177.92f, 1087.95f, -63.5768f, nullptr},
    {1174.52f, 1067.23f, -64.402f, nullptr},  {1171.27f, 1051.09f, -65.0833f, nullptr},
    {1163.22f, 1031.7f, -64.954f, nullptr},   {1154.25f, 1010.25f, -63.5299f, nullptr},
    {1141.07f, 999.479f, -63.3713f, nullptr}, {1127.12f, 1000.37f, -60.628f, nullptr},
    {1106.17f, 1001.66f, -61.7457f, nullptr}, {1085.64f, 1005.62f, -58.5932f, nullptr},
    {1064.88f, 1008.65f, -52.3547f, nullptr}, {1044.16f, 1011.96f, -47.2647f, nullptr},
    {1029.72f, 1014.88f, -45.3546f, nullptr}, {1013.94f, 1028.7f, -43.9786f, nullptr},
    {990.89f, 1039.3f, -42.7659f, nullptr},   {978.269f, 1043.84f, -44.4588f, nullptr},
};

// Horde Base to Farm
BattleBotPath vPath_AB_HordeBase_to_Farm = {
    {707.259f, 707.839f, -17.5318f, nullptr}, {712.063f, 712.928f, -20.1802f, nullptr},
    {725.941f, 728.682f, -29.7536f, nullptr}, {734.715f, 739.591f, -35.2144f, nullptr},
    {747.607f, 756.161f, -40.899f, nullptr},  {753.994f, 766.668f, -43.3049f, nullptr},
    {758.715f, 787.106f, -46.7014f, nullptr}, {762.077f, 807.831f, -48.4721f, nullptr},
    {764.132f, 821.68f, -49.656f, nullptr},   {767.947f, 839.274f, -50.8574f, nullptr},
    {773.745f, 852.013f, -52.6226f, nullptr}, {785.123f, 869.103f, -54.2089f, nullptr},
    {804.429f, 874.961f, -55.2691f, nullptr},
};

// Horde Base to Gold Mine
BattleBotPath vPath_AB_HordeBase_to_GoldMine = {
    {707.259f, 707.839f, -17.5318f, nullptr}, {717.935f, 716.874f, -23.3941f, nullptr},
    {739.195f, 732.483f, -34.5791f, nullptr}, {757.087f, 742.008f, -38.1123f, nullptr},
    {776.946f, 748.775f, -42.7346f, nullptr}, {797.138f, 754.539f, -46.3237f, nullptr},
    {817.37f, 760.167f, -48.9235f, nullptr},  {837.638f, 765.664f, -49.7374f, nullptr},
    {865.092f, 774.738f, -51.9831f, nullptr}, {878.86f, 777.149f, -47.2361f, nullptr},
    {903.911f, 780.212f, -53.1424f, nullptr}, {923.454f, 787.888f, -54.7937f, nullptr},
    {946.218f, 798.93f, -59.0904f, nullptr},  {978.1f, 813.321f, -66.7268f, nullptr},
    {1002.94f, 817.895f, -77.3119f, nullptr}, {1030.77f, 820.92f, -88.7717f, nullptr},
    {1058.61f, 823.889f, -94.1623f, nullptr}, {1081.6f, 828.32f, -99.4137f, nullptr},
    {1104.64f, 844.773f, -106.387f, nullptr}, {1117.56f, 853.686f, -110.716f, nullptr},
    {1144.9f, 850.049f, -110.522f, nullptr},
};

// Horde Base to Lumber Mill
BattleBotPath vPath_AB_HordeBase_to_LumberMill = {
    {707.259f, 707.839f, -17.5318f, nullptr}, {721.611f, 726.507f, -27.9646f, nullptr},
    {733.846f, 743.573f, -35.8633f, nullptr}, {746.201f, 760.547f, -40.838f, nullptr},
    {758.937f, 787.565f, -46.741f, nullptr},  {761.289f, 801.357f, -48.0037f, nullptr},
    {764.341f, 822.128f, -49.6908f, nullptr}, {769.766f, 842.244f, -51.1239f, nullptr},
    {775.322f, 855.093f, -53.1161f, nullptr}, {783.995f, 874.216f, -55.0822f, nullptr},
    {789.917f, 886.902f, -56.2935f, nullptr}, {798.03f, 906.259f, -57.1162f, nullptr},
    {803.183f, 919.266f, -57.6692f, nullptr}, {813.248f, 937.688f, -57.7106f, nullptr},
    {820.412f, 958.712f, -56.1492f, nullptr}, {814.247f, 973.692f, -50.4602f, nullptr},
    {807.697f, 985.502f, -47.2383f, nullptr}, {795.672f, 1002.69f, -44.9382f, nullptr},
    {784.653f, 1020.77f, -38.6278f, nullptr}, {784.826f, 1037.34f, -31.5719f, nullptr},
    {786.083f, 1051.28f, -24.0793f, nullptr}, {787.314f, 1065.23f, -16.8918f, nullptr},
    {788.892f, 1086.17f, -6.42608f, nullptr}, {792.077f, 1106.53f, 4.81124f, nullptr},
    {800.398f, 1119.48f, 8.5814f, nullptr},   {812.476f, 1131.1f, 10.439f, nullptr},
    {829.704f, 1142.52f, 10.738f, nullptr},   {842.646f, 1143.51f, 11.9984f, nullptr},
    {857.674f, 1146.16f, 11.529f, nullptr},
};

// Farm to Blacksmith
BattleBotPath vPath_AB_Farm_to_Blacksmith = {
    {803.826f, 874.909f, -55.2547f, nullptr}, {808.763f, 887.991f, -57.4437f, nullptr},
    {818.33f, 906.674f, -59.3554f, nullptr},  {828.634f, 924.972f, -60.5664f, nullptr},
    {835.255f, 937.308f, -60.2915f, nullptr}, {845.244f, 955.78f, -60.4208f, nullptr},
    {852.125f, 967.965f, -61.3135f, nullptr}, {863.232f, 983.109f, -62.6402f, nullptr},
    {875.413f, 989.245f, -61.2916f, nullptr}, {895.765f, 994.41f, -63.6287f, nullptr},
    {914.16f, 1001.09f, -58.37f, nullptr},    {932.418f, 1011.44f, -51.9225f, nullptr},
    {944.244f, 1018.92f, -49.1438f, nullptr}, {961.55f, 1030.81f, -45.814f, nullptr},
    {978.122f, 1043.87f, -44.4682f, nullptr},
};

// Stables to Gold Mine
BattleBotPath vPath_AB_Stables_to_GoldMine = {
    {1169.52f, 1198.71f, -56.2742f, nullptr}, {1166.72f, 1183.58f, -56.3633f, nullptr},
    {1172.14f, 1170.99f, -56.4735f, nullptr}, {1185.18f, 1164.02f, -56.4269f, nullptr},
    {1193.98f, 1155.85f, -55.924f, nullptr},  {1201.51f, 1145.65f, -56.4733f, nullptr},
    {1205.39f, 1134.81f, -56.2366f, nullptr}, {1207.57f, 1106.9f, -58.4748f, nullptr},
    {1209.4f, 1085.98f, -63.4022f, nullptr},  {1212.68f, 1065.25f, -66.514f, nullptr},
    {1216.42f, 1037.52f, -72.0457f, nullptr}, {1215.4f, 1011.56f, -78.3338f, nullptr},
    {1209.8f, 992.293f, -83.2433f, nullptr},  {1201.23f, 973.121f, -88.5661f, nullptr},
    {1192.16f, 954.183f, -94.2209f, nullptr}, {1181.88f, 935.894f, -99.5239f, nullptr},
    {1169.86f, 918.68f, -105.588f, nullptr},  {1159.36f, 900.497f, -110.461f, nullptr},
    {1149.32f, 874.429f, -112.142f, nullptr}, {1145.34f, 849.824f, -110.523f, nullptr},
};

// Stables to Lumber Mill
BattleBotPath vPath_AB_Stables_to_LumberMill = {
    {1169.52f, 1198.71f, -56.2742f, nullptr},  {1169.33f, 1203.43f, -56.5457f, nullptr},
    {1164.77f, 1208.73f, -56.1907f, nullptr},  {1141.52f, 1224.99f, -53.8204f, nullptr},
    {1127.54f, 1224.82f, -48.2081f, nullptr},  {1106.56f, 1225.58f, -50.5154f, nullptr},
    {1085.6f, 1226.54f, -53.1863f, nullptr},   {1064.6f, 1226.82f, -50.4381f, nullptr},
    {1043.6f, 1227.27f, -46.5439f, nullptr},   {1022.61f, 1227.72f, -44.7157f, nullptr},
    {1001.61f, 1227.62f, -42.6876f, nullptr},  {980.623f, 1226.93f, -40.4687f, nullptr},
    {959.628f, 1227.1f, -35.3838f, nullptr},   {938.776f, 1226.34f, -23.5399f, nullptr},
    {926.138f, 1217.21f, -16.2176f, nullptr},  {911.966f, 1205.99f, -9.69655f, nullptr},
    {895.135f, 1198.85f, -0.546275f, nullptr}, {873.419f, 1189.27f, 9.3466f, nullptr},
    {863.821f, 1181.72f, 9.76912f, nullptr},   {851.803f, 1166.3f, 10.4423f, nullptr},
    {853.921f, 1150.92f, 11.543f, nullptr},
};

// Farm to Gold Mine
BattleBotPath vPath_AB_Farm_to_GoldMine = {
    {803.826f, 874.909f, -55.2547f, nullptr}, {801.662f, 865.689f, -56.9445f, nullptr},
    {806.433f, 860.776f, -57.5899f, nullptr}, {816.236f, 857.397f, -57.7029f, nullptr},
    {826.717f, 855.846f, -57.9914f, nullptr}, {836.128f, 851.257f, -57.8321f, nullptr},
    {847.933f, 843.837f, -58.1296f, nullptr}, {855.08f, 832.688f, -57.7373f, nullptr},
    {864.513f, 813.663f, -57.574f, nullptr},  {864.229f, 797.762f, -54.2057f, nullptr},
    {862.967f, 787.372f, -53.0276f, nullptr}, {864.163f, 776.33f, -52.0372f, nullptr},
    {872.583f, 777.391f, -48.5342f, nullptr}, {893.575f, 777.922f, -49.1826f, nullptr},
    {915.941f, 783.534f, -53.6598f, nullptr}, {928.105f, 789.929f, -55.4802f, nullptr},
    {946.263f, 800.46f, -59.166f, nullptr},   {958.715f, 806.845f, -62.1494f, nullptr},
    {975.79f, 811.913f, -65.9648f, nullptr},  {989.468f, 814.883f, -71.3089f, nullptr},
    {1010.13f, 818.643f, -80.0817f, nullptr}, {1023.97f, 820.667f, -86.1114f, nullptr},
    {1044.84f, 823.011f, -92.0583f, nullptr}, {1058.77f, 824.482f, -94.1937f, nullptr},
    {1079.13f, 829.402f, -99.1207f, nullptr}, {1092.85f, 836.986f, -102.755f, nullptr},
    {1114.75f, 851.21f, -109.782f, nullptr},  {1128.22f, 851.928f, -111.078f, nullptr},
    {1145.14f, 849.895f, -110.523f, nullptr},
};

// Farm to Lumber Mill
BattleBotPath vPath_AB_Farm_to_LumberMill = {
    {803.826f, 874.909f, -55.2547f, nullptr}, {802.874f, 894.28f, -56.4661f, nullptr},
    {806.844f, 920.39f, -57.3157f, nullptr},  {814.003f, 934.161f, -57.6065f, nullptr},
    {824.594f, 958.47f, -58.4916f, nullptr},  {820.434f, 971.184f, -53.201f, nullptr},
    {808.339f, 987.79f, -47.5705f, nullptr},  {795.98f, 1004.76f, -44.9189f, nullptr},
    {785.497f, 1019.18f, -39.2806f, nullptr}, {783.94f, 1032.46f, -33.5692f, nullptr},
    {784.956f, 1053.41f, -22.8368f, nullptr}, {787.499f, 1074.25f, -12.4232f, nullptr},
    {789.406f, 1088.11f, -5.28606f, nullptr}, {794.617f, 1109.17f, 6.1966f, nullptr},
    {801.514f, 1120.77f, 8.81455f, nullptr},  {817.3f, 1134.59f, 10.6064f, nullptr},
    {828.961f, 1142.98f, 10.7354f, nullptr},  {841.63f, 1147.75f, 11.6916f, nullptr},
    {854.326f, 1150.55f, 11.537f, nullptr},
};

//* ALLIANCE SIDE WAYPOINTS *//
BattleBotPath vPath_AV_AllianceSpawn_To_AllianceCrossroad1 = {
    {768.306f, -492.228f, 97.862f, nullptr}, {758.694f, -489.560f, 96.219f, nullptr},
    {718.949f, -473.185f, 75.285f, nullptr}, {701.759f, -457.199f, 64.398f, nullptr},
    {691.888f, -424.726f, 63.641f, nullptr}, {663.458f, -408.930f, 67.525f, nullptr},
    {650.696f, -400.027f, 67.948f, nullptr}, {621.638f, -383.551f, 67.511f, nullptr},
    {584.176f, -395.038f, 65.210f, nullptr}, {554.333f, -392.831f, 55.495f, nullptr},
    {518.020f, -415.663f, 43.470f, nullptr}, {444.974f, -429.032f, 27.276f, nullptr},
    {418.297f, -409.409f, 9.173f, nullptr},  {400.182f, -392.450f, -1.197f, nullptr}
};

BattleBotPath vPath_AV_AllianceFortress_To_AllianceCrossroad1 = {
    {654.750f, -32.779f, 48.611f, nullptr},  {639.731f, -46.509f, 44.072f, nullptr},
    {630.953f, -64.360f, 41.341f, nullptr},  {634.789f, -85.583f, 41.495f, nullptr},
    {628.271f, -100.943f, 40.328f, nullptr}, {621.330f, -129.900f, 33.687f, nullptr},
    {620.615f, -153.156f, 33.606f, nullptr}, {622.186f, -171.443f, 36.848f, nullptr},
    {624.456f, -188.047f, 38.569f, nullptr}, {629.185f, -222.637f, 38.362f, nullptr},
    {633.239f, -252.286f, 34.275f, nullptr}, {635.941f, -272.053f, 30.130f, nullptr},
    {632.884f, -294.946f, 30.267f, nullptr}, {625.348f, -322.407f, 30.133f, nullptr},
    {608.386f, -335.968f, 30.347f, nullptr}, {588.856f, -331.991f, 30.485f, nullptr},
    {560.140f, -327.872f, 17.396f, nullptr}, {530.523f, -324.481f, 1.718f, nullptr},
    {511.340f, -329.767f, -1.084f, nullptr}, {497.221f, -341.494f, -1.184f, nullptr},
    {465.281f, -365.577f, -1.243f, nullptr}, {437.839f, -376.473f, -1.243f, nullptr},
    {414.292f, -384.557f, -1.243f, nullptr}
};

BattleBotPath vPath_AV_AllianceCrossroad1_To_AllianceCrossroad2 = {
    {391.160f, -391.667f, -1.244f, nullptr}, {369.595f, -388.874f, -0.153f, nullptr},
    {334.986f, -384.282f, -0.726f, nullptr}, {308.373f, -383.026f, -0.336f, nullptr},
    {287.175f, -386.773f, 5.531f, nullptr},  {276.595f, -394.487f, 12.126f, nullptr},
    {264.248f, -405.109f, 23.509f, nullptr}, {253.142f, -412.069f, 31.665f, nullptr},
    {237.243f, -416.570f, 37.103f, nullptr}, {216.805f, -416.987f, 40.497f, nullptr},
    {195.369f, -407.750f, 42.876f, nullptr}, {179.619f, -402.642f, 42.793f, nullptr},
    {157.154f, -391.535f, 43.616f, nullptr}, {137.928f, -380.956f, 43.018f, nullptr},
    {117.990f, -380.243f, 43.571f, nullptr}
};

BattleBotPath vPath_AV_StoneheartGrave_To_AllianceCrossroad2 = {
    {73.141f, -481.863f, 48.479f, nullptr}, {72.974f, -461.923f, 48.498f, nullptr},
    {73.498f, -443.377f, 48.989f, nullptr}, {74.061f, -423.435f, 49.235f, nullptr},
    {83.086f, -403.871f, 47.412f, nullptr}, {102.003f, -388.023f, 45.095f, nullptr}
};

BattleBotPath vPath_AV_AllianceCrossroad2_To_StoneheartBunker = {
    {113.412f, -381.154f, 44.324f, nullptr},  {87.868f, -389.039f, 45.025f, nullptr},
    {62.170f, -388.790f, 45.012f, nullptr},   {30.645f, -390.873f, 45.644f, nullptr},
    {6.239f, -410.405f, 45.157f, nullptr},    {-11.185f, -423.994f, 45.222f, nullptr},
    {-19.595f, -437.877f, 46.383f, nullptr},  {-31.747f, -451.316f, 45.500f, nullptr},
    {-49.279f, -466.706f, 41.101f, nullptr},  {-78.427f, -459.899f, 27.648f, nullptr},
    {-103.623f, -467.766f, 24.806f, nullptr}, {-113.718f, -476.527f, 25.802f, nullptr},
    {-129.793f, -481.160f, 27.735f, nullptr}
};

BattleBotPath vPath_AV_AllianceCrossroad2_To_AllianceCaptain = {
    {117.948f, -363.836f, 43.485f, nullptr}, {110.096f, -342.635f, 41.331f, nullptr},
    {92.672f, -320.463f, 35.312f, nullptr},  {75.147f, -303.007f, 29.411f, nullptr},
    {59.694f, -293.137f, 24.670f, nullptr},  {41.342f, -293.374f, 17.193f, nullptr},
    {22.388f, -299.599f, 14.204f, nullptr}
};

BattleBotPath vPath_AV_AllianceCrossroads3_To_SnowfallGraveyard = {
    {-141.090f, -248.599f, 6.746f, nullptr},  {-147.551f, -233.354f, 9.675f, nullptr},
    {-153.353f, -219.665f, 17.267f, nullptr}, {-159.091f, -205.990f, 26.091f, nullptr},
    {-164.041f, -188.716f, 35.813f, nullptr}, {-170.634f, -166.838f, 51.540f, nullptr},
    {-183.338f, -154.159f, 64.252f, nullptr}, {-193.333f, -139.166f, 74.581f, nullptr},
    {-199.853f, -124.194f, 78.247f, nullptr}
};

BattleBotPath vPath_AV_AllianceCaptain_To_AllianceCrossroad3 = {
    {31.023f, -290.783f, 15.966f, nullptr},   {31.857f, -270.165f, 16.040f, nullptr},
    {26.531f, -242.488f, 14.158f, nullptr},   {3.448f, -241.318f, 11.900f, nullptr},
    {-24.158f, -233.744f, 9.802f, nullptr},   {-55.556f, -235.327f, 10.038f, nullptr},
    {-93.670f, -255.273f, 6.264f, nullptr},   {-117.164f, -263.636f, 6.363f, nullptr}
};

BattleBotPath vPath_AV_AllianceCaptain_To_HordeCrossroad3 = {
    {31.023f, -290.783f, 15.966f, nullptr}, {31.857f, -270.165f, 16.040f, nullptr},
    {26.531f, -242.488f, 14.158f, nullptr}, {3.448f, -241.318f, 11.900f, nullptr},
    {-24.158f, -233.744f, 9.802f, nullptr}, {-55.556f, -235.327f, 10.038f, nullptr},
    {-93.670f, -255.273f, 6.264f, nullptr}, {-117.164f, -263.636f, 6.363f, nullptr},
    {-154.433f, -272.428f, 8.016f, nullptr},  {-165.219f, -277.141f, 9.138f, nullptr},
    {-174.154f, -281.561f, 7.062f, nullptr},  {-189.765f, -290.755f, 6.668f, nullptr},
    {-213.121f, -303.227f, 6.668f, nullptr},  {-240.497f, -315.013f, 6.668f, nullptr},
    {-260.829f, -329.400f, 6.677f, nullptr},  {-280.652f, -344.530f, 6.668f, nullptr},
    {-305.708f, -363.655f, 6.668f, nullptr},  {-326.363f, -377.530f, 6.668f, nullptr},
    {-347.706f, -377.546f, 11.493f, nullptr}, {-361.965f, -373.012f, 13.904f, nullptr},
    {-379.646f, -367.389f, 16.907f, nullptr}, {-399.610f, -353.045f, 17.793f, nullptr},
    {-411.324f, -335.019f, 17.564f, nullptr}, {-421.800f, -316.128f, 17.843f, nullptr},
    {-435.855f, -293.863f, 19.553f, nullptr}, {-454.279f, -277.457f, 21.943f, nullptr},
    {-473.868f, -280.536f, 24.837f, nullptr}, {-492.305f, -289.846f, 29.787f, nullptr},
    {-504.724f, -313.745f, 31.938f, nullptr}, {-518.431f, -333.087f, 34.017f, nullptr}
};

BattleBotPath vPath_AV_StoneheartBunker_To_HordeCrossroad3 = {
    {-507.656f, -342.031f, 33.079f, nullptr}, {-490.580f, -348.193f, 29.170f, nullptr},
    {-458.194f, -343.101f, 31.685f, nullptr}, {-441.632f, -329.773f, 19.349f, nullptr},
    {-429.951f, -333.153f, 18.078f, nullptr}, {-415.858f, -341.834f, 17.865f, nullptr},
    {-406.698f, -361.322f, 17.764f, nullptr}, {-394.097f, -376.775f, 16.309f, nullptr},
    {-380.107f, -393.161f, 10.662f, nullptr}, {-359.474f, -405.379f, 10.437f, nullptr},
    {-343.166f, -415.036f, 10.177f, nullptr}, {-328.328f, -423.823f, 11.057f, nullptr},
    {-315.454f, -431.447f, 17.709f, nullptr}, {-296.180f, -449.228f, 22.316f, nullptr},
    {-272.700f, -459.303f, 28.764f, nullptr}, {-262.987f, -457.030f, 30.248f, nullptr},
    {-244.145f, -452.620f, 25.754f, nullptr}, {-221.311f, -448.195f, 25.166f, nullptr},
    {-201.762f, -457.441f, 27.413f, nullptr}, {-172.130f, -474.654f, 28.884f, nullptr},
    {-153.135f, -480.692f, 30.459f, nullptr}, {-137.077f, -478.766f, 28.798f, nullptr}
};

BattleBotPath vPath_AV_AllianceCrossroad1_To_AllianceMine = {
    {414.329f, -386.483f, -1.244f, nullptr}, {428.252f, -380.010f, -1.244f, nullptr},
    {446.203f, -372.263f, -1.244f, nullptr}, {468.352f, -360.936f, -1.244f, nullptr},
    {490.502f, -344.252f, -1.228f, nullptr}, {515.565f, -328.078f, -1.085f, nullptr},
    {531.431f, -323.435f, 1.906f, nullptr},  {548.612f, -324.795f, 10.162f, nullptr},
    {565.412f, -326.485f, 20.217f, nullptr}, {579.313f, -331.417f, 28.435f, nullptr},
    {593.026f, -336.281f, 30.215f, nullptr}, {614.580f, -331.387f, 30.236f, nullptr},
    {626.524f, -309.520f, 30.375f, nullptr}, {642.822f, -290.896f, 30.201f, nullptr},
    {661.428f, -285.810f, 29.862f, nullptr}, {670.488f, -281.637f, 27.951f, nullptr},
    {687.522f, -273.793f, 23.510f, nullptr}, {706.938f, -272.231f, 31.122f, nullptr},
    {725.715f, -281.845f, 40.529f, nullptr}, {733.208f, -296.224f, 47.418f, nullptr},
    {742.182f, -308.196f, 52.947f, nullptr}, {749.742f, -319.208f, 56.275f, nullptr},
    {760.992f, -335.660f, 60.279f, nullptr}, {783.734f, -342.468f, 61.410f, nullptr},
    {791.843f, -330.986f, 63.040f, nullptr}, {800.683f, -338.452f, 63.286f, nullptr},
    {812.383f, -337.218f, 64.698f, nullptr}, {826.326f, -331.789f, 64.492f, nullptr},
    {839.641f, -338.601f, 65.461f, nullptr}, {851.763f, -345.123f, 65.935f, nullptr},
    {871.511f, -345.464f, 64.947f, nullptr}, {882.320f, -340.819f, 66.864f, nullptr},
    {898.911f, -333.166f, 67.532f, nullptr}, {910.825f, -334.185f, 66.889f, nullptr},
    {922.109f, -336.746f, 66.120f, nullptr}, {929.915f, -353.314f, 65.902f, nullptr},
    {918.736f, -367.359f, 66.307f, nullptr}, {920.196f, -380.444f, 62.599f, nullptr},
    {920.625f, -400.310f, 59.454f, nullptr}, {920.521f, -410.085f, 57.002f, nullptr},
    {917.319f, -424.261f, 56.972f, nullptr}, {909.302f, -429.930f, 58.459f, nullptr},
    {893.164f, -430.083f, 55.782f, nullptr}, {873.846f, -425.108f, 51.387f, nullptr},
    {860.920f, -421.705f, 51.032f, nullptr}, {839.651f, -412.104f, 47.572f, nullptr},
    {831.515f, -410.477f, 47.778f, nullptr}
};
//* ALLIANCE SIDE WAYPOINTS *//

//* HORDE SIDE WAYPOINTS *//
BattleBotPath vPath_AV_HordeSpawn_To_MainRoad = {
    {-1366.182f, -532.170f, 53.354f, nullptr}, {-1325.007f, -516.055f, 51.554f, nullptr},
    {-1273.492f, -514.574f, 50.360f, nullptr}, {-1232.875f, -515.097f, 51.085f, nullptr},
    {-1201.299f, -500.807f, 51.665f, nullptr}, {-1161.199f, -476.367f, 54.956f, nullptr},
    {-1135.679f, -469.551f, 56.934f, nullptr}, {-1113.439f, -458.271f, 52.196f, nullptr},
    {-1086.750f, -444.735f, 52.903f, nullptr}, {-1061.950f, -434.380f, 51.396f, nullptr},
    {-1031.777f, -424.596f, 51.262f, nullptr}, {-967.556f, -399.110f, 49.213f, nullptr}
};

BattleBotPath vPath_AV_SnowfallGraveyard_To_HordeCaptain = {
    {-213.992f, -103.451f, 79.389f, nullptr}, {-222.690f, -95.820f, 77.588f, nullptr},
    {-237.377f, -88.173f, 65.871f, nullptr},  {-253.605f, -85.059f, 56.342f, nullptr},
    {-272.886f, -94.676f, 42.306f, nullptr},  {-289.627f, -108.123f, 26.978f, nullptr},
    {-304.265f, -105.120f, 20.341f, nullptr}, {-316.857f, -92.162f, 22.999f, nullptr},
    {-332.066f, -75.537f, 27.062f, nullptr},  {-358.184f, -76.459f, 27.212f, nullptr},
    {-388.166f, -81.693f, 23.836f, nullptr},  {-407.733f, -90.216f, 23.385f, nullptr},
    {-420.646f, -122.109f, 23.955f, nullptr}, {-418.916f, -143.640f, 24.135f, nullptr},
    {-419.211f, -171.836f, 24.088f, nullptr}, {-425.798f, -195.843f, 26.290f, nullptr},
    {-445.352f, -195.483f, 35.300f, nullptr}, {-464.614f, -194.387f, 49.409f, nullptr},
    {-477.910f, -193.219f, 54.985f, nullptr}, {-488.230f, -187.985f, 56.729f, nullptr}
};

BattleBotPath vPath_AV_HordeCrossroad3_To_IcebloodTower = {
    {-533.792f, -341.435f, 35.860f, nullptr}, {-551.527f, -332.298f, 38.432f, nullptr},
    {-574.093f, -312.653f, 44.791f, nullptr}
};

BattleBotPath vPath_AV_IcebloodTower_To_HordeCaptain = {
    {-569.690f, -295.928f, 49.096f, nullptr}, {-559.809f, -282.641f, 52.074f, nullptr},
    {-546.890f, -261.488f, 53.194f, nullptr}, {-529.471f, -236.931f, 56.746f, nullptr},
    {-518.182f, -222.736f, 56.922f, nullptr}, {-500.372f, -205.938f, 57.364f, nullptr},
    {-494.455f, -190.473f, 57.190f, nullptr}
};

BattleBotPath vPath_AV_IcebloodTower_To_IcebloodGrave = {
    {-584.305f, -313.025f, 47.651f, nullptr}, {-600.831f, -327.032f, 51.026f, nullptr},
    {-613.276f, -343.187f, 54.958f, nullptr}, {-625.873f, -364.812f, 56.829f, nullptr},
    {-625.494f, -390.816f, 58.781f, nullptr}
};

BattleBotPath vPath_AV_IcebloodGrave_To_TowerBottom = {
    {-635.524f, -393.738f, 59.527f, nullptr}, {-659.484f, -386.214f, 63.131f, nullptr},
    {-679.221f, -374.851f, 65.710f, nullptr}, {-694.579f, -368.145f, 66.017f, nullptr},
    {-726.698f, -346.235f, 66.804f, nullptr}, {-743.446f, -345.899f, 66.566f, nullptr},
    {-754.564f, -344.804f, 67.422f, nullptr}
};

BattleBotPath vPath_AV_TowerBottom_To_HordeCrossroad1 = {
    {-764.722f, -339.262f, 67.669f, nullptr},  {-777.559f, -338.964f, 66.287f, nullptr},
    {-796.674f, -341.982f, 61.848f, nullptr},  {-812.721f, -346.317f, 53.286f, nullptr},
    {-826.586f, -350.765f, 50.140f, nullptr},  {-842.410f, -355.642f, 49.750f, nullptr},
    {-861.475f, -361.517f, 50.514f, nullptr},  {-878.634f, -366.805f, 49.987f, nullptr},
    {-897.097f, -374.362f, 48.931f, nullptr},  {-920.177f, -383.808f, 49.487f, nullptr},
    {-947.087f, -392.660f, 48.533f, nullptr},  {-977.268f, -395.606f, 49.426f, nullptr},
    {-993.685f, -394.251f, 50.180f, nullptr},  {-1016.760f, -390.774f, 50.955f, nullptr},
    {-1042.994f, -383.854f, 50.904f, nullptr}, {-1066.925f, -377.541f, 52.535f, nullptr},
    {-1103.309f, -365.939f, 51.502f, nullptr}, {-1127.469f, -354.968f, 51.502f, nullptr}
};

BattleBotPath vPath_AV_HordeCrossroad1_To_FrostwolfGrave = {
    {-1127.565f, -340.254f, 51.753f, nullptr}, {-1112.843f, -337.645f, 53.368f, nullptr},
    {-1089.873f, -334.993f, 54.580f, nullptr}
};

BattleBotPath vPath_AV_HordeCrossroad1_To_HordeFortress = {
    {-1140.070f, -349.834f, 51.090f, nullptr}, {-1161.807f, -352.447f, 51.782f, nullptr},
    {-1182.047f, -361.856f, 52.458f, nullptr}, {-1203.318f, -365.951f, 54.427f, nullptr},
    {-1228.105f, -367.462f, 58.155f, nullptr}, {-1243.013f, -357.409f, 59.866f, nullptr},
    {-1245.382f, -337.206f, 59.322f, nullptr}, {-1236.790f, -323.051f, 60.500f, nullptr},
    {-1227.642f, -311.981f, 63.269f, nullptr}, {-1217.120f, -299.546f, 69.058f, nullptr},
    {-1207.536f, -288.218f, 71.742f, nullptr}, {-1198.808f, -270.859f, 72.431f, nullptr},
    {-1203.695f, -255.038f, 72.498f, nullptr}, {-1220.292f, -252.715f, 73.243f, nullptr},
    {-1236.539f, -252.215f, 73.326f, nullptr}, {-1246.512f, -257.577f, 73.326f, nullptr},
    {-1257.051f, -272.847f, 73.018f, nullptr}, {-1265.600f, -284.769f, 77.939f, nullptr},
    {-1282.656f, -290.696f, 88.334f, nullptr}, {-1292.589f, -290.809f, 90.446f, nullptr},
    {-1307.385f, -290.950f, 90.681f, nullptr}, {-1318.955f, -291.061f, 90.451f, nullptr},
    {-1332.717f, -291.117f, 90.806f, nullptr}, {-1346.880f, -287.015f, 91.066f, nullptr}
};

BattleBotPath vPath_AV_FrostwolfGrave_To_HordeMine = {
    {-1075.070f, -332.081f, 55.758f, nullptr}, {-1055.926f, -326.469f, 57.026f, nullptr},
    {-1036.115f, -328.239f, 59.368f, nullptr}, {-1018.217f, -332.306f, 59.335f, nullptr},
    {-990.396f, -337.397f, 58.342f, nullptr},  {-963.987f, -335.529f, 60.945f, nullptr},
    {-954.477f, -321.258f, 63.429f, nullptr},  {-951.052f, -301.476f, 64.761f, nullptr},
    {-955.257f, -282.794f, 63.683f, nullptr},  {-960.355f, -261.040f, 64.498f, nullptr},
    {-967.410f, -230.933f, 67.408f, nullptr},  {-967.187f, -207.444f, 68.924f, nullptr},
    // The entrance is still 165 yards from the foreman. Follow the lower tunnel until MoveNear can take over.
    {-951.511f, -181.242f, 65.529f, nullptr},  {-919.089f, -148.021f, 62.032f, nullptr},
};
//* HORDE SIDE WAYPOINTS *//

BattleBotPath vPath_EY_Horde_Spawn_to_Crossroad1Horde = {
    {1809.102f, 1540.854f, 1267.142f, nullptr}, {1832.335f, 1539.495f, 1256.417f, nullptr},
    {1846.995f, 1539.792f, 1243.077f, nullptr}, {1846.243f, 1530.716f, 1238.477f, nullptr},
    {1883.154f, 1532.143f, 1202.143f, nullptr}, {1941.452f, 1549.086f, 1176.700f, nullptr}};

BattleBotPath vPath_EY_Horde_Crossroad1Horde_to_Crossroad2Horde = {{1951.647f, 1545.187f, 1174.831f, nullptr},
                                                                   {1992.266f, 1546.962f, 1169.816f, nullptr},
                                                                   {2045.865f, 1543.925f, 1163.759f, nullptr}};

BattleBotPath vPath_EY_Crossroad1Horde_to_Blood_Elf_Tower = {{1952.907f, 1539.857f, 1174.638f, nullptr},
                                                             {2000.130f, 1508.182f, 1169.778f, nullptr},
                                                             {2044.239f, 1483.860f, 1166.165f, nullptr},
                                                             {2048.773f, 1389.578f, 1193.903f, nullptr}};

BattleBotPath vPath_EY_Crossroad1Horde_to_Fel_Reaver_Ruins = {{1944.301f, 1557.170f, 1176.370f, nullptr},
                                                              {1992.953f, 1625.188f, 1173.616f, nullptr},
                                                              {2040.421f, 1676.989f, 1177.079f, nullptr},
                                                              {2045.527f, 1736.398f, 1189.661f, nullptr}};

BattleBotPath vPath_EY_Crossroad2Horde_to_Blood_Elf_Tower = {{2049.363f, 1532.337f, 1163.178f, nullptr},
                                                             {2050.149f, 1484.721f, 1165.099f, nullptr},
                                                             {2046.865f, 1423.937f, 1188.882f, nullptr},
                                                             {2048.478f, 1389.491f, 1193.878f, nullptr}};

BattleBotPath vPath_EY_Crossroad2Horde_to_Fel_Reaver_Ruins = {{2052.267f, 1555.692f, 1163.147f, nullptr},
                                                              {2047.684f, 1614.272f, 1165.397f, nullptr},
                                                              {2045.993f, 1668.937f, 1174.978f, nullptr},
                                                              {2044.286f, 1733.128f, 1189.739f, nullptr}};

BattleBotPath vPath_EY_Crossroad2Horde_to_Flag = {{2059.276f, 1546.143f, 1162.394f, nullptr},
                                                  {2115.978f, 1559.244f, 1156.362f, nullptr},
                                                  {2149.140f, 1556.570f, 1158.412f, nullptr},
                                                  {2170.601f, 1567.113f, 1159.456f, nullptr}};

BattleBotPath vPath_EY_Alliance_Spawn_to_Crossroad1Alliance = {
    {2502.110f, 1604.330f, 1260.750f, nullptr}, {2497.077f, 1596.198f, 1257.302f, nullptr},
    {2483.930f, 1597.062f, 1244.660f, nullptr}, {2486.549f, 1617.651f, 1225.837f, nullptr},
    {2449.150f, 1601.792f, 1201.552f, nullptr}, {2395.737f, 1588.287f, 1176.570f, nullptr}};

BattleBotPath vPath_EY_Alliance_Crossroad1Alliance_to_Crossroad2Alliance = {
    {2380.262f, 1586.757f, 1173.567f, nullptr},
    {2333.956f, 1586.052f, 1169.873f, nullptr},
    {2291.210f, 1591.435f, 1166.048f, nullptr},
};

BattleBotPath vPath_EY_Crossroad1Alliance_to_Mage_Tower = {{2380.973f, 1593.445f, 1173.189f, nullptr},
                                                           {2335.762f, 1621.922f, 1169.007f, nullptr},
                                                           {2293.526f, 1643.972f, 1166.501f, nullptr},
                                                           {2288.198f, 1688.568f, 1172.790f, nullptr},
                                                           {2284.286f, 1737.889f, 1189.708f, nullptr}};

BattleBotPath vPath_EY_Crossroad1Alliance_to_Draenei_Ruins = {{2388.687f, 1576.089f, 1175.975f, nullptr},
                                                              {2354.921f, 1522.763f, 1176.060f, nullptr},
                                                              {2300.056f, 1459.208f, 1184.181f, nullptr},
                                                              {2289.880f, 1415.640f, 1196.755f, nullptr},
                                                              {2279.870f, 1387.461f, 1195.003f, nullptr}};

BattleBotPath vPath_EY_Crossroad2Alliance_to_Mage_Tower = {{2282.525f, 1597.721f, 1164.553f, nullptr},
                                                           {2281.028f, 1651.310f, 1165.426f, nullptr},
                                                           {2284.633f, 1736.082f, 1189.708f, nullptr}};

BattleBotPath vPath_EY_Crossroad2Alliance_to_Draenei_Ruins = {{2282.487f, 1581.630f, 1165.318f, nullptr},
                                                              {2284.728f, 1525.618f, 1170.812f, nullptr},
                                                              {2287.697f, 1461.228f, 1183.450f, nullptr},
                                                              {2290.861f, 1413.606f, 1197.115f, nullptr}};

BattleBotPath vPath_EY_Crossroad2Alliance_to_Flag = {{2275.622f, 1586.123f, 1164.469f, nullptr},
                                                     {2221.334f, 1575.123f, 1158.277f, nullptr},
                                                     {2178.372f, 1572.144f, 1159.462f, nullptr}};

BattleBotPath vPath_EY_Draenei_Ruins_to_Blood_Elf_Tower = {
    {2287.925f, 1406.976f, 1197.004f, nullptr}, {2283.283f, 1454.769f, 1184.243f, nullptr},
    {2237.519f, 1398.161f, 1178.191f, nullptr}, {2173.150f, 1388.084f, 1170.185f, nullptr},
    {2105.039f, 1381.507f, 1162.911f, nullptr}, {2074.315f, 1404.387f, 1178.141f, nullptr},
    {2047.649f, 1411.681f, 1192.032f, nullptr}, {2049.197f, 1387.392f, 1193.799f, nullptr}};

BattleBotPath vPath_EY_Fel_Reaver_to_Mage_Tower = {
    {2044.519f, 1726.113f, 1189.395f, nullptr}, {2045.408f, 1682.986f, 1177.574f, nullptr},
    {2097.595f, 1736.117f, 1170.419f, nullptr}, {2158.866f, 1746.998f, 1161.184f, nullptr},
    {2220.635f, 1757.837f, 1151.886f, nullptr}, {2249.922f, 1721.807f, 1161.550f, nullptr},
    {2281.021f, 1694.735f, 1174.020f, nullptr}, {2284.522f, 1728.234f, 1189.015f, nullptr}};

BattleBotPath vPath_IC_Ally_Keep_to_Ally_Front_Crossroad = {
    //{ 351.652f, -834.837f, 48.916f, nullptr },
    {434.768f, -833.976f, 46.090f, nullptr},
    {506.782f, -828.594f, 24.313f, nullptr},
    {524.955f, -799.002f, 19.498f, nullptr}};

BattleBotPath vPath_IC_Ally_Front_Crossroad_to_Workshop = {
    {524.955f, -799.002f, 19.498f, nullptr}, {573.557f, -804.838f, 9.6291f, nullptr},
    {627.977f, -810.197f, 3.5154f, nullptr}, {681.501f, -805.208f, 3.1464f, nullptr},
    {721.905f, -797.917f, 4.5112f, nullptr}, {774.466f, -801.058f, 6.3428f, nullptr}};

BattleBotPath vPath_IC_Ally_Keep_to_Ally_Dock_Crossroad = {{434.768f, -833.976f, 46.090f, nullptr},
                                                           {446.710f, -776.008f, 48.783f, nullptr},
                                                           {463.745f, -742.368f, 48.584f, nullptr},
                                                           {488.201f, -714.563f, 36.564f, nullptr},
                                                           {525.923f, -666.880f, 25.425f, nullptr}};

BattleBotPath vPath_IC_Ally_Front_Crossroad_to_Ally_Dock_Crossroad = {{524.955f, -799.002f, 19.498f, nullptr},
                                                                      {542.225f, -745.142f, 18.348f, nullptr},
                                                                      {545.309f, -712.497f, 22.005f, nullptr},
                                                                      {538.678f, -748.361f, 18.261f, nullptr},
                                                                      {525.923f, -666.880f, 25.425f, nullptr}};

BattleBotPath vPath_IC_Lower_Graveyard_to_Lower_Graveyard_Crossroad = {{443.095f, -310.797f, 51.749f, nullptr},
                                                                       {462.733f, -323.587f, 48.706f, nullptr},
                                                                       {471.540f, -343.914f, 40.706f, nullptr},
                                                                       {475.622f, -360.728f, 34.384f, nullptr},
                                                                       {484.458f, -379.796f, 33.122f, nullptr}};

BattleBotPath vPath_IC_Lower_Graveyard_Crossroad_to_Ally_Docks_Crossroad = {
    {484.458f, -379.796f, 33.122f, nullptr}, {509.786f, -380.592f, 33.122f, nullptr},
    {532.549f, -381.576f, 33.122f, nullptr}, {553.506f, -386.102f, 33.507f, nullptr},
    {580.533f, -398.536f, 33.416f, nullptr}, {605.112f, -409.843f, 33.121f, nullptr},
    {619.212f, -419.169f, 33.121f, nullptr}, {631.702f, -428.763f, 33.070f, nullptr},
    {648.483f, -444.714f, 28.629f, nullptr}};

BattleBotPath vPath_IC_Lower_Graveyard_Crossroad_to_Ally_Docks_Second_Crossroad = {
    {484.458f, -379.796f, 33.122f, nullptr}, {470.771f, -394.789f, 33.112f, nullptr},
    {461.191f, -409.475f, 33.120f, nullptr}, {452.794f, -431.842f, 33.120f, nullptr},
    {452.794f, -456.896f, 33.658f, nullptr}, {453.279f, -481.742f, 33.052f, nullptr},
    {453.621f, -504.979f, 32.956f, nullptr}, {452.006f, -526.792f, 32.221f, nullptr},
    {453.150f, -548.212f, 29.133f, nullptr}, {455.224f, -571.323f, 26.119f, nullptr},
    {465.486f, -585.424f, 25.756f, nullptr}, {475.366f, -598.414f, 25.784f, nullptr},
    {477.702f, -605.757f, 25.714f, nullptr}};

BattleBotPath vPath_IC_Ally_Dock_Crossroad_to_Ally_Docks_Second_Crossroad = {{525.923f, -666.880f, 25.425f, nullptr},
                                                                             {497.190f, -630.709f, 25.626f, nullptr},
                                                                             {477.702f, -605.757f, 25.714f, nullptr}};

BattleBotPath vPath_IC_Ally_Docks_Second_Crossroad_to_Ally_Docks_Crossroad = {{477.702f, -605.757f, 25.714f, nullptr},
                                                                              {493.697f, -555.838f, 26.014f, nullptr},
                                                                              {522.939f, -525.199f, 26.014f, nullptr},
                                                                              {580.398f, -486.274f, 26.013f, nullptr},
                                                                              {650.132f, -445.811f, 28.503f, nullptr}};

BattleBotPath vPath_IC_Ally_Docks_Crossroad_to_Docks_Flag = {{650.132f, -445.811f, 28.503f, nullptr},
                                                             {690.527f, -452.961f, 18.039f, nullptr},
                                                             {706.813f, -430.003f, 13.797f, nullptr},
                                                             {726.427f, -364.849f, 17.815f, nullptr}};

BattleBotPath vPath_IC_Docks_Graveyard_to_Docks_Flag = {
    {638.142f, -283.782f, 11.512f, nullptr}, {655.760f, -284.433f, 13.220f, nullptr},
    {661.656f, -299.912f, 12.756f, nullptr}, {675.068f, -317.192f, 12.627f, nullptr},
    {692.712f, -323.866f, 12.686f, nullptr}, {712.968f, -341.285f, 13.350f, nullptr},
    {726.427f, -364.849f, 17.815f, nullptr}};

BattleBotPath vPath_IC_Ally_Keep_to_Quarry_Crossroad = {
    {320.547f, -919.896f, 48.481f, nullptr}, {335.384f, -922.371f, 49.518f, nullptr},
    {353.471f, -920.316f, 48.660f, nullptr}, {353.305f, -958.823f, 47.665f, nullptr},
    {369.196f, -989.960f, 37.719f, nullptr}, {380.671f, -1023.51f, 29.369f, nullptr}};

BattleBotPath vPath_IC_Quarry_Crossroad_to_Quarry_Flag = {
    {380.671f, -1023.51f, 29.369f, nullptr}, {361.584f, -1052.89f, 27.445f, nullptr},
    {341.853f, -1070.17f, 24.024f, nullptr}, {295.845f, -1075.22f, 16.164f, nullptr},
    {253.030f, -1094.06f, 4.1517f, nullptr}, {211.391f, -1121.80f, 1.9591f, nullptr},
    {187.836f, -1155.66f, 1.9749f, nullptr}, {221.193f, -1186.87f, 8.0247f, nullptr},
    {249.181f, -1162.09f, 16.687f, nullptr}};

BattleBotPath vPath_IC_Ally_Front_Crossroad_to_Hangar_First_Crossroad = {{524.955f, -799.002f, 19.498f, nullptr},
                                                                         {512.563f, -840.166f, 23.913f, nullptr},
                                                                         {513.418f, -877.726f, 26.333f, nullptr},
                                                                         {512.962f, -945.951f, 39.382f, nullptr}};

BattleBotPath vPath_IC_Ally_Keep_to_Hangar_First_Crossroad = {{434.768f, -833.976f, 46.090f, nullptr},
                                                              {486.355f, -909.736f, 26.112f, nullptr},
                                                              {512.962f, -945.951f, 39.382f, nullptr}};

BattleBotPath vPath_IC_Hangar_First_Crossroad_to_Hangar_Second_Crossroad = {{512.962f, -945.951f, 39.382f, nullptr},
                                                                            {499.525f, -985.850f, 47.659f, nullptr},
                                                                            {492.794f, -1016.36f, 49.834f, nullptr},
                                                                            {481.738f, -1052.67f, 60.190f, nullptr}};

BattleBotPath vPath_IC_Quarry_Crossroad_to_Hangar_Second_Crossroad = {{380.671f, -1023.51f, 29.369f, nullptr},
                                                                      {430.997f, -1021.72f, 31.021f, nullptr},
                                                                      {439.528f, -1044.88f, 41.827f, nullptr},
                                                                      {455.062f, -1060.67f, 67.209f, nullptr},
                                                                      {481.738f, -1052.67f, 60.190f, nullptr}};

BattleBotPath vPath_IC_Hangar_Second_Crossroad_to_Hangar_Flag = {
    // Both lower roads end at this bend. Without a shared waypoint the nearest leg
    // from here points downhill, even for an objective at the top of the ramp.
    vPath_IC_Hangar_First_Crossroad_to_Hangar_Second_Crossroad.back(),
    {508.945f, -1103.30f, 79.054f, nullptr}, {536.397f, -1145.79f, 95.478f, nullptr},
    {573.242f, -1138.19f, 109.26f, nullptr}, {609.051f, -1112.93f, 128.31f, nullptr},
    {645.569f, -1094.58f, 132.13f, nullptr}, {689.621f, -1068.33f, 132.87f, nullptr},
    {730.045f, -1042.67f, 133.03f, nullptr}, {755.322f, -1030.28f, 133.30f, nullptr},
    {801.685f, -1005.46f, 132.39f, nullptr}, {806.404f, -1001.709f, 132.382f, nullptr}};

BattleBotPath vPath_IC_Horde_Keep_to_Horde_Front_Crossroad = {{1128.646f, -763.221f, 48.385f, nullptr},
                                                              {1091.273f, -763.619f, 42.352f, nullptr},
                                                              {1032.825f, -763.024f, 30.420f, nullptr},
                                                              {991.4235f, -807.672f, 21.788f, nullptr}};

BattleBotPath vPath_IC_Horde_Front_Crossroad_to_Horde_Hangar_Crossroad = {{991.4235f, -807.672f, 21.788f, nullptr},
                                                                          {999.1844f, -855.182f, 21.484f, nullptr},
                                                                          {1012.089f, -923.098f, 19.296f, nullptr}};

BattleBotPath vPath_IC_Horde_Keep_to_Horde_Hangar_Crossroad = {{1128.646f, -763.221f, 48.385f, nullptr},
                                                               {1121.090f, -816.666f, 49.008f, nullptr},
                                                               {1107.106f, -851.459f, 48.804f, nullptr},
                                                               {1072.313f, -888.355f, 30.853f, nullptr},
                                                               {1012.089f, -923.098f, 19.296f, nullptr}};

BattleBotPath vPath_IC_Horde_Hangar_Crossroad_to_Hangar_Flag = {
    {1001.745f, -973.174f, 15.784f, nullptr},  {1015.437f, -1019.47f, 15.578f, nullptr},
    {1009.622f, -1067.78f, 15.777f, nullptr},  {988.0692f, -1113.32f, 18.254f, nullptr},
    {943.7221f, -1134.50f, 32.296f, nullptr},  {892.2205f, -1115.16f, 63.319f, nullptr},
    {849.6576f, -1090.88f, 91.943f, nullptr},  {814.9168f, -1056.42f, 117.275f, nullptr},
    {799.0856f, -1034.62f, 129.000f, nullptr}, {801.685f, -1005.46f, 132.39f, nullptr}};

BattleBotPath vPath_IC_Horde_Keep_to_Horde_Dock_Crossroad = {{1128.646f, -763.221f, 48.385f, nullptr},
                                                             {1116.203f, -723.328f, 48.655f, nullptr},
                                                             {1093.246f, -696.880f, 37.041f, nullptr},
                                                             {1034.226f, -653.581f, 24.432f, nullptr}};

BattleBotPath vPath_IC_Horde_Front_Crossroad_to_Horde_Dock_Crossroad = {{991.4235f, -807.672f, 21.788f, nullptr},
                                                                        {1025.305f, -757.165f, 29.241f, nullptr},
                                                                        {1029.308f, -710.366f, 26.366f, nullptr},
                                                                        {1034.226f, -653.581f, 24.432f, nullptr}};

BattleBotPath vPath_IC_Horde_Dock_Crossroad_to_Refinery_Crossroad = {{1034.226f, -653.581f, 24.432f, nullptr},
                                                                     {1102.358f, -617.505f, 5.4963f, nullptr},
                                                                     {1116.255f, -580.956f, 18.184f, nullptr},
                                                                     {1114.414f, -546.731f, 23.422f, nullptr},
                                                                     {1148.358f, -503.947f, 23.423f, nullptr}};

BattleBotPath vPath_IC_Refinery_Crossroad_to_Refinery_Base = {{1148.358f, -503.947f, 23.423f, nullptr},
                                                              {1201.885f, -500.425f, 4.7262f, nullptr},
                                                              {1240.595f, -471.971f, 0.8933f, nullptr},
                                                              {1265.993f, -435.419f, 10.669f, nullptr}};

BattleBotPath vPath_IC_Horde_Side_Gate_to_Refinery_Base = {
    {1218.676f, -660.487f, 47.870f, nullptr}, {1211.677f, -626.181f, 46.085f, nullptr},
    {1212.720f, -562.300f, 19.514f, nullptr}, {1238.803f, -538.997f, 3.9892f, nullptr},
    {1248.875f, -482.852f, 0.8933f, nullptr}, {1265.993f, -435.419f, 10.669f, nullptr}};

BattleBotPath vPath_IC_Refinery_Crossroad_to_Docks_Crossroad = {
    {1148.358f, -503.947f, 23.423f, nullptr}, {1127.010f, -469.451f, 23.422f, nullptr},
    {1100.976f, -431.146f, 21.312f, nullptr}, {1053.812f, -405.457f, 12.749f, nullptr},
    {1005.570f, -375.439f, 12.695f, nullptr}, {963.4349f, -353.282f, 12.356f, nullptr},
    {907.1394f, -380.470f, 11.912f, nullptr}};

BattleBotPath vPath_IC_Horde_Dock_Crossroad_to_Docks_Crossroad = {
    {1034.226f, -653.581f, 24.432f, nullptr}, {1013.435f, -622.066f, 24.486f, nullptr},
    {988.1990f, -547.937f, 24.424f, nullptr}, {982.4955f, -508.332f, 24.524f, nullptr},
    {982.5065f, -462.920f, 16.833f, nullptr}, {948.8842f, -421.200f, 16.877f, nullptr},
    {907.1394f, -380.470f, 11.912f, nullptr}};

BattleBotPath vPath_IC_Docks_Crossroad_to_Docks_Flag = {{907.1394f, -380.470f, 11.912f, nullptr},
                                                        {851.5726f, -382.503f, 11.906f, nullptr},
                                                        {808.1441f, -381.199f, 11.906f, nullptr},
                                                        {761.1740f, -381.854f, 14.504f, nullptr},
                                                        {726.427f, -364.849f, 17.815f, nullptr}};

BattleBotPath vPath_IC_Horde_Front_Crossroad_to_Workshop = {
    {991.4235f, -807.672f, 21.788f, nullptr}, {944.5518f, -800.344f, 13.155f, nullptr},
    {907.1300f, -798.892f, 8.3237f, nullptr}, {842.9721f, -795.224f, 5.2007f, nullptr},
    {804.5959f, -794.269f, 5.9836f, nullptr}, {774.466f, -801.058f, 6.3428f, nullptr}};

BattleBotPath vPath_IC_Central_Graveyard_to_Workshop = {
    {775.377f, -664.151f, 8.388f, nullptr}, {776.299f, -684.079f, 5.036f, nullptr},
    {777.451f, -707.525f, 0.051f, nullptr}, {779.059f, -734.611f, 1.695f, nullptr},
    {779.643f, -767.010f, 4.843f, nullptr}, {774.466f, -801.058f, 6.3428f, nullptr}};

BattleBotPath vPath_IC_Horde_East_Gate_to_Horde_Keep = {
    {1216.1918f, -864.922f, 48.852f, nullptr}, {1197.3117f, -866.054f, 48.916f, nullptr},
    {1174.195f, -867.931f, 48.621f, nullptr},  {1149.671f, -869.240f, 48.096f, nullptr},
    {1128.257f, -860.087f, 49.562f, nullptr},  {1118.730f, -829.959f, 49.074f, nullptr},
    {1123.201f, -806.498f, 48.896f, nullptr},  {1129.685f, -787.156f, 48.680f, nullptr},
    {1128.646f, -763.221f, 48.385f, nullptr}};

BattleBotPath vPath_IC_Workshop_to_Workshop_Keep = {{773.792f, -825.637f, 8.127f, nullptr},
                                                    {772.706f, -841.881f, 11.622f, nullptr},
                                                    {773.057f, -859.936f, 12.418f, nullptr}};

BattleBotPath vPath_IC_Alliance_Base = {
    {402.020f, -832.289f, 48.627f, nullptr}, {384.784f, -832.551f, 48.830f, nullptr},
    {369.413f, -832.480f, 48.916f, nullptr}, {346.677f, -832.355f, 48.916f, nullptr},
    {326.296f, -832.189f, 48.916f, nullptr}, {311.174f, -832.204f, 48.916f, nullptr},
};

BattleBotPath vPath_IC_Horde_Base = {
    {1158.652f, -762.680f, 48.628f, nullptr}, {1171.598f, -762.628f, 48.649f, nullptr},
    {1189.102f, -763.484f, 48.915f, nullptr}, {1208.599f, -764.332f, 48.915f, nullptr},
    {1227.592f, -764.782f, 48.915f, nullptr}, {1253.676f, -765.441f, 48.915f, nullptr},
};

BattleBotPath vPath_IC_Workshop_to_North_West = {
    {786.051f, -801.798f, 5.968f, nullptr},   {801.767f, -800.845f, 6.201f, nullptr},
    {830.190f, -800.059f, 5.163f, nullptr},   {858.827f, -797.691f, 5.602f, nullptr},
    {881.579f, -795.190f, 6.441f, nullptr},   {905.796f, -792.252f, 8.008f, nullptr},
    {929.874f, -788.912f, 10.674f, nullptr},  {960.001f, -784.233f, 15.521f, nullptr},
    {991.890f, -780.605f, 22.402f, nullptr},  {1014.062f, -761.863f, 28.672f, nullptr},
    {1019.925f, -730.822f, 27.421f, nullptr}, {1022.320f, -698.581f, 25.993f, nullptr},
    {1022.539f, -665.405f, 24.574f, nullptr}, {1016.279f, -632.780f, 24.487f, nullptr},
    {1004.839f, -602.680f, 24.501f, nullptr}, {992.826f, -567.833f, 24.558f, nullptr},
    {984.998f, -535.303f, 24.485f, nullptr},
};

BattleBotPath vPath_IC_South_West_Crossroads = {
    {528.932f, -667.953f, 25.413f, nullptr}, {514.800f, -650.381f, 26.171f, nullptr},
    {488.367f, -621.869f, 25.820f, nullptr}, {479.491f, -594.284f, 26.095f, nullptr},
    {498.094f, -557.031f, 26.015f, nullptr}, {528.272f, -528.761f, 26.015f, nullptr},
    {595.746f, -480.009f, 26.007f, nullptr}, {632.156f, -458.182f, 27.416f, nullptr},
    {656.013f, -446.685f, 28.003f, nullptr},
};

BattleBotPath vPath_IC_Hanger_to_Workshop = {
    {808.923f, -1003.441f, 132.380f, nullptr}, {804.031f, -1002.785f, 132.382f, nullptr},
    {798.466f, -1021.472f, 132.292f, nullptr}, {795.472f, -1031.693f, 130.232f, nullptr},
    {804.631f, -1042.672f, 125.310f, nullptr}, {827.549f, -1061.778f, 111.276f, nullptr},
    {847.424f, -1077.930f, 98.061f, nullptr},  {868.225f, -1091.563f, 83.794f, nullptr},
    {894.100f, -1104.828f, 66.570f, nullptr},  {923.615f, -1117.689f, 47.391f, nullptr},
    {954.614f, -1119.716f, 27.880f, nullptr},  {970.397f, -1116.281f, 22.124f, nullptr},
    {985.906f, -1105.714f, 18.572f, nullptr},  {996.308f, -1090.605f, 17.669f, nullptr},
    {1003.693f, -1072.916f, 16.583f, nullptr}, {1008.660f, -1051.310f, 15.970f, nullptr},
    {1008.437f, -1026.678f, 15.623f, nullptr}, {1000.103f, -999.047f, 16.487f, nullptr},
    {988.412f, -971.096f, 17.796f, nullptr},   {971.503f, -945.742f, 14.438f, nullptr},
    {947.420f, -931.306f, 13.209f, nullptr},   {922.920f, -916.960f, 10.859f, nullptr},
    {901.607f, -902.203f, 9.854f, nullptr},    {881.932f, -882.226f, 7.848f, nullptr},
    {861.795f, -862.477f, 6.731f, nullptr},    {844.186f, -845.952f, 6.192f, nullptr},
    {826.565f, -826.551f, 5.171f, nullptr},    {809.497f, -815.351f, 6.179f, nullptr},
    {790.787f, -809.678f, 6.450f, nullptr},
};

std::vector<BattleBotPath*> const vPaths_WS = {
    &vPath_WSG_HordeFlagRoom_to_HordeGraveyard,
    &vPath_WSG_HordeGraveyard_to_HordeTunnel,
    &vPath_WSG_HordeTunnel_to_HordeFlagRoom,
    &vPath_WSG_AllianceFlagRoom_to_AllianceGraveyard,
    &vPath_WSG_AllianceGraveyard_to_AllianceTunnel,
    &vPath_WSG_AllianceTunnel_to_AllianceFlagRoom,
    &vPath_WSG_HordeTunnel_to_HordeBaseRoof,
    &vPath_WSG_AllianceTunnel_to_AllianceBaseRoof,
    &vPath_WSG_AllianceTunnel_to_HordeTunnel,
    &vPath_WSG_AllianceGraveyardLower_to_HordeFlagRoom,
    &vPath_WSG_HordeGraveyardLower_to_AllianceFlagRoom,
    &vPath_WSG_HordeGraveyardLower_to_HordeTunnel,
    &vPath_WSG_AllianceGraveyardLower_to_AllianceTunnel,
    &vPath_WSG_AllianceGraveyardJump,
    &vPath_WSG_HordeGraveyardJump
};

std::vector<BattleBotPath*> const vPaths_AB = {
    &vPath_AB_AllianceBase_to_Stables,  &vPath_AB_AllianceBase_to_GoldMine, &vPath_AB_AllianceBase_to_LumberMill,
    &vPath_AB_Stables_to_Blacksmith,    &vPath_AB_HordeBase_to_Farm,        &vPath_AB_HordeBase_to_GoldMine,
    &vPath_AB_HordeBase_to_LumberMill,  &vPath_AB_Farm_to_Blacksmith,       &vPath_AB_Stables_to_GoldMine,
    &vPath_AB_Stables_to_LumberMill,    &vPath_AB_Farm_to_GoldMine,         &vPath_AB_Farm_to_LumberMill,
    &vPath_AB_Blacksmith_to_LumberMill, &vPath_AB_Blacksmith_to_GoldMine,   &vPath_AB_Farm_to_Stable,
};

std::vector<BattleBotPath*> const vPaths_AV = {
    &vPath_AV_AllianceSpawn_To_AllianceCrossroad1,
    &vPath_AV_AllianceFortress_To_AllianceCrossroad1,
    &vPath_AV_AllianceCrossroad1_To_AllianceCrossroad2,
    &vPath_AV_StoneheartGrave_To_AllianceCrossroad2,
    &vPath_AV_AllianceCrossroad2_To_StoneheartBunker,
    &vPath_AV_AllianceCrossroad2_To_AllianceCaptain,
    &vPath_AV_AllianceCaptain_To_HordeCrossroad3,
    &vPath_AV_AllianceCrossroads3_To_SnowfallGraveyard,
    //&vPath_AV_AllianceCaptain_To_AllianceCrossroad3,
    &vPath_AV_StoneheartBunker_To_HordeCrossroad3,
    &vPath_AV_AllianceCrossroad1_To_AllianceMine,
    &vPath_AV_HordeSpawn_To_MainRoad,
    &vPath_AV_SnowfallGraveyard_To_HordeCaptain,
    &vPath_AV_HordeCrossroad3_To_IcebloodTower,
    &vPath_AV_IcebloodTower_To_HordeCaptain,
    &vPath_AV_IcebloodTower_To_IcebloodGrave,
    &vPath_AV_IcebloodGrave_To_TowerBottom,
    &vPath_AV_TowerBottom_To_HordeCrossroad1,
    &vPath_AV_HordeCrossroad1_To_FrostwolfGrave,
    &vPath_AV_HordeCrossroad1_To_HordeFortress,
    &vPath_AV_FrostwolfGrave_To_HordeMine
};

std::vector<BattleBotPath*> const vPaths_EY = {
    &vPath_EY_Horde_Spawn_to_Crossroad1Horde,
    &vPath_EY_Horde_Crossroad1Horde_to_Crossroad2Horde,
    &vPath_EY_Crossroad1Horde_to_Blood_Elf_Tower,
    &vPath_EY_Crossroad1Horde_to_Fel_Reaver_Ruins,
    &vPath_EY_Crossroad2Horde_to_Blood_Elf_Tower,
    &vPath_EY_Crossroad2Horde_to_Fel_Reaver_Ruins,
    &vPath_EY_Crossroad2Horde_to_Flag,
    &vPath_EY_Alliance_Spawn_to_Crossroad1Alliance,
    &vPath_EY_Alliance_Crossroad1Alliance_to_Crossroad2Alliance,
    &vPath_EY_Crossroad1Alliance_to_Mage_Tower,
    &vPath_EY_Crossroad1Alliance_to_Draenei_Ruins,
    &vPath_EY_Crossroad2Alliance_to_Mage_Tower,
    &vPath_EY_Crossroad2Alliance_to_Draenei_Ruins,
    &vPath_EY_Crossroad2Alliance_to_Flag,
    &vPath_EY_Draenei_Ruins_to_Blood_Elf_Tower,
    &vPath_EY_Fel_Reaver_to_Mage_Tower,
};

std::vector<BattleBotPath*> const vPaths_IC = {
    &vPath_IC_Ally_Dock_Crossroad_to_Ally_Docks_Second_Crossroad,
    &vPath_IC_Ally_Docks_Crossroad_to_Docks_Flag,
    &vPath_IC_Ally_Docks_Second_Crossroad_to_Ally_Docks_Crossroad,
    &vPath_IC_Lower_Graveyard_Crossroad_to_Ally_Docks_Crossroad,
    &vPath_IC_Lower_Graveyard_Crossroad_to_Ally_Docks_Second_Crossroad,
    &vPath_IC_Lower_Graveyard_to_Lower_Graveyard_Crossroad,
    &vPath_IC_Ally_Front_Crossroad_to_Ally_Dock_Crossroad,
    &vPath_IC_Ally_Front_Crossroad_to_Hangar_First_Crossroad,
    &vPath_IC_Ally_Front_Crossroad_to_Workshop,
    &vPath_IC_Ally_Keep_to_Ally_Dock_Crossroad,
    &vPath_IC_Ally_Keep_to_Ally_Front_Crossroad,
    &vPath_IC_Ally_Keep_to_Hangar_First_Crossroad,
    &vPath_IC_Ally_Keep_to_Quarry_Crossroad,
    &vPath_IC_Docks_Crossroad_to_Docks_Flag,
    &vPath_IC_Docks_Graveyard_to_Docks_Flag,
    &vPath_IC_Hangar_First_Crossroad_to_Hangar_Second_Crossroad,
    &vPath_IC_Hangar_Second_Crossroad_to_Hangar_Flag,
    &vPath_IC_Horde_Dock_Crossroad_to_Docks_Crossroad,
    &vPath_IC_Horde_Dock_Crossroad_to_Refinery_Crossroad,
    &vPath_IC_Horde_Front_Crossroad_to_Horde_Dock_Crossroad,
    &vPath_IC_Horde_Front_Crossroad_to_Horde_Hangar_Crossroad,
    &vPath_IC_Horde_Front_Crossroad_to_Workshop,
    &vPath_IC_Horde_Hangar_Crossroad_to_Hangar_Flag,
    &vPath_IC_Horde_Keep_to_Horde_Dock_Crossroad,
    &vPath_IC_Horde_Keep_to_Horde_Front_Crossroad,
    &vPath_IC_Horde_Keep_to_Horde_Hangar_Crossroad,
    &vPath_IC_Horde_Side_Gate_to_Refinery_Base,
    &vPath_IC_Quarry_Crossroad_to_Hangar_Second_Crossroad,
    &vPath_IC_Quarry_Crossroad_to_Quarry_Flag,
    &vPath_IC_Refinery_Crossroad_to_Docks_Crossroad,
    &vPath_IC_Refinery_Crossroad_to_Refinery_Base,
    &vPath_IC_Central_Graveyard_to_Workshop,
    &vPath_IC_Horde_East_Gate_to_Horde_Keep,
    &vPath_IC_Workshop_to_Workshop_Keep,
    &vPath_IC_Alliance_Base,
    &vPath_IC_Horde_Base,
    &vPath_IC_Workshop_to_North_West,
    &vPath_IC_South_West_Crossroads,
    &vPath_IC_Hanger_to_Workshop,
};

std::vector<BattleBotPath*> const vPaths_NoReverseAllowed = {
    &vPath_WSG_AllianceGraveyardJump,
    &vPath_WSG_HordeGraveyardJump,
    &vPath_IC_Central_Graveyard_to_Workshop,
    &vPath_IC_Docks_Graveyard_to_Docks_Flag,
};

static std::vector<std::pair<uint8, uint32>> AV_AttackObjectives_Horde = {
    // Attack - these are in order they should be attacked
    {BG_AV_NODES_STONEHEART_GRAVE, BG_AV_OBJECT_FLAG_A_STONEHEART_GRAVE},
    {BG_AV_NODES_STONEHEART_BUNKER, BG_AV_OBJECT_FLAG_A_STONEHEART_BUNKER},
    {BG_AV_NODES_ICEWING_BUNKER, BG_AV_OBJECT_FLAG_A_ICEWING_BUNKER},
    {BG_AV_NODES_STORMPIKE_GRAVE, BG_AV_OBJECT_FLAG_A_STORMPIKE_GRAVE},
    {BG_AV_NODES_DUNBALDAR_SOUTH, BG_AV_OBJECT_FLAG_A_DUNBALDAR_SOUTH},
    {BG_AV_NODES_DUNBALDAR_NORTH, BG_AV_OBJECT_FLAG_A_DUNBALDAR_NORTH},
    {BG_AV_NODES_FIRSTAID_STATION, BG_AV_OBJECT_FLAG_A_FIRSTAID_STATION},
};

static std::vector<std::pair<uint8, uint32>> AV_AttackObjectives_Alliance = {
    // Attack - these are in order they should be attacked
    {BG_AV_NODES_ICEBLOOD_GRAVE, BG_AV_OBJECT_FLAG_H_ICEBLOOD_GRAVE},
    {BG_AV_NODES_ICEBLOOD_TOWER, BG_AV_OBJECT_FLAG_H_ICEBLOOD_TOWER},
    {BG_AV_NODES_TOWER_POINT, BG_AV_OBJECT_FLAG_H_TOWER_POINT},
    {BG_AV_NODES_FROSTWOLF_GRAVE, BG_AV_OBJECT_FLAG_H_FROSTWOLF_GRAVE},
    {BG_AV_NODES_FROSTWOLF_ETOWER, BG_AV_OBJECT_FLAG_H_FROSTWOLF_ETOWER},
    {BG_AV_NODES_FROSTWOLF_WTOWER, BG_AV_OBJECT_FLAG_H_FROSTWOLF_WTOWER},
    {BG_AV_NODES_FROSTWOLF_HUT, BG_AV_OBJECT_FLAG_H_FROSTWOLF_HUT},
};

static std::vector<std::pair<uint8, uint32>> AV_DefendObjectives_Horde = {
    {BG_AV_NODES_FROSTWOLF_HUT, BG_AV_OBJECT_FLAG_H_FROSTWOLF_HUT},
    {BG_AV_NODES_FROSTWOLF_WTOWER, BG_AV_OBJECT_FLAG_H_FROSTWOLF_WTOWER},
    {BG_AV_NODES_FROSTWOLF_ETOWER, BG_AV_OBJECT_FLAG_H_FROSTWOLF_ETOWER},
    {BG_AV_NODES_FROSTWOLF_GRAVE, BG_AV_OBJECT_FLAG_H_FROSTWOLF_GRAVE},
    {BG_AV_NODES_TOWER_POINT, BG_AV_OBJECT_FLAG_H_TOWER_POINT},
    {BG_AV_NODES_ICEBLOOD_TOWER, BG_AV_OBJECT_FLAG_H_ICEBLOOD_TOWER},
    {BG_AV_NODES_ICEBLOOD_GRAVE, BG_AV_OBJECT_FLAG_H_ICEBLOOD_GRAVE},
};

static std::vector<std::pair<uint8, uint32>> AV_DefendObjectives_Alliance = {
    {BG_AV_NODES_FIRSTAID_STATION, BG_AV_OBJECT_FLAG_A_FIRSTAID_STATION},
    {BG_AV_NODES_DUNBALDAR_SOUTH, BG_AV_OBJECT_FLAG_A_DUNBALDAR_SOUTH},
    {BG_AV_NODES_DUNBALDAR_NORTH, BG_AV_OBJECT_FLAG_A_DUNBALDAR_NORTH},
    {BG_AV_NODES_STORMPIKE_GRAVE, BG_AV_OBJECT_FLAG_A_STORMPIKE_GRAVE},
    {BG_AV_NODES_ICEWING_BUNKER, BG_AV_OBJECT_FLAG_A_ICEWING_BUNKER},
    {BG_AV_NODES_STONEHEART_BUNKER, BG_AV_OBJECT_FLAG_A_STONEHEART_BUNKER},
    {BG_AV_NODES_STONEHEART_GRAVE, BG_AV_OBJECT_FLAG_A_STONEHEART_GRAVE},
};

static uint32 AB_AttackObjectives[] = {
    BG_AB_NODE_STABLES,
    BG_AB_NODE_BLACKSMITH,
    BG_AB_NODE_FARM, BG_AB_NODE_LUMBER_MILL,
    BG_AB_NODE_GOLD_MINE
};

static std::tuple<uint32, uint32, uint32> EY_AttackObjectives[] = {
    {POINT_FEL_REAVER, BG_EY_OBJECT_FLAG_FEL_REAVER, AT_FEL_REAVER_POINT},
    {POINT_BLOOD_ELF, BG_EY_OBJECT_FLAG_BLOOD_ELF, AT_BLOOD_ELF_POINT},
    {POINT_DRAENEI_RUINS, BG_EY_OBJECT_FLAG_DRAENEI_RUINS, AT_DRAENEI_RUINS_POINT},
    {POINT_MAGE_TOWER, BG_EY_OBJECT_FLAG_MAGE_TOWER, AT_MAGE_TOWER_POINT}
};

static std::unordered_map<uint32, Position> EY_NodePositions = {
    {POINT_FEL_REAVER, Position(2044.173f, 1727.503f, 1189.505f)},
    {POINT_BLOOD_ELF, Position(2048.277f, 1395.093f, 1194.255f)},
    {POINT_DRAENEI_RUINS, Position(2286.245f, 1404.683f, 1196.991f)},
    {POINT_MAGE_TOWER, Position(2284.720f, 1728.457f, 1189.153f)}
};

static std::pair<uint32, uint32> IC_AttackObjectives[] = {
    {NODE_TYPE_WORKSHOP, BG_IC_GO_WORKSHOP_BANNER},
    {NODE_TYPE_DOCKS, BG_IC_GO_DOCKS_BANNER},
    {NODE_TYPE_HANGAR, BG_IC_GO_HANGAR_BANNER},
};

// useful commands for fixing BG bugs and checking waypoints/paths
bool BGTactics::HandleConsoleCommand(ChatHandler* handler, char const* args)
{
    if (!sPlayerbotAIConfig.Enabled)
    {
        handler->PSendSysMessage("|cffff0000Playerbot system is currently disabled!");
        return true;
    }
    WorldSession* session = handler->GetSession();
    if (!session)
    {
        handler->PSendSysMessage("Command can only be used from an active session");
        return true;
    }
    std::string const commandOutput = HandleConsoleCommandPrivate(session, args);
    if (!commandOutput.empty())
        handler->PSendSysMessage(commandOutput.c_str());
    return true;
}

// has different name to above as some compilers get confused
std::string const BGTactics::HandleConsoleCommandPrivate(WorldSession* session, char const* args)
{
    Player* player = session->GetPlayer();
    if (!player)
        return "Error - session player not found";
    if (!player->CanBeGameMaster())
        return "Command can only be used by a GM";
    Battleground* bg = player->GetBattleground();
    if (!bg)
        return "Command can only be used within a battleground";
    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bg->GetBgTypeID(true);
    char const* usage = "usage: showpath(=[num]) / showcreature=[num] / showobject=[num]";
    char* cmd = strtok((char*)args, " ");
    // char* charname = strtok(nullptr, " ");
    if (!cmd)
        return usage;

    if (!strncmp(cmd, "showpath", 8))
    {
        int num = -1;
        if (!strncmp(cmd, "showpath=all", 12))
        {
            num = -2;
        }
        else if (!strncmp(cmd, "showpath=", 9))
        {
            if (sscanf(cmd, "showpath=%d", &num) == -1 || num < 0)
                return "Bad showpath parameter";
        }
        std::vector<BattleBotPath*> const* vPaths;
        switch (bgType)
        {
            case BATTLEGROUND_AB:
                vPaths = &vPaths_AB;
                break;
            case BATTLEGROUND_AV:
                vPaths = &vPaths_AV;
                break;
            case BATTLEGROUND_WS:
                vPaths = &vPaths_WS;
                break;
            case BATTLEGROUND_EY:
                vPaths = &vPaths_EY;
                break;
            case BATTLEGROUND_IC:
                vPaths = &vPaths_IC;
                break;
            default:
                vPaths = nullptr;
                break;
        }
        if (!vPaths)
            return "This battleground has no paths and is unsupported";
        if (num == -1)
        {
            float closestPoint = FLT_MAX;
            for (uint32 j = 0; j < vPaths->size(); j++)
            {
                auto const& path = (*vPaths)[j];
                for (uint32 i = 0; i < path->size(); i++)
                {
                    BattleBotWaypoint& waypoint = ((*path)[i]);
                    float dist = player->GetDistance(waypoint.x, waypoint.y, waypoint.z);
                    if (closestPoint > dist)
                    {
                        closestPoint = dist;
                        num = j;
                    }
                }
            }
        }
        uint32 min = 0u;
        uint32 max = vPaths->size() - 1;
        if (num >= 0)  // num specified or found
        {
            if (uint32(num) > max)
                return fmt::format("Path {} of range of 0 - {}", num, max);
            min = num;
            max = num;
        }
        for (uint32 j = min; j <= max; j++)
        {
            auto const& path = (*vPaths)[j];
            for (uint32 i = 0; i < path->size(); i++)
            {
                BattleBotWaypoint& waypoint = ((*path)[i]);
                Creature* wpCreature = player->SummonCreature(15631, waypoint.x, waypoint.y, waypoint.z, 0,
                                                              TEMPSUMMON_TIMED_DESPAWN, 15000u);
                wpCreature->SetOwnerGUID(player->GetGUID());
            }
        }
        if (num >= 0)
            return fmt::format("Showing path {}", num);
        return fmt::format("Showing paths 0 - {}", max);
    }

    if (!strncmp(cmd, "showcreature=", 13))
    {
        uint32 num;
        if (sscanf(cmd, "showcreature=%u", &num) == -1)
            return "Bad showcreature parameter";
        if (num >= bg->BgCreatures.size())
            return fmt::format("Creature out of range of 0 - {}", bg->BgCreatures.size() - 1);
        Creature* c = bg->GetBGCreature(num);
        if (!c)
            return "Creature not found";
        Creature* wpCreature = player->SummonCreature(15631, c->GetPositionX(), c->GetPositionY(), c->GetPositionZ(), 0,
                                                      TEMPSUMMON_TIMED_DESPAWN, 15000u);
        wpCreature->SetOwnerGUID(player->GetGUID());
        float distance = player->GetDistance(c);
        float exactDistance = player->GetExactDist(c);
        return fmt::format("Showing Creature {} location={:.3f},{:.3f},{:.3f} distance={} exactDistance={}",
            num, c->GetPositionX(), c->GetPositionY(), c->GetPositionZ(), distance, exactDistance);
    }

    if (!strncmp(cmd, "showobject=", 11))
    {
        uint32 num;
        if (sscanf(cmd, "showobject=%u", &num) == -1)
            return "Bad showobject parameter";
        if (num >= bg->BgObjects.size())
            return fmt::format("Object out of range of 0 - {}", bg->BgObjects.size() - 1);
        GameObject* o = bg->GetBGObject(num);
        if (!o)
            return "GameObject not found";
        Creature* wpCreature = player->SummonCreature(15631, o->GetPositionX(), o->GetPositionY(), o->GetPositionZ(), 0,
                                                      TEMPSUMMON_TIMED_DESPAWN, 15000u);
        wpCreature->SetOwnerGUID(player->GetGUID());
        float distance = player->GetDistance(o);
        float exactDistance = player->GetExactDist(o);
        return fmt::format("Showing GameObject {} location={:.3f},{:.3f},{:.3f} distance={} exactDistance={}",
            num, o->GetPositionX(), o->GetPositionY(), o->GetPositionZ(), distance, exactDistance);
    }

    return usage;
}

// Depends on OnBattlegroundStart in playerbots.cpp
void BGTactics::SetBotStrategies(uint32 instanceId, BGStrategyData const& data)
{
    std::lock_guard<std::mutex> lock(bgStrategiesMutex);
    bgStrategies[instanceId] = data;
}

void BGTactics::ClearBotStrategies(uint32 instanceId)
{
    std::lock_guard<std::mutex> lock(bgStrategiesMutex);
    bgStrategies.erase(instanceId);
}

uint8 BGTactics::GetBotStrategyForTeam(Battleground* bg, TeamId teamId)
{
    if (!bg)
        return 0;
    std::lock_guard<std::mutex> lock(bgStrategiesMutex);
    auto itr = bgStrategies.find(bg->GetInstanceID());
    if (itr == bgStrategies.end())
        return 0;

    return teamId == TEAM_ALLIANCE ? itr->second.allianceStrategy : itr->second.hordeStrategy;
}

uint8 BGTactics::GetWsgDefenderCount(Battleground* bg, TeamId teamId)
{
    if (!bg)
        return WSG_DEFENDER_ROLES_BALANCED;

    WSBotStrategy teamStrategy = static_cast<WSBotStrategy>(GetBotStrategyForTeam(bg, teamId));
    WSBotStrategy enemyStrategy = static_cast<WSBotStrategy>(GetBotStrategyForTeam(bg, bg->GetOtherTeamId(teamId)));

    uint8 defendersCount = WSG_DEFENDER_ROLES_BALANCED;
    switch (teamStrategy)
    {
        case WS_STRATEGY_BALANCED:
            defendersCount = WSG_DEFENDER_ROLES_BALANCED;
            break;
        case WS_STRATEGY_OFFENSIVE:
            defendersCount = WSG_DEFENDER_ROLES_OFFENSIVE;
            break;
        case WS_STRATEGY_DEFENSIVE:
            defendersCount = WSG_DEFENDER_ROLES_DEFENSIVE;
            break;
        default:
            defendersCount = WSG_DEFENDER_ROLES_BALANCED;
            break;
    }

    if (enemyStrategy == WS_STRATEGY_DEFENSIVE)
        defendersCount = WSG_DEFENDER_ROLES_VS_DEFENSIVE;

    return defendersCount;
}

BGTactics::WsgJumpResult BGTactics::WsJumpDown()
{
    Battleground* bg = bot->GetBattleground();
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS)
        return WsgJumpResult::NotApplicable;

    PositionInfo goal = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
    if (!goal.isSet() || goal.mapId != bot->GetMapId())
        return WsgJumpResult::NotApplicable;

    TeamId team = bot->GetTeamId();
    Position const& ownBase = team == TEAM_HORDE ? WS_FLAG_POS_HORDE : WS_FLAG_POS_ALLIANCE;
    Position const& enemyBase = team == TEAM_HORDE ? WS_FLAG_POS_ALLIANCE : WS_FLAG_POS_HORDE;
    BattleBotPath const& jumpPath = team == TEAM_HORDE ? vPath_WSG_HordeGraveyardJump : vPath_WSG_AllianceGraveyardJump;
    constexpr float descentHeight = 10.0f;
    bool towardEnemyBase = enemyBase.GetExactDist2dSq(goal.x, goal.y) < ownBase.GetExactDist2dSq(goal.x, goal.y);
    bool belowLedge = goal.z + descentHeight < jumpPath.at(1).z;
    // A resurrection departure owns its exit; live home-plateau approaches do not.
    if (!_wsgGraveyardDeparture && !_wsgJumpNextPoint && !towardEnemyBase && !belowLedge)
        return WsgJumpResult::NotApplicable;

    Position const hordeJumpPositions[] = {
        {1038.220f, 1420.197f, 340.099f}, {1029.242f, 1387.024f, 340.866f}, {1045.764f, 1389.831f, 340.825f},
        {1057.076f, 1393.081f, 339.505f}, {1075.233f, 1398.645f, 323.669f}, {1096.590f, 1395.070f, 317.016f},
        {1134.380f, 1370.130f, 312.741f},
    };
    Position const allianceJumpPositions[] = {
        {1415.548f, 1554.538f, 343.164f}, {1407.234f, 1551.658f, 343.432f}, {1385.325f, 1544.592f, 322.047f},
        {1370.710f, 1543.550f, 321.585f}, {1339.410f, 1533.420f, 313.336f},
    };
    std::span<Position const> positions = team == TEAM_HORDE ? std::span<Position const>(hordeJumpPositions)
                                                             : std::span<Position const>(allianceJumpPositions);
    constexpr uint32 hordeJumpPoint = 4;
    constexpr uint32 allianceJumpPoint = 2;
    uint32 jumpPoint = team == TEAM_HORDE ? hordeJumpPoint : allianceJumpPoint;
    constexpr float departureRadius = 4.0f;
    constexpr float graveyardRadius = 12.0f;
    if (!_wsgJumpNextPoint)
    {
        float closestDistance = _wsgGraveyardDeparture ? graveyardRadius : departureRadius;
        for (uint32 i = 0; i + 1 < positions.size(); ++i)
        {
            float distance = bot->GetDistance(positions[i]);
            if (distance < closestDistance)
            {
                closestDistance = distance;
                _wsgJumpNextPoint = i + 1;
            }
        }
        _wsgGraveyardDeparture = false;
        if (!_wsgJumpNextPoint)
            return WsgJumpResult::NotApplicable;
    }

    if (bot->isMoving() || IsWaitingForLastMove(MovementPriority::MOVEMENT_NORMAL))
        return WsgJumpResult::Blocked;
    if (_wsgJumpNextPoint >= positions.size())
    {
        ClearWsgJump();
        return WsgJumpResult::NotApplicable;
    }
    if (bot->GetDistance(positions[_wsgJumpNextPoint]) <= departureRadius)
        ++_wsgJumpNextPoint;
    if (_wsgJumpNextPoint >= positions.size())
    {
        ClearWsgJump();
        return WsgJumpResult::NotApplicable;
    }

    Position const& target = positions[_wsgJumpNextPoint];
    constexpr float departureResumeRadius = 90.0f;
    if (bot->GetDistance(target) > departureResumeRadius ||
        IsUnsafeWsgCliffApproach(target.GetPositionX(), target.GetPositionY(), target.GetPositionZ()) ||
        (_wsgJumpNextPoint == jumpPoint && bot->GetDistance(positions[jumpPoint - 1]) > departureRadius))
    {
        ClearWsgJump();
        return WsgJumpResult::NotApplicable;
    }
    bool moved = _wsgJumpNextPoint == jumpPoint
                     ? JumpTo(bg->GetMapId(), target.GetPositionX(), target.GetPositionY(), target.GetPositionZ())
                     : MoveTo(bg->GetMapId(), target.GetPositionX(), target.GetPositionY(), target.GetPositionZ());
    return moved ? WsgJumpResult::Moved : WsgJumpResult::Blocked;
}

bool BGTactics::eyJumpDown()
{
    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return false;
    Position const hordeJumpPositions[] = {
        EY_WAITING_POS_HORDE,
        {1838.007f, 1539.856f, 1253.383f},
        {1846.264f, 1535.062f, 1240.796f},
        {1849.813f, 1527.303f, 1237.262f},
        {1849.041f, 1518.884f, 1223.624f},
    };
    Position const allianceJumpPositions[] = {
        EY_WAITING_POS_ALLIANCE,
        {2492.955f, 1597.769f, 1254.828f},
        {2484.601f, 1598.209f, 1244.344f},
        {2478.424f, 1609.539f, 1238.651f},
        {2475.926f, 1619.658f, 1218.706f},
    };
    Position const* positons = bot->GetTeamId() == TEAM_HORDE ? hordeJumpPositions : allianceJumpPositions;
    {
        if (bot->GetDistance(positons[0]) < 16.0f)
        {
            MoveTo(bg->GetMapId(), positons[1].GetPositionX(), positons[1].GetPositionY(), positons[1].GetPositionZ());
            return true;
        }
        if (bot->GetDistance(positons[1]) < 4.0f)
        {
            JumpTo(bg->GetMapId(), positons[2].GetPositionX(), positons[2].GetPositionY(), positons[2].GetPositionZ());
            return true;
        }
        if (bot->GetDistance(positons[2]) < 4.0f)
        {
            MoveTo(bg->GetMapId(), positons[3].GetPositionX(), positons[3].GetPositionY(), positons[3].GetPositionZ());
            return true;
        }
        if (bot->GetDistance(positons[3]) < 4.0f)
        {
            JumpTo(bg->GetMapId(), positons[4].GetPositionX(), positons[4].GetPositionY(), positons[4].GetPositionZ());
            return true;
        }
    }
    return false;
}

//
// actual bg tactics below
//
namespace
{
// A flag can only be returned inside the actual scoring trigger of a controlled tower.
// With no owned tower, help contest a nearby site instead of retreating to the spawn.
struct EyeFlagGoal
{
    AreaTrigger const* trigger = nullptr;
    bool controlled = false;
    uint32 point = 0;
};

EyeFlagGoal ChooseEyeFlagGoal(BattlegroundEY* eye, Player* carrier, std::optional<uint32> rally)
{
    TeamId const team = carrier->GetTeamId();
    EyeFlagGoal goal;
    float best = FLT_MAX;
    for (auto const& [point, object, trigger] : EY_AttackObjectives)
    {
        AreaTrigger const* area = sObjectMgr->GetAreaTrigger(trigger);
        if (!area || area->map != carrier->GetMapId())
            continue;

        auto const& tower = eye->GetCapturePointInfo(point);
        bool const controlled = tower.IsUnderControl(team);
        if (goal.controlled && !controlled)
            continue;

        float distance = carrier->GetExactDist(area->x, area->y, area->z);
        if (!controlled)
        {
            distance -= 25.0f * std::min<int32>(tower._playersCount[team], 3);
            distance += 25.0f * std::min<int32>(tower._playersCount[eye->GetOtherTeamId(team)], 3);
            if (tower.IsUncontrolled())
                distance -= 50.0f;
            if (rally == point)
                distance -= 40.0f;
        }
        if (distance < best || (controlled && !goal.controlled))
        {
            goal = {area, controlled, point};
            best = distance;
        }
    }
    return goal;
}

// One local guard per friendly point. Reconsider the assignments once per map every two seconds.
template <uint32 Count>
struct BannerGuards final : DataMap::Base
{
    uint32 next = 0;
    std::array<ObjectGuid, Count> guards{};

    static std::optional<Position> Post(Battleground* bg, Player* bot, std::string const& key, float radius,
                                        auto const& center, auto const& friendly, ObjectGuid carrier = ObjectGuid::Empty)
    {
        auto* plan = bot->GetMap()->CustomData.GetDefault<BannerGuards>(key);
        if (bg->GetStartTime() >= plan->next)
        {
            plan->next = bg->GetStartTime() + 2 * IN_MILLISECONDS;
            std::array<float, Count> distance;
            distance.fill(radius);
            std::array<ObjectGuid, Count> chosen{};
            for (auto const& ref : bg->GetBgMap()->GetPlayers())
            {
                Player* member = ref.GetSource();
                if (!member || !member->IsInWorld() || member->IsBeingTeleported() || !member->IsAlive() ||
                    member->GetGUID() == carrier)
                    continue;
                PlayerbotAI* ai = GET_PLAYERBOT_AI(member);
                if (!ai || ai->HasGameClientMaster())
                    continue;
                for (uint32 point = 0; point < Count; ++point)
                {
                    if (!friendly(point, member->GetTeamId()))
                        continue;
                    float const range = member->GetExactDist(center(point));
                    bool const incumbent = plan->guards[point] == member->GetGUID();
                    float const limit = incumbent && bg->ToBattlegroundAB() ? radius + 20.0f : radius;
                    if (range > limit)
                        continue;
                    // A runner still outside the banner circle cannot relieve a guard already on post.
                    float const onPost = bg->ToBattlegroundAB() && range < 25.0f ? radius : 0.0f;
                    float const cost = range - (incumbent ? 20.0f : 0.0f) - onPost;
                    if (cost < distance[point])
                    {
                        chosen[point] = member->GetGUID();
                        distance[point] = cost;
                    }
                }
            }
            if (bg->ToBattlegroundAB())
                for (uint32 i = 0; i < Count; ++i)
                    if (chosen[i] && chosen[i] != plan->guards[i])
                        LOG_DEBUG("playerbots", "Basin {}: post {} guard change replacement {}", bg->GetInstanceID(), i,
                                  bool(plan->guards[i]));
            plan->guards = chosen;
        }
        // A flag may have changed hands between refreshes.
        for (uint32 point = 0; point < Count; ++point)
            if (plan->guards[point] == bot->GetGUID() && friendly(point, bot->GetTeamId()))
                return center(point);
        return std::nullopt;
    }
};

Position BasinBanner(uint32 point)
{
    auto const& pos = BG_AB_NodePositions[point];
    return Position(pos[0], pos[1], pos[2]);
}

bool HoldingBasinBanner(BattlegroundAB const* basin, uint32 point, TeamId team)
{
    auto const& node = basin->GetCapturePointInfo(point);
    // Both sides see a neutral owner during the one-minute countdown.
    return node._ownerTeamId == team ||
           node._state == (team == TEAM_ALLIANCE ? BG_AB_NODE_STATE_ALLY_CONTESTED : BG_AB_NODE_STATE_HORDE_CONTESTED);
}

// Keep the roster local to the map. Fill one slot at each contested point before sending a second responder.
struct PointResponse final : DataMap::Base
{
    uint32 Next = 0;
    std::map<ObjectGuid, uint32> Orders;
    ObjectGuid Carrier;
    ObjectGuid Escort;
    ObjectGuid Runner;
    std::optional<uint32> Recovery;
    bool Regroup = false;

    struct Request
    {
        uint32 Point;
        Position Center;
        uint32 Need;
        bool Urgent;
        float SecondsLeft = 0.0f;
    };

    void Assign(Battleground* bg, TeamId team, std::vector<Request> const& requests, auto const& available)
    {
        Next = bg->GetStartTime() + 2 * IN_MILLISECONDS;
        auto const previous = std::move(Orders);
        Orders.clear();
        if (requests.empty())
            return;

        std::vector<std::tuple<float, uint32, ObjectGuid>> candidates;
        for (auto const& ref : bg->GetBgMap()->GetPlayers())
        {
            Player* member = ref.GetSource();
            if (!member || !member->IsInWorld() || !member->IsAlive() || member->IsBeingTeleported() ||
                member->GetTeamId() != team || member->IsInCombat() || member->GetVictim() ||
                member->IsNonMeleeSpellCast(false))
                continue;
            PlayerbotAI* ai = GET_PLAYERBOT_AI(member);
            if (!ai || ai->HasGameClientMaster() || !available(member))
                continue;

            auto const last = previous.find(member->GetGUID());
            for (uint32 i = 0; i < requests.size(); ++i)
            {
                Request const& request = requests[i];
                float const distance = member->GetExactDist(request.Center);
                bool const rescue = request.Urgent && bg->ToBattlegroundAB();
                // A mounted responder can cross the Basin before a contested banner becomes occupied.
                if (distance > (rescue ? 520.0f : 350.0f) || distance < 12.0f)
                    continue;

                float const continuity = last != previous.end() && last->second == request.Point ? 45.0f : 0.0f;
                float cost = distance - continuity;
                if (rescue)
                    cost = distance * 7.0f / std::max(1.0f, member->GetSpeed(MOVE_RUN)) - continuity;
                if (request.SecondsLeft > 0.0f)
                {
                    if (distance < float(BG_EY_POINT_RADIUS))
                        continue;
                    float const speed = std::max(1.0f, member->GetSpeed(MOVE_RUN));
                    float const travel = (distance - float(BG_EY_POINT_RADIUS)) / speed;
                    cost = travel * 7.0f - continuity;
                    if (travel > request.SecondsLeft)
                        cost += 80.0f;
                }
                candidates.emplace_back(cost + (request.Urgent ? 0.0f : 600.0f), i, member->GetGUID());
            }
        }

        std::sort(candidates.begin(), candidates.end());
        std::vector<uint32> filled(requests.size());
        constexpr uint32 maxResponders = 4;
        for (uint32 wave = 0; wave < maxResponders && Orders.size() < maxResponders; ++wave)
            for (auto const& [cost, index, guid] : candidates)
            {
                Request const& request = requests[index];
                if (filled[index] != wave || wave >= request.Need || !Orders.emplace(guid, request.Point).second)
                    continue;

                ++filled[index];
                auto const last = previous.find(guid);
                if (last == previous.end() || last->second != request.Point)
                    LOG_DEBUG("playerbots", "Relief {}: team {} point {} slot {} urgent {}", bg->GetInstanceID(),
                              uint32(team), request.Point, wave, request.Urgent);
                if (Orders.size() == maxResponders)
                    break;
            }
    }
};

std::optional<Position> BasinResponse(BattlegroundAB* basin, Player* bot)
{
    TeamId const team = bot->GetTeamId();
    if (basin->GetBgMap() != bot->GetMap())
        return std::nullopt;

    auto* plan = bot->GetMap()->CustomData.GetDefault<PointResponse>(team == TEAM_ALLIANCE ? "playerbots.basin.alliance"
                                                                                           : "playerbots.basin.horde");
    auto const recapture = [basin, team](uint32 point)
    {
        auto const& node = basin->GetCapturePointInfo(point);
        return node._captured && node._state == (team == TEAM_ALLIANCE ? BG_AB_NODE_STATE_HORDE_CONTESTED
                                                                       : BG_AB_NODE_STATE_ALLY_CONTESTED);
    };
    if (basin->GetStartTime() >= plan->Next)
    {
        std::array<uint32, BG_AB_DYNAMIC_NODES_COUNT> allies{};
        std::array<uint32, BG_AB_DYNAMIC_NODES_COUNT> enemies{};
        std::array<uint32, BG_AB_DYNAMIC_NODES_COUNT> incoming{};
        for (auto const& ref : basin->GetBgMap()->GetPlayers())
        {
            Player* member = ref.GetSource();
            if (!member || !member->IsInWorld() || !member->IsAlive() || member->IsBeingTeleported())
                continue;
            bool const friendly = member->GetTeamId() == team;
            if (!friendly && (member->HasStealthAura() || member->HasInvisibilityAura()))
                continue;
            for (uint32 i = 0; i < allies.size(); ++i)
            {
                Position const banner = BasinBanner(i);
                float const distance = member->GetExactDist(banner);
                if (distance < 35.0f)
                    ++(friendly ? allies : enemies)[i];
                else if (!friendly && distance < 85.0f && member->isMoving() &&
                         member->HasInArc(float(M_PI) / 2.0f, &banner))
                    ++incoming[i];
            }
        }

        std::vector<PointResponse::Request> requests;
        for (uint32 i = 0; i < allies.size(); ++i)
        {
            bool const held = HoldingBasinBanner(basin, i, team);
            // A visible approach gives the relief group time to reach the banner before the assault.
            uint32 const pressure = enemies[i] + incoming[i];
            bool const urgent = recapture(i) || (held && pressure && pressure >= allies[i]);
            if (urgent || (held && !allies[i]))
            {
                int32 const deficit = int32(pressure) - int32(allies[i]);
                uint32 const need = urgent ? uint32(std::clamp(deficit + 1, 2, 4)) : 1u;
                requests.push_back({i, BasinBanner(i), need, urgent});
            }
        }

        auto const* posts =
            bot->GetMap()->CustomData.Get<BannerGuards<BG_AB_DYNAMIC_NODES_COUNT>>("playerbots.basin.guards");
        auto const available = [&](Player* member)
        {
            for (uint32 i = 0; i < allies.size(); ++i)
            {
                if (posts && posts->guards[i] == member->GetGUID() && HoldingBasinBanner(basin, i, team))
                    return false;
                if (member->GetExactDist(BasinBanner(i)) >= 35.0f)
                    continue;
                if (recapture(i))
                    return false;
                if (!HoldingBasinBanner(basin, i, team))
                    continue;

                // Release spare defenders only while a live guard remains on a quiet post.
                Player* guard = posts && posts->guards[i]
                                    ? ObjectAccessor::GetPlayer(basin->GetBgMap(), posts->guards[i])
                                    : nullptr;
                return !enemies[i] && !incoming[i] && allies[i] > 1 && guard && guard->IsAlive() &&
                       guard->GetTeamId() == team && guard->GetExactDist(BasinBanner(i)) < 25.0f;
            }
            return true;
        };
        plan->Assign(basin, team, requests, available);

        uint32 contested = 0;
        uint32 covered = 0;
        for (auto const& request : requests)
        {
            if (!recapture(request.Point))
                continue;
            ++contested;
            if (std::ranges::any_of(plan->Orders, [&](auto const& order) { return order.second == request.Point; }))
                ++covered;
        }
        if (contested > 1)
            LOG_DEBUG("playerbots", "Basin {}: team {} concurrent {} assigned {}", basin->GetInstanceID(), uint32(team),
                      contested, covered);
    }

    auto const it = plan->Orders.find(bot->GetGUID());
    if (it == plan->Orders.end() || (!recapture(it->second) && !HoldingBasinBanner(basin, it->second, team)))
        return std::nullopt;
    return BasinBanner(it->second);
}

enum class EyePriority
{
    Towers,
    Balanced,
    Flag
};

EyePriority EyeScorePlan(BattlegroundEY* eye, TeamId team, GameObject* flag, float approach)
{
    uint32 owned = 0;
    float delivery = FLT_MAX;
    for (auto const& [point, object, trigger] : EY_AttackObjectives)
    {
        if (!eye->GetCapturePointInfo(point).IsUnderControl(team))
            continue;
        ++owned;
        if (flag)
            delivery = std::min(delivery, flag->GetExactDist(EY_NodePositions.at(point)));
    }
    if (!owned || !flag || !flag->isSpawned())
        return EyePriority::Towers;

    uint32 const configured = sWorld->getIntConfig(CONFIG_BATTLEGROUND_EYEOFTHESTORM_CAPTUREPOINTS);
    uint32 const limit = configured ? configured : uint32(BG_EY_MAX_TEAM_SCORE);
    uint32 const score = eye->GetTeamScore(team);
    uint32 const remaining = limit - std::min(score, limit);
    uint32 const income = BG_EY_TickPoints[owned - 1];
    uint32 const bonus = BG_EY_FlagPoints[owned - 1];
    // Estimate the trip at normal run speed. The capture spell adds time before the return leg.
    float const seconds = (approach + delivery) / 7.0f + 8.0f;
    uint32 const ticks = uint32(seconds / 2.0f);
    if (income * ticks >= remaining)
        return EyePriority::Towers;
    if (bonus + income * ticks >= remaining || owned == EY_POINTS_MAX)
        return EyePriority::Flag;

    uint32 const extra = BG_EY_TickPoints[owned] - income;
    if (bonus < extra * ticks)
        return EyePriority::Towers;
    return bonus >= 2 * extra * ticks ? EyePriority::Flag : EyePriority::Balanced;
}

EyeFlagGoal EyeCarrierGoal(BattlegroundEY* eye, Player* carrier)
{
    auto const* plan = carrier->GetMap()->CustomData.Get<PointResponse>(
        carrier->GetTeamId() == TEAM_ALLIANCE ? "playerbots.eye.alliance" : "playerbots.eye.horde");
    // Keep the same destination as the recovery group, but always take an available deposit.
    if (plan && plan->Carrier == carrier->GetGUID() && plan->Recovery && eye->GetStartTime() < plan->Next)
    {
        EyeFlagGoal const goal = ChooseEyeFlagGoal(eye, carrier, plan->Recovery);
        if (goal.controlled || goal.point == *plan->Recovery)
            return goal;
        for (auto const& [point, object, trigger] : EY_AttackObjectives)
            if (point == *plan->Recovery)
                if (AreaTrigger const* area = sObjectMgr->GetAreaTrigger(trigger);
                    area && area->map == carrier->GetMapId())
                    return {area, false, point};
        return goal;
    }
    return ChooseEyeFlagGoal(eye, carrier, std::nullopt);
}

std::optional<Position> EyeResponse(BattlegroundEY* eye, Player* bot)
{
    if (!eye || eye->GetBgMap() != bot->GetMap() || !bot->IsAlive() || bot->GetGUID() == eye->GetFlagPickerGUID())
        return std::nullopt;

    TeamId const team = bot->GetTeamId();
    TeamId const enemy = eye->GetOtherTeamId(team);
    auto* plan = bot->GetMap()->CustomData.GetDefault<PointResponse>(team == TEAM_ALLIANCE ? "playerbots.eye.alliance"
                                                                                           : "playerbots.eye.horde");
    ObjectGuid const picker = eye->GetFlagPickerGUID();
    if (eye->GetStartTime() >= plan->Next || picker != plan->Carrier)
    {
        std::optional<uint32> const rally = plan->Carrier == picker ? plan->Recovery : std::nullopt;
        plan->Carrier = picker;
        plan->Escort.Clear();
        plan->Recovery.reset();
        plan->Regroup = false;
        bool ownsTower = false;
        std::vector<PointResponse::Request> requests;
        // Count incoming pressure before the two-second capture bar update. Keep it separate from bar speed.
        std::array<int32, EY_POINTS_MAX> incoming{};
        for (auto const& ref : eye->GetBgMap()->GetPlayers())
        {
            Player* member = ref.GetSource();
            if (!member || !member->IsInWorld() || member->GetTeamId() != enemy || !member->IsAlive() ||
                member->IsBeingTeleported() || !member->isMoving() || !member->CanCaptureTowerPoint())
                continue;
            for (uint32 point = 0; point < EY_POINTS_MAX; ++point)
            {
                auto const& center = EY_NodePositions.at(point);
                float const range = member->GetExactDist(center);
                if (range >= float(BG_EY_POINT_RADIUS) && range < 100.0f &&
                    member->HasInArc(float(M_PI) / 2.0f, &center))
                    ++incoming[point];
            }
        }
        for (uint32 point = 0; point < EY_POINTS_MAX; ++point)
        {
            auto const& tower = eye->GetCapturePointInfo(point);
            if (!tower.IsUnderControl(team))
                continue;
            ownsTower = true;
            // Count eligible players from the capture bar. Stealth and invisibility do not move it.
            int32 const deficit = tower._playersCount[enemy] - tower._playersCount[team];
            int32 const pressure = deficit + incoming[point];
            bool const contested = tower._playersCount[enemy] || incoming[point];
            if (pressure >= 0 && (contested || !tower._playersCount[team]))
            {
                float const margin = team == TEAM_ALLIANCE ? tower._barStatus - BG_EY_PROGRESS_BAR_NEUTRAL_HIGH
                                                           : BG_EY_PROGRESS_BAR_NEUTRAL_LOW - tower._barStatus;
                float const seconds =
                    2.0f * (1.0f + margin / std::clamp<int32>(deficit, 1, BG_EY_POINT_MAX_CAPTURERS_COUNT));
                // Extra cover lets the first arrivals survive focused fire at the edge of the tower.
                uint32 const need = contested ? uint32(std::clamp(pressure + 2, 2, 4)) : 1u;
                requests.push_back({point, EY_NodePositions.at(point), need, contested, seconds});
            }
        }
        // With no deposit available, send one guard to the runner and a separate group to the same tower.
        Player* carrier = picker ? ObjectAccessor::GetPlayer(eye->GetBgMap(), picker) : nullptr;
        if (!ownsTower && carrier && carrier->IsAlive() && carrier->GetTeamId() == team)
        {
            EyeFlagGoal const goal = ChooseEyeFlagGoal(eye, carrier, rally);
            if (goal.trigger && !goal.controlled)
            {
                plan->Recovery = goal.point;
                requests.push_back({goal.point, EY_NodePositions.at(goal.point), 3, true});
                float nearest = 200.0f;
                bool isolated = true;
                bool threatened = false;
                for (auto const& ref : eye->GetBgMap()->GetPlayers())
                {
                    Player* member = ref.GetSource();
                    if (!member || member == carrier || !member->IsInWorld() || !member->IsAlive() ||
                        member->IsBeingTeleported())
                        continue;

                    float const distance = member->GetExactDist(carrier);
                    if (member->GetTeamId() != team)
                    {
                        if (distance < 60.0f && carrier->CanSeeOrDetect(member) &&
                            carrier->IsValidAttackTarget(member) && carrier->IsWithinLOSInMap(member))
                            threatened = true;
                        continue;
                    }
                    if (distance < 30.0f)
                        isolated = false;
                    if (member->IsInCombat() || member->IsNonMeleeSpellCast(false))
                        continue;
                    PlayerbotAI* ai = GET_PLAYERBOT_AI(member);
                    if (!ai || ai->HasGameClientMaster() || distance > 200.0f)
                        continue;
                    // Prefer a healer already within range of a wounded runner.
                    bool const canHeal = distance < 35.0f && carrier->GetHealthPct() < 70.0f &&
                                         PlayerbotAI::IsHeal(member) && member->IsWithinLOSInMap(carrier);
                    float const cost = distance - (canHeal ? 25.0f : 0.0f);
                    if (cost < nearest)
                    {
                        nearest = cost;
                        plan->Escort = member->GetGUID();
                    }
                }
                plan->Regroup = isolated && threatened && plan->Escort && nearest < 150.0f;
                LOG_DEBUG("playerbots", "Eye {}: team {} recover tower {} escort {}", eye->GetInstanceID(),
                          uint32(team), goal.point, bool(plan->Escort));
            }
        }

        auto const* posts = bot->GetMap()->CustomData.Get<BannerGuards<EY_POINTS_MAX>>("playerbots.eye.guards");
        plan->Assign(
            eye, team, requests,
            [&](Player* member)
            {
                if (!member->CanCaptureTowerPoint() || member->GetGUID() == picker || member->GetGUID() == plan->Escort)
                    return false;

                for (uint32 point = 0; point < EY_POINTS_MAX; ++point)
                {
                    auto const& tower = eye->GetCapturePointInfo(point);
                    if (tower.IsUnderControl(team) &&
                        member->GetExactDist(EY_NodePositions.at(point)) < float(BG_EY_POINT_RADIUS) &&
                        ((posts && posts->guards[point] == member->GetGUID()) ||
                         tower._playersCount[team] <= tower._playersCount[enemy] + incoming[point] + 1))
                        return false;
                }
                return true;
            });

        ObjectGuid const previous = plan->Runner;
        plan->Runner.Clear();
        if (ownsTower && eye->GetFlagState() == BG_EY_FLAG_STATE_ON_BASE)
        {
            GameObject* flag = eye->GetBGObject(BG_EY_OBJECT_FLAG_NETHERSTORM);
            if (flag && flag->isSpawned())
            {
                float best = 260.0f;
                for (auto const& ref : eye->GetBgMap()->GetPlayers())
                {
                    Player* member = ref.GetSource();
                    if (!member || !member->IsInWorld() || !member->IsAlive() || member->IsBeingTeleported() ||
                        member->GetTeamId() != team || member->IsInCombat() || member->IsNonMeleeSpellCast(false) ||
                        plan->Orders.contains(member->GetGUID()))
                        continue;
                    PlayerbotAI* ai = GET_PLAYERBOT_AI(member);
                    if (!ai || ai->HasGameClientMaster())
                        continue;
                    float const distance = member->GetExactDist(flag);
                    float const cost = distance - (member->GetGUID() == previous ? 35.0f : 0.0f);
                    if (cost >= best)
                        continue;
                    bool holdsPost = false;
                    for (uint32 point = 0; point < EY_POINTS_MAX; ++point)
                        if (eye->GetCapturePointInfo(point).IsUnderControl(team) &&
                            member->GetExactDist(EY_NodePositions.at(point)) < float(BG_EY_POINT_RADIUS))
                            holdsPost = true;
                    if (holdsPost)
                        continue;

                    EyePriority const priority = EyeScorePlan(eye, team, flag, distance);
                    if (priority == EyePriority::Flag || (priority == EyePriority::Balanced && distance < 120.0f))
                    {
                        best = cost;
                        plan->Runner = member->GetGUID();
                    }
                }
                if (plan->Runner && plan->Runner != previous)
                    LOG_DEBUG("playerbots", "Eye {}: team {} sends flag runner at score {}", eye->GetInstanceID(),
                              uint32(team), eye->GetTeamScore(team));
            }
        }
    }
    if (plan->Runner == bot->GetGUID() && eye->GetFlagState() == BG_EY_FLAG_STATE_ON_BASE)
        if (GameObject* flag = eye->GetBGObject(BG_EY_OBJECT_FLAG_NETHERSTORM); flag && flag->isSpawned())
            return flag->GetPosition();

    auto const it = plan->Orders.find(bot->GetGUID());
    if (plan->Escort == bot->GetGUID() && picker)
    {
        Player* carrier = ObjectAccessor::GetPlayer(eye->GetBgMap(), picker);
        if (carrier && carrier->IsAlive() && carrier->GetTeamId() == team)
            return carrier->GetPosition();
    }
    if (it == plan->Orders.end() ||
        (plan->Recovery != it->second && !eye->GetCapturePointInfo(it->second).IsUnderControl(team)))
        return std::nullopt;
    return EY_NodePositions.at(it->second);
}

// Keep a guard on each assaulted tower until it burns or the defenders retake it.
struct ValleyPost
{
    uint32 Node = 0;
    Position Banner;
    std::array<ObjectGuid, 3> Guards{};

    bool Contested(BattlegroundAV const* valley, TeamId team) const
    {
        auto const& node = valley->GetAVNodeInfo(Node);
        return node.State == POINT_ASSAULTED && node.OwnerId == team;
    }

    bool Assigned(ObjectGuid guid) const { return std::find(Guards.begin(), Guards.end(), guid) != Guards.end(); }

    bool IsTower() const { return Node >= BG_AV_NODES_DUNBALDAR_SOUTH; }

    Position const& Station() const
    {
        return IsTower() ? AVNodeMovementTargets.at(static_cast<uint8>(Node)).pos : Banner;
    }

    bool NeedsReturn(Player* member, float radius) const
    {
        // The ramp passes directly below the flag. Turn back before the guard leaves the flag floor.
        return member->GetExactDist(Banner) > radius ||
               (IsTower() && std::abs(member->GetPositionZ() - Banner.GetPositionZ()) > 4.0f);
    }
};

struct ValleyGroup final : DataMap::Base
{
    uint32 Next = 0;
    uint32 Assembled = 0;
    struct Strength
    {
        uint32 Players = 0;
        uint32 Tanks = 0;
        uint32 Healers = 0;

        bool Meets(Strength const& required) const
        {
            return Players >= required.Players && Tanks >= required.Tanks && Healers >= required.Healers;
        }
    };

    enum class Order
    {
        Gather,
        Pull,
        Reinforce,
        Finish,
        BreakStalemate,
        Regroup
    };

    static constexpr float RoomRadius = 40.0f;
    static constexpr uint32 StalemateDelay = 90 * IN_MILLISECONDS;
    static constexpr uint32 RegroupDelay = 18 * IN_MILLISECONDS;
    static constexpr float ApproachRadius = 125.0f;
    static constexpr uint32 MarshalCount = 4;
    bool InBase = false;
    Strength Room;
    uint32 Marshals = 0;
    Order Plan = Order::Gather;
    uint32 RegroupUntil = 0;
    ObjectGuid MainTank;
    ObjectGuid OffTank;
    ObjectGuid OffTarget;
    std::array<ObjectGuid, 2> Miners{};
    static constexpr size_t PostCount = 5;
    std::array<ValleyPost, PostCount> Posts{};

    ValleyPost const* GuardPost(BattlegroundAV const* valley, Player* member) const
    {
        for (auto const& post : Posts)
            if (post.Assigned(member->GetGUID()) && post.Contested(valley, member->GetTeamId()))
                return &post;

        return nullptr;
    }

    static uint32 Rank(uint32 instance, uint32 counter, uint32 salt)
    {
        uint32 h = (counter ^ (instance << 16)) * 2654435761u + salt * 40503u;
        h ^= h >> 15;
        h *= 2246822519u;
        return h ^ (h >> 13);
    }

    static char const* Key(TeamId team)
    {
        return team == TEAM_ALLIANCE ? "playerbots.av.alliance" : "playerbots.av.horde";
    }

    static ValleyGroup const& AtGeneral(BattlegroundAV* valley, TeamId team, Creature* general)
    {
        auto* map = valley->GetBgMap();
        auto* group = map->CustomData.GetDefault<ValleyGroup>(Key(team));
        if (valley->GetStartTime() < group->Next)
            return *group;

        group->Next = valley->GetStartTime() + 2 * IN_MILLISECONDS;
        group->Room = {};
        group->InBase = false;
        auto& posts = group->Posts;
        posts[0].Node = team == TEAM_HORDE ? BG_AV_NODES_FIRSTAID_STATION : BG_AV_NODES_FROSTWOLF_HUT;
        posts[1].Node = team == TEAM_HORDE ? BG_AV_NODES_DUNBALDAR_SOUTH : BG_AV_NODES_FROSTWOLF_ETOWER;
        posts[2].Node = team == TEAM_HORDE ? BG_AV_NODES_DUNBALDAR_NORTH : BG_AV_NODES_FROSTWOLF_WTOWER;
        posts[3].Node = team == TEAM_HORDE ? BG_AV_NODES_ICEWING_BUNKER : BG_AV_NODES_TOWER_POINT;
        posts[4].Node = team == TEAM_HORDE ? BG_AV_NODES_STONEHEART_BUNKER : BG_AV_NODES_ICEBLOOD_TOWER;
        std::array<std::vector<std::pair<float, ObjectGuid>>, PostCount> volunteers;
        std::vector<std::tuple<float, size_t, ObjectGuid>> relief;
        for (auto& post : posts)
        {
            auto const& pos = BG_AV_ObjectPos[post.Node];
            post.Banner.Relocate(pos[0], pos[1], pos[2]);
        }

        std::vector<Player*> nearby;
        std::vector<std::pair<uint32, ObjectGuid>> candidates;
        for (auto const& ref : map->GetPlayers())
        {
            Player* member = ref.GetSource();
            if (!member || !member->IsInWorld() || member->IsBeingTeleported() || member->GetTeamId() != team)
                continue;

            PlayerbotAI* ai = GET_PLAYERBOT_AI(member);
            bool const autonomous = ai && !ai->HasGameClientMaster();
            if (autonomous)
                candidates.emplace_back(Rank(valley->GetInstanceID(), member->GetGUID().GetCounter(), 8),
                                        member->GetGUID());

            if (!member->IsAlive())
                continue;

            group->InBase |= member->GetExactDist2d(general) < 150.0f;
            if (autonomous && general->GetVictim() != member)
            {
                for (size_t i = 0; i < posts.size(); ++i)
                {
                    auto const& post = posts[i];
                    if (!post.Contested(valley, team))
                        continue;

                    float const range = member->GetExactDist(post.Banner);
                    float const height = std::abs(member->GetPositionZ() - post.Banner.GetPositionZ());
                    bool const tower = post.IsTower();
                    if (range > (tower ? 60.0f : 75.0f) || height > (tower ? 24.0f : 12.0f))
                        continue;

                    if (PlayerbotAI::IsHeal(member) || PlayerbotAI::IsTank(member))
                        break;

                    ObjectGuid const guid = member->GetGUID();
                    bool const returning = post.Assigned(guid);
                    float const cost = range - (returning ? 15.0f : 0.0f);
                    bool const local = tower ? range < 22.0f && height <= 7.0f : range <= (returning ? 60.0f : 40.0f);
                    if (local)
                    {
                        volunteers[i].emplace_back(cost, guid);
                        break;
                    }

                    // A guard on the ramp can return. Never pull a new guard out of combat or a general fight.
                    if (member->IsNonMeleeSpellCast(false) || (!returning && member->IsInCombat()) ||
                        (general->IsInCombat() && member->GetExactDist(general->GetHomePosition()) < 50.0f))
                        continue;

                    relief.emplace_back(cost, i, guid);
                }
            }

            if (member->GetExactDist(general->GetHomePosition()) <= RoomRadius)
                nearby.push_back(member);
        }
        std::sort(candidates.begin(), candidates.end());
        group->Miners = {};
        for (size_t i = 0; i < std::min(candidates.size(), group->Miners.size()); ++i)
            group->Miners[i] = candidates[i].second;

        bool const needMiners = valley->GetMineOwner(team == TEAM_HORDE ? AV_SOUTH_MINE : AV_NORTH_MINE) != team;
        auto const isMiner = [&](ObjectGuid guid)
        { return needMiners && std::find(group->Miners.begin(), group->Miners.end(), guid) != group->Miners.end(); };

        // Reserve all occupied posts first. The two Frostwolf towers share the same pool of relief.
        for (size_t i = 0; i < posts.size(); ++i)
        {
            auto& guards = posts[i].Guards;
            guards = {};
            std::sort(volunteers[i].begin(), volunteers[i].end());
            size_t count = 0;
            for (auto const& [cost, guid] : volunteers[i])
            {
                if (isMiner(guid))
                    continue;

                guards[count++] = guid;
                if (count == (i == 0 ? guards.size() : 2))
                    break;
            }
        }

        std::sort(relief.begin(), relief.end());
        for (auto const& [cost, index, guid] : relief)
        {
            auto& guard = posts[index].Guards.front();
            if (!guard.IsEmpty() || isMiner(guid))
                continue;

            if (std::none_of(posts.begin(), posts.end(),
                             [guid](ValleyPost const& post) { return post.Assigned(guid); }))
                guard = guid;
        }

        std::vector<std::tuple<int, float, ObjectGuid>> tanks;
        for (Player* member : nearby)
        {
            if (group->GuardPost(valley, member) || isMiner(member->GetGUID()))
                continue;

            ++group->Room.Players;
            if (PlayerbotAI::IsHeal(member))
                ++group->Room.Healers;
            else if (PlayerbotAI::IsTank(member))
            {
                ++group->Room.Tanks;
                PlayerbotAI* ai = GET_PLAYERBOT_AI(member);
                if (!ai || ai->HasGameClientMaster())
                    continue;

                ObjectGuid const guid = member->GetGUID();
                int const rank = guid == group->MainTank          ? 0
                                 : general->GetVictim() == member ? 1
                                 : guid == group->OffTank         ? 2
                                                                  : 3;
                tanks.emplace_back(rank, member->GetExactDist(general), guid);
            }
        }

        // A live tank keeps the assignment until it leaves the room. Promote the backup on the next update.
        std::sort(tanks.begin(), tanks.end());
        group->MainTank = tanks.empty() ? ObjectGuid::Empty : std::get<2>(tanks.front());
        group->OffTank = tanks.size() < 2 ? ObjectGuid::Empty : std::get<2>(tanks[1]);
        group->UpdateMarshals(valley, team);
        group->UpdatePlan(valley->GetStartTime(), general);
        return *group;
    }

    bool Committed() const { return Plan != Order::Gather && Plan != Order::Regroup; }

    bool OnMineDuty(BattlegroundAV const* valley, Player* member) const
    {
        TeamId const team = member->GetTeamId();
        return valley->GetMineOwner(team == TEAM_HORDE ? AV_SOUTH_MINE : AV_NORTH_MINE) != team &&
               std::find(Miners.begin(), Miners.end(), member->GetGUID()) != Miners.end();
    }

    bool CanOpen(Player* player) const
    {
        return MainTank.IsEmpty() ? PlayerbotAI::IsTank(player) : MainTank == player->GetGUID();
    }

    void UpdateMarshals(BattlegroundAV const* valley, TeamId team)
    {
        uint32 const first = team == TEAM_HORDE ? AV_CPLACE_A_MARSHAL_SOUTH : AV_CPLACE_H_MARSHAL_ICE;
        Marshals = 0;
        ObjectGuid const previous = OffTarget;
        OffTarget.Clear();
        int best = 0;
        for (uint32 slot = first; slot < first + MarshalCount; ++slot)
        {
            // A destroyed tower leaves an empty slot. GetBGCreature would log an error for this case.
            if (slot >= valley->BgCreatures.size() || valley->BgCreatures[slot].IsEmpty())
                continue;

            Creature* marshal = valley->GetBgMap()->GetCreature(valley->BgCreatures[slot]);
            if (!marshal || !marshal->IsAlive())
                continue;

            ++Marshals;
            Unit* victim = marshal->GetVictim();
            if (OffTank.IsEmpty() || !victim || !victim->IsPlayer() || victim->ToPlayer()->GetTeamId() != team ||
                marshal->IsInEvadeMode())
                continue;

            // Protect healers first, then keep the same marshal on the off tank.
            int const priority = PlayerbotAI::IsHeal(victim->ToPlayer()) ? 3 : marshal->GetGUID() == previous ? 2 : 1;
            if (priority > best)
            {
                best = priority;
                OffTarget = marshal->GetGUID();
            }
        }
    }

    void UpdatePlan(uint32 now, Creature* general)
    {
        if (Room.Players < 3)
            Assembled = 0;
        else if (!Assembled)
            Assembled = now;

        bool const engaged = general->IsInCombat() && general->GetVictim() && !general->IsInEvadeMode();
        bool const committed = Committed();
        if (engaged && general->GetHealthPct() <= 20.0f)
        {
            RegroupUntil = 0;
            Plan = Order::Finish;
            return;
        }

        // Give the next wave time to assemble if the last attack lost its tanks or healers.
        if (committed && (engaged || Plan == Order::Reinforce || Plan == Order::Finish) &&
            (!Room.Tanks || !Room.Healers || Room.Players < 3))
        {
            Assembled = 0;
            RegroupUntil = now + RegroupDelay;
        }

        if (now < RegroupUntil)
        {
            Plan = Order::Regroup;
            return;
        }

        Plan = Order::Gather;
        if (general->IsInEvadeMode())
            return;

        // A lone pull must not commit the team. Let reinforcements join a coordinated attack.
        if (engaged && committed && Room.Players >= 3)
        {
            Plan = Order::Reinforce;
            return;
        }

        // With all four marshals alive, send attackers to the towers first.
        static constexpr std::array<Strength, MarshalCount> required = {Strength{8, 1, 2}, Strength{12, 1, 3},
                                                                        Strength{16, 2, 4}, Strength{22, 3, 5}};
        if (Marshals < required.size() && Room.Meets(required[Marshals]))
            Plan = Order::Pull;
        else if (Assembled && now - Assembled >= StalemateDelay &&
                 Room.Meets(Marshals >= 3 ? required[1] : required[0]))
            Plan = Order::BreakStalemate;
    }

    static bool Ready(BattlegroundAV* valley, TeamId team, Creature* general)
    {
        return !general->IsInEvadeMode() && AtGeneral(valley, team, general).Committed();
    }
};

std::optional<ICNodePointType> GuardedIsleDepot(uint32 role)
{
    switch (role)
    {
        case 1:
            return NODE_TYPE_DOCKS;
        case 4:
            return NODE_TYPE_HANGAR;
        case 7:
            return NODE_TYPE_WORKSHOP;
        default:
            return std::nullopt;
    }
}

bool HoldingIsleDepot(BattlegroundIC* island, Player* bot, uint32 role)
{
    auto const depot = GuardedIsleDepot(role);
    if (!island || !depot || !bot->IsAlive() || bot->GetVehicle())
        return false;

    ICNodePoint const& point = island->GetICNodePoint(*depot);
    if (!point.needChange || point.faction != bot->GetBgTeamId())
        return false;

    GameObject* flag = island->GetBGObject(point.gameobject_type);
    return flag && bot->IsWithinDistInMap(flag, 30.0f);
}

enum class KeepPhase
{
    Enter,
    ReturnHome,
    Capture,
    Defend,
    Commander
};

struct KeepOrder
{
    KeepPhase phase;
    Position goal;
};

bool InsideIsleKeep(Player* player, bool hordeKeep)
{
    float const x = player->GetPositionX();
    float const y = player->GetPositionY();
    if (hordeKeep)
        return x > 1156.0f && y > -849.0f && y < -679.0f;
    return x < 408.0f && y > -900.0f && y < -765.0f;
}

Creature* EnemyCommander(BattlegroundIC* island, TeamId team)
{
    return island->GetBGCreature(team == TEAM_ALLIANCE ? BG_IC_NPC_OVERLORD_AGMAR
                                                       : BG_IC_NPC_HIGH_COMMANDER_HALFORD_WYRMBANE);
}

// Only needed during the one-minute contest. Keep two defenders at the banner once a strike group is inside.
class KeepAssaultGroup final : public DataMap::Base
{
public:
    bool CanAdvance(BattlegroundIC* island, Player* bot, GameObject* flag)
    {
        uint32 const now = island->GetStartTime();
        if (now >= _nextUpdate)
        {
            _nextUpdate = now + 2 * IN_MILLISECONDS;
            std::vector<std::pair<float, ObjectGuid>> nearby;
            for (auto const& ref : island->GetBgMap()->GetPlayers())
            {
                Player* member = ref.GetSource();
                if (!member || !member->IsInWorld() || !member->IsAlive() || member->GetVehicle() ||
                    member->GetBgTeamId() != bot->GetBgTeamId() ||
                    !InsideIsleKeep(member, bot->GetBgTeamId() == TEAM_ALLIANCE) ||
                    !member->IsWithinDistInMap(flag, 100.0f))
                    continue;

                PlayerbotAI* ai = GET_PLAYERBOT_AI(member);
                if (!ai || ai->HasGameClientMaster())
                    continue;

                float const penalty = PlayerbotAI::IsHeal(member) || PlayerbotAI::IsTank(member) ? 100.0f : 0.0f;
                nearby.emplace_back(member->GetExactDist(flag) + penalty, member->GetGUID());
            }

            _ready = nearby.size() >= 7;
            if (_ready)
            {
                std::sort(nearby.begin(), nearby.end());
                _guards = {nearby[0].second, nearby[1].second};
            }
        }

        return _ready && bot->GetGUID() != _guards[0] && bot->GetGUID() != _guards[1];
    }

private:
    uint32 _nextUpdate = 0;
    bool _ready = false;
    std::array<ObjectGuid, 2> _guards{};
};

// Use successive existing road junctions for reinforcements. Keep portals and cliff approaches use the BG paths.
std::optional<Position> NextIsleJunction(Player* player, bool towardHorde)
{
    float const x = player->GetPositionX();
    float const y = player->GetPositionY();
    if (x < 420.0f || x > 1135.0f || y < -935.0f || y > -655.0f || player->GetPositionZ() > 70.0f)
        return std::nullopt;

    BattleBotWaypoint const* best = nullptr;
    for (BattleBotPath const* path :
         {&vPath_IC_Ally_Front_Crossroad_to_Workshop, &vPath_IC_Horde_Front_Crossroad_to_Workshop,
          &vPath_IC_Ally_Keep_to_Ally_Front_Crossroad, &vPath_IC_Horde_Keep_to_Horde_Front_Crossroad})
    {
        for (auto const& wp : *path)
        {
            float const advance = towardHorde ? wp.x - x : x - wp.x;
            if (advance < 15.0f || player->GetExactDist(wp.x, wp.y, wp.z) > 160.0f)
                continue;
            if (!best || (towardHorde ? wp.x > best->x : wp.x < best->x))
                best = &wp;
        }
    }
    if (!best)
        return std::nullopt;
    return Position(best->x, best->y, best->z);
}

// A recalled guard on a side road may still be moving uphill to the hangar. Pick a nearby road
// point toward the open gate until the guard reaches the central road or the direct approach.
std::optional<Position> NextIsleReturnWaypoint(Player* player, Position const& gate)
{
    float remaining = player->GetExactDist(gate) - 15.0f;
    std::optional<Position> next;
    for (BattleBotPath const* path : vPaths_IC)
    {
        for (auto const& wp : *path)
        {
            if (std::abs(wp.z - player->GetPositionZ()) > 36.0f ||
                player->GetExactDistSq(wp.x, wp.y, wp.z) > 100.0f * 100.0f)
                continue;

            float const distance = gate.GetExactDist(wp.x, wp.y, wp.z);
            if (distance < remaining)
            {
                remaining = distance;
                next.emplace(wp.x, wp.y, wp.z);
            }
        }
    }
    return next;
}

// The home keep has no automatic infantry garrison. Recall a small group from its own half of the map
// after a breach. Leave drivers, bombers, escorts and the force attacking the other keep in place.
class IsleHomeGuard final : public DataMap::Base
{
public:
    static std::string const& Key(TeamId team)
    {
        static std::string const keys[] = {"playerbots.isle.home.alliance", "playerbots.isle.home.horde"};
        return keys[team == TEAM_HORDE ? 1 : 0];
    }

    bool Assigned(BattlegroundIC* island, Player* bot)
    {
        uint32 const now = island->GetStartTime();
        if (now >= _nextUpdate)
        {
            _nextUpdate = now + 2 * IN_MILLISECONDS;
            Refresh(island, bot->GetBgTeamId());
        }
        return Contains(bot->GetGUID());
    }

    bool Contains(ObjectGuid guid) const { return std::find(_guards.begin(), _guards.end(), guid) != _guards.end(); }

private:
    void Refresh(BattlegroundIC* island, TeamId team)
    {
        bool const horde = team == TEAM_HORDE;
        GameObject* flag = island->GetBGObject(horde ? BG_IC_GO_HORDE_BANNER : BG_IC_GO_ALLIANCE_BANNER);
        if (!flag)
        {
            _guards.clear();
            return;
        }

        std::vector<std::pair<float, Player*>> candidates;
        for (auto const& ref : island->GetBgMap()->GetPlayers())
        {
            Player* member = ref.GetSource();
            if (!member || !member->IsInWorld() || !member->IsAlive() || member->GetBgTeamId() != team ||
                member->GetVehicle() || member->GetTransport() || member->IsBeingTeleported() ||
                (horde ? member->GetPositionX() < 780.0f : member->GetPositionX() > 780.0f))
                continue;

            bool const assigned = Contains(member->GetGUID());
            // Allow time to turn around on the ramp without recruiting anyone on the upper deck.
            if (member->GetPositionZ() > (assigned ? 110.0f : 80.0f))
                continue;
            float const distance = member->GetExactDist(flag);
            if (distance > 520.0f || (!assigned && member->IsInCombat() && !InsideIsleKeep(member, horde)))
                continue;

            PlayerbotAI* ai = GET_PLAYERBOT_AI(member);
            if (!ai || ai->HasGameClientMaster() || EnterVehicleAction::GetIsleAssignment(member))
                continue;
            auto const status = IsleSiege::GetGroundStatus(member);
            if (status.bomb || status.retreat || status.escort)
                continue;

            // Avoid replacing a returning guard each time another player passes slightly closer.
            candidates.emplace_back(distance - (assigned ? 100.0f : 0.0f), member);
        }
        std::sort(candidates.begin(), candidates.end(), [](auto const& a, auto const& b) { return a.first < b.first; });
        size_t const limit = std::min<uint32>(3, island->GetPlayersCountByTeam(team) / 10);
        std::vector<ObjectGuid> guards;
        for (auto const& candidate : candidates)
        {
            if (guards.size() >= limit)
                break;
            Player* member = candidate.second;
            if (!Contains(member->GetGUID()))
                LOG_DEBUG("playerbots", "Isle {}: {} returns to home keep, team {}, flag distance {:.1f}",
                          island->GetInstanceID(), member->GetName(), uint32(team), member->GetExactDist(flag));
            guards.push_back(member->GetGUID());
        }
        _guards.swap(guards);
    }

    uint32 _nextUpdate = 0;
    std::vector<ObjectGuid> _guards;
};

bool GuardOwnKeep(BattlegroundIC* island, Player* player)
{
    if (!player->IsAlive() || player->GetVehicle() || player->GetTransport() || player->GetMap() != island->GetBgMap())
        return false;

    bool const horde = player->GetBgTeamId() == TEAM_HORDE;
    GameObject* port = island->GetBGObject(horde ? BG_IC_GO_HORDE_KEEP_PORTCULLIS : BG_IC_GO_DOODAD_PORTCULLISACTIVE02);
    if (!port || !port->isSpawned() || port->getLootState() != GO_ACTIVATED)
        return false;

    auto* guards = player->GetMap()->CustomData.GetDefault<IsleHomeGuard>(IsleHomeGuard::Key(player->GetBgTeamId()));
    return guards->Assigned(island, player);
}

// Both commanders become visible on the first breach. Check the actual gate of the destination keep.
std::optional<KeepOrder> GetKeepOrder(BattlegroundIC* island, Player* player)
{
    bool const home = GuardOwnKeep(island, player);
    bool const hordeKeep = home ? player->GetBgTeamId() == TEAM_HORDE : player->GetBgTeamId() == TEAM_ALLIANCE;
    if (!home)
    {
        GameObject* port =
            island->GetBGObject(hordeKeep ? BG_IC_GO_HORDE_KEEP_PORTCULLIS : BG_IC_GO_DOODAD_PORTCULLISACTIVE02);
        if (!port || !port->isSpawned() || port->getLootState() != GO_ACTIVATED)
            return std::nullopt;
    }

    if (!InsideIsleKeep(player, hordeKeep))
    {
        static constexpr std::array<uint32, 3> hordeGates = {BG_IC_GO_HORDE_GATE_1, BG_IC_GO_HORDE_GATE_2,
                                                             BG_IC_GO_HORDE_GATE_3};
        static constexpr std::array<uint32, 3> allianceGates = {BG_IC_GO_ALLIANCE_GATE_3, BG_IC_GO_ALLIANCE_GATE_1,
                                                                BG_IC_GO_ALLIANCE_GATE_2};
        GameObject* nearest = nullptr;
        for (uint32 index : hordeKeep ? hordeGates : allianceGates)
        {
            GameObject* gate = island->GetBGObject(index);
            if (gate && gate->GetDestructibleState() == GO_DESTRUCTIBLE_DESTROYED &&
                (!nearest || player->GetExactDist2d(gate) < player->GetExactDist2d(nearest)))
                nearest = gate;
        }
        if (!nearest)
            return std::nullopt;

        // Aim beyond the threshold, so the next movement starts on the courtyard side.
        Position inside = nearest->GetPosition();
        if (nearest->GetEntry() == GO_HORDE_GATE_1 || nearest->GetEntry() == GO_ALLIANCE_GATE_3)
            inside.m_positionX += hordeKeep ? 14.0f : -14.0f;
        else
            inside.m_positionY += inside.GetPositionY() < (hordeKeep ? -763.0f : -834.0f) ? 14.0f : -14.0f;
        return KeepOrder{home ? KeepPhase::ReturnHome : KeepPhase::Enter, inside};
    }

    ICNodePoint const& point = island->GetICNodePoint(hordeKeep ? NODE_TYPE_GRAVEYARD_H : NODE_TYPE_GRAVEYARD_A);
    GameObject* flag = island->GetBGObject(hordeKeep ? BG_IC_GO_HORDE_BANNER : BG_IC_GO_ALLIANCE_BANNER);
    if (!flag)
        return std::nullopt;

    Position goal = flag->GetPosition();
    if (home)
    {
        Creature* boss =
            island->GetBGCreature(hordeKeep ? BG_IC_NPC_OVERLORD_AGMAR : BG_IC_NPC_HIGH_COMMANDER_HALFORD_WYRMBANE);
        if (boss && boss->IsAlive() && boss->IsInCombat())
            return KeepOrder{KeepPhase::Defend, boss->GetHomePosition()};
    }
    if (point.faction != player->GetBgTeamId())
        return KeepOrder{KeepPhase::Capture, goal};

    static std::string const attackA = "playerbots.isle.attack.alliance";
    static std::string const attackH = "playerbots.isle.attack.horde";
    if (!home && (!point.needChange || player->GetMap()
                                           ->CustomData.GetDefault<KeepAssaultGroup>(hordeKeep ? attackH : attackA)
                                           ->CanAdvance(island, player, flag)))
    {
        Creature* boss = EnemyCommander(island, player->GetBgTeamId());
        if (boss && boss->IsAlive() && boss->IsVisible())
            return KeepOrder{KeepPhase::Commander, boss->GetHomePosition()};
    }

    // Cover the flag while the capture timer runs. A stable offset avoids crowding the channeler.
    float const angle = float(player->GetGUID().GetCounter() % 12) * float(M_PI) / 6.0f;
    goal.m_positionX += 9.0f * std::cos(angle);
    goal.m_positionY += 9.0f * std::sin(angle);
    return KeepOrder{KeepPhase::Defend, goal};
}
}  // namespace

bool ValleyGeneralAction::IsMarshal(Unit const* unit)
{
    if (!unit || !unit->IsCreature())
        return false;

    // A destroyed tower removes its marshal. A lookup by battleground slot would report a missing creature.
    for (uint32 id = AV_NPC_A_MARSHAL_SOUTH; id <= AV_NPC_H_MARSHAL_WTOWER; ++id)
        if (unit->GetEntry() == BG_AV_CreatureInfo[id])
            return true;

    return false;
}

ValleyGeneralAction::PullInfo ValleyGeneralAction::InspectPull(BattlegroundAV const* valley, TeamId team)
{
    // The sampler must never create a cache or refresh assignments.
    auto const* group = valley->GetBgMap()->CustomData.Get<ValleyGroup>(ValleyGroup::Key(team));
    if (!group)
        return {"unknown", 0, 0, 0, 0};

    char const* order = "unknown";
    switch (group->Plan)
    {
        case ValleyGroup::Order::Gather:
            order = "gather";
            break;
        case ValleyGroup::Order::Pull:
            order = "pull";
            break;
        case ValleyGroup::Order::Reinforce:
            order = "reinforce";
            break;
        case ValleyGroup::Order::Finish:
            order = "finish";
            break;
        case ValleyGroup::Order::BreakStalemate:
            order = "stalemate";
            break;
        case ValleyGroup::Order::Regroup:
            order = "regroup";
            break;
    }
    return {order, group->Marshals, group->Room.Players, group->Room.Tanks, group->Room.Healers};
}

ValleyGeneralAction::Duty ValleyGeneralAction::InspectDuty(BattlegroundAV const* valley, Player* member)
{
    Duty duty;
    auto const* group = member->GetMap()->CustomData.Get<ValleyGroup>(ValleyGroup::Key(member->GetTeamId()));
    if (!group)
        return duty;

    if (auto const* post = group->GuardPost(valley, member))
        duty.GuardNode = static_cast<int32>(post->Node);

    if (group->MainTank == member->GetGUID())
        duty.TankRole = "main";
    else if (group->OffTank == member->GetGUID())
        duty.TankRole = "off";

    return duty;
}

bool ValleyGeneralAction::MayPull(Player* player)
{
    auto const* group = player->GetMap()->CustomData.Get<ValleyGroup>(ValleyGroup::Key(player->GetTeamId()));
    return group && group->Committed() && group->CanOpen(player);
}

bool ValleyGeneralAction::IsMainTank(Player* player)
{
    auto const* group = player->GetMap()->CustomData.Get<ValleyGroup>(ValleyGroup::Key(player->GetTeamId()));
    return group && group->MainTank == player->GetGUID();
}

bool ValleyGeneralAction::HoldTarget(Creature* target, uint32 now)
{
    Unit* victim = target->GetVictim();
    if (victim && victim != bot && (!victim->IsPlayer() || !PlayerbotAI::IsTank(victim->ToPlayer())) &&
        !bot->IsMounted())
    {
        char const* spell = nullptr;
        switch (bot->getClass())
        {
            case CLASS_WARRIOR:
                spell = "taunt";
                break;
            case CLASS_DRUID:
                spell = "growl";
                break;
            case CLASS_PALADIN:
                spell = "hand of reckoning";
                break;
            case CLASS_DEATH_KNIGHT:
                spell = "dark command";
                break;
            default:
                break;
        }
        if (spell && botAI->CanCastSpell(spell, target))
        {
            _lastFocus = now;
            return botAI->CastSpell(spell, target);
        }
    }

    if (bot->GetVictim() == target && AI_VALUE(Unit*, "current target") == target)
        return false;

    Unit* enemy = IsleSiege::PrepareGroundAttack(bot, target);
    if (!enemy || !Attack(enemy))
        return false;

    _lastFocus = now;
    return true;
}

bool ValleyGeneralAction::isUseful()
{
    Battleground* bg = bot->GetBattleground();
    return bg && bg->GetStatus() == STATUS_IN_PROGRESS && bg->ToBattlegroundAV() && bot->IsAlive() &&
           bg->GetBgMap() == bot->GetMap() && !bot->IsBeingTeleported() && !botAI->HasGameClientMaster() &&
           !bot->IsNonMeleeSpellCast(false);
}

bool ValleyGeneralAction::Execute(Event /*event*/)
{
    if (!isUseful())
        return false;

    BattlegroundAV* valley = bot->GetBattleground()->ToBattlegroundAV();
    uint32 const now = getMSTime();
    TeamId const team = bot->GetTeamId();
    Creature* general = valley->GetBGCreature(team == TEAM_HORDE ? AV_CPLACE_A_BOSS : AV_CPLACE_H_BOSS);
    if (!general || !general->IsAlive())
        return false;

    Position const& home = general->GetHomePosition();
    float const distance = bot->GetExactDist(home);
    // A general can pick a new victim on the tower ramp between two focus checks.
    // Let the victim return immediately, even when the last attack was less than three seconds ago.
    if (general->GetVictim() == bot && !general->IsInEvadeMode() && distance <= 145.0f &&
        bot->GetExactDist2d(home) > 20.0f && std::abs(bot->GetPositionZ() - home.GetPositionZ()) <= 24.0f)
    {
        if (bot->IsImmobilizedState())
            return false;

        // Leave an active return path in place so the bot can use other combat actions.
        MotionMaster* motion = bot->GetMotionMaster();
        float x, y, z;
        if (bot->isMoving() && motion->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE &&
            motion->GetDestination(x, y, z) && home.GetExactDist(x, y, z) <= 8.0f)
            return false;

        return MoveNear(bot->GetMapId(), home.GetPositionX(), home.GetPositionY(), home.GetPositionZ(), 4.0f,
                        MovementPriority::MOVEMENT_COMBAT);
    }

    if (_lastFocus && now - _lastFocus < 3 * IN_MILLISECONDS)
        return false;

    auto const& group = ValleyGroup::AtGeneral(valley, team, general);
    if (botAI->IsHeal(bot))
    {
        if (distance > ValleyGroup::ApproachRadius || group.Plan == ValleyGroup::Order::Regroup ||
            group.MainTank.IsEmpty() || bot->IsImmobilizedState() || general->GetVictim() == bot ||
            (bot->GetVictim() && bot->GetVictim()->IsPlayer()) || group.OnMineDuty(valley, bot))
            return false;

        Player* tank = ObjectAccessor::GetPlayer(bot->GetMap(), group.MainTank);
        if (!tank || !tank->IsAlive() || !tank->IsInWorld() || tank->IsBeingTeleported() || tank->GetTeamId() != team ||
            tank->GetExactDist(home) > ValleyGroup::RoomRadius ||
            (distance <= ValleyGroup::RoomRadius && bot->GetDistance(tank) <= 22.0f && bot->IsWithinLOSInMap(tank)))
            return false;

        // Let an available heal take priority over a change of position.
        Unit* patient = AI_VALUE(Unit*, "party member to heal");
        if (patient && patient->IsAlive() && patient->IsInWorld() && patient->GetMap() == bot->GetMap() &&
            bot->IsFriendlyTo(patient) && patient->GetHealthPct() < sPlayerbotAIConfig.MediumHealth &&
            bot->IsWithinDistInMap(patient, sPlayerbotAIConfig.HealDistance) && bot->IsWithinLOSInMap(patient))
            return false;

        Position const& goal = !general->IsInCombat() && distance > ValleyGroup::RoomRadius
                                   ? (team == TEAM_HORDE ? AV_BOSS_WAIT_H : AV_BOSS_WAIT_A)
                                   : tank->GetPosition();
        if (!MoveNear(bot->GetMapId(), goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(),
                      general->IsInCombat() ? 8.0f : 3.0f, MovementPriority::MOVEMENT_COMBAT))
            return false;

        _lastFocus = now;
        return true;
    }

    if (auto const* post = group.GuardPost(valley, bot))
    {
        if (bot->IsImmobilizedState() || general->GetVictim() == bot ||
            !post->NeedsReturn(bot, post->IsTower() ? 12.0f : 18.0f))
            return false;

        Position const& station = post->Station();
        if (!MoveNear(bot->GetMapId(), station.GetPositionX(), station.GetPositionY(), station.GetPositionZ(), 1.5f,
                      MovementPriority::MOVEMENT_COMBAT))
            return false;

        _lastFocus = now;
        return true;
    }

    // The outer posts are far outside the general's room. Apply the pull radius only after guard duty.
    if (distance > 65.0f || general->IsInEvadeMode() || general->GetExactDist(home) > 40.0f ||
        !bot->IsValidAttackTarget(general) || !ValleyGroup::Ready(valley, team, general) ||
        (!general->IsInCombat() && !group.CanOpen(bot)))
        return false;

    Unit* victim = bot->GetVictim();
    bool const onMarshal = IsMarshal(victim);
    bool const mainTank = bot->GetGUID() == group.MainTank;
    if (bot->GetGUID() == group.OffTank && !group.OffTarget.IsEmpty() && general->IsInCombat() &&
        general->GetVictim() != bot)
    {
        Creature* marshal = bot->GetMap()->GetCreature(group.OffTarget);
        if (marshal && marshal->IsAlive() && marshal->IsInCombat() && !marshal->IsInEvadeMode() &&
            bot->GetDistance(marshal) <= 28.0f && bot->IsValidAttackTarget(marshal) && bot->IsWithinLOSInMap(marshal))
            return HoldTarget(marshal, now);
    }

    if (!mainTank && onMarshal && botAI->IsTank(bot) && victim->GetVictim() == bot && general->GetVictim() != bot)
        return false;

    if (!mainTank && victim == general && AI_VALUE(Unit*, "current target") == general)
        return false;

    // Help the pull reach the room instead of splitting on marshals at the entrance.
    if (bot->GetDistance(general) > 28.0f || bot->GetExactDist(home) > 40.0f || !bot->IsWithinLOSInMap(general))
    {
        if (bot->IsImmobilizedState() || std::abs(bot->GetPositionZ() - home.GetPositionZ()) > 10.0f ||
            (bot->isMoving() && bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE) ||
            (victim && victim->IsPlayer()) || distance < 5.0f)
            return false;

        MovementPriority const priority =
            onMarshal && general->IsInCombat() ? MovementPriority::MOVEMENT_COMBAT : MovementPriority::MOVEMENT_NORMAL;
        return MoveNear(bot->GetMapId(), home.GetPositionX(), home.GetPositionY(), home.GetPositionZ(), 4.0f, priority);
    }

    if (mainTank)
        return HoldTarget(general, now);

    uint32 const entry = general->GetEntry();
    Unit* target = IsleSiege::PrepareGroundAttack(bot, general);
    if (!target || !Attack(target))
        return false;

    // Allow class skills to execute between retargets even if the combat engine selected another enemy.
    _lastFocus = now;
    LOG_DEBUG("playerbots", "Valley {}: {} attacks general {}", bot->GetInstanceId(), bot->GetName(), entry);
    return true;
}

bool IsleKeepAssaultAction::IsHomeGuard(Player* player)
{
    // The world-thread replay sampler must not refresh assignments or create a missing plan.
    auto const* guards = player->GetMap()->CustomData.Get<IsleHomeGuard>(IsleHomeGuard::Key(player->GetBgTeamId()));
    return guards && guards->Contains(player->GetGUID());
}

bool IsleKeepAssaultAction::isUseful()
{
    Battleground* bg = bot->GetBattleground();
    return bg && bg->GetStatus() == STATUS_IN_PROGRESS && bg->ToBattlegroundIC() && bot->IsAlive() &&
           !bot->GetVehicle() && !botAI->HasGameClientMaster() && !bot->IsBeingTeleported() &&
           !bot->IsNonMeleeSpellCast(false);
}

bool IsleKeepAssaultAction::Execute(Event /*event*/)
{
    if (!isUseful())
        return false;

    BattlegroundIC* island = bot->GetBattleground()->ToBattlegroundIC();
    auto order = GetKeepOrder(island, bot);
    if (!order)
        return false;

    Position goal = order->goal;
    if ((order->phase == KeepPhase::Enter || order->phase == KeepPhase::ReturnHome) && bot->GetExactDist(goal) > 180.0f)
    {
        auto junction = NextIsleJunction(bot, goal.GetPositionX() > bot->GetPositionX());
        if (!junction && order->phase == KeepPhase::ReturnHome)
            junction = NextIsleReturnWaypoint(bot, goal);
        if (!junction)
            return false;
        goal = *junction;
    }

    float const distance = bot->GetExactDist(goal);
    if (order->phase == KeepPhase::Commander && distance <= 22.0f &&
        std::abs(bot->GetPositionZ() - goal.GetPositionZ()) < 6.0f)
    {
        Creature* boss = EnemyCommander(island, bot->GetBgTeamId());
        if (boss && bot->IsValidAttackTarget(boss) && bot->IsWithinDistInMap(boss, 28.0f) &&
            bot->IsWithinLOSInMap(boss))
        {
            if (botAI->IsHeal(bot) || bot->GetVictim() == boss || AI_VALUE(Unit*, "current target") == boss)
                return false;

            Unit* target = IsleSiege::PrepareGroundAttack(bot, boss);
            return target && Attack(target);
        }
    }

    if (bot->IsInCombat() || botAI->GetState() == BOT_STATE_COMBAT || PlayerHasFlag::IsCapturingFlag(bot))
        return false;

    if (order->phase == KeepPhase::Capture && distance <= INTERACTION_DISTANCE)
        return false;  // The existing flag action handles interaction, interruption and friendly channelers.

    if (order->phase == KeepPhase::Defend && distance < 3.0f)
        return true;

    if (distance < 2.0f)
        return false;

    return MoveTo(bot->GetMapId(), goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(), false, false, false,
                  true, MovementPriority::MOVEMENT_COMBAT) ||
           bot->isMoving();
}

bool BGTactics::Execute(Event /*event*/)
{
    Battleground* bg = bot->GetBattleground();
    if (!bg)
    {
        botAI->ResetStrategies();
        return false;
    }

    if (bg->GetStatus() == STATUS_WAIT_LEAVE)
        return BGStatusAction::LeaveBG(botAI);

    if (bg->isArena())
    {
        // can't use this in arena - no vPaths/vFlagIds (will crash server)
        botAI->ResetStrategies();
        return false;
    }

    if (bg->GetStatus() == STATUS_IN_PROGRESS)
        botAI->ChangeStrategy("-buff", BOT_STATE_NON_COMBAT);

    std::vector<BattleBotPath*> const* vPaths;
    std::vector<uint32> const* vFlagIds;
    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bot->GetBattleground()->GetBgTypeID(true);

    switch (bgType)
    {
        case BATTLEGROUND_AB:
        {
            vPaths = &vPaths_AB;
            vFlagIds = &vFlagsAB;
            break;
        }
        case BATTLEGROUND_AV:
        {
            vPaths = &vPaths_AV;
            vFlagIds = &vFlagsAV;
            break;
        }
        case BATTLEGROUND_WS:
        {
            vPaths = &vPaths_WS;
            vFlagIds = &vFlagsWS;
            break;
        }
        case BATTLEGROUND_EY:
        {
            vPaths = &vPaths_EY;
            vFlagIds = &vFlagsEY;
            break;
        }
        case BATTLEGROUND_IC:
        {
            vPaths = &vPaths_IC;
            vFlagIds = &vFlagsIC;
            break;
        }
        default:
            // can't use this in this BG - no vPaths/vFlagIds (will crash server)
            botAI->ResetStrategies();
            return false;
    }

    if (getName() == "move to start")
        return moveToStart();

    if (getName() == "reset objective force")
    {
        if (bgType == BATTLEGROUND_AV && bot->IsNonMeleeSpellCast(false))
            return false;

        bool isCarryingFlag =
            bot->HasAura(BG_WS_SPELL_WARSONG_FLAG) ||
            bot->HasAura(BG_WS_SPELL_SILVERWING_FLAG) ||
            bot->HasAura(BG_EY_NETHERSTORM_FLAG_SPELL);

        if (!isCarryingFlag)
        {
            bot->StopMoving();
            bot->GetMotionMaster()->Clear();
            return resetObjective();  // Reset objective to not use "old" data
        }
    }

    if (getName() == "select objective")
        return selectObjective();

    if (bgType == BATTLEGROUND_AV && bg->GetStatus() == STATUS_IN_PROGRESS && getName() == "move to objective" &&
        bot->IsAlive() && !bot->IsBeingTeleported() && !botAI->HasGameClientMaster() &&
        bg->GetBgMap() == bot->GetMap() && !bot->IsInCombat() && !bot->GetVictim() &&
        !bot->IsNonMeleeSpellCast(false) && !bot->IsImmobilizedState())
    {
        TeamId const team = bot->GetTeamId();
        auto* valley = bg->ToBattlegroundAV();
        Creature* general = bg->GetBGCreature(team == TEAM_HORDE ? AV_CPLACE_A_BOSS : AV_CPLACE_H_BOSS);
        if (valley && general && general->IsAlive())
        {
            auto const& group = ValleyGroup::AtGeneral(valley, team, general);
            if (auto const* post = group.GuardPost(valley, bot))
            {
                if (!post->NeedsReturn(bot, 10.0f))
                {
                    if (bot->isMoving() &&
                        bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
                        bot->StopMoving();

                    return false;
                }

                Position const& station = post->Station();
                return MoveNear(bot->GetMapId(), station.GetPositionX(), station.GetPositionY(), station.GetPositionZ(),
                                1.5f);
            }

            if (group.Plan == ValleyGroup::Order::Regroup &&
                bot->GetExactDist(general->GetHomePosition()) <= ValleyGroup::ApproachRadius &&
                !group.OnMineDuty(valley, bot))
            {
                Position const& rally = team == TEAM_HORDE ? AV_BOSS_WAIT_H : AV_BOSS_WAIT_A;
                if (bot->GetExactDist(rally) <= 6.0f)
                {
                    if (bot->isMoving() &&
                        bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
                        bot->StopMoving();

                    return false;
                }

                return MoveNear(bot->GetMapId(), rally.GetPositionX(), rally.GetPositionY(), rally.GetPositionZ(),
                                3.0f);
            }
        }
    }

    if (bgType == BATTLEGROUND_AB && bg->GetStatus() == STATUS_IN_PROGRESS && getName() == "move to objective" &&
        bot->IsAlive() && !bot->IsBeingTeleported() && !botAI->HasGameClientMaster() && bg->GetBgMap() == bot->GetMap() &&
        !bot->IsInCombat() && !bot->GetVictim() && !bot->IsNonMeleeSpellCast(false))
    {
        BattlegroundAB* basin = bg->ToBattlegroundAB();
        if (!basin)
            return false;
        auto const friendly = [basin](uint32 point, TeamId team) { return HoldingBasinBanner(basin, point, team); };
        if (auto const post = BannerGuards<BG_AB_DYNAMIC_NODES_COUNT>::Post(bg, bot, "playerbots.basin.guards", 45.0f,
                                                                           BasinBanner, friendly))
        {
            if (bot->GetExactDist(*post) <= 10.0f)
            {
                // The guard may still have the old attack route after a capture or handoff.
                if (bot->isMoving() && bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
                {
                    bot->GetMotionMaster()->Clear();
                    bot->StopMoving();
                }
                return true;
            }
            return MoveNear(bot->GetMapId(), post->GetPositionX(), post->GetPositionY(), post->GetPositionZ(), 4.0f);
        }

        if (auto const support = BasinResponse(basin, bot); support && bot->GetExactDist(*support) > 12.0f)
        {
            if (!bot->IsMounted() && bot->GetExactDist(*support) > 75.0f && bot->IsOutdoors() &&
                botAI->DoSpecificAction("check mount state", Event(), true))
                return true;
            PositionInfo& objective = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
            if (!objective.isSet() || objective.x != support->GetPositionX() || objective.y != support->GetPositionY())
            {
                objective.Set(support->GetPositionX(), support->GetPositionY(), support->GetPositionZ(),
                              bot->GetMapId());
                return moveToObjective(false) || selectObjectiveWp(*vPaths) || moveToObjective(true);
            }
        }
    }

    if (bgType == BATTLEGROUND_EY && bg->GetStatus() == STATUS_IN_PROGRESS && bot->IsAlive() &&
        !bot->IsBeingTeleported() && !botAI->HasGameClientMaster() && bg->GetBgMap() == bot->GetMap() &&
        (getName() == "move to objective" || getName() == "check flag"))
    {
        BattlegroundEY* eye = bg->ToBattlegroundEY();
        if (!eye)
            return false;
        if (eye->GetFlagPickerGUID() == bot->GetGUID())
        {
            EyeFlagGoal const goal = EyeCarrierGoal(eye, bot);
            AreaTrigger const* area = goal.trigger;
            if (!area)
                return false;

            PositionInfo& objective = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
            if (goal.controlled && bot->IsInAreaTriggerRadius(area))
            {
                WorldPacket data(CMSG_AREATRIGGER);
                data << area->entry;
                bot->GetSession()->HandleAreaTriggerOpcode(data);
                if (eye->GetFlagPickerGUID() != bot->GetGUID())
                {
                    objective.Reset();
                    LOG_DEBUG("playerbots", "Eye {}: {} delivered flag at {}", bg->GetInstanceID(), bot->GetName(),
                              area->entry);
                    return true;
                }
                return false;
            }

            if (getName() == "check flag" || (!goal.controlled && bot->IsInCombat()))
                return false;

            // Until a deposit opens, meet the assigned guard before running alone through a visible enemy.
            if (!goal.controlled)
            {
                auto const* plan = bot->GetMap()->CustomData.Get<PointResponse>(
                    bot->GetTeamId() == TEAM_ALLIANCE ? "playerbots.eye.alliance" : "playerbots.eye.horde");
                if (plan && plan->Carrier == bot->GetGUID() && plan->Regroup && eye->GetStartTime() < plan->Next)
                {
                    Player* guard = ObjectAccessor::GetPlayer(eye->GetBgMap(), plan->Escort);
                    if (guard && guard->IsAlive() && !guard->IsBeingTeleported() &&
                        guard->GetTeamId() == bot->GetTeamId() && bot->GetExactDist(guard) > 25.0f &&
                        MoveNear(guard, 8.0f, MovementPriority::MOVEMENT_COMBAT))
                    {
                        objective.Reset();
                        LOG_DEBUG("playerbots", "Eye {}: team {} carrier regroups", eye->GetInstanceID(),
                                  uint32(bot->GetTeamId()));
                        return true;
                    }
                }
            }

            bool const changed = !objective.isSet() || objective.x != area->x || objective.y != area->y;
            objective.Set(area->x, area->y, area->z, bot->GetMapId());
            float const distance = bot->GetExactDist(area->x, area->y, area->z);
            if (!goal.controlled && distance < 15.0f)
                return false;
            if (!changed && bot->isMoving())
                return false;
            if (distance > 100.0f && selectObjectiveWp(*vPaths))
                return true;
            return MoveTo(bot->GetMapId(), area->x, area->y, area->z, false, false, false, true,
                          MovementPriority::MOVEMENT_COMBAT);
        }

        if (getName() == "move to objective" && !bot->IsInCombat() && !bot->GetVictim() &&
            !bot->IsNonMeleeSpellCast(false))
        {
            auto const center = [](uint32 point) { return EY_NodePositions.at(point); };
            auto const friendly = [eye](uint32 point, TeamId team)
            {
                return eye->GetCapturePointInfo(point).IsUnderControl(team);
            };
            if (auto const post = BannerGuards<EY_POINTS_MAX>::Post(eye, bot, "playerbots.eye.guards",
                                                                    float(BG_EY_POINT_RADIUS), center, friendly,
                                                                    eye->GetFlagPickerGUID()))
            {
                if (bot->GetExactDist(*post) <= 12.0f)
                    return false;
                return MoveTo(bot->GetMapId(), post->GetPositionX(), post->GetPositionY(), post->GetPositionZ());
            }
            if (auto const support = EyeResponse(eye, bot))
            {
                if (!bot->IsMounted() && bot->GetExactDist(*support) > 85.0f && bot->IsOutdoors() &&
                    botAI->DoSpecificAction("check mount state", Event(), true))
                    return true;
                if (bot->GetExactDist(*support) <= 12.0f)
                {
                    if (bot->isMoving() &&
                        bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
                        bot->StopMoving();
                    return false;
                }
                PositionInfo& objective = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
                // A moving carrier should not restart the route on every update.
                if (!objective.isSet() || support->GetExactDist(objective.x, objective.y, objective.z) > 8.0f)
                {
                    objective.Set(support->GetPositionX(), support->GetPositionY(), support->GetPositionZ(),
                                  bot->GetMapId());
                    return moveToObjective(false) || selectObjectiveWp(*vPaths) || moveToObjective(true);
                }
            }
        }
    }

    if (bgType == BATTLEGROUND_IC && bot->GetVehicle())
    {
        if (getName() == "check flag")
            return false;

        if (getName() == "move to objective")
        {
            if (bg->GetStatus() != STATUS_IN_PROGRESS || !botAI->IsInVehicle(true) || botAI->HasGameClientMaster())
                return false;

            Unit* vehicle = bot->GetVehicleBase();
            switch (vehicle->GetEntry())
            {
                case NPC_CATAPULT:
                case NPC_SIEGE_ENGINE_H:
                case NPC_SIEGE_ENGINE_A:
                case NPC_DEMOLISHER:
                case NPC_GLAIVE_THROWER_H:
                case NPC_GLAIVE_THROWER_A:
                    break;
                default:
                    return false;
            }

            // A siege driver follows one movement order at a time, even while in combat.
            PositionMap& positions = context->GetValue<PositionMap&>("position")->Get();
            if (!IsleSiege::SetObjective(bg->ToBattlegroundIC(), botAI, true))
                return false;
            PositionInfo& goal = positions["bg objective"];
            if ((!positions["bg siege"].isSet() && vehicle->GetEntry() != NPC_CATAPULT) || !goal.isSet())
                return false;

            float const distance = vehicle->GetExactDist2d(goal.x, goal.y);
            if (vehicle->isMoving() || distance < 6.0f)
                return true;

            if (distance > 180.0f && selectObjectiveWp(*vPaths))
                return true;

            return MoveNear(bot->GetMapId(), goal.x, goal.y, goal.z, 1.5f);
        }
    }

    if (getName() == "move to objective")
    {
        if (bg->GetStatus() == STATUS_WAIT_JOIN)
            return false;
        if (bot->isMoving())
            return false;

        if (!bot->IsStopped())
            return false;

        switch (bot->GetMotionMaster()->GetCurrentMovementGeneratorType())
        {
            // TODO: should ESCORT_MOTION_TYPE be here seeing as bots use it by default?
            case IDLE_MOTION_TYPE:
            case CHASE_MOTION_TYPE:
            case POINT_MOTION_TYPE:
                break;
            default:
                return true;
        }

        if (vFlagIds && atFlag(*vPaths, *vFlagIds))
            return true;

        if (useBuff())
            return true;

        // NOTE: can't use IsInCombat() when in vehicle as player is stuck in combat forever while in vehicle (ac bug?)
        bool inCombat = bot->GetVehicle() ? (bool)AI_VALUE(Unit*, "enemy player target") : bot->IsInCombat();
        // a vehicle driver with a siege position keeps driving to it; its weapons still fire on the way
        bool const siegeDrive = botAI->IsInVehicle(true) &&
                                context->GetValue<PositionMap&>("position")->Get()["bg siege"].isSet();
        if (inCombat && !siegeDrive && !PlayerHasFlag::IsCapturingFlag(bot))
        {
            // bot->GetMotionMaster()->MovementExpired();
            return false;
        }

        PositionInfo const objective = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
        float objectiveDist = FLT_MAX;
        if (objective.isSet())
            objectiveDist = bot->GetDistance(objective.x, objective.y, objective.z);
        if (objectiveDist < BG_OBJECTIVE_REACHED_DISTANCE)
            moveToObjective(false);  // The bot arrived. Reset the objective and select a new one without movement.
        else if (moveToObjective(false) || selectObjectiveWp(*vPaths))
            return true;
        else
            return moveToObjective(true);

        // bot with flag should only move to objective
        if (bot->HasAura(BG_WS_SPELL_WARSONG_FLAG) || bot->HasAura(BG_WS_SPELL_SILVERWING_FLAG) ||
            bot->HasAura(BG_EY_NETHERSTORM_FLAG_SPELL))
            return false;

        // EotS routes meet at the bases, bridges and center: head straight to the objective instead of a random route
        if (bgType == BATTLEGROUND_EY)
            return moveToObjective(true);

        // A random route here would overwrite the approach to the selected banner.
        if (bgType == BATTLEGROUND_AV || bgType == BATTLEGROUND_AB)
            return true;

        if (startNewPathBegin(*vPaths) || startNewPathFree(*vPaths))
            return true;

        return moveToObjective(true);
    }

    if (getName() == "use buff")
        return useBuff();

    if (getName() == "check flag")
    {
        if (vFlagIds && atFlag(*vPaths, *vFlagIds))
            return true;
    }

    if (getName() == "check objective")
        return resetObjective();

    return false;
}

bool BGTactics::moveToStart(bool force)
{
    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return false;

    if (!force && bg->GetStatus() != STATUS_WAIT_JOIN)
        return false;

    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bg->GetBgTypeID(true);

    if (bgType == BATTLEGROUND_WS)
    {
        uint32 role = context->GetValue<uint32>("bg role")->Get();

        int startSpot = role < 4 ? BB_WSG_WAIT_SPOT_LEFT : role > 6 ? BB_WSG_WAIT_SPOT_RIGHT : BB_WSG_WAIT_SPOT_SPAWN;
        if (bg->GetStatus() == STATUS_WAIT_JOIN)
        {
            WsgTeamAssignment assignment = context->GetValue<WsgTeamAssignment>("wsg team assignment")->Get();
            constexpr uint32 startSpotCount = 3;
            startSpot = assignment.Role % startSpotCount;
        }
        if (startSpot == BB_WSG_WAIT_SPOT_RIGHT)
        {
            if (bot->GetTeamId() == TEAM_HORDE)
                MoveTo(bg->GetMapId(), WS_WAITING_POS_HORDE_1.GetPositionX() + frand(-4.0f, 4.0f),
                       WS_WAITING_POS_HORDE_1.GetPositionY() + frand(-4.0f, 4.0f),
                       WS_WAITING_POS_HORDE_1.GetPositionZ());
            else
                MoveTo(bg->GetMapId(), WS_WAITING_POS_ALLIANCE_1.GetPositionX() + frand(-4.0f, 4.0f),
                       WS_WAITING_POS_ALLIANCE_1.GetPositionY() + frand(-4.0f, 4.0f),
                       WS_WAITING_POS_ALLIANCE_1.GetPositionZ());
        }
        else if (startSpot == BB_WSG_WAIT_SPOT_LEFT)
        {
            if (bot->GetTeamId() == TEAM_HORDE)
                MoveTo(bg->GetMapId(), WS_WAITING_POS_HORDE_2.GetPositionX() + frand(-4.0f, 4.0f),
                       WS_WAITING_POS_HORDE_2.GetPositionY() + frand(-4.0f, 4.0f),
                       WS_WAITING_POS_HORDE_2.GetPositionZ());
            else
                MoveTo(bg->GetMapId(), WS_WAITING_POS_ALLIANCE_2.GetPositionX() + frand(-4.0f, 4.0f),
                       WS_WAITING_POS_ALLIANCE_2.GetPositionY() + frand(-4.0f, 4.0f),
                       WS_WAITING_POS_ALLIANCE_2.GetPositionZ());
        }
        else  // BB_WSG_WAIT_SPOT_SPAWN
        {
            if (bot->GetTeamId() == TEAM_HORDE)
                MoveTo(bg->GetMapId(), WS_WAITING_POS_HORDE_3.GetPositionX() + frand(-10.0f, 10.0f),
                       WS_WAITING_POS_HORDE_3.GetPositionY() + frand(-10.0f, 10.0f),
                       WS_WAITING_POS_HORDE_3.GetPositionZ());
            else
                MoveTo(bg->GetMapId(), WS_WAITING_POS_ALLIANCE_3.GetPositionX() + frand(-10.0f, 10.0f),
                       WS_WAITING_POS_ALLIANCE_3.GetPositionY() + frand(-10.0f, 10.0f),
                       WS_WAITING_POS_ALLIANCE_3.GetPositionZ());
        }
    }
    else if (bgType == BATTLEGROUND_AB)
    {
        if (bot->GetTeamId() == TEAM_HORDE)
            MoveTo(bg->GetMapId(), AB_WAITING_POS_HORDE.GetPositionX() + frand(-7.0f, 7.0f),
                   AB_WAITING_POS_HORDE.GetPositionY() + frand(-2.0f, 2.0f), AB_WAITING_POS_HORDE.GetPositionZ());
        else
            MoveTo(bg->GetMapId(), AB_WAITING_POS_ALLIANCE.GetPositionX() + frand(-7.0f, 7.0f),
                   AB_WAITING_POS_ALLIANCE.GetPositionY() + frand(-2.0f, 2.0f), AB_WAITING_POS_ALLIANCE.GetPositionZ());
    }
    else if (bgType == BATTLEGROUND_AV)
    {
        if (bot->GetTeamId() == TEAM_HORDE)
            MoveTo(bg->GetMapId(), AV_WAITING_POS_HORDE.GetPositionX() + frand(-5.0f, 5.0f),
                   AV_WAITING_POS_HORDE.GetPositionY() + frand(-3.0f, 3.0f), AV_WAITING_POS_HORDE.GetPositionZ());
        else
            MoveTo(bg->GetMapId(), AV_WAITING_POS_ALLIANCE.GetPositionX() + frand(-5.0f, 5.0f),
                   AV_WAITING_POS_ALLIANCE.GetPositionY() + frand(-3.0f, 3.0f), AV_WAITING_POS_ALLIANCE.GetPositionZ());
    }
    else if (bgType == BATTLEGROUND_EY)
    {
        /* Disabled: Not needed here and sometimes the bots can go out of map (at least with my map files)
        if (bot->GetTeamId() == TEAM_HORDE)
        {
            MoveTo(bg->GetMapId(), EY_WAITING_POS_HORDE.GetPositionX(), EY_WAITING_POS_HORDE.GetPositionY(), EY_WAITING_POS_HORDE.GetPositionZ());
        }
        else
        {
            MoveTo(bg->GetMapId(), EY_WAITING_POS_ALLIANCE.GetPositionX(), EY_WAITING_POS_ALLIANCE.GetPositionZ(), EY_WAITING_POS_ALLIANCE.GetPositionZ());
        }
        */
    }
    else if (bgType == BATTLEGROUND_IC)
    {
        uint32 role = context->GetValue<uint32>("bg role")->Get();

        if (bot->GetTeamId() == TEAM_HORDE)
        {
            if (role == 9)  // refinery
                MoveTo(bg->GetMapId(), IC_WEST_WAITING_POS_HORDE.GetPositionX() + frand(-5.0f, 5.0f),
                       IC_WEST_WAITING_POS_HORDE.GetPositionY() + frand(-5.0f, 5.0f),
                       IC_WEST_WAITING_POS_HORDE.GetPositionZ());
            else if (role >= 3 && role < 6)  // hanger
                MoveTo(bg->GetMapId(), IC_EAST_WAITING_POS_HORDE.GetPositionX() + frand(-5.0f, 5.0f),
                       IC_EAST_WAITING_POS_HORDE.GetPositionY() + frand(-5.0f, 5.0f),
                       IC_EAST_WAITING_POS_HORDE.GetPositionZ());
            else  // everything else
                MoveTo(bg->GetMapId(), IC_WAITING_POS_HORDE.GetPositionX() + frand(-5.0f, 5.0f),
                       IC_WAITING_POS_HORDE.GetPositionY() + frand(-5.0f, 5.0f), IC_WAITING_POS_HORDE.GetPositionZ());
        }
        else
        {
            if (role < 3)  // docks
                MoveTo(
                    bg->GetMapId(), IC_WAITING_POS_ALLIANCE.GetPositionX() + frand(-5.0f, 5.0f),
                    IC_WAITING_POS_ALLIANCE.GetPositionY() + frand(-5.0f, 5.0f),
                    IC_WAITING_POS_ALLIANCE.GetPositionZ());  // dont bother using west, there's no paths to use anyway
            else if (role == 9 || (role >= 3 && role < 6))    // quarry and hanger
                MoveTo(bg->GetMapId(), IC_EAST_WAITING_POS_ALLIANCE.GetPositionX() + frand(-5.0f, 5.0f),
                       IC_EAST_WAITING_POS_ALLIANCE.GetPositionY() + frand(-5.0f, 5.0f),
                       IC_EAST_WAITING_POS_ALLIANCE.GetPositionZ());
            else  // everything else
                MoveTo(bg->GetMapId(), IC_WAITING_POS_ALLIANCE.GetPositionX() + frand(-5.0f, 5.0f),
                       IC_WAITING_POS_ALLIANCE.GetPositionY() + frand(-5.0f, 5.0f),
                       IC_WAITING_POS_ALLIANCE.GetPositionZ());
        }
    }

    return true;
}

bool BGTactics::isUseful()
{
    Battleground* bg = bot->GetBattleground();
    return !(bg && bg->GetBgTypeID(true) == BATTLEGROUND_WS && getName() == "move to objective");
}

bool WsgObjectiveRefreshAction::isUseful()
{
    Battleground* bg = bot->GetBattleground();
    return bg && bg->GetBgTypeID(true) == BATTLEGROUND_WS && bg->GetStatus() == STATUS_IN_PROGRESS && bot->IsAlive();
}

bool WsgObjectiveRefreshAction::Execute(Event /*event*/) { return RefreshWsgObjective(); }

bool BGTactics::RefreshWsgObjective()
{
    context->GetValue<WsgTeamAssignment>("wsg team assignment")->Reset();
    bool refreshed = selectObjective(true);
    ClearObsoleteWsgFollow();
    return refreshed;
}

bool WsgObjectiveRouteAction::isUseful()
{
    Battleground* bg = bot->GetBattleground();
    bool useful = bg && bg->GetBgTypeID(true) == BATTLEGROUND_WS && bg->GetStatus() == STATUS_IN_PROGRESS &&
                  bot->IsAlive() && !bot->IsImmobilizedState() && !bot->IsNonMeleeSpellCast(false) &&
                  (!bot->IsInCombat() || PlayerHasFlag::IsCapturingFlag(bot));
    if (!useful)
        return false;
    if (botAI->IsHeal(bot) && ShouldYieldWsgTactics(botAI))
    {
        Unit* target = AI_VALUE(Unit*, "party member to heal");
        if (target && target->GetHealthPct() < sPlayerbotAIConfig.CriticalHealth)
            return false;
    }
    return true;
}

namespace
{
// Meet a departing carrier on the observed side of the base. The carrier keeps its own route.
Position WarsongMeeting(Player* guard, Unit* carrier)
{
    bool const alliance = guard->GetTeamId() == TEAM_ALLIANCE;
    float const direction = alliance ? 1.0f : -1.0f;
    float const separation = direction * (guard->GetPositionX() - carrier->GetPositionX());
    if (separation < 45.0f || guard->GetExactDist(carrier) < 70.0f)
        return carrier->GetPosition();

    BattleBotPath const& tunnel =
        alliance ? vPath_WSG_HordeTunnel_to_HordeFlagRoom : vPath_WSG_AllianceTunnel_to_AllianceFlagRoom;
    BattleBotPath const& ramp =
        alliance ? vPath_WSG_HordeGraveyard_to_HordeTunnel : vPath_WSG_AllianceGraveyard_to_AllianceTunnel;
    BattleBotWaypoint const& exit = tunnel.front();
    if (direction * (exit.x - carrier->GetPositionX()) < 25.0f)
        return carrier->GetPosition();

    // A height difference distinguishes the ramp from the tunnel below it.
    auto const nearest = [carrier](BattleBotPath const& path)
    {
        float distance = FLT_MAX;
        for (auto const& point : path)
            distance = std::min(distance, carrier->GetExactDist(point.x, point.y, point.z));
        return distance;
    };
    if (nearest(ramp) + 5.0f < nearest(tunnel))
    {
        for (auto const& point : ramp)
            if (direction * (point.x - carrier->GetPositionX()) > 30.0f && point.z < 330.0f)
                return {point.x, point.y, point.z};
    }
    return {exit.x, exit.y, exit.z};
}
}  // namespace

bool WsgObjectiveRouteAction::Execute(Event /*event*/)
{
    if (!_wsgInstanceId)
        RefreshWsgObjective();

    if (!botAI->HasGameClientMaster() && AI_VALUE(WsgTeamAssignment, "wsg team assignment").Escort)
    {
        Unit* carrier = AI_VALUE(Unit*, "team flag carrier");
        if (carrier != bot && IsValidWsgCarrier(bot, carrier, true))
        {
            if (!bot->IsMounted() && !bot->IsInCombat() && !bot->GetVictim() && bot->IsOutdoors() &&
                bot->GetExactDist(carrier) > 75.0f && botAI->DoSpecificAction("check mount state", Event(), true))
                return true;

            Position const meeting = WarsongMeeting(bot, carrier);
            PositionInfo& objective = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
            if (!objective.isSet() || meeting.GetExactDist(objective.x, objective.y, objective.z) > 18.0f)
            {
                ClearWsgRoute();
                objective.Set(meeting.GetPositionX(), meeting.GetPositionY(), meeting.GetPositionZ(), bot->GetMapId());
                LOG_DEBUG("playerbots", "Warsong {}: {} meets carrier at {:.1f} {:.1f} from {:.1f} yards",
                          bot->GetInstanceId(), bot->GetName(), meeting.GetPositionX(), meeting.GetPositionY(),
                          bot->GetExactDist(carrier));
            }
        }
    }

    if (!bot->IsInCombat() && !botAI->HasGameClientMaster() && !PlayerHasFlag::IsCapturingFlag(bot) &&
        AI_VALUE(WsgTeamAssignment, "wsg team assignment").WaitForSupport)
    {
        uint32 const now = getMSTime();
        if (!_lastRally || now - _lastRally >= 60 * IN_MILLISECONDS)
            _lastRally = now;

        if (now - _lastRally < 5 * IN_MILLISECONDS)
        {
            SuspendWsgRouteProgress();
            if (bot->isMoving() && bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
                bot->StopMoving();

            return true;
        }
    }

    return ExecuteWsgRoute();
}

bool BGTactics::ExecuteWsgRoute()
{
    _wsgState._wsgRouteBlocked = false;
    ValidateWsgRoute();
    UpdateWsgRouteLane();
    CheckWsgRouteProgress();
    LastMovement const& lastMove = AI_VALUE(LastMovement&, "last movement");
    if (lastMove.priority > MovementPriority::MOVEMENT_NORMAL &&
        IsWaitingForLastMove(MovementPriority::MOVEMENT_NORMAL))
    {
        _wsgState._wsgRouteBlocked = true;
        return false;
    }
    switch (bot->GetMotionMaster()->GetCurrentMovementGeneratorType())
    {
        case IDLE_MOTION_TYPE:
        case POINT_MOTION_TYPE:
        case CHASE_MOTION_TYPE:
            break;
        default:
            _wsgState._wsgRouteBlocked = true;
            return false;
    }
    if (_wsgPath)
    {
        bool moved = MoveToWsgWaypoint();
        if (!moved)
            _wsgState._wsgRouteBlocked = true;
        return moved;
    }

    WsgJumpResult jumpResult = WsJumpDown();
    if (jumpResult == WsgJumpResult::Blocked)
        _wsgState._wsgRouteBlocked = true;
    return jumpResult == WsgJumpResult::Moved;
}

bool BGTactics::CanStartWsgRouteFallback()
{
    if (_wsgPath || _wsgState._wsgRouteBlocked)
        return false;
    // A pending direct lane move must not fall through into a reverse corridor.
    return !(_wsgMidfieldPath && !_wsgMidfieldReached &&
             (bot->isMoving() || IsWaitingForLastMove(MovementPriority::MOVEMENT_NORMAL)));
}

bool WsgObjectiveApproachAction::isUseful()
{
    return CanStartWsgRouteFallback() && WsgObjectiveRouteAction::isUseful();
}

bool WsgObjectiveApproachAction::Execute(Event /*event*/) { return moveToObjective(false); }

bool WsgObjectiveCorridorAction::isUseful()
{
    return CanStartWsgRouteFallback() && WsgObjectiveRouteAction::isUseful();
}

bool WsgObjectiveCorridorAction::Execute(Event /*event*/) { return selectObjectiveWp(vPaths_WS); }

bool WsgObjectiveDirectAction::isUseful() { return CanStartWsgRouteFallback() && WsgObjectiveRouteAction::isUseful(); }

bool WsgObjectiveDirectAction::Execute(Event /*event*/) { return moveToObjective(true); }

void BGTactics::SuspendWsgRouteProgress()
{
    _wsgProgressMs = 0;
    _wsgStalledSamples = 0;
}

bool WsgEscortFollowAction::isUseful()
{
    Battleground* bg = bot->GetBattleground();
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS || bg->GetStatus() != STATUS_IN_PROGRESS || !bot->IsAlive() ||
        bot->IsImmobilizedState() || bot->IsNonMeleeSpellCast(false))
        return false;
    if (!context->GetValue<ObjectGuid>("wsg follow carrier")->Get().IsEmpty())
        return true;
    WsgTeamAssignment assignment = context->GetValue<WsgTeamAssignment>("wsg team assignment")->Get();
    Unit* carrier = AI_VALUE(Unit*, "team flag carrier");
    return assignment.Valid && assignment.Escort && carrier != bot && IsValidWsgCarrier(bot, carrier, true) &&
           bot->GetExactDist2d(carrier) < sPlayerbotAIConfig.SightDistance;
}

bool WsgEscortFollowAction::Execute(Event /*event*/)
{
    bool cleared = ClearObsoleteWsgFollow();
    WsgTeamAssignment assignment = context->GetValue<WsgTeamAssignment>("wsg team assignment")->Get();
    ObjectGuid guid = context->GetValue<ObjectGuid>("wsg follow carrier")->Get();
    if (_hasEscortIndex && assignment.EscortIndex != _escortIndex && !guid.IsEmpty() &&
        bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE)
    {
        auto* follow = static_cast<FollowMovementGenerator<Player>*>(bot->GetMotionMaster()->top());
        Unit* target = follow->GetTarget();
        if (target && target->GetGUID() == guid)
        {
            bot->StopMoving();
            bot->GetMotionMaster()->Clear();
            context->GetValue<ObjectGuid>("wsg follow carrier")->Set(ObjectGuid::Empty);
            ClearWsgRoute();
            cleared = true;
        }
    }
    _escortIndex = assignment.EscortIndex;
    _hasEscortIndex = assignment.Valid && assignment.Escort;
    if (!assignment.Valid || !assignment.Escort || ShouldYieldWsgTactics(botAI))
        return cleared;
    return protectFC() || cleared;
}

Unit* WsgSupportAttackAction::GetTarget()
{
    ObjectGuid guid = context->GetValue<ObjectGuid>("wsg support target")->Get();
    Unit* target = guid.IsEmpty() ? nullptr : botAI->GetUnit(guid);
    return IsWsgSupportTarget(botAI, target) ? target : nullptr;
}

bool WsgSupportAttackAction::isUseful()
{
    Unit* target = GetTarget();
    return target && !BGTactics::ShouldYieldWsgTactics(botAI) && !PlayerHasFlag::IsCapturingFlag(bot) &&
           target != AI_VALUE(Unit*, "current target");
}

bool WsgRegroupAction::isUseful() { return ShouldRegroupWsgEscort(botAI); }

bool BGTactics::ShouldYieldWsgTactics(PlayerbotAI* botAI)
{
    Player* player = botAI->GetBot();
    Battleground* bg = player->GetBattleground();
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS)
        return false;
    if (player->IsNonMeleeSpellCast(false))
        return true;
    if (!botAI->IsHeal(player))
        return false;
    Unit* healTarget = botAI->GetAiObjectContext()->GetValue<Unit*>("party member to heal")->Get();
    return healTarget && healTarget->IsAlive() && healTarget->IsInWorld() && !healTarget->IsCharmed() &&
           healTarget->GetMap() == player->GetMap() && player->IsFriendlyTo(healTarget) &&
           healTarget->GetHealthPct() < sPlayerbotAIConfig.MediumHealth &&
           player->IsWithinDistInMap(healTarget, sPlayerbotAIConfig.HealDistance) &&
           player->IsWithinLOSInMap(healTarget);
}

bool BGTactics::selectObjective(bool reset)
{
    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return false;

    if (bg->GetStatus() != STATUS_IN_PROGRESS)
        return false;

    PositionMap& posMap = context->GetValue<PositionMap&>("position")->Get();
    PositionInfo pos = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
    if (pos.isSet() && !reset)
        return false;

    WorldObject* BgObjective = nullptr;

    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bg->GetBgTypeID(true);
    switch (bgType)
    {
        case BATTLEGROUND_AV:
        {
            BattlegroundAV* av = static_cast<BattlegroundAV*>(bg);
            TeamId team = bot->GetTeamId();
            uint8 role = context->GetValue<uint32>("bg role")->Get();
            AVBotStrategy strategyHorde = static_cast<AVBotStrategy>(GetBotStrategyForTeam(bg, TEAM_HORDE));
            AVBotStrategy strategyAlliance = static_cast<AVBotStrategy>(GetBotStrategyForTeam(bg, TEAM_ALLIANCE));
            AVBotStrategy strategy = (team == TEAM_ALLIANCE) ? strategyAlliance : strategyHorde;
            AVBotStrategy enemyStrategy = (team == TEAM_ALLIANCE) ? strategyHorde : strategyAlliance;

            // Same value for this bot all game, so re-selecting keeps the objective until the battle state changes
            auto stableHash = [&](uint32 guidCounter, uint32 salt) -> uint32
            {
                return ValleyGroup::Rank(bg->GetInstanceID(), guidCounter, salt);
            };
            auto stableRoll = [&](uint32 salt, uint32 range) -> uint32
            {
                return stableHash(bot->GetGUID().GetCounter(), salt) % range;
            };
            // Each bot ranks every node by its own score, so a node joining or leaving the list only moves the bots
            // that were headed there; an index into the list would send everyone elsewhere whenever it changed
            auto stablePick = [&](std::vector<GameObject*> const& objectives, uint32 salt) -> GameObject*
            {
                GameObject* best = nullptr;
                uint32 bestScore = 0;
                for (GameObject* go : objectives)
                {
                    uint32 score = stableHash(go->GetGUID().GetCounter(), stableHash(bot->GetGUID().GetCounter(), salt));
                    if (!best || score > bestScore)
                    {
                        best = go;
                        bestScore = score;
                    }
                }
                return best;
            };

            uint8 defendersProhab = 4;
            bool enableSnowfall = true;

            switch (strategy)
            {
                case AV_STRATEGY_BALANCED:
                    defendersProhab = 4;
                    break;
                case AV_STRATEGY_OFFENSIVE:
                    defendersProhab = 1;
                    break;
                case AV_STRATEGY_DEFENSIVE:
                    defendersProhab = 9;
                    enableSnowfall = false;
                    break;
                default:
                    break;
            }

            if (enemyStrategy == AV_STRATEGY_DEFENSIVE)
                defendersProhab = 0;

            bool isDefender = role < defendersProhab;
            bool isAdvanced = !isDefender && role > 8;

            auto const& attackObjectives =
                (team == TEAM_HORDE) ? AV_AttackObjectives_Horde : AV_AttackObjectives_Alliance;
            auto const& defendObjectives =
                (team == TEAM_HORDE) ? AV_DefendObjectives_Horde : AV_DefendObjectives_Alliance;

            uint32 destroyedNodes = 0;
            for (auto const& [nodeId, _] : defendObjectives)
                if (av->GetAVNodeInfo(nodeId).State == POINT_DESTROYED)
                    destroyedNodes++;

            float botX = bot->GetPositionX();
            if (isDefender)
            {
                if ((team == TEAM_HORDE && botX >= -62.0f) || (team == TEAM_ALLIANCE && botX <= -462.0f))
                    isDefender = false;
            }

            if (isDefender && destroyedNodes > 0)
            {
                uint32 switchChance = 20 + (destroyedNodes * 15);
                if (stableRoll(1, 100) < switchChance)
                    isDefender = false;
            }

            TeamId enemyTeam = (team == TEAM_HORDE) ? TEAM_ALLIANCE : TEAM_HORDE;
            uint32 enemyBossId = (team == TEAM_HORDE) ? AV_CREATURE_A_BOSS : AV_CREATURE_H_BOSS;
            uint32 ownBossId = (team == TEAM_HORDE) ? AV_CREATURE_H_BOSS : AV_CREATURE_A_BOSS;

            uint32 towersDown = 0;
            bool attackNodesLeft = false;
            for (auto const& [nodeId, _] : attackObjectives)
            {
                BG_AV_NodeInfo const& node = av->GetAVNodeInfo(nodeId);
                if (node.State == POINT_DESTROYED)
                    towersDown++;
                else if (node.TotalOwnerId != team)
                    attackNodesLeft = true;
            }

            uint8 const lastGY = team == TEAM_HORDE ? BG_AV_NODES_FIRSTAID_STATION : BG_AV_NODES_FROSTWOLF_HUT;
            bool const foothold = av->GetAVNodeInfo(lastGY).OwnerId == team;
            // Reinforce the forward graveyard while it changes hands, without counting it as a respawn yet.
            bool const advance = !av->IsCaptainAlive(enemyTeam) && role >= 2 &&
                                 (foothold || botAI->IsHeal(bot) || botAI->IsTank(bot) || stableRoll(11, 100) < 55);
            bool const pushPhase = towersDown >= 2 || !attackNodesLeft || strategy == AV_STRATEGY_OFFENSIVE || advance;

            // Once the team pushes the enemy boss, only a home guard stays unless the base is under attack
            if (isDefender && pushPhase && role >= 2)
            {
                bool underThreat = false;
                if (!advance || role < 4)
                    for (auto const& [nodeId, _] : defendObjectives)
                    {
                        BG_AV_NodeInfo const& node = av->GetAVNodeInfo(nodeId);
                        if (node.State == POINT_ASSAULTED && node.OwnerId != team)
                            underThreat = true;
                    }

                if (!underThreat)
                    if (Creature* ownBoss = bg->GetBGCreature(ownBossId))
                        underThreat = ValleyGroup::AtGeneral(av, enemyTeam, ownBoss).InBase;

                if (!underThreat)
                    isDefender = false;
            }

            // --- Mine Capture ---
            // The two bots of the team with the lowest roll take our side's mine, and go back whenever it is lost
            BG_AV_OTHER_VALUES mineType = (team == TEAM_HORDE) ? AV_SOUTH_MINE : AV_NORTH_MINE;
            Creature* enemyBoss = bg->GetBGCreature(enemyBossId);
            if (enemyBoss && !enemyBoss->IsAlive())
                enemyBoss = nullptr;

            if (!BgObjective && av->GetMineOwner(mineType) != team && enemyBoss)
            {
                auto const& miners = ValleyGroup::AtGeneral(av, team, enemyBoss).Miners;
                if (std::find(miners.begin(), miners.end(), bot->GetGUID()) != miners.end())
                {
                    uint32 bossEntry = (team == TEAM_HORDE) ? AV_CPLACE_MINE_S_3 : AV_CPLACE_MINE_N_3;
                    Creature* mineBoss = bg->GetBGCreature(bossEntry);
                    if (mineBoss && mineBoss->IsAlive())
                        BgObjective = mineBoss;
                    else
                    {
                        Position const* minePositions[] = {(team == TEAM_HORDE) ? &AV_MINE_SOUTH_1 : &AV_MINE_NORTH_1,
                                                           (team == TEAM_HORDE) ? &AV_MINE_SOUTH_2 : &AV_MINE_NORTH_2,
                                                           (team == TEAM_HORDE) ? &AV_MINE_SOUTH_3 : &AV_MINE_NORTH_3};

                        Position const* chosen = minePositions[stableRoll(9, 3)];
                        pos.Set(chosen->GetPositionX(), chosen->GetPositionY(), chosen->GetPositionZ(), bot->GetMapId());
                        posMap["bg objective"] = pos;
                        return true;
                    }
                }
            }

            // --- Nearby Enemy ---
            if (!BgObjective && urand(0, 99) < 8)
            {
                if (Unit* enemy = AI_VALUE(Unit*, "enemy player target"))
                {
                    if (bot->GetDistance(enemy) < 500.0f)
                    {
                        pos.Set(enemy->GetPositionX(), enemy->GetPositionY(), enemy->GetPositionZ(), bot->GetMapId());
                        posMap["bg objective"] = pos;
                        BgObjective = enemy;
                    }
                }
            }

            // --- Snowfall ---
            bool hasSnowfallRole = enableSnowfall && ((team == TEAM_ALLIANCE && role < 6) || (team == TEAM_HORDE && role < 5));

            if (!BgObjective && hasSnowfallRole)
            {
                BG_AV_NodeInfo const& snowfallNode = av->GetAVNodeInfo(BG_AV_NODES_SNOWFALL_GRAVE);
                if (snowfallNode.OwnerId == TEAM_NEUTRAL)
                {
                    if (GameObject* go = bg->GetBGObject(BG_AV_OBJECT_FLAG_N_SNOWFALL_GRAVE))
                    {
                        Position objPos = go->GetPosition();
                        float rx, ry, rz;
                        bot->GetRandomPoint(objPos, frand(5.0f, 15.0f), rx, ry, rz);

                        pos.Set(rx, ry, rz, go->GetMapId());
                        posMap["bg objective"] = pos;
                        BgObjective = go;
                    }
                }
            }

            // --- Defender Logic ---
            if (!BgObjective && isDefender)
            {
                std::vector<GameObject*> contestedObjectives;
                std::vector<GameObject*> availableObjectives;

                for (auto const& [nodeId, goId] : defendObjectives)
                {
                    BG_AV_NodeInfo const& node = av->GetAVNodeInfo(nodeId);
                    if (node.State == POINT_DESTROYED)
                        continue;

                    GameObject* go = bg->GetBGObject(goId);
                    if (!go)
                        continue;

                    if (node.State == POINT_ASSAULTED)
                        contestedObjectives.push_back(go);
                    else
                        availableObjectives.push_back(go);
                }

                if (!contestedObjectives.empty())
                    BgObjective = stablePick(contestedObjectives, 2);
                else if (!availableObjectives.empty())
                    BgObjective = stablePick(availableObjectives, 3);
            }

            // --- Retake ---
            // Our nodes the enemy is assaulting or holds, or that we are assaulting back: bots nearby and a quarter of
            // the rest go back, a tower only until its capture timer runs out, a graveyard until it is ours again
            if (!BgObjective)
            {
                GameObject* retakeTarget = nullptr;
                float retakeDist = 0.0f;
                for (auto const& [nodeId, goId] : defendObjectives)
                {
                    BG_AV_NodeInfo const& node = av->GetAVNodeInfo(nodeId);
                    if (node.State == POINT_DESTROYED || (node.OwnerId != enemyTeam && node.State != POINT_ASSAULTED))
                        continue;

                    GameObject* go = bg->GetBGObject(goId);
                    if (!go)
                        continue;

                    float dist = bot->GetDistance(go);
                    if (!retakeTarget || dist < retakeDist)
                    {
                        retakeTarget = go;
                        retakeDist = dist;
                    }
                }

                if (retakeTarget && !advance && (retakeDist < 250.0f || stableRoll(10, 100) < 25))
                    BgObjective = retakeTarget;
            }

            // --- Captain ---
            // A third of the attackers go for him, and every attacker already fighting nearby joins in, so he isn't
            // pulled by two or three bots while the rest fight at the tower next to him
            if (!BgObjective && !isDefender && av->IsCaptainAlive(enemyTeam))
            {
                uint32 creatureId = (team == TEAM_HORDE) ? AV_CREATURE_A_CAPTAIN : AV_CREATURE_H_CAPTAIN;
                if (Creature* captain = bg->GetBGCreature(creatureId))
                    if (captain->IsAlive() && (stableRoll(4, 100) < 33 || bot->GetDistance(captain) < 150.0f))
                        BgObjective = captain;
            }

            // --- Enemy Boss ---
            // Counts teammates already fighting there too, so late arrivals join a pull in progress.
            // Evaluated on first use only, since most picks settle on an objective before reaching it
            std::optional<bool> bossGroupReadyCache;
            auto bossGroupReady = [&]() -> bool
            {
                if (!bossGroupReadyCache)
                    bossGroupReadyCache = enemyBoss && ValleyGroup::Ready(av, team, enemyBoss);

                return *bossGroupReadyCache;
            };

            // Start the tower timers on the way in. Do not divert tanks, healers or a pull already in progress.
            if (!BgObjective && advance && !isDefender && enemyBoss && !enemyBoss->IsInCombat() &&
                !botAI->IsTank(bot) && !botAI->IsHeal(bot))
            {
                auto const& group = ValleyGroup::AtGeneral(av, team, enemyBoss);
                bool const stalled = group.Assembled && av->GetStartTime() - group.Assembled >= 45 * IN_MILLISECONDS;
                bool const needTowers = group.Marshals == ValleyGroup::MarshalCount || stalled;
                if (!bossGroupReady() && stableRoll(12, 100) < (needTowers ? 50u : 25u))
                    for (auto const& [nodeId, goId] : attackObjectives)
                        if ((nodeId == group.Posts[1].Node || nodeId == group.Posts[2].Node ||
                             (needTowers && nodeId >= BG_AV_NODES_DUNBALDAR_SOUTH)) &&
                            av->GetAVNodeInfo(nodeId).State == POINT_CONTROLLED)
                        {
                            BgObjective = bg->GetBGObject(goId);
                            break;
                        }
            }

            if (!BgObjective && enemyBoss && pushPhase && bossGroupReady() &&
                (enemyBoss->IsInCombat() || ValleyGroup::AtGeneral(av, team, enemyBoss).CanOpen(bot)))
                BgObjective = enemyBoss;

            if (!BgObjective && advance && !isDefender && enemyBoss)
            {
                if (!foothold)
                    BgObjective = bg->GetBGObject(team == TEAM_HORDE ? BG_AV_OBJECT_FLAG_A_FIRSTAID_STATION
                                                                     : BG_AV_OBJECT_FLAG_H_FROSTWOLF_HUT);
                else
                {
                    Position const& goal = team == TEAM_HORDE ? AV_BOSS_WAIT_H : AV_BOSS_WAIT_A;
                    pos.Set(goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(), bot->GetMapId());
                    posMap["bg objective"] = pos;
                    return true;
                }
            }

            // --- Attacker Logic ---
            if (!BgObjective)
            {
                std::vector<GameObject*> candidates;
                std::vector<GameObject*> assaultedByTeam;

                // Nodes we are assaulting still fill the window, so it doesn't slide forward and back as they flip
                size_t windowSize = isAdvanced ? 1
                                    : strategy == AV_STRATEGY_OFFENSIVE ? 3
                                    : strategy == AV_STRATEGY_DEFENSIVE ? 1
                                                                        : 2;

                for (auto const& [nodeId, goId] : attackObjectives)
                {
                    BG_AV_NodeInfo const& node = av->GetAVNodeInfo(nodeId);
                    GameObject* go = bg->GetBGObject(goId);
                    if (!go || node.State == POINT_DESTROYED || node.TotalOwnerId == team)
                        continue;

                    if (node.State == POINT_ASSAULTED && node.OwnerId == team)
                        assaultedByTeam.push_back(go);
                    else
                        candidates.push_back(go);

                    if (!candidates.empty() && candidates.size() + assaultedByTeam.size() >= windowSize)
                        break;
                }

                // Some attackers hold the nodes we assaulted so the enemy can't retake them during the capture timer
                if (!assaultedByTeam.empty() && stableRoll(5, 100) < 25)
                    BgObjective = stablePick(assaultedByTeam, 6);
                else if (!candidates.empty())
                    BgObjective = stablePick(candidates, 7);
                else
                {
                    // Fallback: move to boss wait position
                    Position const& waitPos = (team == TEAM_HORDE) ? AV_BOSS_WAIT_H : AV_BOSS_WAIT_A;

                    float rx, ry, rz;
                    bot->GetRandomPoint(waitPos, 5.0f, rx, ry, rz);

                    pos.Set(rx, ry, rz, bot->GetMapId());
                    posMap["bg objective"] = pos;

                    // Wait at the rally point instead of pulling the boss alone; arriving there re-checks the group
                    if (!bossGroupReady() ||
                        (!enemyBoss->IsInCombat() && !ValleyGroup::AtGeneral(av, team, enemyBoss).CanOpen(bot)))
                        return true;

                    BgObjective = enemyBoss;
                }
            }

            // --- Movement logic for any valid objective ---
            if (BgObjective)
            {
                Position objPos = BgObjective->GetPosition();

                Optional<uint8> linkedNodeId;
                for (auto const& [nodeId, goId] : attackObjectives)
                    if (bg->GetBGObject(goId) == BgObjective)
                        linkedNodeId = nodeId;

                if (!linkedNodeId)
                {
                    for (auto const& [nodeId, goId] : defendObjectives)
                        if (bg->GetBGObject(goId) == BgObjective)
                            linkedNodeId = nodeId;
                }

                float rx, ry, rz;
                if (linkedNodeId && *linkedNodeId == lastGY)
                {
                    // Finish the approach within click range, even if the group has not formed yet.
                    objPos.GetPosition(rx, ry, rz);
                }
                else if (linkedNodeId && AVNodeMovementTargets.count(*linkedNodeId))
                {
                    AVNodePositionData const& data = AVNodeMovementTargets[*linkedNodeId];
                    bot->GetRandomPoint(data.pos, frand(-data.maxRadius, data.maxRadius), rx, ry, rz);
                }
                else
                    bot->GetRandomPoint(objPos, frand(-2.0f, 2.0f), rx, ry, rz);

                pos.Set(rx, ry, rz, BgObjective->GetMapId());
                posMap["bg objective"] = pos;
                return true;
            }

            break;
        }
        case BATTLEGROUND_WS:
        {
            Position target;
            TeamId team = bot->GetTeamId();

            BattlegroundWS* warsong = static_cast<BattlegroundWS*>(bg);
            TeamId enemyTeam = bg->GetOtherTeamId(team);
            uint8 ownFlagState = warsong->GetFlagState(team);
            uint8 enemyFlagState = warsong->GetFlagState(enemyTeam);
            bool carryingEnemyFlag = warsong->GetFlagPickerGUID(enemyTeam) == bot->GetGUID();
            WsgTeamAssignment assignment = context->GetValue<WsgTeamAssignment>("wsg team assignment")->Get();
            uint32 role = assignment.Valid ? assignment.Role : context->GetValue<uint32>("bg role")->Get();
            uint8 defendersCount = assignment.Valid ? assignment.Defenders : GetWsgDefenderCount(bg, team);
            constexpr uint32 fallbackEscortRoles = 2;
            uint32 escortRoles = assignment.Valid ? assignment.Escorts : fallbackEscortRoles;
            bool escortRole =
                assignment.Valid ? assignment.Escort : role >= defendersCount && role < defendersCount + escortRoles;
            bool baseDefender = assignment.Valid ? assignment.BaseDefender : role == 0 && defendersCount > 0;
            bool returnerRole = assignment.Valid ? assignment.Returner : role < defendersCount;

            auto ResolveCarrier = [&](TeamId flagTeam) -> Player*
            {
                ObjectGuid guid = warsong->GetFlagPickerGUID(flagTeam);
                Player* carrier = guid.IsEmpty() ? nullptr : ObjectAccessor::GetPlayer(bg->GetBgMap(), guid);
                return carrier && carrier->IsInWorld() && carrier->IsAlive() && carrier->GetMap() == bot->GetMap()
                           ? carrier
                           : nullptr;
            };

            Player* friendlyCarrier =
                enemyFlagState == BG_WS_FLAG_STATE_ON_PLAYER ? ResolveCarrier(enemyTeam) : nullptr;
            Player* enemyCarrier = ownFlagState == BG_WS_FLAG_STATE_ON_PLAYER ? ResolveCarrier(team) : nullptr;
            auto PatrolMidfield = [&]()
            {
                // Screen the enemy half rather than retreating the whole offense
                // behind the carrier. Keep a patrol leg until reached.
                PositionInfo& patrol = posMap["wsg midfield patrol"];
                constexpr float patrolArrivalRadius = 12.0f;
                if (!patrol.isSet() || patrol.mapId != bot->GetMapId() ||
                    bot->GetDistance(patrol.x, patrol.y, patrol.z) < patrolArrivalRadius)
                {
                    constexpr float forwardOffset = 35.0f;
                    constexpr float laneSpacing = 45.0f;
                    constexpr float patrolSpread = 25.0f;
                    constexpr uint32 laneCount = 3;
                    float direction = team == TEAM_ALLIANCE ? -1.0f : 1.0f;
                    bool defenderRole = assignment.Valid ? assignment.Defender : role < defendersCount;
                    if (defenderRole && !escortRole && !returnerRole)
                        direction = -direction;
                    float lane = static_cast<float>(role % laneCount) - 1.0f;
                    Position center(WS_ROAM_POS.GetPositionX() + direction * forwardOffset,
                                    WS_ROAM_POS.GetPositionY() + lane * laneSpacing, WS_ROAM_POS.GetPositionZ());
                    Position point = bot->GetRandomPoint(center, patrolSpread);
                    if (point.IsPositionValid())
                        patrol.Set(point.GetPositionX(), point.GetPositionY(), point.GetPositionZ(), bot->GetMapId());
                }
                if (patrol.isSet())
                    target.Relocate(patrol.x, patrol.y, patrol.z);
                else
                    target.Relocate(WS_ROAM_POS);
            };
            bool enemyObserved = enemyCarrier && bot->CanSeeOrDetect(enemyCarrier);
            bool pursueEnemyCarrier = returnerRole;

            if (carryingEnemyFlag)
            {
                // A carrier can score only when its own flag is home.
                GameObject* ownBaseFlag =
                    bg->GetBGObject(team == TEAM_ALLIANCE ? BG_WS_OBJECT_A_FLAG : BG_WS_OBJECT_H_FLAG);
                if (ownFlagState == BG_WS_FLAG_STATE_ON_BASE && ownBaseFlag && ownBaseFlag->isSpawned() &&
                    ownBaseFlag->GetGoState() == GO_STATE_READY)
                    target.Relocate(team == TEAM_ALLIANCE ? WS_FLAG_POS_ALLIANCE : WS_FLAG_POS_HORDE);
                else
                    target.Relocate(team == TEAM_ALLIANCE ? WS_FLAG_HIDE_ALLIANCE[0] : WS_FLAG_HIDE_HORDE[0]);
            }
            else if (ownFlagState == BG_WS_FLAG_STATE_ON_GROUND &&
                     (assignment.Valid ? assignment.Defender : role < defendersCount) && !escortRole &&
                     !assignment.CommittedAttack)
            {
                GameObject* droppedFlag = bg->GetBgMap()->GetGameObject(warsong->GetDroppedFlagGUID(team));
                if (droppedFlag && droppedFlag->isSpawned() && bot->CanSeeOrDetect(droppedFlag))
                    target.Relocate(droppedFlag->GetPosition());
                else
                    target.Relocate(team == TEAM_ALLIANCE ? WS_FLAG_POS_ALLIANCE : WS_FLAG_POS_HORDE);
            }
            else if (enemyObserved && pursueEnemyCarrier)
                target.Relocate(enemyCarrier->GetPosition());
            else if (ownFlagState == BG_WS_FLAG_STATE_ON_PLAYER && returnerRole && enemyCarrier)
            {
                // BG map positions expose carrier X/Y even without local detection.
                // Route to the marker, but require normal detection before attacking.
                float x = enemyCarrier->GetPositionX();
                float y = enemyCarrier->GetPositionY();
                Position const& enemyBase = team == TEAM_ALLIANCE ? WS_FLAG_POS_HORDE : WS_FLAG_POS_ALLIANCE;
                constexpr float flagRoomMarkerRadius = 80.0f;
                float sampleZ = bot->GetPositionZ();
                if (enemyBase.GetExactDist2d(x, y) < flagRoomMarkerRadius)
                    sampleZ = enemyBase.GetPositionZ();
                // Use known terrain/flag-room height, not the hidden EFC's Z.
                float groundZ = bot->GetMap()->GetHeight(x, y, sampleZ);
                if (groundZ != VMAP_INVALID_HEIGHT_VALUE)
                    target.Relocate(x, y, groundZ);
                else if (enemyFlagState == BG_WS_FLAG_STATE_ON_PLAYER)
                    target.Relocate(enemyBase);
                else
                    PatrolMidfield();
            }
            else if (enemyFlagState == BG_WS_FLAG_STATE_ON_GROUND && !baseDefender &&
                     !(assignment.Valid ? assignment.Defender : role < defendersCount))
            {
                GameObject* droppedFlag = bg->GetBgMap()->GetGameObject(warsong->GetDroppedFlagGUID(enemyTeam));
                if (droppedFlag && droppedFlag->isSpawned() && bot->CanSeeOrDetect(droppedFlag))
                    target.Relocate(droppedFlag->GetPosition());
                else
                    PatrolMidfield();
            }
            else if (friendlyCarrier && friendlyCarrier != bot && escortRole)
                target.Relocate(WarsongMeeting(bot, friendlyCarrier));
            else if (baseDefender && !assignment.CommittedAttack)
                target.Relocate(team == TEAM_ALLIANCE ? WS_FLAG_POS_ALLIANCE : WS_FLAG_POS_HORDE);
            else if ((assignment.Valid ? assignment.Defender : role < defendersCount) && !assignment.CommittedAttack)
            {
                Position const& home = team == TEAM_ALLIANCE ? WS_FLAG_POS_ALLIANCE : WS_FLAG_POS_HORDE;
                Position const& front = team == TEAM_ALLIANCE ? WS_FLAG_FRONT_ALLIANCE : WS_FLAG_FRONT_HORDE;
                PositionInfo& defense = posMap["wsg home defense"];
                constexpr float defenseAreaRadius = 25.0f;
                if (!defense.isSet() || defense.mapId != bot->GetMapId() ||
                    home.GetExactDist(defense.x, defense.y, defense.z) > defenseAreaRadius)
                {
                    constexpr float defenseMinSpread = 4.0f;
                    constexpr float defenseMaxSpread = 15.0f;
                    constexpr float defenseHalfArc = static_cast<float>(M_PI) / 2.5f;
                    constexpr float defenseMaxBelow = 0.5f;
                    Position point;
                    if (GetRandomPointInCone(home, home.GetAngle(&front), defenseHalfArc, defenseMinSpread,
                                             defenseMaxSpread, point, defenseMaxBelow))
                        defense.Set(point.GetPositionX(), point.GetPositionY(), point.GetPositionZ(), bot->GetMapId());
                    else
                        defense.Reset();
                }
                if (defense.isSet())
                    target.Relocate(defense.x, defense.y, defense.z);
                else
                    target.Relocate(home);
            }
            else if (enemyFlagState == BG_WS_FLAG_STATE_ON_BASE)
            {
                GameObject* baseFlag =
                    bg->GetBGObject(enemyTeam == TEAM_ALLIANCE ? BG_WS_OBJECT_A_FLAG : BG_WS_OBJECT_H_FLAG);
                if (baseFlag && baseFlag->isSpawned() && baseFlag->GetGoState() == GO_STATE_READY)
                    target.Relocate(team == TEAM_ALLIANCE ? WS_FLAG_POS_HORDE : WS_FLAG_POS_ALLIANCE);
                else
                    PatrolMidfield();
            }
            else
            {
                // Unassigned attackers screen midfield, not the carrier's retreat.
                // This does not reveal a hidden carrier or dropped flag's position.
                PatrolMidfield();
            }

            if (!target.IsPositionValid())
                return false;

            pos.Set(target.GetPositionX(), target.GetPositionY(), target.GetPositionZ(), bot->GetMapId());
            posMap["bg objective"] = pos;
            return true;
        }
        case BATTLEGROUND_AB:
        {
            if (!bg)
                break;

            BattlegroundAB* ab = static_cast<BattlegroundAB*>(bg);
            TeamId team = bot->GetTeamId();

            if (auto goal = BasinResponse(ab, bot))
            {
                posMap["bg objective"].Set(goal->GetPositionX(), goal->GetPositionY(), goal->GetPositionZ(), bot->GetMapId());
                return true;
            }

            uint8 role = context->GetValue<uint32>("bg role")->Get();
            ABBotStrategy strategyHorde = static_cast<ABBotStrategy>(GetBotStrategyForTeam(bg, TEAM_HORDE));
            ABBotStrategy strategyAlliance = static_cast<ABBotStrategy>(GetBotStrategyForTeam(bg, TEAM_ALLIANCE));
            ABBotStrategy strategy = (team == TEAM_ALLIANCE) ? strategyAlliance : strategyHorde;
            ABBotStrategy enemyStrategy = (team == TEAM_ALLIANCE) ? strategyHorde : strategyAlliance;

            uint8 defendersProhab = 3;
            if (strategy == AB_STRATEGY_OFFENSIVE)
                defendersProhab = 1;
            else if (strategy == AB_STRATEGY_DEFENSIVE)
                defendersProhab = 6;

            if (enemyStrategy == AB_STRATEGY_DEFENSIVE)
                defendersProhab = 2;

            bool isDefender = role < defendersProhab;
            bool isSilly = urand(0, 99) < 20;

            BgObjective = nullptr;

            // --- PRIORITY 1: Nearby enemy (rare aggressive impulse)
            if (urand(0, 99) < 5)
            {
                if (Unit* enemy = AI_VALUE(Unit*, "enemy player target"))
                {
                    if (bot->GetDistance(enemy) < 500.0f)
                    {
                        pos.Set(enemy->GetPositionX(), enemy->GetPositionY(), enemy->GetPositionZ(), bot->GetMapId());
                        posMap["bg objective"] = pos;
                        break;
                    }
                }
            }

            // --- PRIORITY 2: No valid nodes? Camp or attack visible enemy
            bool hasValidTarget = false;
            for (uint32 nodeId : AB_AttackObjectives)
            {
                uint8 state = ab->GetCapturePointInfo(nodeId)._state;
                if (state == BG_AB_NODE_STATE_NEUTRAL ||
                    (team == TEAM_ALLIANCE &&
                     (state == BG_AB_NODE_STATE_HORDE_OCCUPIED || state == BG_AB_NODE_STATE_HORDE_CONTESTED)) ||
                    (team == TEAM_HORDE &&
                     (state == BG_AB_NODE_STATE_ALLY_OCCUPIED || state == BG_AB_NODE_STATE_ALLY_CONTESTED)))
                {
                    hasValidTarget = true;
                    break;
                }
            }

            if (!hasValidTarget)
            {
                if (Unit* enemy = AI_VALUE(Unit*, "enemy player target"))
                {
                    if (bot->GetDistance(enemy) < 500.0f)
                    {
                        pos.Set(enemy->GetPositionX(), enemy->GetPositionY(), enemy->GetPositionZ(), bot->GetMapId());
                        posMap["bg objective"] = pos;
                        break;
                    }
                }

                // Camp enemy GY fallback
                Position camp = (team == TEAM_ALLIANCE) ? AB_GY_CAMPING_HORDE : AB_GY_CAMPING_ALLIANCE;
                float rx, ry, rz;
                bot->GetRandomPoint(camp, 10.0f, rx, ry, rz);
                pos.Set(rx, ry, rz, bot->GetMapId());
                posMap["bg objective"] = pos;
                break;
            }

            // --- PRIORITY 3: Defender logic ---
            if (isDefender && urand(0, 99) < 85)
            {
                float closestDist = FLT_MAX;
                for (uint32 nodeId : AB_AttackObjectives)
                {
                    uint8 state = ab->GetCapturePointInfo(nodeId)._state;

                    bool isContested = (team == TEAM_ALLIANCE && state == BG_AB_NODE_STATE_HORDE_CONTESTED) ||
                                       (team == TEAM_HORDE && state == BG_AB_NODE_STATE_ALLY_CONTESTED);
                    bool isOwned = (team == TEAM_ALLIANCE && state == BG_AB_NODE_STATE_ALLY_OCCUPIED) ||
                                   (team == TEAM_HORDE && state == BG_AB_NODE_STATE_HORDE_OCCUPIED);

                    if (!isContested && !isOwned)
                        continue;

                    GameObject* go = bg->GetBGObject(nodeId * BG_AB_OBJECTS_PER_NODE);
                    if (!go)
                        continue;

                    float dist = bot->GetDistance(go);
                    if (dist < closestDist)
                    {
                        closestDist = dist;
                        BgObjective = go;
                    }
                }
            }

            // --- PRIORITY 4: Attack objectives ---
            if (!BgObjective)
            {
                std::vector<GameObject*> objectivePool;

                for (uint8 i = 0; i < 3; ++i)
                {
                    float bestDist = isSilly ? 0.0f : FLT_MAX;
                    GameObject* chosen = nullptr;

                    for (uint32 nodeId : AB_AttackObjectives)
                    {
                        uint8 state = ab->GetCapturePointInfo(nodeId)._state;

                        bool isNeutral = state == BG_AB_NODE_STATE_NEUTRAL;
                        bool isEnemyOccupied = (team == TEAM_ALLIANCE && state == BG_AB_NODE_STATE_HORDE_OCCUPIED) ||
                                               (team == TEAM_HORDE && state == BG_AB_NODE_STATE_ALLY_OCCUPIED);
                        // an enemy assault can be clicked back; our own assault can't
                        bool isEnemyContested =
                            (team == TEAM_ALLIANCE && state == BG_AB_NODE_STATE_HORDE_CONTESTED) ||
                            (team == TEAM_HORDE && state == BG_AB_NODE_STATE_ALLY_CONTESTED);

                        if (!(isNeutral || isEnemyOccupied || isEnemyContested))
                            continue;

                        GameObject* go = bg->GetBGObject(nodeId * BG_AB_OBJECTS_PER_NODE);
                        if (!go || std::find(objectivePool.begin(), objectivePool.end(), go) != objectivePool.end())
                            continue;

                        float dist = bot->GetDistance(go);
                        if ((isSilly && dist > bestDist) || (!isSilly && dist < bestDist))
                        {
                            bestDist = dist;
                            chosen = go;
                        }
                    }

                    if (chosen)
                        objectivePool.push_back(chosen);
                }

                if (!objectivePool.empty())
                    BgObjective = objectivePool[urand(0, objectivePool.size() - 1)];
            }

            // MoveNear already offsets the approach. A second random offset often misses interaction range.
            if (BgObjective)
            {
                pos.Set(BgObjective->GetPositionX(), BgObjective->GetPositionY(), BgObjective->GetPositionZ(),
                        BgObjective->GetMapId());
                posMap["bg objective"] = pos;
            }

            return true;
        }
        case BATTLEGROUND_EY:
        {
            BattlegroundEY* eyeOfTheStormBG = (BattlegroundEY*)bg;
            TeamId team = bot->GetTeamId();
            uint8 role = context->GetValue<uint32>("bg role")->Get();

            EYBotStrategy strategyHorde = static_cast<EYBotStrategy>(GetBotStrategyForTeam(bg, TEAM_HORDE));
            EYBotStrategy strategyAlliance = static_cast<EYBotStrategy>(GetBotStrategyForTeam(bg, TEAM_ALLIANCE));
            EYBotStrategy strategy = (team == TEAM_ALLIANCE) ? strategyAlliance : strategyHorde;

            auto IsOwned = [&](uint32 nodeId) -> bool
            { return eyeOfTheStormBG->GetCapturePointInfo(nodeId)._ownerTeamId == team; };

            uint8 defendersProhab = 4;
            switch (strategy)
            {
                case EY_STRATEGY_FLAG_FOCUS:
                    defendersProhab = 2;
                    break;
                case EY_STRATEGY_FRONT_FOCUS:
                case EY_STRATEGY_BACK_FOCUS:
                    defendersProhab = 3;
                    break;
                default:
                    defendersProhab = 4;
                    break;
            }

            bool isDefender = role < defendersProhab;

            std::tuple<uint32, uint32, uint32> front[2];
            std::tuple<uint32, uint32, uint32> back[2];

            if (team == TEAM_HORDE)
            {
                front[0] = EY_AttackObjectives[0];
                front[1] = EY_AttackObjectives[1];
                back[0] = EY_AttackObjectives[2];
                back[1] = EY_AttackObjectives[3];
            }
            else
            {
                front[0] = EY_AttackObjectives[2];
                front[1] = EY_AttackObjectives[3];
                back[0] = EY_AttackObjectives[0];
                back[1] = EY_AttackObjectives[1];
            }

            bool foundObjective = false;

            if (eyeOfTheStormBG->GetFlagPickerGUID() == bot->GetGUID())
            {
                EyeFlagGoal const goal = EyeCarrierGoal(eyeOfTheStormBG, bot);
                if (!goal.trigger)
                    return false;
                posMap["bg objective"].Set(goal.trigger->x, goal.trigger->y, goal.trigger->z, bot->GetMapId());
                return true;
            }

            if (auto goal = EyeResponse(eyeOfTheStormBG, bot))
            {
                posMap["bg objective"].Set(goal->GetPositionX(), goal->GetPositionY(), goal->GetPositionZ(), bot->GetMapId());
                return true;
            }

            // --- PRIORITY 2: Nearby unowned contested node ---
            if (!foundObjective)
            {
                for (auto const& [nodeId, _, __] : EY_AttackObjectives)
                {
                    if (IsOwned(nodeId))
                        continue;

                    auto it = EY_NodePositions.find(nodeId);
                    if (it == EY_NodePositions.end())
                        continue;

                    Position const& p = it->second;
                    if (bot->IsWithinDist2d(p.GetPositionX(), p.GetPositionY(), 125.0f))
                    {
                        float rx, ry, rz;
                        bot->GetRandomPoint(p, 5.0f, rx, ry, rz);
                        pos.Set(rx, ry, rz, bot->GetMapId());
                        foundObjective = true;
                    }
                }
            }

            // --- PRIORITY 3: Random nearby enemy (20%) ---
            if (!foundObjective && urand(0, 99) < 20)
            {
                if (Unit* enemy = AI_VALUE(Unit*, "enemy player target"))
                {
                    if (bot->GetDistance(enemy) < 250.0f)
                    {
                        pos.Set(enemy->GetPositionX(), enemy->GetPositionY(), enemy->GetPositionZ(), bot->GetMapId());
                        foundObjective = true;
                    }
                }
            }

            // --- PRIORITY 4: Defender Logic ---
            if (!foundObjective && isDefender && urand(0, 99) <= 80)
            {
                // 1. Chase enemy flag carrier
                if (Unit* enemyFC = AI_VALUE(Unit*, "enemy flag carrier"))
                {
                    if (bot->CanSeeOrDetect(enemyFC, false, false, true) && enemyFC->IsAlive())
                    {
                        pos.Set(enemyFC->GetPositionX(), enemyFC->GetPositionY(), enemyFC->GetPositionZ(), bot->GetMapId());
                        foundObjective = true;
                    }
                }

                // 2. Support friendly flag carrier
                if (!foundObjective)
                {
                    if (Unit* friendlyFC = AI_VALUE(Unit*, "team flag carrier"))
                    {
                        if (friendlyFC->IsAlive())
                        {
                            pos.Set(friendlyFC->GetPositionX(), friendlyFC->GetPositionY(), friendlyFC->GetPositionZ(), bot->GetMapId());
                            foundObjective = true;
                        }
                    }
                }

                // 3. Pick up the flag
                if (!foundObjective)
                {
                    if (GameObject* flag = bg->GetBGObject(BG_EY_OBJECT_FLAG_NETHERSTORM);
                        flag && flag->isSpawned() &&
                        EyeScorePlan(eyeOfTheStormBG, team, flag, bot->GetExactDist(flag)) != EyePriority::Towers)
                    {
                        pos.Set(flag->GetPositionX(), flag->GetPositionY(), flag->GetPositionZ(), flag->GetMapId());
                        foundObjective = true;
                    }
                }

                // 4. Default: defend owned node
                if (!foundObjective && urand(0, 99) < 50)
                {
                    std::vector<uint32> owned;
                    for (auto const& obj : front)
                    {
                        uint32 nodeId = std::get<0>(obj);
                        if (IsOwned(nodeId))
                            owned.push_back(nodeId);
                    }

                    if (!owned.empty())
                    {
                        uint32 chosenId = owned[urand(0, owned.size() - 1)];
                        if (EY_NodePositions.contains(chosenId))
                        {
                            Position const& p = EY_NodePositions[chosenId];
                            float rx, ry, rz;
                            bot->GetRandomPoint(p, 5.0f, rx, ry, rz);
                            pos.Set(rx, ry, rz, bot->GetMapId());
                            foundObjective = true;
                        }
                    }
                }
            }

            // --- PRIORITY 5: Flag Strategy ---
            // Keep a majority available for towers even when the team prioritises the flag.
            if (!foundObjective && strategy == EY_STRATEGY_FLAG_FOCUS && role < 5)
            {
                bool ownsAny = false;
                for (auto const& [nodeId, _, __] : EY_AttackObjectives)
                {
                    if (IsOwned(nodeId))
                    {
                        ownsAny = true;
                        break;
                    }
                }

                if (ownsAny)
                {
                    if (Unit* fc = AI_VALUE(Unit*, "enemy flag carrier"))
                    {
                        pos.Set(fc->GetPositionX(), fc->GetPositionY(), fc->GetPositionZ(), bot->GetMapId());
                        foundObjective = true;
                    }
                    else if (GameObject* flag = bg->GetBGObject(BG_EY_OBJECT_FLAG_NETHERSTORM);
                             flag && flag->isSpawned() &&
                             EyeScorePlan(eyeOfTheStormBG, team, flag, bot->GetExactDist(flag)) != EyePriority::Towers)
                    {
                        pos.Set(flag->GetPositionX(), flag->GetPositionY(), flag->GetPositionZ(), flag->GetMapId());
                        foundObjective = true;
                    }
                }
                else
                {
                    float bestDist = FLT_MAX;
                    Optional<uint32> bestNode;

                    for (auto const& [nodeId, _, __] : EY_AttackObjectives)
                    {
                        if (IsOwned(nodeId))
                            continue;

                        auto it = EY_NodePositions.find(nodeId);
                        if (it == EY_NodePositions.end())
                            continue;

                        float dist = bot->GetDistance(it->second);
                        if (dist < bestDist)
                        {
                            bestDist = dist;
                            bestNode = nodeId;
                        }
                    }

                    if (bestNode && EY_NodePositions.contains(*bestNode))
                    {
                        Position const& p = EY_NodePositions[*bestNode];
                        float rx, ry, rz;
                        bot->GetRandomPoint(p, 5.0f, rx, ry, rz);
                        pos.Set(rx, ry, rz, bot->GetMapId());
                        foundObjective = true;
                    }
                }
            }

            // --- PRIORITY 6: Strategy Objectives ---
            if (!foundObjective)
            {
                std::vector<std::tuple<uint32, uint32, uint32>> priority, secondary;

                switch (strategy)
                {
                    case EY_STRATEGY_FRONT_FOCUS:
                        priority = {front[0], front[1]};
                        secondary = {back[0], back[1]};
                        break;
                    case EY_STRATEGY_BACK_FOCUS:
                        priority = {back[0], back[1]};
                        secondary = {front[0], front[1]};
                        break;
                    case EY_STRATEGY_BALANCED:
                    default:
                        priority = {front[0], front[1], back[0], back[1]};
                        break;
                }

                std::vector<uint32> candidates;

                for (auto const& obj : priority)
                {
                    uint32 nodeId = std::get<0>(obj);
                    if (!IsOwned(nodeId))
                        candidates.push_back(nodeId);
                }

                if (candidates.empty())
                {
                    for (auto const& obj : secondary)
                    {
                        uint32 nodeId = std::get<0>(obj);
                        if (!IsOwned(nodeId))
                            candidates.push_back(nodeId);
                    }
                }

                if (!candidates.empty())
                {
                    uint32 chosen = candidates[urand(0, candidates.size() - 1)];
                    if (EY_NodePositions.contains(chosen))
                    {
                        Position const& p = EY_NodePositions[chosen];
                        pos.Set(p.GetPositionX(), p.GetPositionY(), p.GetPositionZ(), bot->GetMapId());
                        foundObjective = true;
                    }
                }
            }

            // --- PRIORITY 7: Camp GY if everything is owned ---
            bool ownsAll = IsOwned(std::get<0>(front[0])) && IsOwned(std::get<0>(front[1])) &&
                           IsOwned(std::get<0>(back[0])) && IsOwned(std::get<0>(back[1]));

            if (!foundObjective && ownsAll)
            {
                Position camp = (team == TEAM_HORDE) ? EY_GY_CAMPING_ALLIANCE : EY_GY_CAMPING_HORDE;
                float rx, ry, rz;
                bot->GetRandomPoint(camp, 10.0f, rx, ry, rz);
                pos.Set(rx, ry, rz, bot->GetMapId());
                foundObjective = true;
            }

            if (foundObjective)
                posMap["bg objective"] = pos;

            return true;
        }
        case BATTLEGROUND_IC:
        {
            BattlegroundIC* isleOfConquestBG = (BattlegroundIC*)bg;
            uint32 role = context->GetValue<uint32>("bg role")->Get();
            bool inVehicle = botAI->IsInVehicle();
            bool controlsVehicle = botAI->IsInVehicle(true);

            // skip if not the driver
            if (inVehicle && !controlsVehicle)
                return false;

            // Hold one role at each depot, including the hangar, until its vehicles or portals spawn.
            // A neutral flag can be turned during its first countdown. Use the team actually
            // holding the timer in that case, even if the previous contested icon is still up.
            auto shouldAttackDepot = [depot = GuardedIsleDepot(role), team = bot->GetBgTeamId()](ICNodePoint const& point)
            {
                if (point.needChange)
                    return point.faction != team || depot == point.nodeType;

                return point.nodeState != (team == TEAM_ALLIANCE ? NODE_STATE_CONTROLLED_A : NODE_STATE_CONTROLLED_H);
            };

            if (auto order = GetKeepOrder(isleOfConquestBG, bot))
            {
                posMap["bg siege"].Reset();
                if (controlsVehicle)
                    return false;

                Position const& goal = order->goal;
                posMap["bg objective"].Set(goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(),
                                           bot->GetMapId());
                return true;
            }

            if (controlsVehicle)
                return IsleSiege::SetObjective(isleOfConquestBG, botAI, true);

            if (bot->GetBgTeamId() == TEAM_HORDE)
            {
                if (!BgObjective && role == 9)  // Capture Side base
                {
                    // Capture Refinery
                    ICNodePoint const& nodePoint = isleOfConquestBG->GetICNodePoint(NODE_TYPE_REFINERY);
                    if (nodePoint.nodeState != NODE_STATE_CONFLICT_H && nodePoint.nodeState != NODE_STATE_CONTROLLED_H)
                    {
                        BgObjective = bg->GetBGObject(BG_IC_GO_REFINERY_BANNER);
                        // LOG_INFO("playerbots", "bot={} attack refinery", bot->GetName());
                    }
                }

                if (!BgObjective && role < 3)  // Capture Docks
                {
                    ICNodePoint const& nodePoint = isleOfConquestBG->GetICNodePoint(NODE_TYPE_DOCKS);
                    if (shouldAttackDepot(nodePoint))
                    {
                        if (GameObject* pGO = bg->GetBGObject(BG_IC_GO_DOCKS_BANNER))
                        {
                            BgObjective = pGO;
                            // LOG_INFO("playerbots", "bot={} attack docks", bot->GetName());
                        }
                    }
                }
                if (!BgObjective && role < 6)  // Capture Hangar
                {
                    ICNodePoint const& nodePoint = isleOfConquestBG->GetICNodePoint(NODE_TYPE_HANGAR);
                    if (shouldAttackDepot(nodePoint))
                    {
                        if (GameObject* pGO = bg->GetBGObject(BG_IC_GO_HANGAR_BANNER))
                        {
                            BgObjective = pGO;
                            // LOG_INFO("playerbots", "bot={} attack hangar", bot->GetName());
                        }
                    }
                }
                if (!BgObjective)  // Capture Workshop
                {
                    ICNodePoint const& nodePoint = isleOfConquestBG->GetICNodePoint(NODE_TYPE_WORKSHOP);
                    if (shouldAttackDepot(nodePoint))
                    {
                        if (GameObject* pGO = bg->GetBGObject(BG_IC_GO_WORKSHOP_BANNER))
                        {
                            BgObjective = pGO;
                            // LOG_INFO("playerbots", "bot={} attack workshop", bot->GetName());
                        }
                    }
                }
                if (!BgObjective)  // Guard point that's not fully capped (also gets them in place to board vehicle)
                {
                    uint32 len = end(IC_AttackObjectives) - begin(IC_AttackObjectives);
                    for (uint32 i = 0; i < len; i++)
                    {
                        auto const& objective =
                            IC_AttackObjectives[(i + role) %
                                                len];  // use role to determine which objective checked first
                        if (isleOfConquestBG->GetICNodePoint(objective.first).nodeState != NODE_STATE_CONTROLLED_H)
                        {
                            if (GameObject* pGO = bg->GetBGObject(objective.second))
                            {
                                BgObjective = pGO;
                                // LOG_INFO("playerbots", "bot={} guard point while it captures", bot->GetName());
                                break;
                            }
                        }
                    }
                }
            }

            if (bot->GetBgTeamId() == TEAM_ALLIANCE)  // ALLIANCE
            {
                if (!BgObjective && role == 9)  // Capture Side base
                {
                    // Capture Refinery
                    ICNodePoint const& nodePoint = isleOfConquestBG->GetICNodePoint(NODE_TYPE_QUARRY);
                    if (nodePoint.nodeState != NODE_STATE_CONFLICT_A && nodePoint.nodeState != NODE_STATE_CONTROLLED_A)
                    {
                        BgObjective = bg->GetBGObject(BG_IC_GO_QUARRY_BANNER);
                        // LOG_INFO("playerbots", "bot={} attack quarry", bot->GetName());
                    }
                }

                if (!BgObjective && role < 3)  // Capture Docks
                {
                    ICNodePoint const& nodePoint = isleOfConquestBG->GetICNodePoint(NODE_TYPE_DOCKS);
                    if (shouldAttackDepot(nodePoint))
                    {
                        if (GameObject* pGO = bg->GetBGObject(BG_IC_GO_DOCKS_BANNER))
                        {
                            BgObjective = pGO;
                            // LOG_INFO("playerbots", "bot={} attack docks", bot->GetName());
                        }
                    }
                }
                if (!BgObjective && role < 6)  // Capture Hangar
                {
                    ICNodePoint const& nodePoint = isleOfConquestBG->GetICNodePoint(NODE_TYPE_HANGAR);
                    if (shouldAttackDepot(nodePoint))
                    {
                        if (GameObject* pGO = bg->GetBGObject(BG_IC_GO_HANGAR_BANNER))
                        {
                            BgObjective = pGO;
                            // LOG_INFO("playerbots", "bot={} attack hangar", bot->GetName());
                        }
                    }
                }
                if (!BgObjective)  // Capture Workshop
                {
                    ICNodePoint const& nodePoint = isleOfConquestBG->GetICNodePoint(NODE_TYPE_WORKSHOP);
                    if (shouldAttackDepot(nodePoint))
                    {
                        if (GameObject* pGO = bg->GetBGObject(BG_IC_GO_WORKSHOP_BANNER))
                        {
                            BgObjective = pGO;
                            // LOG_INFO("playerbots", "bot={} attack workshop", bot->GetName());
                        }
                    }
                }
                if (!BgObjective)  // Guard point that's not fully capped (also gets them in place to board vehicle)
                {
                    uint32 len = end(IC_AttackObjectives) - begin(IC_AttackObjectives);
                    for (uint32 i = 0; i < len; i++)
                    {
                        auto const& objective =
                            IC_AttackObjectives[(i + role) %
                                                len];  // use role to determine which objective checked first
                        if (isleOfConquestBG->GetICNodePoint(objective.first).nodeState != NODE_STATE_CONTROLLED_A)
                        {
                            if (GameObject* pGO = bg->GetBGObject(objective.second))
                            {
                                BgObjective = pGO;
                                // LOG_INFO("playerbots", "bot={} guard point while it captures", bot->GetName());
                                break;
                            }
                        }
                    }
                }
            }

            if (!BgObjective)
                return IsleSiege::SetObjective(isleOfConquestBG, botAI, false);

            posMap["bg objective"].Set(BgObjective->GetPositionX(), BgObjective->GetPositionY(),
                                       BgObjective->GetPositionZ(), bot->GetMapId());
            return true;
        }
        default:
            break;
    }

    return false;
}

bool BGTactics::moveToObjective(bool ignoreDist)
{
    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return false;

    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bg->GetBgTypeID(true);

    PositionInfo pos = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
    if (!pos.isSet())
        return selectObjective();
    else
    {
        if (bgType == BATTLEGROUND_WS)
            pos = GetWsgRoutingGoal(pos);

        // Use portals in Isle of Conquest Base
        if (bgType == BATTLEGROUND_IC)
        {
            if (IsLockedInsideKeep())
                return true;
        }

        if (!ignoreDist && ServerFacade::instance().IsDistanceGreaterThan(ServerFacade::instance().GetDistance2d(bot, pos.x, pos.y), 100.0f))
        {
            // std::ostringstream out;
            // out << "It is too far away! " << pos.x << ", " << pos.y << ", Distance: " <<
            // ServerFacade::instance().GetDistance2d(bot, pos.x, pos.y); bot->Say(out.str(), LANG_UNIVERSAL);
            return false;
        }

        if (IsUnsafeWsgCliffApproach(pos.x, pos.y, pos.z))
            return false;

        // don't try to move if already close
        if (bot->GetDistance(pos.x, pos.y, pos.z) < BG_OBJECTIVE_REACHED_DISTANCE)
        {
            resetObjective();
            return true;
        }

        // std::ostringstream out; out << "Moving to objective " << pos.x << ", " << pos.y << ", Distance: " <<
        // ServerFacade::instance().GetDistance2d(bot, pos.x, pos.y); bot->Say(out.str(), LANG_UNIVERSAL);

        // dont increase from 1.5 will cause bugs with horde capping AV towers
        return MoveNear(bot->GetMapId(), pos.x, pos.y, pos.z, 1.5f);
    }
    return false;
}

bool BGTactics::selectObjectiveWp(std::vector<BattleBotPath*> const& vPaths)
{
    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return false;

    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bg->GetBgTypeID(true);

    PositionInfo pos = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
    if (!pos.isSet())
        return false;

    if (bgType == BATTLEGROUND_AV)
    {
        // get bots out of cave when they respawn there (otherwise path selection happens while they're deep within cave
        // and the results arent good)
        Position const caveSpawn = bot->GetTeamId() == TEAM_ALLIANCE ? AV_CAVE_SPAWN_ALLIANCE : AV_CAVE_SPAWN_HORDE;
        if (bot->GetDistance(caveSpawn) < 16.0f)
        {
            return moveToStart(true);
        }
    }
    else if (bgType == BATTLEGROUND_EY)
    {
        if (eyJumpDown())
            return true;
    }

    bool isWarsong = bgType == BATTLEGROUND_WS;
    PositionInfo const objective = pos;
    if (isWarsong)
        pos = GetWsgRoutingGoal(pos);
    uint32 now = getMSTime();
    bool avoidPreviousPath = _wsgAvoidPath && now - _wsgAvoidMs < 20 * IN_MILLISECONDS;
    if (isWarsong)
    {
        bool carrying = _wsgCarrying;

        // Reuse a nearby approach only when there is no planned midfield lane.
        constexpr uint32 approachWindow = 45 * IN_MILLISECONDS;
        if (carrying && !_wsgMidfieldPath && _wsgApproachPath && now - _wsgApproachMs < approachWindow &&
            (!avoidPreviousPath || _wsgApproachPath != _wsgAvoidPath))
        {
            bool reverse = !_wsgApproachReverse;
            bool allowed = !reverse || std::find(vPaths_NoReverseAllowed.begin(), vPaths_NoReverseAllowed.end(),
                                                 _wsgApproachPath) == vPaths_NoReverseAllowed.end();
            if (allowed)
            {
                float closestDistance = FLT_MAX;
                uint32 closestPoint = 0;
                for (uint32 i = 0; i < _wsgApproachPath->size(); ++i)
                {
                    BattleBotWaypoint const& waypoint = _wsgApproachPath->at(i);
                    float distance = bot->GetDistance(waypoint.x, waypoint.y, waypoint.z);
                    if (distance < closestDistance)
                    {
                        closestDistance = distance;
                        closestPoint = i;
                    }
                }
                constexpr float approachResumeRadius = 45.0f;
                uint32 lastPoint = reverse ? 0 : _wsgApproachPath->size() - 1;
                if (closestDistance < approachResumeRadius && closestPoint != lastPoint &&
                    _wsgApproachPath != _wsgCompletedPath)
                {
                    _wsgPath = _wsgApproachPath;
                    _wsgReverse = reverse;
                    _wsgNextPoint = reverse ? closestPoint - 1 : closestPoint + 1;
                    _wsgGoalX = objective.x;
                    _wsgGoalY = objective.y;
                    return MoveToWsgWaypoint();
                }
            }
        }
    }

    avoidPreviousPath = _wsgAvoidPath && now - _wsgAvoidMs < 20 * IN_MILLISECONDS;
    GuidVector observedEnemies;
    if (isWarsong)
        observedEnemies = AI_VALUE(GuidVector, "nearest enemy players");

    float chosenPathScore = FLT_MAX;  // lower score is better
    BattleBotPath* chosenPath = nullptr;
    uint32 chosenPathPoint = 0;
    bool chosenPathReverse = false;

    float botDistanceLimit = 50.0f;         // limit for how far path can be from bot
    float botDistanceScoreSubtract = 8.0f;  // path score modifier - lower = less likely to chose a further path (it's
                                            // basically the distance from bot that's ignored)
    float botDistanceScoreMultiply =
        3.0f;  // path score modifier - higher = less likely to chose a further path (it's basically a multiplier on
               // distance from bot - makes distance from bot more signifcant than distance from destination)

    if (bgType == BATTLEGROUND_IC)
    {
        // botDistanceLimit = 80.0f;
        botDistanceScoreMultiply = 8.0f;
        botDistanceScoreSubtract = 2.0f;
    }
    else if (bgType == BATTLEGROUND_AV)
    {
        botDistanceLimit = 80.0f;
        botDistanceScoreMultiply = 8.0f;
    }
    else if (bgType == BATTLEGROUND_AB || bgType == BATTLEGROUND_EY || bgType == BATTLEGROUND_WS)
    {
        botDistanceScoreSubtract = 2.0f;
        botDistanceScoreMultiply = 4.0f;
    }

    auto isAtWsgRoof = [](BattleBotPath const& roofPath, float x, float y, float z)
    {
        BattleBotWaypoint const& roof = roofPath.back();
        float deltaX = x - roof.x;
        float deltaY = y - roof.y;
        float deltaZ = z - roof.z;
        return deltaX * deltaX + deltaY * deltaY <= WSG_ROOF_LOCATION_RADIUS * WSG_ROOF_LOCATION_RADIUS &&
               deltaZ * deltaZ <= WSG_ROOF_HEIGHT_TOLERANCE * WSG_ROOF_HEIGHT_TOLERANCE;
    };

    bool useMidfieldLane = isWarsong && _wsgMidfieldPath && (!avoidPreviousPath || _wsgMidfieldPath != _wsgAvoidPath);
    // uint32 index = -1;
    // uint32 chosenPathIndex = -1;
    for (auto const& path : vPaths)
    {
        // WsJumpDown owns the ledge descent; generic point movement cannot represent that jump.
        if (isWarsong && (path == &vPath_WSG_AllianceGraveyardJump || path == &vPath_WSG_HordeGraveyardJump))
            continue;
        // Keep a trip's crossing lane while allowing every local connector.
        if (useMidfieldLane && path != _wsgMidfieldPath &&
            (path == &vPath_WSG_HordeGraveyardLower_to_AllianceFlagRoom ||
             path == &vPath_WSG_AllianceTunnel_to_HordeTunnel ||
             path == &vPath_WSG_AllianceGraveyardLower_to_HordeFlagRoom))
            continue;
        // Roof corridors are detours; score them only for a roof objective or a route back down.
        if (isWarsong &&
            (path == &vPath_WSG_AllianceTunnel_to_AllianceBaseRoof ||
             path == &vPath_WSG_HordeTunnel_to_HordeBaseRoof) &&
            !isAtWsgRoof(*path, pos.x, pos.y, pos.z) &&
            !isAtWsgRoof(*path, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ()))
            continue;
        if (isWarsong && avoidPreviousPath && path == _wsgAvoidPath)
            continue;
        constexpr float completedExitRadius = 30.0f;
        if (isWarsong && path == _wsgCompletedPath)
        {
            BattleBotWaypoint const& exit = _wsgCompletedReverse ? path->front() : path->back();
            if (bot->GetDistance(exit.x, exit.y, exit.z) < completedExitRadius)
                continue;
        }

        // index++;
        // TODO need to remove sqrt from these two and distToBot but it totally throws path scoring out of
        // whack if you do that without changing how its implemented (I'm amazed it works as well as it does
        // using sqrt'ed distances)
        // In a reworked version maybe compare the differences of path distances to point (ie: against best path)
        // or maybe ratio's (where if a path end is twice the difference in distance from destination we basically
        // use that to multiply the total score?
        BattleBotWaypoint& startPoint = ((*path)[0]);
        float const startPointDistToDestination =
            sqrt(Position(pos.x, pos.y, pos.z, 0.f).GetExactDist(startPoint.x, startPoint.y, startPoint.z));
        BattleBotWaypoint& endPoint = ((*path)[path->size() - 1]);
        float const endPointDistToDestination =
            sqrt(Position(pos.x, pos.y, pos.z, 0.f).GetExactDist(endPoint.x, endPoint.y, endPoint.z));

        bool reverse = startPointDistToDestination < endPointDistToDestination;

        // dont travel reverse if it's a reverse paths
        if (reverse && std::find(vPaths_NoReverseAllowed.begin(), vPaths_NoReverseAllowed.end(), path) !=
                           vPaths_NoReverseAllowed.end())
            continue;

        int closestPointIndex = -1;
        float closestPointDistToBot = FLT_MAX;
        float closestPointRealDistance = FLT_MAX;
        for (uint32 i = 0; i < path->size(); i++)
        {
            BattleBotWaypoint& waypoint = ((*path)[i]);
            float const realDistance = bot->GetDistance(waypoint.x, waypoint.y, waypoint.z);
            float const distToBot = sqrt(realDistance);
            if (closestPointDistToBot > distToBot)
            {
                closestPointDistToBot = distToBot;
                closestPointRealDistance = realDistance;
                closestPointIndex = i;
            }
        }

        constexpr float wsgResumeRadius = 90.0f;
        if (isWarsong && closestPointRealDistance > wsgResumeRadius)
            continue;

        // don't pick path where bot is already closest to the paths closest point to target (it means path cant lead it
        // anywhere) don't pick path where closest point is too far away
        if (closestPointIndex == int(reverse ? 0 : path->size() - 1) || closestPointDistToBot > botDistanceLimit)
            continue;
        uint32 entryPoint = reverse ? closestPointIndex - 1 : closestPointIndex + 1;
        BattleBotWaypoint const& closestPoint = path->at(closestPointIndex);
        BattleBotWaypoint const& entry = path->at(entryPoint);
        if (isWarsong && (IsUnsafeWsgCliffApproach(closestPoint.x, closestPoint.y, closestPoint.z) ||
                          IsUnsafeWsgCliffApproach(entry.x, entry.y, entry.z)))
            continue;

        // creates a score based on dist-to-bot and dist-to-destination, where lower is better, and dist-to-bot is more
        // important (when its beyond a certain distance) dist-to-bot is more important because otherwise they cant
        // reach it at all (or will fly through air with MM::MovePoint()), also bot may need to use multiple paths (one
        // after another) anyway
        float distToDestination = reverse ? startPointDistToDestination : endPointDistToDestination;
        float pathScore = (closestPointDistToBot < botDistanceScoreSubtract
                               ? 0.0f
                               : ((closestPointDistToBot - botDistanceScoreSubtract) * botDistanceScoreMultiply)) +
                          distToDestination;

        // LOG_INFO("playerbots", "bot={}\t{:6.1f}\t{:4.1f}\t{:4.1f}\t{}", bot->GetName(), pathScore,
        // closestPointDistToBot, distToDestination, vPaths_AB_name[pathNum]);

        if (isWarsong)
        {
            // Use only locally detected enemies, never remote roster positions.
            constexpr float dangerRadius = 45.0f;
            constexpr float dangerPenalty = 8.0f;
            for (ObjectGuid const& guid : observedEnemies)
            {
                Player* enemy = ObjectAccessor::GetPlayer(bot->GetMap(), guid);
                if (!enemy || !enemy->IsAlive() || enemy->GetMap() != bot->GetMap() ||
                    enemy->GetTeamId() == bot->GetTeamId() || !bot->CanSeeOrDetect(enemy))
                    continue;
                BattleBotWaypoint const& exit = reverse ? path->front() : path->back();
                BattleBotWaypoint const& entry = path->at(closestPointIndex);
                if (enemy->GetDistance(entry.x, entry.y, entry.z) < dangerRadius ||
                    enemy->GetDistance(exit.x, exit.y, exit.z) < dangerRadius)
                    pathScore += dangerPenalty;
            }
        }

        if (chosenPathScore > pathScore)
        {
            chosenPathScore = pathScore;
            chosenPath = path;
            chosenPathPoint = closestPointIndex;
            chosenPathReverse = reverse;
            // chosenPathIndex = index;
        }
    }

    if (!chosenPath)
        return false;

    if (isWarsong)
    {
        _wsgPath = chosenPath;
        _wsgReverse = chosenPathReverse;
        _wsgNextPoint = chosenPathReverse ? chosenPathPoint - 1 : chosenPathPoint + 1;
        _wsgGoalX = objective.x;
        _wsgGoalY = objective.y;
        return MoveToWsgWaypoint();
    }

    return moveToObjectiveWp(chosenPath, chosenPathPoint, chosenPathReverse);
}

bool BGTactics::resetObjective()
{
    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return false;

    // Adjust role-change chance based on battleground type
    uint32 oddsToChangeRole = 1;  // default low
    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bg->GetBgTypeID(true);

    if (bgType == BATTLEGROUND_WS)
        oddsToChangeRole = 2;
    else if (bgType == BATTLEGROUND_EY || bgType == BATTLEGROUND_IC || bgType == BATTLEGROUND_AB)
        oddsToChangeRole = 1;
    else if (bgType == BATTLEGROUND_AV)
        oddsToChangeRole = 0;

    bool isCarryingFlag = bot->HasAura(BG_WS_SPELL_WARSONG_FLAG) || bot->HasAura(BG_WS_SPELL_SILVERWING_FLAG) ||
                          bot->HasAura(BG_EY_NETHERSTORM_FLAG_SPELL);

    // Change role if allowed by odds and not carrying flag
    bool isWarsong = bg->GetBgTypeID(true) == BATTLEGROUND_WS;
    if (!isWarsong && urand(0, 99) < oddsToChangeRole && !isCarryingFlag)
    {
        // Reaching the flag resets the objective repeatedly during the one-minute countdown.
        // Preserve the local guard's role while still reconsidering movement and keep orders.
        auto* role = context->GetValue<uint32>("bg role");
        if (bgType != BATTLEGROUND_IC || !HoldingIsleDepot(bg->ToBattlegroundIC(), bot, role->Get()))
            role->Set(urand(0, 9));
    }

    // Reset objective position
    PositionMap& posMap = context->GetValue<PositionMap&>("position")->Get();
    PositionInfo pos = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
    pos.Reset();
    posMap["bg objective"] = pos;

    return selectObjective(true);
}

bool BGTactics::moveToObjectiveWp(BattleBotPath* const& currentPath, uint32 currentPoint, bool reverse)
{
    if (!currentPath)
        return false;

    uint32 const lastPointInPath = reverse ? 0 : ((*currentPath).size() - 1);

    // NOTE: can't use IsInCombat() when in vehicle as player is stuck in combat forever while in vehicle (ac bug?)
    bool inCombat = bot->GetVehicle() ? (bool)AI_VALUE(Unit*, "enemy player target") : bot->IsInCombat();
    Unit* base = bot->GetVehicleBase();
    bool const siegeDrive =
        base && botAI->IsInVehicle(true) && bot->GetBattleground() && bot->GetBattleground()->ToBattlegroundIC() &&
        (base->GetEntry() == NPC_CATAPULT || context->GetValue<PositionMap&>("position")->Get()["bg siege"].isSet());
    if (currentPoint == lastPointInPath || (inCombat && !siegeDrive && !PlayerHasFlag::IsCapturingFlag(bot)) ||
        !bot->IsAlive())
    {
        // Path is over.
        // std::ostringstream out;
        // out << "Reached path end!";
        // bot->Say(out.str(), LANG_UNIVERSAL);
        resetObjective();
        return false;
    }

    uint32 currPoint = currentPoint;

    if (reverse)
        currPoint--;
    else
        currPoint++;

    uint32 nPoint = reverse ? std::max((int)(currPoint - urand(1, 5)), 0)
                            : std::min((uint32)(currPoint + urand(1, 5)), lastPointInPath);
    BattleBotWaypoint& nextPoint = currentPath->at(nPoint);

    // std::ostringstream out;
    // out << "WP: ";
    // reverse ? out << currPoint << " <<< -> " << nPoint : out << currPoint << ">>> ->" << nPoint;
    // out << ", " << nextPoint.x << ", " << nextPoint.y << " Path Size: " << currentPath->size() << ", Dist: " <<
    // ServerFacade::instance().GetDistance2d(bot, nextPoint.x, nextPoint.y); bot->Say(out.str(), LANG_UNIVERSAL);

    return MoveTo(bot->GetMapId(), nextPoint.x + frand(-2, 2), nextPoint.y + frand(-2, 2), nextPoint.z);
}

bool BGTactics::IsUnsafeWsgCliffApproach(float x, float y, float z) const
{
    PerformanceData* cliffCheckData = nullptr;
    if (sPerfMonitor.IsEnabled())
    {
        static thread_local PerformanceData* data = sPerfMonitor.acquire(PERF_MON_VALUE, "wsg cliff check");
        cliffCheckData = data;
    }
    PerfMonitorScope cliffCheck(cliffCheckData);
    Battleground* bg = bot->GetBattleground();
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS || !bot->IsAlive() ||
        z <= bot->GetPositionZ() + WSG_CLIFF_HEIGHT_TOLERANCE)
        return false;

    constexpr float landingRadius = 45.0f;
    constexpr float ledgeRadius = 20.0f;
    for (BattleBotPath const* cliff : {&vPath_WSG_HordeGraveyardJump, &vPath_WSG_AllianceGraveyardJump})
    {
        BattleBotWaypoint const& ledge = cliff->at(1);
        BattleBotWaypoint const& landing = cliff->back();
        if (bot->GetPositionZ() + WSG_CLIFF_HEIGHT_TOLERANCE >= ledge.z ||
            bot->GetExactDist2d(landing.x, landing.y) > landingRadius ||
            Position(x, y, z).GetExactDist2d(ledge.x, ledge.y) > ledgeRadius)
            continue;

        // A complete terrain path can take the ramp around this one-way jump.
        PerformanceData* cliffPathData = nullptr;
        if (sPerfMonitor.IsEnabled())
        {
            static thread_local PerformanceData* data = sPerfMonitor.acquire(PERF_MON_VALUE, "wsg cliff pathfind");
            cliffPathData = data;
        }
        PerfMonitorScope cliffPath(cliffPathData);
        PathGenerator path(bot);
        path.CalculatePath(x, y, z);
        return !(path.GetPathType() & PATHFIND_NORMAL) ||
               (path.GetPathType() & (PATHFIND_SHORTCUT | PATHFIND_NOT_USING_PATH));
    }
    return false;
}

void BGTactics::ClearWsgRoute()
{
    _wsgPath = nullptr;
    _wsgProgressMs = 0;
    _wsgStalledSamples = 0;
}

void BGTactics::ClearWsgJump()
{
    _wsgJumpNextPoint = 0;
    _wsgGraveyardDeparture = false;
}

void BGTactics::ValidateWsgRoute()
{
    Battleground* bg = bot->GetBattleground();
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS)
        return;

    bool carrying =
        static_cast<BattlegroundWS*>(bg)->GetFlagPickerGUID(bg->GetOtherTeamId(bot->GetTeamId())) == bot->GetGUID();
    if (_wsgInstanceId != bg->GetInstanceID())
    {
        ClearWsgRoute();
        ClearWsgJump();
        ClearWsgLane();
        _wsgApproachPath = nullptr;
        _wsgAvoidPath = nullptr;
        _wsgCompletedPath = nullptr;
        _wsgInstanceId = bg->GetInstanceID();
        _wsgCarrying = carrying;
        GraveyardStruct const* graveyard = bg->GetClosestGraveyard(bot);
        constexpr float graveyardRadius = 12.0f;
        _wsgGraveyardDeparture = !carrying && graveyard && graveyard->Map == bot->GetMapId() &&
                                 bot->GetDistance(graveyard->x, graveyard->y, graveyard->z) < graveyardRadius;
    }
    if (_wsgCarrying != carrying)
    {
        ClearWsgRoute();
        ClearWsgJump();
        ClearWsgLane();
        _wsgAvoidPath = nullptr;
        _wsgCompletedPath = nullptr;
        if (!carrying)
            _wsgApproachPath = nullptr;
        _wsgCarrying = carrying;
    }

    PositionInfo goal = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
    if (!goal.isSet())
    {
        ClearWsgRoute();
        return;
    }
    constexpr float goalChangeDistance = 20.0f;
    float dx = goal.x - _wsgGoalX;
    float dy = goal.y - _wsgGoalY;
    if (dx * dx + dy * dy > goalChangeDistance * goalChangeDistance)
    {
        ClearWsgRoute();
        _wsgAvoidPath = nullptr;
        _wsgCompletedPath = nullptr;
        _wsgGoalX = goal.x;
        _wsgGoalY = goal.y;
    }
}
void BGTactics::ClearWsgLane()
{
    _wsgMidfieldPath = nullptr;
    _wsgMidfieldReached = false;
}

PositionInfo BGTactics::GetWsgRoutingGoal(PositionInfo goal) const
{
    if (_wsgMidfieldPath && !_wsgMidfieldReached)
        goal.Set(_wsgMidfieldGoal.GetPositionX(), _wsgMidfieldGoal.GetPositionY(), _wsgMidfieldGoal.GetPositionZ(),
                 goal.mapId);
    return goal;
}

void BGTactics::UpdateWsgRouteLane()
{
    Battleground* bg = bot->GetBattleground();
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS)
        return;

    PositionInfo goal = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
    Position const& destinationBase =
        _wsgCarrying ? (bot->GetTeamId() == TEAM_ALLIANCE ? WS_FLAG_POS_ALLIANCE : WS_FLAG_POS_HORDE)
                     : (bot->GetTeamId() == TEAM_ALLIANCE ? WS_FLAG_POS_HORDE : WS_FLAG_POS_ALLIANCE);
    WsgTeamAssignment assignment = AI_VALUE(WsgTeamAssignment, "wsg team assignment");
    uint32 role = AI_VALUE(uint32, "bg role");
    uint8 defenders = assignment.Valid ? assignment.Defenders : GetWsgDefenderCount(bg, bot->GetTeamId());
    constexpr uint32 fallbackEscortRoles = 2;
    bool escort = assignment.Valid ? assignment.Escort : role >= defenders && role < defenders + fallbackEscortRoles;
    bool returner = assignment.Valid ? assignment.Returner : role < defenders;
    constexpr float flagRoomRadius = 80.0f;
    if (!goal.isSet() || goal.mapId != bot->GetMapId() ||
        destinationBase.GetExactDist(goal.x, goal.y, goal.z) > flagRoomRadius ||
        (!_wsgCarrying && (escort || returner)))
    {
        if (_wsgMidfieldPath)
            ClearWsgRoute();
        ClearWsgLane();
        return;
    }

    float direction = goal.x < WS_ROAM_POS.GetPositionX() ? -1.0f : 1.0f;
    if (_wsgMidfieldPath)
    {
        constexpr float laneArrivalRadius = 20.0f;
        if (bot->GetDistance(_wsgMidfieldGoal) <= laneArrivalRadius)
            _wsgMidfieldReached = true;
        // Abandon an unreached lane after external movement well into the far half.
        constexpr float farSideMargin = 80.0f;
        if (!_wsgMidfieldReached && (bot->GetPositionX() - _wsgMidfieldGoal.GetPositionX()) * direction > farSideMargin)
        {
            ClearWsgRoute();
            ClearWsgLane();
        }
        return;
    }

    // Only start a lane plan for a fresh cross-field trip, never a committed descent or corridor.
    constexpr float midfieldClearance = 80.0f;
    if (_wsgPath || _wsgGraveyardDeparture || _wsgJumpNextPoint ||
        (bot->GetPositionX() - WS_ROAM_POS.GetPositionX()) * direction > -midfieldClearance ||
        (goal.x - WS_ROAM_POS.GetPositionX()) * direction < midfieldClearance)
        return;

    struct MidfieldLane
    {
        BattleBotPath* Path;
        uint32 Point;
    };
    constexpr uint32 outerMidfieldPoint = 2;
    constexpr uint32 centralMidfieldPoint = 4;
    std::array<MidfieldLane, 3> const lanes = {
        {{&vPath_WSG_HordeGraveyardLower_to_AllianceFlagRoom, outerMidfieldPoint},
         {&vPath_WSG_AllianceTunnel_to_HordeTunnel, centralMidfieldPoint},
         {&vPath_WSG_AllianceGraveyardLower_to_HordeFlagRoom, outerMidfieldPoint}}};
    GuidVector observedEnemies;
    if (_wsgCarrying)
        observedEnemies = AI_VALUE(GuidVector, "nearest enemy players");
    uint32 now = getMSTime();
    constexpr uint32 avoidWindow = 20 * IN_MILLISECONDS;
    bool avoidPreviousPath = _wsgAvoidPath && now - _wsgAvoidMs < avoidWindow;
    MidfieldLane const* chosen = nullptr;
    uint32 lowestDanger = UINT32_MAX;
    uint32 bestSupport = 0;
    uint32 equalChoices = 0;
    constexpr float dangerRadius = 60.0f;
    // Send the attack group across the same lane for this wave. Carriers still choose by observed danger.
    uint32 const wave = bg->GetStartTime() / (90 * IN_MILLISECONDS);
    uint32 const laneIndex = (bg->GetInstanceID() + wave + uint32(bot->GetTeamId())) % lanes.size();
    for (MidfieldLane const& lane : lanes)
    {
        if (avoidPreviousPath && lane.Path == _wsgAvoidPath)
            continue;

        if (!_wsgCarrying && assignment.Valid && assignment.Attacker && !avoidPreviousPath &&
            lane.Path != lanes[laneIndex].Path)
            continue;

        BattleBotWaypoint const& point = lane.Path->at(lane.Point);
        uint32 danger = 0;
        for (ObjectGuid const& guid : observedEnemies)
        {
            Player* enemy = ObjectAccessor::GetPlayer(bot->GetMap(), guid);
            if (!enemy || !enemy->IsInWorld() || !enemy->IsAlive() || enemy->GetMap() != bot->GetMap() ||
                enemy->GetTeamId() == bot->GetTeamId() || !bot->CanSeeOrDetect(enemy))
                continue;
            if (enemy->GetDistance(point.x, point.y, point.z) < dangerRadius)
                ++danger;
        }
        // Only break ties on a fresh return trip. Never override the observed enemy count,
        // switch lanes mid-crossing or wait for reinforcements with the flag.
        uint32 support = 0;
        if (_wsgCarrying && danger <= lowestDanger)
        {
            for (auto const& [guid, member] : bg->GetPlayers())
            {
                if (!member || member == bot || !member->IsAlive() || !member->IsInWorld() ||
                    member->GetMap() != bot->GetMap() || member->GetTeamId() != bot->GetTeamId() ||
                    member->IsBeingTeleported())
                    continue;

                float const distance = member->GetExactDist(point.x, point.y, point.z);
                if (distance < 85.0f)
                    support += distance < 35.0f ? 2u : 1u;
            }
        }
        if (danger < lowestDanger || (danger == lowestDanger && support > bestSupport))
        {
            lowestDanger = danger;
            bestSupport = support;
            equalChoices = 1;
            chosen = &lane;
        }
        else if (danger == lowestDanger && support == bestSupport && urand(1, ++equalChoices) == 1)
            chosen = &lane;
    }
    if (chosen)
    {
        BattleBotWaypoint const& point = chosen->Path->at(chosen->Point);
        _wsgMidfieldPath = chosen->Path;
        _wsgMidfieldGoal.Relocate(point.x, point.y, point.z);
        _wsgMidfieldReached = false;
    }
}

void BGTactics::CheckWsgRouteProgress()
{
    uint32 now = getMSTime();
    constexpr uint32 progressInterval = 8 * IN_MILLISECONDS;
    if (!_wsgLastProgressCheckMs || now - _wsgLastProgressCheckMs > progressInterval)
        SuspendWsgRouteProgress();
    _wsgLastProgressCheckMs = now;

    if (!_wsgPath || !bot->IsAlive() || bot->IsInCombat() || bot->IsImmobilizedState() ||
        _wsgNextPoint >= _wsgPath->size())
    {
        _wsgProgressMs = 0;
        _wsgStalledSamples = 0;
        return;
    }

    BattleBotWaypoint const& next = _wsgPath->at(_wsgNextPoint);
    LastMovement const& lastMove = AI_VALUE(LastMovement&, "last movement");
    if (lastMove.priority > MovementPriority::MOVEMENT_NORMAL ||
        IsWaitingForLastMove(MovementPriority::MOVEMENT_NORMAL) || ShouldYieldWsgTactics(botAI))
    {
        SuspendWsgRouteProgress();
        return;
    }
    if (IsUnsafeWsgCliffApproach(next.x, next.y, next.z))
    {
        ClearWsgRoute();
        return;
    }
    constexpr float waypointArrivalRadius = 8.0f;
    if (bot->GetDistance(next.x, next.y, next.z) <= waypointArrivalRadius)
    {
        _wsgProgressMs = 0;
        _wsgStalledSamples = 0;
        return;
    }

    if (!_wsgProgressMs)
    {
        _wsgProgressMs = now;
        _wsgProgressDistance = bot->GetDistance(next.x, next.y, next.z);
        return;
    }
    if (now - _wsgProgressMs < progressInterval)
        return;

    constexpr float minimumProgress = 3.0f;
    float distance = bot->GetDistance(next.x, next.y, next.z);
    _wsgStalledSamples = _wsgProgressDistance - distance < minimumProgress ? _wsgStalledSamples + 1 : 0;
    _wsgProgressMs = now;
    _wsgProgressDistance = distance;
    constexpr uint8 stalledSamplesLimit = 2;
    if (_wsgStalledSamples < stalledSamplesLimit)
        return;

    _wsgAvoidPath = _wsgPath;
    _wsgAvoidMs = now;
    ClearWsgRoute();
    ClearWsgLane();
}

bool BGTactics::MoveToWsgWaypoint()
{
    if (!_wsgPath || _wsgNextPoint >= _wsgPath->size())
    {
        ClearWsgRoute();
        return false;
    }

    BattleBotWaypoint const& next = _wsgPath->at(_wsgNextPoint);
    constexpr float waypointRadius = 8.0f;
    bool moving = bot->isMoving();
    if (moving && bot->GetDistance(next.x, next.y, next.z) > waypointRadius)
        return false;
    if (bot->GetDistance(next.x, next.y, next.z) <= waypointRadius)
    {
        bool atEnd = _wsgReverse ? _wsgNextPoint == 0 : _wsgNextPoint + 1 == _wsgPath->size();
        if (atEnd)
        {
            _wsgCompletedPath = _wsgPath;
            _wsgCompletedReverse = _wsgReverse;
            ClearWsgRoute();
            return false;
        }
        uint32 followingPoint = _wsgReverse ? _wsgNextPoint - 1 : _wsgNextPoint + 1;
        BattleBotWaypoint const& following = _wsgPath->at(followingPoint);
        if (moving && !bot->IsWithinLOS(following.x, following.y, following.z))
            return false;
        _wsgNextPoint = followingPoint;
        _wsgProgressMs = 0;
    }
    else if (moving)
        return false;

    // These legacy tunnel points are buff spurs, not required corridor corners.
    constexpr uint32 speedBuffPoint = 7;
    if (_wsgNextPoint == speedBuffPoint && (_wsgPath == &vPath_WSG_HordeTunnel_to_HordeFlagRoom ||
                                            _wsgPath == &vPath_WSG_AllianceTunnel_to_AllianceFlagRoom))
    {
        BattlegroundWS* warsong = static_cast<BattlegroundWS*>(bot->GetBattleground());
        GameObject* speedBuff = warsong->GetBGObject(
            _wsgPath == &vPath_WSG_HordeTunnel_to_HordeFlagRoom ? BG_WS_OBJECT_SPEEDBUFF_2 : BG_WS_OBJECT_SPEEDBUFF_1);
        if (_wsgCarrying || warsong->GetFlagState(bot->GetTeamId()) != BG_WS_FLAG_STATE_ON_BASE || !speedBuff ||
            !speedBuff->isSpawned() || speedBuff->getLootState() != GO_READY)
            _wsgNextPoint = _wsgReverse ? _wsgNextPoint - 1 : _wsgNextPoint + 1;
    }

    uint32 movePoint = _wsgNextPoint;
    constexpr uint32 maxLookaheadPoints = 3;
    constexpr float lookaheadRadius = 45.0f;
    constexpr float minimumAlignmentSquared = 0.96f;
    bool tunnelBuffPath = _wsgPath == &vPath_WSG_HordeTunnel_to_HordeFlagRoom ||
                          _wsgPath == &vPath_WSG_AllianceTunnel_to_AllianceFlagRoom;
    bool jumpPath = std::find(vPaths_NoReverseAllowed.begin(), vPaths_NoReverseAllowed.end(), _wsgPath) !=
                    vPaths_NoReverseAllowed.end();
    float fromX = bot->GetPositionX();
    float fromY = bot->GetPositionY();
    float fromZ = bot->GetPositionZ();
    for (uint32 i = 0; !jumpPath && i < maxLookaheadPoints; ++i)
    {
        bool atEnd = _wsgReverse ? movePoint == 0 : movePoint + 1 == _wsgPath->size();
        if (atEnd || (tunnelBuffPath && movePoint == speedBuffPoint))
            break;
        uint32 following = _wsgReverse ? movePoint - 1 : movePoint + 1;
        if (tunnelBuffPath && following == speedBuffPoint)
            break;
        BattleBotWaypoint const& current = _wsgPath->at(movePoint);
        BattleBotWaypoint const& candidate = _wsgPath->at(following);
        float ax = current.x - fromX;
        float ay = current.y - fromY;
        float az = current.z - fromZ;
        float bx = candidate.x - current.x;
        float by = candidate.y - current.y;
        float bz = candidate.z - current.z;
        float dot = ax * bx + ay * by + az * bz;
        float lengthProduct = (ax * ax + ay * ay + az * az) * (bx * bx + by * by + bz * bz);
        // Coalesce only nearly straight, LOS-clear segments. Keep corners, buff
        // spurs and one-way jumps explicit instead of randomly cutting across them.
        if (dot <= 0.0f || dot * dot < minimumAlignmentSquared * lengthProduct ||
            IsUnsafeWsgCliffApproach(candidate.x, candidate.y, candidate.z) ||
            bot->GetDistance(candidate.x, candidate.y, candidate.z) > lookaheadRadius ||
            !bot->IsWithinLOS(candidate.x, candidate.y, candidate.z))
            break;
        fromX = current.x;
        fromY = current.y;
        fromZ = current.z;
        movePoint = following;
    }

    BattleBotWaypoint const& waypoint = _wsgPath->at(movePoint);
    if (IsUnsafeWsgCliffApproach(waypoint.x, waypoint.y, waypoint.z))
    {
        ClearWsgRoute();
        return false;
    }
    constexpr float routeResumeRadius = 90.0f;
    if (bot->GetDistance(waypoint.x, waypoint.y, waypoint.z) > routeResumeRadius)
    {
        ClearWsgRoute();
        return false;
    }

    if (moving && !bot->IsWithinLOS(waypoint.x, waypoint.y, waypoint.z))
        return false;

    bool moved = MoveTo(bot->GetMapId(), waypoint.x, waypoint.y, waypoint.z);
    if (moved)
    {
        if (_wsgNextPoint != movePoint)
        {
            _wsgProgressMs = 0;
            _wsgStalledSamples = 0;
        }
        _wsgNextPoint = movePoint;
    }
    if (moved && !_wsgCarrying)
    {
        BattleBotWaypoint const& approachEnd = _wsgReverse ? _wsgPath->front() : _wsgPath->back();
        Position const& enemyBase = bot->GetTeamId() == TEAM_ALLIANCE ? WS_FLAG_POS_HORDE : WS_FLAG_POS_ALLIANCE;
        constexpr float flagRoomRadius = 70.0f;
        if (enemyBase.GetExactDist(approachEnd.x, approachEnd.y, approachEnd.z) < flagRoomRadius)
        {
            _wsgApproachPath = _wsgPath;
            _wsgApproachReverse = _wsgReverse;
            _wsgApproachMs = getMSTime();
        }
    }
    return moved;
}

bool BGTactics::startNewPathBegin(std::vector<BattleBotPath*> const& vPaths)
{
    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return false;

    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bg->GetBgTypeID(true);

    if (bgType == BATTLEGROUND_IC)
        return false;

    PositionInfo pos = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
    if (!pos.isSet())
        return false;

    // Important for eye of the storm bg, so that bots stay near bg objective (see selectObjective for more Info)
    if (bot->GetDistance(pos.x, pos.y, pos.z) < 25.0f)
        return false;

    struct AvailablePath
    {
        AvailablePath(BattleBotPath* pPath_, bool reverse_) : pPath(pPath_), reverse(reverse_) {}

        BattleBotPath* pPath = nullptr;
        bool reverse = false;
    };

    std::vector<AvailablePath> availablePaths;
    for (auto const& pPath : vPaths)
    {
        // TODO remove sqrt
        BattleBotWaypoint* pStart = &((*pPath)[0]);
        if (sqrt(bot->GetDistance(pStart->x, pStart->y, pStart->z)) < INTERACTION_DISTANCE)
            availablePaths.emplace_back(AvailablePath(pPath, false));

        // Some paths are not allowed backwards.
        if (std::find(vPaths_NoReverseAllowed.begin(), vPaths_NoReverseAllowed.end(), pPath) !=
            vPaths_NoReverseAllowed.end())
            continue;

        // TODO remove sqrt
        BattleBotWaypoint* pEnd = &((*pPath)[(*pPath).size() - 1]);
        if (sqrt(bot->GetDistance(pEnd->x, pEnd->y, pEnd->z)) < INTERACTION_DISTANCE)
            availablePaths.emplace_back(AvailablePath(pPath, true));
    }

    if (availablePaths.empty())
        return false;

    uint32 randomPath = urand(0, availablePaths.size() - 1);
    AvailablePath const* chosenPath = &availablePaths[randomPath];

    BattleBotPath* currentPath = chosenPath->pPath;
    bool reverse = chosenPath->reverse;
    uint32 currentPoint = reverse ? currentPath->size() - 1 : 0;

    return moveToObjectiveWp(currentPath, currentPoint, reverse);
}

bool BGTactics::startNewPathFree(std::vector<BattleBotPath*> const& vPaths)
{
    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return false;

    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bg->GetBgTypeID(true);

    if (bgType == BATTLEGROUND_IC)
        return false;

    PositionInfo pos = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
    if (!pos.isSet())
        return false;

    // Important for eye of the storm bg, so that bots stay near bg objective (see selectObjective for more Info)
    if (bot->GetDistance(pos.x, pos.y, pos.z) < 25.0f)
        return false;

    BattleBotPath* pClosestPath = nullptr;
    uint32 closestPoint = 0;
    float closestDistance = FLT_MAX;

    for (auto const& pPath : vPaths)
    {
        for (uint32 i = 0; i < pPath->size(); i++)
        {
            BattleBotWaypoint& waypoint = ((*pPath)[i]);
            // TODO remove sqrt
            float const distanceToPoint = sqrt(bot->GetDistance(waypoint.x, waypoint.y, waypoint.z));
            if (distanceToPoint < closestDistance)
            {
                pClosestPath = pPath;
                closestPoint = i;
                closestDistance = distanceToPoint;
            }
        }
    }

    if (!pClosestPath)
        return false;

    BattleBotPath* currentPath = pClosestPath;
    bool reverse = false;
    uint32 currentPoint = closestPoint - 1;

    return moveToObjectiveWp(currentPath, currentPoint, reverse);
}

/**
 * @brief Handles flag/base capturing gameplay in battlegrounds
 *
 * This function manages the logic for capturing flags and bases in various battlegrounds.
 * It handles:
 * - Enemy detection and combat near objectives
 * - Coordination with friendly players who are capturing
 * - Different capture mechanics for each battleground type
 * - Proper positioning and movement
 *
 * @param vPaths Vector of possible paths the bot can take
 * @param vFlagIds Vector of flag/base GameObjects that can be captured
 * @return true if handling a flag/base action, false otherwise
 */
bool BGTactics::atFlag(std::vector<BattleBotPath*> const& vPaths, std::vector<uint32> const& vFlagIds)
{
    // Basic sanity checks
    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return false;

    // Get the actual BG type (in case of random BG)
    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bg->GetBgTypeID(true);

    // Initialize vectors for nearby objects and players
    GuidVector closeObjects;
    GuidVector closePlayers;
    float flagRange = 0.0f;

    // Eye of the Storm helpers used later when handling capture positioning
    BattlegroundEY* eyeBg = nullptr;
    GameObject* eyCenterFlag = nullptr;
    if (bgType == BATTLEGROUND_EY)
    {
        eyeBg = static_cast<BattlegroundEY*>(bg);
        if (eyeBg)
            eyCenterFlag = eyeBg->GetBGObject(BG_EY_OBJECT_FLAG_NETHERSTORM);
    }

    bool defendingBasin = false;
    // Set up appropriate search ranges and object lists based on BG type
    switch (bgType)
    {
        case BATTLEGROUND_AB:
        {
            BattlegroundAB* basin = bg->ToBattlegroundAB();
            if (!basin || bg->GetBgMap() != bot->GetMap() || bg->GetStatus() != STATUS_IN_PROGRESS)
                return false;

            // A banner changes GUID on assault. The nearby object cache can still contain the old banner.
            for (uint32 i = 0; i < BG_AB_DYNAMIC_NODES_COUNT; ++i)
            {
                if (bot->GetExactDist(BasinBanner(i)) > 12.0f || HoldingBasinBanner(basin, i, bot->GetTeamId()))
                    continue;

                GameObject* banner =
                    basin->GetBGObject(i * BG_AB_OBJECTS_PER_NODE + basin->GetCapturePointInfo(i)._state);
                if (banner && banner->isSpawned() && banner->InSamePhase(bot))
                {
                    closeObjects.push_back(banner->GetGUID());
                    auto const& node = basin->GetCapturePointInfo(i);
                    defendingBasin = node._captured && node._ownerTeamId == TEAM_NEUTRAL;
                }
            }
            if (!closeObjects.empty())
                closePlayers = *context->GetValue<GuidVector>("closest friendly players");
            flagRange = INTERACTION_DISTANCE;
            break;
        }
        case BATTLEGROUND_AV:
        case BATTLEGROUND_IC:
        {
            // For territory control BGs, use standard interaction range
            closeObjects = *context->GetValue<GuidVector>("closest game objects");
            closePlayers = *context->GetValue<GuidVector>("closest friendly players");
            flagRange = INTERACTION_DISTANCE;
            break;
        }
        case BATTLEGROUND_WS:
        case BATTLEGROUND_EY:
        {
            // For flag carrying BGs, use wider range and ignore LOS
            closeObjects = *context->GetValue<GuidVector>("nearest game objects no los");
            closePlayers = *context->GetValue<GuidVector>("closest friendly players");
            flagRange = 25.0f;
            break;
        }
        default:
            break;
    }

    if (closeObjects.empty())
        return false;

    auto keepStationaryWhileCapturing = [&](CurrentSpellTypes spellType)
    {
        Spell* currentSpell = bot->GetCurrentSpell(spellType);
        if (!currentSpell || !currentSpell->m_spellInfo || currentSpell->m_spellInfo->Id != SPELL_CAPTURE_BANNER)
            return false;

        // If the capture target is no longer available (another bot already captured it), stop channeling
        GameObject* targetFlag = currentSpell->m_targets.GetGOTarget();
        if (!targetFlag || !targetFlag->isSpawned() || targetFlag->GetGoState() != GO_STATE_READY)
        {
            bot->CastStop();
            resetObjective();
            return false;
        }

        if (bot->IsMounted())
        {
            bot->RemoveAurasByType(SPELL_AURA_MOUNTED);
        }

        if (bot->IsInDisallowedMountForm())
        {
            bot->RemoveAurasByType(SPELL_AURA_MOD_SHAPESHIFT);
        }

        if (bot->isMoving())
        {
            bot->StopMoving();
        }

        return true;
    };

    // If we are already channeling the capture spell, keep the bot stationary and dismounted
    if (keepStationaryWhileCapturing(CURRENT_CHANNELED_SPELL) || keepStationaryWhileCapturing(CURRENT_GENERIC_SPELL))
        return true;

    // First identify which flag/base we're trying to interact with
    GameObject* targetFlag = nullptr;
    for (ObjectGuid const guid : closeObjects)
    {
        GameObject* go = botAI->GetGameObject(guid);
        if (!go)
        {
            continue;
        }

        bool const isEyCenterFlag = eyeBg && eyCenterFlag && eyCenterFlag->GetGUID() == go->GetGUID();

        // Check if this object is a valid capture target
        std::vector<uint32>::const_iterator f = std::find(vFlagIds.begin(), vFlagIds.end(), go->GetEntry());
        if (f == vFlagIds.end() && !isEyCenterFlag)
        {
            continue;
        }

        // Verify the object is active and ready
        if (!go->isSpawned() || go->GetGoState() != GO_STATE_READY)
        {
            continue;
        }

        // Check if we're in range (using double range for enemy detection)
        float const dist = bot->GetDistance(go);
        if (flagRange && dist > flagRange * 2.0f)
        {
            continue;
        }

        targetFlag = go;
        break;
    }

    // If we found a valid flag/base to interact with
    if (bgType != BATTLEGROUND_WS && bgType != BATTLEGROUND_AV)
    {
        if (targetFlag)
        {
            // Check for enemy players near the flag using bot's targeting system
            Unit* enemyPlayer = AI_VALUE(Unit*, "enemy player target");
            if (enemyPlayer && enemyPlayer->IsAlive())
            {
                // If enemy is near the flag, engage them before attempting capture
                float enemyDist = enemyPlayer->GetDistance(targetFlag);
                // A free defender can reclaim the banner while a nearby ally occupies the attacker.
                bool const covered = defendingBasin && !bot->IsInCombat() && !bot->GetVictim() &&
                                     enemyPlayer->GetVictim() && enemyPlayer->GetVictim() != bot &&
                                     bot->IsFriendlyTo(enemyPlayer->GetVictim()) &&
                                     enemyPlayer->GetVictim()->IsWithinDistInMap(targetFlag, 15.0f);
                if (!covered && enemyDist < flagRange * 2.0f)
                {
                    // Set enemy as current target and let combat AI handle it
                    context->GetValue<Unit*>("current target")->Set(enemyPlayer);
                    return false;
                }
            }
        }
    }

    // Check if friendly players are already capturing
    if (!closePlayers.empty() && bgType != BATTLEGROUND_EY)
    {
        // Track number of friendly players capturing and the closest one
        uint32 numCapturing = 0;
        Unit* capturingPlayer = nullptr;
        for (auto& guid : closePlayers)
        {
            if (Unit* pFriend = botAI->GetUnit(guid))
            {
                // Check if they're casting or channeling the capture spell
                Spell* spell = pFriend->GetCurrentSpell(CURRENT_GENERIC_SPELL);
                if (!spell)
                {
                    spell = pFriend->GetCurrentSpell(CURRENT_CHANNELED_SPELL);
                }

                if (spell && spell->m_spellInfo && spell->m_spellInfo->Id == SPELL_CAPTURE_BANNER)
                {
                    numCapturing++;
                    capturingPlayer = pFriend;
                }
            }
        }

        // If friendlies are capturing, stay to defend but don't capture
        if (numCapturing > 0 && capturingPlayer && bot->GetGUID() != capturingPlayer->GetGUID())
        {
            // Cover the cast until the banner changes or the caster is interrupted. Let combat actions run.
            if (bgType == BATTLEGROUND_AB || bgType == BATTLEGROUND_AV)
                return getName() == "move to objective" && targetFlag && !bot->IsInCombat();

            // Move away if too close to avoid crowding
            if (bot->GetDistance2d(capturingPlayer) < 3.0f)
            {
                float angle = bot->GetAngle(capturingPlayer);
                float x = bot->GetPositionX() + 5.0f * cos(angle);
                float y = bot->GetPositionY() + 5.0f * sin(angle);
                MoveTo(bot->GetMapId(), x, y, bot->GetPositionZ());
            }

            // Reset objective and take new path for defending
            resetObjective();
            if (!startNewPathBegin(vPaths))
                moveToObjective(true);
            return true;
        }
    }

    // Area is clear of enemies and no friendlies are capturing
    // Proceed with capture mechanics
    for (ObjectGuid const guid : closeObjects)
    {
        GameObject* go = botAI->GetGameObject(guid);
        if (!go)
            continue;

        bool const isEyCenterFlag = eyeBg && eyCenterFlag && eyCenterFlag->GetGUID() == go->GetGUID();

        // Validate this is a capture target
        std::vector<uint32>::const_iterator f = std::find(vFlagIds.begin(), vFlagIds.end(), go->GetEntry());
        if (f == vFlagIds.end() && !isEyCenterFlag)
            continue;

        // Check object is active
        if (!go->isSpawned() || go->GetGoState() != GO_STATE_READY)
            continue;

        bool const eligible = bot->CanUseBattlegroundObject(go);
        float const dist = bot->GetDistance(go);
        if (bgType == BATTLEGROUND_AB)
        {
            float const range = std::min(flagRange, go->GetInteractionDistance());
            // The pole can occlude the ray to its origin. Leave the spell line of sight check to the core.
            if (!bot->isMoving() && !bot->IsInCombat() && !bot->IsNonMeleeSpellCast(false))
                LOG_DEBUG("playerbots", "Basin {}: {} banner {} distance {:.1f} range {:.1f} eligible {} motion {}",
                          bg->GetInstanceID(), bot->GetName(), go->GetEntry(), dist, range, eligible,
                          uint32(bot->GetMotionMaster()->GetCurrentMovementGeneratorType()));
            if (!eligible || bot->IsNonMeleeSpellCast(false))
                return false;

            // Spell::CheckRange tests the oriented display bounds using the capture spell radius.
            if (dist > range || !go->IsAtInteractDistance(bot, sSpellMgr->GetSpellInfo(SPELL_CAPTURE_BANNER)))
            {
                if (bot->IsInCombat() || bot->GetVictim() || botAI->HasGameClientMaster())
                    return false;
                // Finish the short approach even if the route already considers the objective reached.
                return MoveNear(go, 1.5f, MovementPriority::MOVEMENT_COMBAT) || bot->isMoving();
            }
        }
        if (!eligible && bgType != BATTLEGROUND_WS)
            continue;

        if (flagRange && dist > flagRange)
            continue;

        // Special handling for WSG and EY base flags
        bool isWsBaseFlag = bgType == BATTLEGROUND_WS && go->GetEntry() == vFlagsWS[bot->GetTeamId()];
        bool isEyBaseFlag = bgType == BATTLEGROUND_EY && go->GetEntry() == vFlagsEY[0];

        // Ensure bots are inside the Eye of the Storm capture circle before casting
        if (bgType == BATTLEGROUND_EY)
        {
            GameObject* captureFlag = (isEyBaseFlag && eyCenterFlag) ? eyCenterFlag : go;
            float const requiredRange = 2.5f;
            if (!bot->IsWithinDistInMap(captureFlag, requiredRange))
            {
                // Stay mounted while relocating to avoid mount/dismount loops
                return MoveTo(bot->GetMapId(), captureFlag->GetPositionX(), captureFlag->GetPositionY(),
                              captureFlag->GetPositionZ());
            }

            // Once inside the circle, dismount and stop before starting the channel
            if (bot->IsMounted())
            {
                bot->RemoveAurasByType(SPELL_AURA_MOUNTED);
            }

            if (bot->IsInDisallowedMountForm())
            {
                bot->RemoveAurasByType(SPELL_AURA_MOD_SHAPESHIFT);
            }

            if (bot->isMoving())
            {
                bot->StopMoving();
            }
        }

        // Don't capture own flag in WSG unless carrying enemy flag
        if (isWsBaseFlag && bgType == BATTLEGROUND_WS &&
            !(bot->HasAura(BG_WS_SPELL_WARSONG_FLAG) || bot->HasAura(BG_WS_SPELL_SILVERWING_FLAG)))
            continue;

        // Handle capture mechanics based on BG type
        switch (bgType)
        {
            case BATTLEGROUND_AV:
            case BATTLEGROUND_AB:
            case BATTLEGROUND_IC:
            {
                // Prevent capturing from inside flag pole
                if (dist == 0.0f)
                {
                    float const moveDist = bot->GetObjectSize() + go->GetObjectSize() + 0.1f;
                    return MoveTo(bot->GetMapId(), go->GetPositionX() + (urand(0, 1) ? -moveDist : moveDist),
                                  go->GetPositionY() + (urand(0, 1) ? -moveDist : moveDist), go->GetPositionZ());
                }

                // Dismount before capturing
                if (bot->IsMounted())
                    bot->RemoveAurasByType(SPELL_AURA_MOUNTED);

                if (bot->IsInDisallowedMountForm())
                    bot->RemoveAurasByType(SPELL_AURA_MOD_SHAPESHIFT);

                if (bgType == BATTLEGROUND_AB && bot->isMoving())
                    bot->StopMoving();

                // Cast the capture spell
                SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(SPELL_CAPTURE_BANNER);
                if (!spellInfo)
                    return false;

                Spell* spell = new Spell(bot, spellInfo, TRIGGERED_NONE);
                spell->m_targets.SetGOTarget(go);
                SpellCastResult const result = spell->prepare(&spell->m_targets);
                if (bgType == BATTLEGROUND_AB)
                {
                    LOG_DEBUG("playerbots", "Basin {}: {} banner {} cast result {}", bg->GetInstanceID(),
                              bot->GetName(), go->GetEntry(), uint32(result));
                    if (result != SPELL_CAST_OK)
                        return false;
                }

                botAI->WaitForSpellCast(spell);

                resetObjective();
                return true;
            }
            case BATTLEGROUND_WS:
            {
                if (dist < INTERACTION_DISTANCE)
                {
                    // Handle flag capture at base
                    if (isWsBaseFlag)
                    {
                        if (bot->GetTeamId() == TEAM_HORDE)
                        {
                            WorldPacket data(CMSG_AREATRIGGER);
                            data << uint32(BG_WS_TRIGGER_HORDE_FLAG_SPAWN);
                            bot->GetSession()->HandleAreaTriggerOpcode(data);
                        }
                        else
                        {
                            WorldPacket data(CMSG_AREATRIGGER);
                            data << uint32(BG_WS_TRIGGER_ALLIANCE_FLAG_SPAWN);
                            bot->GetSession()->HandleAreaTriggerOpcode(data);
                        }
                        return true;
                    }

                    // Dismount before picking up flag
                    if (bot->IsMounted())
                        bot->RemoveAurasByType(SPELL_AURA_MOUNTED);

                    if (bot->IsInDisallowedMountForm())
                        bot->RemoveAurasByType(SPELL_AURA_MOD_SHAPESHIFT);

                    // Pick up the flag
                    WorldPacket data(CMSG_GAMEOBJ_USE);
                    data << go->GetGUID();
                    bot->GetSession()->HandleGameObjectUseOpcode(data);

                    resetObjective();
                    return true;
                }
                else
                {
                    // Move to flag if not in range
                    return MoveTo(bot->GetMapId(), go->GetPositionX(), go->GetPositionY(), go->GetPositionZ());
                }
            }
            case BATTLEGROUND_EY:
            {  // Handle Netherstorm flag capture requiring a channel
                if (dist < INTERACTION_DISTANCE)
                {
                    // Dismount before interacting
                    if (bot->IsMounted())
                    {
                        bot->RemoveAurasByType(SPELL_AURA_MOUNTED);
                    }

                    if (bot->IsInDisallowedMountForm())
                    {
                        bot->RemoveAurasByType(SPELL_AURA_MOD_SHAPESHIFT);
                    }

                    // Handle center flag differently (requires spell cast)
                    if (isEyCenterFlag)
                    {
                        for (uint8 type = CURRENT_MELEE_SPELL; type <= CURRENT_CHANNELED_SPELL; ++type)
                        {
                            if (Spell* currentSpell = bot->GetCurrentSpell(static_cast<CurrentSpellTypes>(type)))
                            {
                                // m_spellInfo may be null in some states: protect access
                                if (currentSpell->m_spellInfo && currentSpell->m_spellInfo->Id == SPELL_CAPTURE_BANNER)
                                {
                                    bot->StopMoving();
                                    botAI->SetNextCheckDelay(500);
                                    return true;
                                }
                            }
                        }

                        SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(SPELL_CAPTURE_BANNER);
                        if (!spellInfo)
                            return false;

                        Spell* spell = new Spell(bot, spellInfo, TRIGGERED_NONE);
                        spell->m_targets.SetGOTarget(go);

                        bot->StopMoving();
                        spell->prepare(&spell->m_targets);

                        botAI->WaitForSpellCast(spell);
                        resetObjective();
                        return true;
                    }

                    // Pick up dropped flag
                    WorldPacket data(CMSG_GAMEOBJ_USE);
                    data << go->GetGUID();
                    bot->GetSession()->HandleGameObjectUseOpcode(data);

                    resetObjective();
                    return true;
                }
                else
                {
                    // Move to flag if not in range
                    return MoveTo(bot->GetMapId(), go->GetPositionX(), go->GetPositionY(), go->GetPositionZ());
                }
            }
            default:
                break;
        }
    }

    return false;
}

bool BGTactics::flagTaken()
{
    BattlegroundWS* bg = (BattlegroundWS*)bot->GetBattleground();
    if (!bg)
        return false;

    return !bg->GetFlagPickerGUID(bg->GetOtherTeamId(bot->GetTeamId())).IsEmpty();
}

bool BGTactics::teamFlagTaken()
{
    BattlegroundWS* bg = (BattlegroundWS*)bot->GetBattleground();
    if (!bg)
        return false;

    return !bg->GetFlagPickerGUID(bot->GetTeamId()).IsEmpty();
}

bool BGTactics::ClearObsoleteWsgFollow()
{
    Battleground* bg = bot->GetBattleground();
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS || bot->IsNonMeleeSpellCast(false))
        return false;
    Value<ObjectGuid>* ownership = context->GetValue<ObjectGuid>("wsg follow carrier");
    ObjectGuid guid = ownership->Get();
    if (guid.IsEmpty())
        return false;
    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() != FOLLOW_MOTION_TYPE)
    {
        ownership->Set(ObjectGuid::Empty);
        return false;
    }
    auto* follow = static_cast<FollowMovementGenerator<Player>*>(bot->GetMotionMaster()->top());
    Unit* carrier = follow->GetTarget();
    if (!carrier || carrier->GetGUID() != guid)
    {
        ownership->Set(ObjectGuid::Empty);
        return false;
    }
    WsgTeamAssignment assignment = context->GetValue<WsgTeamAssignment>("wsg team assignment")->Get();
    bool stillCarrier = IsValidWsgCarrier(bot, carrier, true);
    bool stillSupport = assignment.Valid && assignment.Escort;
    if (stillCarrier && stillSupport)
        return false;
    bot->StopMoving();
    bot->GetMotionMaster()->Clear();
    ownership->Set(ObjectGuid::Empty);
    ClearWsgRoute();
    return true;
}

bool BGTactics::protectFC()
{
    if (bot->IsNonMeleeSpellCast(false))
        return false;

    Battleground* bg = bot->GetBattleground();
    if (!bg || bg->GetStatus() != STATUS_IN_PROGRESS || bg->GetBgTypeID(true) != BATTLEGROUND_WS)
        return false;

    Unit* teamFC = AI_VALUE(Unit*, "team flag carrier");
    if (teamFC == bot || !IsValidWsgCarrier(bot, teamFC, true) ||
        bot->GetExactDist2d(teamFC) >= sPlayerbotAIConfig.SightDistance)
        return false;

    WsgTeamAssignment assignment = context->GetValue<WsgTeamAssignment>("wsg team assignment")->Get();
    if (!assignment.Valid)
        return false;
    bool escort = assignment.Escort;
    if (!escort)
        return false;

    LastMovement const& lastMove = AI_VALUE(LastMovement&, "last movement");
    if (IsWaitingForLastMove(MovementPriority::MOVEMENT_NORMAL) ||
        (bot->isMoving() && lastMove.priority > MovementPriority::MOVEMENT_NORMAL) ||
        IsUnsafeWsgCliffApproach(teamFC->GetPositionX(), teamFC->GetPositionY(), teamFC->GetPositionZ()))
        return false;

    constexpr float escortLeash = 8.0f;
    constexpr float escortSpacing = 5.0f;
    Unit* target = AI_VALUE(Unit*, "current target");
    if ((!bot->IsInCombat() || !IsWsgEscortTargetAllowed(botAI, target)) && IsMovingAllowed(teamFC))
    {
        // The follow action runs before the long route. Close a gap at riding speed when
        // trailing a runner in open midfield, without delaying a guard already ahead.
        float const direction = bot->GetTeamId() == TEAM_ALLIANCE ? 1.0f : -1.0f;
        if (!botAI->HasGameClientMaster() && !bot->IsMounted() && !bot->IsInCombat() && !bot->GetVictim() &&
            teamFC->GetPositionX() >= 1100.0f && teamFC->GetPositionX() <= 1350.0f &&
            direction * (teamFC->GetPositionX() - bot->GetPositionX()) > 30.0f && bot->IsOutdoors() &&
            botAI->DoSpecificAction("check mount state", Event(), true))
            return true;

        if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE)
        {
            auto* follow = static_cast<FollowMovementGenerator<Player>*>(bot->GetMotionMaster()->top());
            Unit* followed = follow->GetTarget();
            if (followed && followed->GetGUID() == teamFC->GetGUID())
                return false;
        }
        if (!bot->IsWithinDistInMap(teamFC, escortLeash))
        {
            // Continuous target-relative motion tracks the moving carrier without
            // repeated point stops; stable offsets avoid a randomized follow pile.
            constexpr float firstEscortAngle = 2.1f;
            constexpr float secondEscortAngle = 4.2f;
            float angle = assignment.EscortIndex == 0   ? firstEscortAngle
                          : assignment.EscortIndex == 1 ? secondEscortAngle
                                                        : 3.14f;
            bool moved = Follow(teamFC, escortSpacing, angle);
            if (moved && bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE)
                context->GetValue<ObjectGuid>("wsg follow carrier")->Set(teamFC->GetGUID());
            return moved;
        }
    }

    return false;
}

bool BGTactics::useBuff()
{
    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return false;

    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bg->GetBgTypeID(true);

    GuidVector closeObjects = AI_VALUE(GuidVector, "nearest game objects no los");
    if (closeObjects.empty())
        return false;

    bool needRegen = bot->GetHealthPct() < sPlayerbotAIConfig.MediumHealth ||
                     (AI_VALUE2(bool, "has mana", "self target") &&
                      AI_VALUE2(uint8, "mana", "self target") < sPlayerbotAIConfig.MediumMana);
    bool needSpeed = (bgType != BATTLEGROUND_WS || bot->HasAura(BG_WS_SPELL_WARSONG_FLAG) ||
                      bot->HasAura(BG_WS_SPELL_SILVERWING_FLAG) || bot->HasAura(BG_EY_NETHERSTORM_FLAG_SPELL)) ||
                     !(teamFlagTaken() || flagTaken());
    bool foundBuff = false;

    for (ObjectGuid const guid : closeObjects)
    {
        GameObject* go = botAI->GetGameObject(guid);
        if (!go)
            continue;

        if (!go->isSpawned())
            continue;
        if (bgType == BATTLEGROUND_WS && go->getLootState() != GO_READY)
            continue;

        // use speed buff only if close
        if (ServerFacade::instance().IsDistanceGreaterThan(ServerFacade::instance().GetDistance2d(bot, go),
                                                 go->GetEntry() == Buff_Entries[0] ? 20.0f : 50.0f))
            continue;

        if (needSpeed && go->GetEntry() == Buff_Entries[0])
            foundBuff = true;

        if (needRegen && go->GetEntry() == Buff_Entries[1])
            foundBuff = true;

        // do not move to Berserk buff if bot is healer or has flag
        if (!(bot->HasAura(BG_WS_SPELL_WARSONG_FLAG) || bot->HasAura(BG_WS_SPELL_SILVERWING_FLAG) ||
              bot->HasAura(BG_EY_NETHERSTORM_FLAG_SPELL)) &&
            !PlayerbotAI::IsHeal(bot) && go->GetEntry() == Buff_Entries[2])
            foundBuff = true;

        if (foundBuff)
        {
            // std::ostringstream out;
            // out << "Moving to buff...";
            // bot->Say(out.str(), LANG_UNIVERSAL);
            return MoveTo(go->GetMapId(), go->GetPositionX(), go->GetPositionY(), go->GetPositionZ());
        }
    }

    return false;
}

// check Isle of Conquest Keep position
bool BGTactics::IsLockedInsideKeep()
{
    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return false;

    BattlegroundTypeId bgType = bg->GetBgTypeID();
    if (bgType == BATTLEGROUND_RB)
        bgType = bg->GetBgTypeID(true);

    if (bgType != BATTLEGROUND_IC)
        return false;

    bool isInside = false;
    if (bot->GetTeamId() == TEAM_ALLIANCE && bot->GetPositionX() < 410.0f && bot->GetPositionY() > -900.0f &&
        bot->GetPositionY() < -765.0f)
        isInside = true;
    if (bot->GetTeamId() == TEAM_HORDE && bot->GetPositionX() > 1153.0f && bot->GetPositionY() > -849.0f &&
        bot->GetPositionY() < -679.0f)
        isInside = true;

    if (!isInside)
        return false;

    GuidVector closeObjects;
    closeObjects = *context->GetValue<GuidVector>("nearest game objects no los");
    if (closeObjects.empty())
        return moveToStart(true);

    GameObject* closestPortal = nullptr;
    float closestDistance = 100.0f;
    bool gateLock = false;

    // check inner gates status
    // ALLIANCE
    if (bot->GetTeamId() == TEAM_ALLIANCE)
    {
        if (GameObject* go = bg->GetBGObject(BG_IC_GO_DOODAD_PORTCULLISACTIVE02))
        {
            if (go->isSpawned())
            {
                gateLock = go->getLootState() != GO_ACTIVATED;
            }
            else
            {
                gateLock = false;
            }
        }
    }
    // HORDE
    if (bot->GetTeamId() == TEAM_HORDE)
    {
        if (GameObject* go = bg->GetBGObject(BG_IC_GO_HORDE_KEEP_PORTCULLIS))
        {
            if (go->isSpawned())
            {
                gateLock = go->getLootState() != GO_ACTIVATED;
            }
            else
            {
                gateLock = false;
            }
        }
    }

    for (ObjectGuid const& guid : closeObjects)
    {
        GameObject* go = botAI->GetGameObject(guid);
        if (!go)
            continue;

        // ALLIANCE
        // get closest portal
        if (bot->GetTeamId() == TEAM_ALLIANCE && go->GetEntry() == GO_TELEPORTER_4)
        {
            float tempDist = ServerFacade::instance().GetDistance2d(bot, go->GetPositionX(), go->GetPositionY());

            if (ServerFacade::instance().IsDistanceLessThan(tempDist, closestDistance))
            {
                closestDistance = tempDist;
                closestPortal = go;
            }
        }

        // HORDE
        // get closest portal
        if (bot->GetTeamId() == TEAM_HORDE && go->GetEntry() == GO_TELEPORTER_2)
        {
            float tempDist = ServerFacade::instance().GetDistance2d(bot, go->GetPositionX(), go->GetPositionY());

            if (ServerFacade::instance().IsDistanceLessThan(tempDist, closestDistance))
            {
                closestDistance = tempDist;
                closestPortal = go;
            }
        }
    }

    // portal not found, move closer
    if (gateLock && !closestPortal)
        return moveToStart(true);

    // portal not found, move closer
    if (!gateLock && !closestPortal)
        return moveToStart(true);

    // nothing found, allow move through
    if (!gateLock || !closestPortal)
        return false;

    // portal found
    if (closestPortal)
    {
        // if close
        if (bot->IsWithinDistInMap(closestPortal, INTERACTION_DISTANCE))
        {
            WorldPacket data(CMSG_GAMEOBJ_USE);
            data << closestPortal->GetGUID();
            bot->GetSession()->HandleGameObjectUseOpcode(data);
            return true;
        }
        else
        {
            return MoveTo(bot->GetMapId(), closestPortal->GetPositionX(), closestPortal->GetPositionY(),
                          closestPortal->GetPositionZ());
        }
    }

    return moveToStart(true);

    return false;
}

bool ArenaTactics::Execute(Event /*event*/)
{
    if (!bot->InBattleground())
    {
        bool IsRandomBot = sRandomPlayerbotMgr.IsRandomBot(bot->GetGUID().GetCounter());
        botAI->ChangeStrategy("-arena", BOT_STATE_COMBAT);
        botAI->ChangeStrategy("-arena", BOT_STATE_NON_COMBAT);
        botAI->ResetStrategies(!IsRandomBot);
        return false;
    }

    Battleground* bg = bot->GetBattleground();
    if (!bg)
        return false;

    if (bg->GetStatus() == STATUS_WAIT_LEAVE)
        return BGStatusAction::LeaveBG(botAI);

    if (bg->GetStatus() != STATUS_IN_PROGRESS)
        return false;

    if (bot->isDead())
        return false;

    if (bot->isMoving())
        return false;

    // startup phase
    if (bg->GetStartDelayTime() > 0)
        return false;

    if (botAI->HasStrategy("collision", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("-collision", BOT_STATE_NON_COMBAT);

    if (botAI->HasStrategy("buff", BOT_STATE_NON_COMBAT))
        botAI->ChangeStrategy("-buff", BOT_STATE_NON_COMBAT);

    Unit* target = bot->GetVictim();
    if (target)
    {
        bool losBlocked = !bot->IsWithinLOSInMap(target) || fabs(bot->GetPositionZ() - target->GetPositionZ()) > 5.0f;

        if (losBlocked)
        {
            PathGenerator path(bot);
            path.CalculatePath(target->GetPositionX(), target->GetPositionY(), target->GetPositionZ(), false);

            if (path.GetPathType() != PATHFIND_NOPATH)
            {
                bot->CastStop();

                float x, y, z;
                target->GetPosition(x, y, z);
                botAI->TellMasterNoFacing("Repositioning to exit the LoS target!");
                return MoveTo(target->GetMapId(), x + frand(-1, +1), y + frand(-1, +1), z, false, true);
            }
        }
    }

    if (!bot->IsInCombat())
        return moveToCenter(bg);

    return true;
}

bool ArenaTactics::moveToCenter(Battleground* bg)
{
    // Sanity check
    if (!bg)
    {
        return true;
    }
    uint32 Preference = 6;

    switch (bot->getClass())
    {
        case CLASS_PRIEST:
        case CLASS_SHAMAN:
        case CLASS_DRUID:
            Preference = 3;
            break;
        case CLASS_WARRIOR:
        case CLASS_PALADIN:
        case CLASS_ROGUE:
        case CLASS_DEATH_KNIGHT:
            Preference = 6;
            break;
        case CLASS_HUNTER:
        case CLASS_MAGE:
        case CLASS_WARLOCK:
            Preference = 9;
            break;
    }

    switch (bg->GetBgTypeID())
    {
        case BATTLEGROUND_BE:
            if (bg->GetTeamStartPosition(bot->GetBgTeamId())->GetPositionY() < 240)
            {
                if (Preference == 3)
                    MoveTo(bg->GetMapId(), 6226.65f + frand(-1, +1), 264.36f + frand(-1, +1), 1.31f, false, true);
                else if (Preference == 6)
                    MoveTo(bg->GetMapId(), 6239.89f + frand(-1, +1), 261.11f + frand(-1, +1), 0.89f, false, true);
                else
                    MoveTo(bg->GetMapId(), 6235.60f + frand(-1, +1), 258.27f + frand(-1, +1), 0.89f, false, true);
            }
            else
            {
                if (Preference == 3)
                    MoveTo(bg->GetMapId(), 6265.72f + frand(-1, +1), 271.92f + frand(-1, +1), 3.65f, false, true);
                else if (Preference == 6)
                    MoveTo(bg->GetMapId(), 6239.89f + frand(-1, +1), 261.11f + frand(-1, +1), 0.89f, false, true);
                else
                    MoveTo(bg->GetMapId(), 6250.50f + frand(-1, +1), 266.66f + frand(-1, +1), 2.63f, false, true);
            }
            break;
        case BATTLEGROUND_RL:
            if (bg->GetTeamStartPosition(bot->GetBgTeamId())->GetPositionY() < 1600)
            {
                if (Preference == 3)
                    MoveTo(bg->GetMapId(), 1262.14f + frand(-1, +1), 1657.63f + frand(-1, +1), 33.76f, false, true);
                else if (Preference == 6)
                    MoveTo(bg->GetMapId(), 1266.85f + frand(-1, +1), 1663.52f + frand(-1, +1), 34.04f, false, true);
                else
                    MoveTo(bg->GetMapId(), 1274.07f + frand(-1, +1), 1656.36f + frand(-1, +1), 34.58f, false, true);
            }
            else
            {
                if (Preference == 3)
                    MoveTo(bg->GetMapId(), 1261.93f + frand(-1, +1), 1669.27f + frand(-1, +1), 34.25f, false, true);
                else if (Preference == 6)
                    MoveTo(bg->GetMapId(), 1266.85f + frand(-1, +1), 1663.52f + frand(-1, +1), 34.04f, false, true);
                else
                    MoveTo(bg->GetMapId(), 1266.37f + frand(-1, +1), 1672.40f + frand(-1, +1), 34.21f, false, true);
            }
            break;
        case BATTLEGROUND_NA:
            if (bg->GetTeamStartPosition(bot->GetBgTeamId())->GetPositionY() < 2870)
            {
                if (Preference == 3)
                    MoveTo(bg->GetMapId(), 4068.85f + frand(-1, +1), 2911.98f + frand(-1, +1), 12.99f, false, true);
                else if (Preference == 6)
                    MoveTo(bg->GetMapId(), 4056.99f + frand(-1, +1), 2919.75f + frand(-1, +1), 13.51f, false, true);
                else
                    MoveTo(bg->GetMapId(), 4056.27f + frand(-1, +1), 2905.33f + frand(-1, +1), 12.90f, false, true);
            }
            else
            {
                if (Preference == 3)
                    MoveTo(bg->GetMapId(), 4043.66f + frand(-1, +1), 2927.93f + frand(-1, +1), 13.17f, false, true);
                else if (Preference == 6)
                    MoveTo(bg->GetMapId(), 4056.99f + frand(-1, +1), 2919.75f + frand(-1, +1), 13.51f, false, true);
                else
                    MoveTo(bg->GetMapId(), 4054.80f + frand(-1, +1), 2934.28f + frand(-1, +1), 13.72f, false, true);
            }
            break;
        case BATTLEGROUND_DS:
            if (!MoveTo(bg->GetMapId(), 1291.58f + frand(-5, +5), 790.87f + frand(-5, +5), 7.8f, false, true))
            {
                // they like to hang around at the tip of the pipes doing nothing, so we just teleport them down
                if (bot->GetDistance(1333.07f, 817.18f, 13.35f) < 4)
                {
                    bot->RemoveAurasWithInterruptFlags(AURA_INTERRUPT_FLAG_TELEPORTED | AURA_INTERRUPT_FLAG_CHANGE_MAP);
                    bot->TeleportTo(bg->GetMapId(), 1330.96f, 816.75f, 3.2f, bot->GetOrientation());
                }
                if (bot->GetDistance(1250.13f, 764.79f, 13.34f) < 4)
                {
                    bot->RemoveAurasWithInterruptFlags(AURA_INTERRUPT_FLAG_TELEPORTED | AURA_INTERRUPT_FLAG_CHANGE_MAP);
                    bot->TeleportTo(bg->GetMapId(), 1252.19f, 765.41f, 3.2f, bot->GetOrientation());
                }
            }
            break;
        case BATTLEGROUND_RV:
            MoveTo(bg->GetMapId(), 764.65f + frand(-2, +2), -283.85f + frand(-2, +2), 28.28f, false, true);
            break;
        default:
            break;
    }

    return true;
}
