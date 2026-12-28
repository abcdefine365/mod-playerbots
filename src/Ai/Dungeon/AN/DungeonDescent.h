/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_DESCENT_H
#define PLAYERBOTS_DUNGEON_DESCENT_H

class PlayerbotAI;

namespace DungeonDescent
{
// Keep guided followers inside the final arena before the door closes.
bool NeedsArenaEntry(PlayerbotAI* ai);

// Call for each route participant before the party distance check.
bool Update(PlayerbotAI* ai);
}  // namespace DungeonDescent

#endif
