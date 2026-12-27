/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "FoSActions.h"

#include <cmath>

#include "EncounterHelpers.h"
#include "FoSTriggers.h"
#include "Playerbots.h"
#include "Spell.h"

namespace
{
Unit* EngagedWatchman(PlayerbotAI* ai, bool peel)
{
    Player* bot = ai->GetBot();
    Unit* focus = nullptr;
    for (Player* member : ai->GetAllPlayersInGroup())
    {
        if (!member || !member->IsInMap(bot) || (peel && member == bot))
            continue;

        for (Unit* attacker : member->getAttackers())
        {
            if (attacker->GetEntry() != NPC_SOULGUARD_WATCHMAN || !attacker->IsAlive() ||
                attacker->HasBreakableByDamageCrowdControlAura() || !bot->IsValidAttackTarget(attacker) ||
                !bot->IsWithinDistInMap(attacker, 50.0f) || !bot->IsWithinLOSInMap(attacker))
                continue;

            if (!focus || attacker->GetGUID() < focus->GetGUID())
                focus = attacker;
        }
    }
    return focus;
}
}  // namespace

bool MoveFromBronjahmAction::Execute(Event /*event*/)
{
    Unit* boss = ForgeOfSouls::Bronjahm(bot);
    if (!boss || !bot->HasAura(SPELL_CORRUPT_SOUL) || ForgeOfSouls::Soulstorm(boss) ||
        bot->GetExactDist2d(boss) >= 15.0f)
        return false;

    // The fragment spawns at the affected player when the debuff ends.
    float const angle = boss->GetAngle(bot);
    float x = boss->GetPositionX() + 17.0f * std::cos(angle);
    float y = boss->GetPositionY() + 17.0f * std::sin(angle);
    float z = boss->GetPositionZ();
    if (!bot->GetMap()->CheckCollisionAndGetValidCoords(bot, bot->GetPositionX(), bot->GetPositionY(),
                                                        bot->GetPositionZ(), x, y, z) ||
        std::abs(z - bot->GetPositionZ()) > 3.0f || boss->GetExactDist2d(x, y) <= bot->GetExactDist2d(boss))
        return false;

    return MoveTo(bot->GetMapId(), x, y, z, false, false, true, false, MovementPriority::MOVEMENT_COMBAT);
}

bool AttackCorruptedSoulFragmentAction::Execute(Event /*event*/)
{
    Unit* boss = ForgeOfSouls::Bronjahm(bot);
    if (!boss || ForgeOfSouls::Soulstorm(boss) || PlayerbotAI::IsHeal(bot) || PlayerbotAI::IsTank(bot))
        return false;

    // Do not abandon a party member under attack from the bridge patrol.
    if (EngagedWatchman(botAI, false))
        return false;

    Unit* fragment = boss->FindNearestCreature(NPC_CORRUPTED_SOUL_FRAGMENT, 50.0f);
    if (!fragment || AI_VALUE(Unit*, "current target") == fragment || !bot->IsValidAttackTarget(fragment))
        return false;

    // Switch damage dealers only. A public skull can also redirect the tank onto the passive add.
    return Attack(fragment);
}

bool BronjahmGroupPositionAction::Execute(Event /*event*/)
{
    Unit* boss = ForgeOfSouls::Bronjahm(bot);
    if (!boss)
        return false;

    if (ForgeOfSouls::Soulstorm(boss))
    {
        // Soulstorm excludes players inside ten yards. Leave room for ranged minimum distances.
        bool const melee = PlayerbotAI::IsMelee(bot);
        if (bot->GetExactDist2d(boss) <= 8.5f && (!melee || bot->IsWithinMeleeRange(boss)))
            return false;

        float const angle = boss->GetAngle(bot);
        float const radius = melee ? 3.0f : 7.0f;
        float const x = boss->GetPositionX() + radius * std::cos(angle);
        float const y = boss->GetPositionY() + radius * std::sin(angle);
        return MoveTo(bot->GetMapId(), x, y, boss->GetPositionZ(), false, false, true, false,
                      MovementPriority::MOVEMENT_COMBAT);
    }

    if (PlayerbotAI::IsHeal(bot))
        return false;

    bool const tank = PlayerbotAI::IsTank(bot);
    if (Unit* patrol = EngagedWatchman(botAI, tank))
        return AI_VALUE(Unit*, "current target") != patrol && Attack(patrol);

    if (!tank || boss->GetVictim() != bot)
        return false;

    Position anchor = BRONJAHM_TANK_POSITION;
    if (Unit* fragment = boss->FindNearestCreature(NPC_CORRUPTED_SOUL_FRAGMENT, 35.0f))
    {
        // Pull away from the incoming fragment without taking the boss out of healing range.
        float const angle = fragment->GetAngle(boss);
        anchor.m_positionX += 10.0f * std::cos(angle);
        anchor.m_positionY += 10.0f * std::sin(angle);
    }

    if (bot->GetExactDist2d(anchor) <= 4.0f)
        return false;
    return MoveTo(bot->GetMapId(), anchor.GetPositionX(), anchor.GetPositionY(), anchor.GetPositionZ(), false, false,
                  true, false, MovementPriority::MOVEMENT_COMBAT);
}

bool BronjahmGroupPositionAction::isUseful() { return true; }

bool DevourerOfSoulsAction::Execute(Event /*event*/)
{
    Unit* boss = ForgeOfSouls::Devourer(bot);
    if (!boss)
        return false;

    bool stopped = false;
    if (ForgeOfSouls::MirrorsDamage(boss))
    {
        stopped = EncounterHelpers::StopAttackingAndChanneling(bot);
        if (Spell* cast = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL))
        {
            if (cast->GetSpellInfo() && !cast->GetSpellInfo()->IsPositive())
            {
                bot->InterruptSpell(CURRENT_GENERIC_SPELL);
                stopped = true;
            }
        }

        // Recall controlled pets without a permanent change to their stances.
        for (Unit* minion : bot->m_Controlled)
        {
            if (EncounterHelpers::IsControllableMinion(minion) &&
                (minion->GetVictim() == boss || minion->IsNonMeleeSpellCast(false)))
            {
                EncounterHelpers::CallBackPets(bot);
                stopped = true;
                break;
            }
        }
    }

    // The boss can rotate in either direction. Cross to the nearer rear flank as the arc approaches.
    constexpr float halfCircle = static_cast<float>(M_PI);
    constexpr float flankAngle = 0.85f * halfCircle;
    float const flankRange = PlayerbotAI::IsMelee(bot) ? 3.5f : 7.0f;
    if (!ForgeOfSouls::Sweeps(boss) || !boss->HasInArc(1.25f * halfCircle, bot))
    {
        // The well pulses for four yards, even while the boss channels Mirrored Soul.
        if (Unit* well = ForgeOfSouls::NearbyWell(bot))
            if (StepOutOfArea(well->GetPosition(), 4.5f))
                return true;

        if (!ForgeOfSouls::MirrorsDamage(boss) && !PlayerbotAI::IsHeal(bot) && !AI_VALUE(Unit*, "current target"))
            return EncounterHelpers::SelectTarget(botAI, boss);

        return stopped;
    }

    float const angle = boss->GetOrientation() + (boss->GetRelativeAngle(bot) <= halfCircle ? flankAngle : -flankAngle);
    float const x = boss->GetPositionX() + flankRange * std::cos(angle);
    float const y = boss->GetPositionY() + flankRange * std::sin(angle);
    return MoveTo(bot->GetMapId(), x, y, boss->GetPositionZ(), false, false, true, false,
                  MovementPriority::MOVEMENT_FORCED) ||
           stopped;
}
