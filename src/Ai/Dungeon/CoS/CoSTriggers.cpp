/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "CoSTriggers.h"

#include "AreaDefines.h"
#include "InstanceScript.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool ExplodeGhoulTrigger::IsActive()
{
    constexpr uint32 salramm = 1;
    InstanceScript* instance = bot->GetInstanceScript();
    return bot->IsInCombat() && bot->GetMapId() == MAP_THE_CULLING_OF_STRATHOLME && instance &&
           instance->GetBossState(salramm) == IN_PROGRESS;
}

bool EpochRangedTrigger::IsActive() { return !PlayerbotAI::IsMelee(bot) && FindThreatTarget(bot, "chrono-lord epoch"); }
