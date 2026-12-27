/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DTKActions.h"

#include "DTKTriggers.h"
#include "EncounterHelpers.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

namespace
{
// SpellShapeshiftForm row 10 grants these temporary spells. The warrior's Taunt has a different spell ID.
constexpr uint32 SlayingStrike = 50799;
constexpr uint32 SkeletonTaunt = 49613;
constexpr uint32 BoneArmor = 49609;
constexpr uint32 TouchOfLife = 49617;
constexpr uint8 DrainHealth = 80;
}  // namespace

bool TharonjaSkeletonAction::isUseful() { return bot->IsInCombat() && DrakTharonKeep::Skeleton(bot); }

bool TharonjaSkeletonAction::Cast(uint32 spell, Unit* target)
{
    return bot->HasSpell(spell) && botAI->CanCastSpell(spell, target) && botAI->CastSpell(spell, target);
}

bool TharonjaSkeletonAction::Execute(Event /*event*/)
{
    if (!DrakTharonKeep::Skeleton(bot))
        return false;

    Unit* boss = FindThreatTarget(bot, "the prophet tharon'ja");
    if (!boss || !boss->IsAlive() || !bot->IsValidAttackTarget(boss))
        return false;

    if (PlayerbotAI::IsTank(bot) && boss->GetVictim() != bot && Cast(SkeletonTaunt, boss))
        return true;

    // Touch of Life drains the enemy. Bone Armor targets the skeleton itself.
    if (bot->HealthBelowPct(DrainHealth) && Cast(TouchOfLife, boss))
        return true;
    if (!bot->HasAura(BoneArmor) && Cast(BoneArmor, bot))
        return true;
    return Cast(SlayingStrike, boss);
}

bool CorpseExplodeSpreadAction::Execute(Event /*event*/)
{
    if (!FindThreatTarget(bot, "trollgore")) { return false; }

    float distance = 5.0f;
    float distanceExtra = 2.0f;
    GuidVector corpses = AI_VALUE(GuidVector, "nearest corpses");
    for (auto i = corpses.begin(); i != corpses.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (unit && unit->GetEntry() == NPC_DRAKKARI_INVADER)
        {
            float currentDistance = bot->GetExactDist2d(unit);
            if (currentDistance < distance + distanceExtra)
                return MoveAway(unit, distance + distanceExtra - currentDistance);
        }
    }
    return false;
}

bool AvoidArcaneFieldAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "novos the summoner");
    if (!boss) { return false; }

    float distance = 12.0f;  // 11 unit radius, 1 unit added as buffer
    if (bot->GetExactDist2d(boss) < distance)
    {
        return MoveAway(boss, distance - bot->GetExactDist2d(boss));
    }
    return false;
}

bool NovosDefaultPositionAction::isUseful()
{
    float const radius = PlayerbotAI::IsHeal(bot) ? 10.0f : 17.0f;
    return bot->GetExactDist(NOVOS_PARTY_POSITION) > radius && !bot->IsNonMeleeSpellCast(false);
}

bool NovosDefaultPositionAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "novos the summoner");
    if (!DrakTharonKeep::Shielded(boss))
        return false;

    // Circle the field after the opening knockback, then hold together at the foot of the stairs.
    Position goal = NOVOS_PARTY_POSITION;
    if (bot->GetPositionY() > boss->GetPositionY() - 8.0f)
    {
        float const x = boss->GetPositionX() + (bot->GetPositionX() < boss->GetPositionX() ? -18.0f : 18.0f);
        float const y = boss->GetPositionY() + (bot->GetPositionY() > boss->GetPositionY() + 9.0f ? 6.0f : -12.0f);
        goal.Relocate(x, y, NOVOS_PARTY_POSITION.GetPositionZ());
    }
    return MoveTo(bot->GetMapId(), goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(), false, false, true,
                  false, MovementPriority::MOVEMENT_COMBAT);
}

bool NovosTargetPriorityAction::isUseful()
{
    return bot->IsInCombat() && !PlayerbotAI::IsHeal(bot) && AI_VALUE(GuidVector, "prioritized targets").empty();
}

bool NovosTargetPriorityAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "novos the summoner");
    if (!DrakTharonKeep::Shielded(boss))
        return false;

    Unit* current = AI_VALUE(Unit*, "current target");
    if (DrakTharonKeep::AboveStairs(current))
    {
        EncounterHelpers::StopAttackingTarget(bot, current);
        EncounterHelpers::CallBackPets(bot);
        context->GetValue<Unit*>("current target")->Set(nullptr);
        current = nullptr;
    }

    // Only the four handlers remove the shield. Intercept each wave as it enters the room.
    bool const tank = PlayerbotAI::IsTank(bot);
    float const range = PlayerbotAI::IsMelee(bot) ? 16.0f : 29.0f;
    Unit* focus = nullptr;
    uint32 best = 0;
    for (ObjectGuid const guid : AI_VALUE(GuidVector, "attackers"))
    {
        Unit* add = botAI->GetUnit(guid);
        if (!add || !add->IsInMap(bot) || !add->IsAlive() || !add->IsInCombat() || DrakTharonKeep::AboveStairs(add) ||
            add->GetExactDist(NOVOS_PARTY_POSITION) > range || add->HasBreakableByDamageCrowdControlAura() ||
            !bot->IsValidAttackTarget(add) || !bot->IsWithinLOSInMap(add))
            continue;

        uint32 priority = 0;
        switch (add->GetEntry())
        {
            case NPC_CRYSTAL_HANDLER:
                priority = 4;
                break;
            case NPC_RISEN_SHADOWCASTER:
                priority = 3;
                break;
            case NPC_HULKING_CORPSE:
                priority = 2;
                break;
            case NPC_FETID_TROLL_CORPSE:
                priority = 1;
                break;
            default:
                continue;
        }

        Unit* victim = add->GetVictim();
        if (tank && victim && victim != bot && victim->IsPlayer())
            priority += 4;
        if (priority > best || (priority == best && add == current))
        {
            focus = add;
            best = priority;
        }
    }
    return focus && focus != current && Attack(focus);
}
