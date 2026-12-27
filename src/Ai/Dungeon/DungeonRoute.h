/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_ROUTE_H
#define PLAYERBOTS_DUNGEON_ROUTE_H

#include "Define.h"

struct Landmark
{
    float X;
    float Y;
    float Z;
    uint32 Boss = 0;
};

#endif
