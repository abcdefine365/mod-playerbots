/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_HORDATA_H
#define PLAYERBOTS_HORDATA_H

#include "Define.h"

// These indices match the three separate interfaces in halls_of_reflection.h.
namespace HallsOfReflection
{
constexpr uint32 MapId = 668;
constexpr uint32 Marwyn = 1;
constexpr uint32 LichKing = 2;
constexpr uint32 PursuerEntry = 36954;
constexpr uint32 FirstLeader = 18;
constexpr uint32 EscapeLeader = 22;
constexpr uint32 IntroComplete = 0;
constexpr uint32 GeneralDefeated = 1;
constexpr uint32 ThroneIntro = 2;
}  // namespace HallsOfReflection

#endif
