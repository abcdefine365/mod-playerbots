/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_QUEST_H
#define PLAYERBOTS_DUNGEON_QUEST_H

class PlayerbotAI;

namespace DungeonQuest
{
// Guide only. Hold a non-combat tick for an active Frozen Halls quest.
bool Update(PlayerbotAI* ai);
}  // namespace DungeonQuest

#endif
