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
// Yield to normal pathfinding once the ghost reaches the Frozen Halls landing.
bool FlyToFrozenHalls(Player* ghost, uint32 portal, Position const& goal);
}  // namespace DungeonGuide

#endif
