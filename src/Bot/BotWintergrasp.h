/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_WINTERGRASP_H
#define PLAYERBOTS_WINTERGRASP_H

#include "Define.h"

class Player;

namespace BotWintergrasp
{
void Configure();
bool IsVolunteer(Player* player);
bool SkipRandomDestination(uint32 zoneId);
}  // namespace BotWintergrasp

#endif
