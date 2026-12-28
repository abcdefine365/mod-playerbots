/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "VHActions.h"

#include "PathGenerator.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"
#include "VHTriggers.h"

bool RegroupVioletHoldAction::Execute(Event /*event*/)
{
    Player* tank = VioletHoldRegroupTrigger::TankToRejoin(botAI);
    if (!tank)
        return false;

    PathGenerator path(bot);
    if (!path.CalculatePath(tank->GetPositionX(), tank->GetPositionY(), tank->GetPositionZ()) ||
        path.GetPathType() != PATHFIND_NORMAL)
        return false;

    return MoveTo(bot->GetMapId(), tank->GetPositionX(), tank->GetPositionY(), tank->GetPositionZ(), false, false, true,
                  true, MovementPriority::MOVEMENT_COMBAT);
}

bool AttackVioletHoldPortalAction::Execute(Event /*event*/)
{
    Unit* target = VioletHoldPortalTarget(botAI);
    return target && AI_VALUE(Unit*, "current target") != target && Attack(target);
}

bool AttackErekemAction::Execute(Event /*event*/)
{
    // Focus boss first, adds after
    Unit* boss = FindThreatTarget(bot, "erekem");
    if (!boss) { return false; }

    // Erekem keeps healing while both guards are alive. Counter his casts
    // and strip Earth Shield or Bloodlust without switching to the guards.
    if (bot->getClass() == CLASS_MAGE && !bot->IsNonMeleeSpellCast(false))
    {
        if (boss->IsNonMeleeSpellCast(true) && botAI->IsInterruptableSpellCasting(boss, "counterspell") &&
            botAI->CanCastSpell("counterspell", boss) && botAI->CastSpell("counterspell", boss))
            return true;

        if ((boss->HasAura(54479) || boss->HasAura(54516)) && botAI->CanCastSpell("spellsteal", boss) &&
            botAI->CastSpell("spellsteal", boss))
            return true;
    }


    if (AI_VALUE(Unit*, "current target") != boss)
    {
        return Attack(boss);
    }
    return false;
}

bool AttackIchorGlobuleAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "ichoron");
    if (!boss) { return false; }

    Unit* currentTarget = AI_VALUE(Unit*, "current target");

    // Tank prioritise boss if it's up
    if (PlayerbotAI::IsTank(bot) && !boss->HasAura(SPELL_DRAINED))
    {
        if (AI_VALUE(Unit*, "current target") != boss)
        {
            return Attack(boss);
        }
        return false;
    }

    GuidVector targets = AI_VALUE(GuidVector, "possible targets");

    for (auto i = targets.begin(); i != targets.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (unit && unit->GetEntry() == NPC_ICHOR_GLOBULE)
        {
            // Check IDs here, NOT Unit* pointers:
            // Don't keep swapping between sentries.
            // If we're already attacking one, don't retarget another
            if (currentTarget && currentTarget->GetEntry() == NPC_ICHOR_GLOBULE)
            {
                return false;
            }
            return Attack(unit);
        }
    }
    // No ichor globules left alive, fall back to targeting boss
    if (currentTarget != boss)
    {
        return Attack(boss);
    }

    return false;
}

bool AttackVoidSentryAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "zuramat the obliterator");
    if (!boss) { return false; }

    Unit* currentTarget = AI_VALUE(Unit*, "current target");
    GuidVector targets = AI_VALUE(GuidVector, "possible targets no los");

    for (auto i = targets.begin(); i != targets.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (unit && unit->GetEntry() == NPC_VOID_SENTRY)
        {
            // Check IDs here, NOT Unit* pointers:
            // Don't keep swapping between sentries.
            // If we're already attacking one, don't retarget another
            if (currentTarget && currentTarget->GetEntry() == NPC_VOID_SENTRY)
            {
                return false;
            }
            return Attack(unit);
        }
    }
    // No void sentries left alive, fall back to targeting boss
    if (currentTarget != boss)
    {
        return Attack(boss);
    }

    return false;
}
