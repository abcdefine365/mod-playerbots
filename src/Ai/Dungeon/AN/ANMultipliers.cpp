/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "ANMultipliers.h"

#include "ANTriggers.h"
#include "ChooseTargetActions.h"
#include "Creature.h"
#include "InstanceScript.h"
#include "Playerbots.h"

float KrikthirMultiplier::GetValue(Action* action)
{
    bool const assist = dynamic_cast<DpsAssistAction*>(action) != nullptr;
    bool const area = action->getThreatType() == Action::ActionThreatType::Aoe;
    if ((!assist && !area) || !Krikthir::InRoom(bot) || !PlayerbotAI::IsDps(bot))
        return 1.0f;

    // Let the party assist the tank on the approach. Only preserve a live watcher or web focus.
    if (assist)
    {
        Unit* current = AI_VALUE(Unit*, "current target");
        if (current && current->IsAlive() &&
            (current->GetEntry() == NPC_WEB_WRAP ||
             (current->IsInCombat() && Krikthir::WatcherPriority(current->GetEntry()))))
            return 0.0f;
    }

    if (area)
    {
        // Instance slots 4, 5 and 6 are Gashra, Narjil and Silthik.
        InstanceScript* instance = bot->GetInstanceScript();
        for (uint32 const slot : {4u, 5u, 6u})
        {
            Creature* watcher = instance->GetCreature(slot);
            if (watcher && watcher->IsAlive() && !watcher->IsInCombat())
                return 0.0f;
        }
    }
    return 1.0f;
}
