/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEONMOUNT_H
#define PLAYERBOTS_DUNGEONMOUNT_H

#include "Define.h"

class Creature;
class Player;
class PlayerbotAI;
struct Position;
class Unit;

namespace DungeonMount
{
// Called by the autonomous guide. Return true while a vehicle transfer owns the tick.
bool Update(PlayerbotAI* ai);
bool Riding(Player* player);
bool CanBoard(Player* player);
bool FinishLanding(PlayerbotAI* ai, bool autonomous = false);
Creature* EregosTarget(Player* player);
void Approach(Unit* drake, Position const& target);
bool ChooseStage(Player* player, Creature* announcer, uint32 menuId, uint32 option);
}  // namespace DungeonMount

#endif
