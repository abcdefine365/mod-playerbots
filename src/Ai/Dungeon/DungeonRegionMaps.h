/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_REGION_MAPS_H
#define PLAYERBOTS_DUNGEON_REGION_MAPS_H

#include "DungeonRegions.h"

namespace DungeonGuide::Regions
{
// The guide still owns the encounter stops. These crossings only shape the walk between them.
// The rock, switchback and tunnel mouth stay mandatory even when the arena is visible.
inline constexpr unsigned Road = 2, FirstAmbush = 3, SecondAmbush = 4, Tunnel = 5;
inline constexpr Link MineLinks[] = {{0, 2}, {5, 7}, {9, 11}, {17, 19}, {19, 21}};
inline constexpr Corridor<23> Mine{{{
                                       {{810.0f, 111.0f, 509.0f}, Road},
                                       {{831.5f, 86.4f, 510.2f}, Road},
                                       {{843.1f, 68.8f, 514.5f}, Road},
                                       {{862.0f, 58.0f, 517.9f}, Road},
                                       {{866.4f, 55.0f, 520.3f}, FirstAmbush},
                                       {{880.0f, 55.0f, 528.0f}, FirstAmbush},
                                       {{904.3f, 68.1f, 544.8f}, FirstAmbush},
                                       {{914.0f, 75.0f, 553.0f}, FirstAmbush},
                                       // Reach the crest to trigger the second ambush before leaving the ramp.
                                       {{929.8f, 75.3f, 562.5f}, FirstAmbush},
                                       {{934.3f, 54.8f, 569.2f}, SecondAmbush},
                                       {{937.8f, 21.2f, 574.6f}, SecondAmbush},
                                       {{932.2f, -11.3f, 583.5f}, SecondAmbush},
                                       {{926.1f, -46.63f, 591.2f}, SecondAmbush},
                                       {{927.11f, -72.6f, 592.2f}, SecondAmbush},
                                       {{969.91f, -117.44f, 597.94f}, SecondAmbush},
                                       {{999.66f, -137.53f, 616.74f}, Tunnel},
                                       {{1045.06f, -116.86f, 628.81f}, Tunnel},
                                       {{1060.01f, -71.27f, 633.75f}, Tunnel},
                                       {{1069.47f, -39.89f, 633.69f}, Tunnel},
                                       {{1068.65f, -9.91f, 633.79f}, Tunnel},
                                       {{1070.0f, 27.0f, 631.0f}, Tunnel},
                                       {{1071.36f, 71.42f, 631.02f}, Tunnel},
                                       {{1064.38f, 99.1f, 631.0f}, Tunnel},
                                   }},
                                   MineLinks};

// Knockbacks can leave actors of different heights under the same tunnel overhang.
// Rejoin the surveyed center line at the current depth without advancing a stage.
constexpr bool TunnelCenter(GroundPoint here, GroundPoint& center)
{
    for (std::size_t i = 1; i < Mine.Nodes.size(); ++i)
    {
        auto const& from = Mine.Nodes[i - 1];
        auto const& to = Mine.Nodes[i];
        if (from.Stage != Tunnel || to.Stage != Tunnel || from.Point.Z < 630.0f || to.Point.Z < 630.0f ||
            to.Point.Y <= from.Point.Y || here.Y < from.Point.Y || here.Y > to.Point.Y)
            continue;

        float const t = (here.Y - from.Point.Y) / (to.Point.Y - from.Point.Y);
        center = {from.Point.X + t * (to.Point.X - from.Point.X), here.Y,
                  from.Point.Z + t * (to.Point.Z - from.Point.Z)};
        return here.Near(center, 15.0f) && here.Z >= center.Z - 4.0f && here.Z <= center.Z + 4.0f;
    }
    return false;
}

// The west bridge and the lower forge are connected by the patrol corner. The east
// bridge is not a return route. Reach the upper forge only via the far stair.
inline constexpr unsigned Bridge = 0, Forge = 1, Passage = 2;
inline constexpr Link ForgeLinks[] = {{4, 6}, {13, 15}, {19, 21}};
inline constexpr Corridor<24> Foundry{
    {{
        {{1332.1f, 179.5f, 53.7f}, Bridge}, {{1331.9f, 138.7f, 48.0f}, Bridge},   {{1317.6f, 108.5f, 40.3f}, Bridge},
        {{1280.5f, 95.7f, 33.6f}, Bridge},  {{1264.8f, 53.3f, 33.6f}, Bridge},    {{1264.8f, 32.0f, 33.6f}, Bridge},
        {{1262.0f, -26.9f, 33.5f}, Bridge}, {{1280.7f, -31.1f, 33.5f}, Forge},    {{1309.5f, -28.5f, 39.1f}, Forge},
        {{1320.5f, -33.4f, 40.2f}, Forge},  {{1332.0f, -55.2f, 37.2f}, Forge},    {{1332.1f, -88.2f, 25.5f}, Forge},
        {{1338.1f, -126.2f, 23.4f}, Forge}, {{1336.1f, -155.3f, 23.2f}, Forge},   {{1340.2f, -180.2f, 23.2f}, Forge},
        {{1332.9f, -197.1f, 23.4f}, Forge}, {{1332.9f, -232.1f, 38.0f}, Forge},   {{1354.1f, -201.6f, 51.8f}, Forge},
        {{1355.4f, -162.8f, 52.2f}, Forge}, {{1347.2f, -134.5f, 54.0f}, Forge},   {{1344.2f, -128.5f, 56.0f}, Forge},
        {{1332.4f, -102.1f, 56.8f}, Forge}, {{1311.5f, -126.8f, 56.1f}, Passage}, {{1292.1f, -161.3f, 52.2f}, Passage},
    }},
    ForgeLinks};

static_assert(Mine.Valid() && Foundry.Valid());
}  // namespace DungeonGuide::Regions

#endif
