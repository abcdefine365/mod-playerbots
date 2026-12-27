/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "FoSMultipliers.h"

#include "ChooseTargetActions.h"
#include "DungeonGuide.h"
#include "FoSActions.h"
#include "FoSTriggers.h"
#include "GenericSpellActions.h"
#include "MovementActions.h"
#include "Playerbots.h"
#include "ReachTargetActions.h"

float MirroredSoulMultiplier::GetValue(Action* action)
{
    Unit* boss = ForgeOfSouls::Devourer(bot);
    if (!boss)
        return 1.0f;

    // Formation and chase actions must not pull a bot back through the rotating beam.
    if (ForgeOfSouls::Sweeps(boss))
    {
        if (boss->HasInArc(1.25f * float(M_PI), bot) && dynamic_cast<CastSpellAction*>(action))
            return 0.0f;
        if (dynamic_cast<MovementAction*>(action) && !dynamic_cast<DevourerOfSoulsAction*>(action) &&
            !dynamic_cast<AttackAction*>(action))
            return 0.0f;
    }

    if (!ForgeOfSouls::MirrorsDamage(boss))
        return 1.0f;
    if (dynamic_cast<CastHealingSpellAction*>(action) || dynamic_cast<CastBuffSpellAction*>(action))
        return 1.0f;
    if (dynamic_cast<AttackAction*>(action))
        return 0.0f;
    if (dynamic_cast<CastSpellAction*>(action) &&
        (action->GetTargetName() == "current target" || action->getThreatType() == Action::ActionThreatType::Aoe))
        return 0.0f;
    return 1.0f;
}

float BronjahmMultiplier::GetValue(Action* action)
{
    // Beside the Animator pack a short sideways retreat can land below the raised walkway.
    // Keep guided ranged bots on the deck while still allowing them to reach spell and healing range.
    if (bot->GetMapId() == 632 && bot->IsInCombat() && bot->GetPositionZ() > 667.0f &&
        bot->GetExactDist(5149.2f, 2344.8f, 668.2f) < 18.0f && dynamic_cast<MovementAction*>(action) &&
        !dynamic_cast<AttackAction*>(action) && !dynamic_cast<ReachTargetAction*>(action) &&
        PlayerbotAI::IsRanged(bot) && !PlayerbotAI::IsTank(bot) && DungeonGuide::HasActiveParty(botAI))
        return 0.0f;

    if (dynamic_cast<DpsAssistAction*>(action))
    {
        Unit* current = AI_VALUE(Unit*, "current target");
        Unit* victim = current ? current->GetVictim() : nullptr;
        if (current && current->IsAlive() && current->IsInCombat() && ForgeOfSouls::SoulguardPriority(current) &&
            victim && victim->IsPlayer() && victim->ToPlayer()->GetGroup() == bot->GetGroup() &&
            !PlayerbotAI::IsTank(bot) && PlayerbotAI::IsDps(bot) && !current->HasBreakableByDamageCrowdControlAura() &&
            bot->IsValidAttackTarget(current) && bot->IsWithinDistInMap(current, 38.0f) &&
            bot->IsWithinLOSInMap(current) && ForgeOfSouls::CanCoordinateSoulguards(botAI))
            return 0.0f;
    }

    Unit* boss = ForgeOfSouls::Bronjahm(bot);
    if (!boss)
        return 1.0f;

    // During the storm, ordinary ranged repositioning would take the party out of the safe area.
    if (ForgeOfSouls::Soulstorm(boss))
    {
        if (dynamic_cast<MovementAction*>(action) && !dynamic_cast<AttackAction*>(action) &&
            !dynamic_cast<ReachMeleeAction*>(action) && !dynamic_cast<ReachPartyMemberToHealAction*>(action))
            return 0.0f;
        return 1.0f;
    }

    if (bot->HasAura(SPELL_CORRUPT_SOUL) && dynamic_cast<MovementAction*>(action) &&
        !dynamic_cast<MoveFromBronjahmAction*>(action))
        return 0.0f;

    if (dynamic_cast<DpsAssistAction*>(action) || dynamic_cast<TankAssistAction*>(action))
    {
        Unit* current = AI_VALUE(Unit*, "current target");
        if (current && current->IsAlive() && !current->HasBreakableByDamageCrowdControlAura() &&
            (current->GetEntry() == NPC_CORRUPTED_SOUL_FRAGMENT || current->GetEntry() == NPC_SOULGUARD_WATCHMAN))
            return 0.0f;
    }
    return 1.0f;
}
