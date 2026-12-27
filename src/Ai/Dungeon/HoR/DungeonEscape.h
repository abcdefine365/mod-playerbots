/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_ESCAPE_H
#define PLAYERBOTS_DUNGEON_ESCAPE_H

#include "Define.h"

class PlayerbotAI;

namespace DungeonEscape
{
// Each bot owns its route state through its active dungeon strategy.
struct Progress
{
    uint32 instanceId = 0;
    uint32 checkpoint = 0;
    uint32 lastRequest = 0;
    uint32 waypoint = 0;
};

// The route driver calls this only for a ready tank outside combat.
bool Update(PlayerbotAI* ai);
}  // namespace DungeonEscape

#endif
