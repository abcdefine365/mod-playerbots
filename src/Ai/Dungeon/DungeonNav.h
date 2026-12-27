/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_NAV_H
#define PLAYERBOTS_DUNGEON_NAV_H

class Player;
struct Position;

namespace DungeonGuide
{
bool WalkStep(Player* player, Position const& goal);
}

#endif
