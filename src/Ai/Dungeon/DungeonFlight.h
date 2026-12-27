/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_FLIGHT_H
#define PLAYERBOTS_DUNGEON_FLIGHT_H

#include "Define.h"

class Player;
struct Position;

namespace DungeonGuide
{
// Fly to the balcony, then use the normal mesh walker through the central hallway.
bool WalkGhostStep(Player* ghost, Position const& goal);
bool FlyToFrozenHalls(Player* ghost, uint32 portal, Position const& goal);
}  // namespace DungeonGuide

#endif
