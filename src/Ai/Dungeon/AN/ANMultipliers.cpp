/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "ANMultipliers.h"

#include "ANTriggers.h"
#include "ChooseTargetActions.h"
#include "Creature.h"
#include "DruidBearActions.h"
#include "InstanceScript.h"
#include "MageActions.h"
#include "Map.h"
#include "Playerbots.h"
#include "RogueActions.h"

float KrikthirMultiplier::GetValue(Action* action)
{
    // Blink can land on the entrance tunnel roof instead of the ramp back to the party.
    if (bot->getClass() == CLASS_MAGE && bot->GetMapId() == 601 && bot->GetPositionZ() > 770.0f &&
        bot->GetPositionY() > 715.0f && bot->GetPositionY() < 752.0f && bot->GetPositionX() > 520.0f &&
        bot->GetPositionX() < 565.0f && dynamic_cast<CastBlinkBackAction*>(action))
        return 0.0f;

    bool const assist = dynamic_cast<DpsAssistAction*>(action) != nullptr;
    bool const area = action->getThreatType() == Action::ActionThreatType::Aoe;
    bool const leap =
        (dynamic_cast<CastFeralChargeBearAction*>(action) || dynamic_cast<CastKillingSpreeAction*>(action)) &&
        bot->GetMap()->IsHeroic();
    if ((!assist && !area && !leap) || !Krikthir::InRoom(bot) || (!leap && !PlayerbotAI::IsDps(bot)))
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

    if (area || leap)
    {
        // Instance slots 4, 5 and 6 are Gashra, Narjil and Silthik.
        InstanceScript* instance = bot->GetInstanceScript();
        for (uint32 const slot : {4u, 5u, 6u})
        {
            Creature* watcher = instance->GetCreature(slot);
            if (watcher && watcher->IsAlive() && !watcher->IsInCombat() &&
                (area || watcher->GetExactDist2d(bot) < 35.0f))
                return 0.0f;
        }
    }
    return 1.0f;
}
