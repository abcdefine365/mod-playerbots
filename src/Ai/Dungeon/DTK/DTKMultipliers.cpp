/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DTKMultipliers.h"

#include "Action.h"
#include "AiObjectContext.h"
#include "AreaDefines.h"
#include "ChooseTargetActions.h"
#include "DTKActions.h"
#include "DTKTriggers.h"
#include "DungeonGuide.h"
#include "GenericSpellActions.h"
#include "Group.h"
#include "MovementActions.h"
#include "Playerbots.h"
#include "ReachTargetActions.h"
#include "ThreatHelpers.h"
#include "Timer.h"

float DrakTharonRampMultiplier::GetValue(Action* action)
{
    if (bot->GetMapId() != MAP_DRAK_THARON_KEEP || !bot->GetMap()->IsHeroic() ||
        (!dynamic_cast<ReachMeleeAction*>(action) && !dynamic_cast<CastReachTargetSpellAction*>(action)))
        return 1.0f;

    // Closing on the first melee attacker draws both packs onto the healer. Let it come up the ramp.
    // The Soulmage can cast from range and must still be chased. Never delay peeling an attacker off an ally.
    Unit* target = AI_VALUE(Unit*, "current target");
    if (!target || !target->EntryEquals(26621, 26624, 26635, 27871) || !target->IsAlive() ||
        bot->IsWithinMeleeRange(target) || !bot->GetGroup() || botAI->HasGameClientMaster() || IsSelfBot(bot))
        return 1.0f;

    Player* tank = DungeonGuide::Tank(bot);
    if (!tank || !tank->IsAlive() || !tank->IsInCombat() || target->GetVictim() != tank || IsSelfBot(tank) ||
        tank->GetPositionX() < -355.0f || tank->GetPositionX() > -325.0f || tank->GetPositionY() > -620.0f ||
        tank->GetPositionY() < -644.0f || tank->GetPositionZ() < 8.0f || tank->GetPositionZ() > 15.0f ||
        tank->IsWithinMeleeRange(target) || !tank->IsWithinLOSInMap(target))
        return 1.0f;

    PlayerbotAI* driver = GET_PLAYERBOT_AI(tank);
    if (!driver)
        return 1.0f;

    auto* value = driver->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide");
    if (!value)
        return 1.0f;

    // The guide stops evaluating readiness during combat. Bound the hold even if the mob gets rooted.
    DungeonGuide::State const& state = value->RefGet();
    if (state.Control == DungeonGuide::Mode::Active && !state.Human && state.Group == bot->GetGroup()->GetGUID() &&
        state.Instance == bot->GetInstanceId() && state.Map == bot->GetMapId() && state.NextCheck &&
        getMSTimeDiff(state.NextCheck, getMSTime()) < 4 * IN_MILLISECONDS)
        return 0.0f;

    return 1.0f;
}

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
