/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DTKMultipliers.h"

#include "Action.h"
#include "ChooseTargetActions.h"
#include "DTKActions.h"
#include "DTKTriggers.h"
#include "GenericSpellActions.h"
#include "MovementActions.h"
#include "Playerbots.h"
#include "ReachTargetActions.h"
#include "ThreatHelpers.h"

float NovosMultiplier::GetValue(Action* action)
{
    bool const assist = dynamic_cast<DpsAssistAction*>(action) || dynamic_cast<TankAssistAction*>(action);
    bool const chase = dynamic_cast<ReachMeleeAction*>(action) || dynamic_cast<ReachSpellAction*>(action) ||
                       dynamic_cast<CastReachTargetSpellAction*>(action);
    if ((!assist && !chase) || !DrakTharonKeep::Shielded(FindThreatTarget(bot, "novos the summoner")))
        return 1.0f;

    Unit* current = AI_VALUE(Unit*, "current target");
    if (DrakTharonKeep::AboveStairs(current))
        return 0.0f;

    if (assist && current && current->IsAlive() && current->IsInCombat() &&
        current->EntryEquals(NPC_HULKING_CORPSE, NPC_RISEN_SHADOWCASTER, NPC_FETID_TROLL_CORPSE, NPC_CRYSTAL_HANDLER))
        return 0.0f;
    return 1.0f;
}

float TharonjaMultiplier::GetValue(Action* action)
{
    if (!DrakTharonKeep::Skeleton(bot))
        return 1.0f;

    // The form replaces class spells. Let normal actions resume as soon as the form ends.
    return dynamic_cast<CastSpellAction*>(action) || dynamic_cast<FleeAction*>(action) ? 0.0f : 1.0f;
}
