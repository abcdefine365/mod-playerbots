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
#include "ThreatHelpers.h"

float NovosMultiplier::GetValue(Action* action)
{
    Unit* boss = FindThreatTarget(bot, "novos the summoner");
    if (!boss) { return 1.0f; }

    if (DrakTharonKeep::Shielded(boss) && bot->GetTarget())
    {
        if (dynamic_cast<DpsAssistAction*>(action)
            || dynamic_cast<TankAssistAction*>(action))
        {
            return 0.0f;
        }
    }
    return 1.0f;
}

float TharonjaMultiplier::GetValue(Action* action)
{
    if (!DrakTharonKeep::Skeleton(bot))
        return 1.0f;

    // The form replaces class spells. Let normal actions resume as soon as the form ends.
    return dynamic_cast<CastSpellAction*>(action) || dynamic_cast<FleeAction*>(action) ? 0.0f : 1.0f;
}
