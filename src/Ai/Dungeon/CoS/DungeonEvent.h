/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_EVENT_H
#define PLAYERBOTS_DUNGEON_EVENT_H

#include <span>

#include "DungeonRoute.h"

class Player;
class PlayerbotAI;

namespace DungeonEvent
{
std::span<Landmark const> Route(Player* player);

// Rejoin a distant escort after returning through the instance entrance.
bool Rejoin(PlayerbotAI* ai, Player* tank);

// Only the autonomous party's ready tank should call this. True holds the route during an event.
bool Update(PlayerbotAI* ai);
}  // namespace DungeonEvent

#endif
