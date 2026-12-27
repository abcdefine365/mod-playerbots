/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "UKActions.h"

#include <array>

#include "Playerbots.h"
#include "ThreatHelpers.h"
#include "UKTriggers.h"

bool AttackFrostTombAction::isUseful() { return !PlayerbotAI::IsHeal(bot); }
bool AttackFrostTombAction::Execute(Event /*event*/)
{
    Unit* frostTomb = nullptr;
    GuidVector targets = AI_VALUE(GuidVector, "possible targets no los");

    for (auto& target : targets)
    {
        Unit* unit = botAI->GetUnit(target);
        if (unit && unit->GetEntry() == NPC_FROST_TOMB)
        {
            frostTomb = unit;
            break;
        }
    }
    if (!frostTomb || AI_VALUE(Unit*, "current target") == frostTomb)
    {
        return false;
    }
    return Attack(frostTomb);
}

bool AttackDalronnAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "dalronn the controller");
    if (!boss) { return false; }

    if (AI_VALUE(Unit*, "current target") == boss)
    {
        return false;
    }
    return Attack(boss);
}

bool IngvarAvoidAxeAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "ingvar the plunderer");
    if (!boss || !bot->GetMap()->IsHeroic())
        return false;

    if (boss->HasUnitFlag2(UNIT_FLAG2_FEIGN_DEATH))
    {
        // Spread during Annhylde's resurrection. These points avoid the two pillars on the east side.
        static std::array<Position, 4> const positions = {{
            {231.0f, -312.0f, 180.5f},
            {239.0f, -304.0f, 180.5f},
            {222.0f, -317.0f, 180.5f},
            {228.0f, -302.0f, 180.5f},
        }};
        size_t slot = 0;
        if (!PlayerbotAI::IsHeal(bot))
        {
            ++slot;
            for (ObjectGuid const guid : AI_VALUE(GuidVector, "group members"))
            {
                if (guid == bot->GetGUID())
                    break;

                Unit* unit = botAI->GetUnit(guid);
                Player* player = unit ? unit->ToPlayer() : nullptr;
                if (player && !PlayerbotAI::IsHeal(player) && !PlayerbotAI::IsTank(player) &&
                    PlayerbotAI::IsRanged(player))
                    ++slot;
            }
        }
        if (slot >= positions.size() || bot->IsNonMeleeSpellCast(false))
            return false;
        Position const& goal = positions[slot];
        if (bot->GetExactDist(goal) < 2.0f || bot->GetExactDist(goal) > 30.0f || boss->GetExactDist(goal) > 30.0f ||
            !boss->IsWithinLOS(goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ() + 1.5f))
            return false;

        return MoveTo(bot->GetMapId(), goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(), false, false,
                      true, false, MovementPriority::MOVEMENT_COMBAT);
    }

    Unit* axe = Ingvar::NearbyAxe(bot, boss);
    if (!axe)
        return false;

    // The five-yard pulse repeats every second until the axe returns.
    if (bot->IsNonMeleeSpellCast(false))
        bot->CastStop();
    return MoveAway(axe, 9.0f - bot->GetExactDist2d(axe));
}

bool IngvarDecurseAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "ingvar the plunderer");
    Unit* victim = boss ? boss->GetVictim() : nullptr;
    uint32 const spell = Ingvar::Decurse(bot);
    if (!spell || !victim || !victim->IsAlive() || !victim->HasAura(SPELL_WOE_STRIKE_H) || !victim->IsPlayer() ||
        !bot->IsInPartyWith(victim) || bot->IsNonMeleeSpellCast(false))
        return false;

    // Woe Strike reflects direct healing onto the caster. Keep emergency heals available.
    if (PlayerbotAI::IsHeal(bot) && victim->HealthBelowPct(30))
        return false;
    return botAI->CanCastSpell(spell, victim) && botAI->CastSpell(spell, victim);
}

bool IngvarStopCastAction::Execute(Event /*event*/)
{
    if (!Ingvar::CastAtRisk(bot, FindThreatTarget(bot, "ingvar the plunderer")))
        return false;

    bot->InterruptSpell(bot->GetCurrentSpell(CURRENT_GENERIC_SPELL) ? CURRENT_GENERIC_SPELL : CURRENT_CHANNELED_SPELL);
    return true;
}

bool IngvarDodgeSmashAction::isUseful()
{
    if (bot->GetMap()->IsHeroic())
        return Ingvar::InSmash(bot, FindThreatTarget(bot, "ingvar the plunderer"));

    return !AI_VALUE2(bool, "behind", "current target");
}

bool IngvarDodgeSmashAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "ingvar the plunderer");
    if (!boss) { return false; }

    float distance = bot->GetExactDist2d(boss->GetPosition());
    if (bot->GetMap()->IsHeroic())
    {
        if (!Ingvar::InSmash(bot, boss))
            return false;

        if (bot->IsNonMeleeSpellCast(false))
            bot->CastStop();

        // Ranged players near the edge should step out instead of crossing the entire cone.
        if (distance > 6.0f)
            return MoveAway(boss, 14.0f - distance);
        return Move(bot->GetAngle(boss), distance + 3.0f);
    }

    // Extra units to move into the boss, instead of being just 1 pixel past his midpoint.
    // Can be adjusted - this value tends to mirror how a human would play,
    // and visibly ensures you won't get hit while not creating excessive movements.
    float distanceExtra = 2.0f;
    return Move(bot->GetAngle(boss), distance + distanceExtra);
}

bool IngvarSmashReturnAction::isUseful() { return AI_VALUE2(bool, "behind", "current target"); }
bool IngvarSmashReturnAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "ingvar the plunderer");
    if (!boss) { return false; }

    float distance = bot->GetExactDist2d(boss->GetPosition());
    return Move(bot->GetAngle(boss), distance + bot->GetMeleeReach());
}
