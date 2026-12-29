/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "FoSActions.h"

#include <cmath>

#include "DungeonGuide.h"
#include "EncounterHelpers.h"
#include "FoSTriggers.h"
#include "Map.h"
#include "MotionMaster.h"
#include "Playerbots.h"
#include "Spell.h"

namespace
{
uint32 InterruptPriority(Unit* caster)
{
    if (caster->FindCurrentSpellBySpellId(69080) || caster->FindCurrentSpellBySpellId(70206))  // Bone Volley
        return 4;
    if (caster->FindCurrentSpellBySpellId(69128))  // Soul Siphon
        return 3;
    if (caster->FindCurrentSpellBySpellId(69564) || caster->FindCurrentSpellBySpellId(70205))  // Shadow Mend
        return 2;
    if (caster->FindCurrentSpellBySpellId(69066) || caster->FindCurrentSpellBySpellId(70213))  // Drain Life
        return 1;
    return 0;
}

char const* SoulguardInterrupt(Player* bot)
{
    switch (bot->getClass())
    {
        case CLASS_ROGUE:
            return "kick";
        case CLASS_SHAMAN:
            return "wind shear";
        case CLASS_MAGE:
            return "counterspell";
        case CLASS_WARRIOR:
            return "shield bash";
        case CLASS_DEATH_KNIGHT:
            return "mind freeze";
        case CLASS_HUNTER:
            return "silencing shot";
        default:
            return nullptr;
    }
}

Unit* EngagedSoulguard(PlayerbotAI* ai, char const* interrupt = nullptr)
{
    Player* bot = ai->GetBot();
    // Auto Shot should not prevent a hunter from switching targets or using Silencing Shot.
    if (!ForgeOfSouls::CanCoordinateSoulguards(ai) || bot->IsCrowdControlled() ||
        bot->IsNonMeleeSpellCast(false, false, true))
        return nullptr;

    Unit* focus = nullptr;
    uint32 best = 0;
    for (Player* member : ai->GetAllPlayersInGroup())
    {
        if (!member || !member->IsInMap(bot))
            continue;

        // Only react to an active attacker. The next group may already be within spell range on the ramp.
        for (Unit* attacker : member->getAttackers())
        {
            if (!attacker || !attacker->IsAlive() || !attacker->IsInCombat() || attacker->GetVictim() != member)
                continue;

            uint32 priority = ForgeOfSouls::SoulguardPriority(attacker);
            if (!priority || attacker->HasBreakableByDamageCrowdControlAura() || !bot->IsValidAttackTarget(attacker) ||
                !bot->IsWithinDistInMap(attacker, 38.0f) || !bot->IsWithinLOSInMap(attacker))
                continue;

            if (interrupt)
            {
                priority = InterruptPriority(attacker);
                if (!priority || !ai->IsInterruptableSpellCasting(attacker, interrupt) ||
                    !ai->CanCastSpell(interrupt, attacker))
                    continue;
            }

            // Two Animators can share a pack. Give every damage dealer the same tie breaker.
            if (!focus || priority > best || (priority == best && attacker->GetGUID() < focus->GetGUID()))
            {
                best = priority;
                focus = attacker;
            }
        }
    }
    return focus;
}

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

bool PrepareForSoulstormFear(PlayerbotAI* ai, Unit* boss)
{
    Player* bot = ai->GetBot();
    if (bot->IsCrowdControlled() || bot->IsNonMeleeSpellCast(false, false, true))
        return false;

    // Fear is a two-second cast with no interrupt flag. Use normal class abilities before control is lost.
    constexpr uint32 Fear = 68950;
    constexpr uint32 FearWard = 6346;
    bool const healer = PlayerbotAI::IsHeal(bot);
    if (bot->getClass() == CLASS_DRUID && healer && boss->FindCurrentSpellBySpellId(Fear) &&
        ai->CanCastSpell("barkskin", bot) && ai->CastSpell("barkskin", bot))
        return true;

    if (bot->getClass() != CLASS_PRIEST && bot->getClass() != CLASS_SHAMAN &&
        !(bot->getClass() == CLASS_DRUID && healer))
        return false;

    Player* recipient = healer ? bot : nullptr;
    for (Player* member : ai->GetAllPlayersInGroup())
    {
        if (!member || !member->IsAlive() || !member->IsInMap(bot))
            continue;
        if (healer && member->HealthBelowPct(65))
            return false;
        if (PlayerbotAI::IsHeal(member))
            recipient = member;
    }

    if (bot->getClass() == CLASS_PRIEST && recipient && !recipient->HasAura(FearWard) &&
        ai->CanCastSpell("fear ward", recipient))
        return ai->CastSpell("fear ward", recipient);

    if (bot->getClass() == CLASS_SHAMAN && boss->FindCurrentSpellBySpellId(Fear) &&
        !ai->GetAiObjectContext()->GetValue<bool>("has totem", "tremor totem")->Get() &&
        ai->CanCastSpell("tremor totem", bot))
        return ai->CastSpell("tremor totem", bot);

    // A pre-cast Rejuvenation keeps ticking through the three seconds of forced movement.
    return bot->getClass() == CLASS_DRUID && bot->GetPowerPct(POWER_MANA) > 35.0f &&
           !ai->HasAura("rejuvenation", bot) && ai->CanCastSpell("rejuvenation", bot) &&
           ai->CastSpell("rejuvenation", bot);
}
}  // namespace

bool InterruptSoulguardAction::Execute(Event /*event*/)
{
    char const* interrupt = SoulguardInterrupt(bot);
    Unit* caster = interrupt ? EngagedSoulguard(botAI, interrupt) : nullptr;
    return caster && botAI->CastSpell(interrupt, caster);
}

bool FocusSoulguardAction::Execute(Event /*event*/)
{
    if (PlayerbotAI::IsTank(bot) || !PlayerbotAI::IsDps(bot))
        return false;

    Unit* focus = EngagedSoulguard(botAI);
    return focus && AI_VALUE(Unit*, "current target") != focus && Attack(focus);
}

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
        // Fear can push a caster out of the storm while Magic's Bane is due. Give casters
        // room to run before the first pulse, preserving the minimum range for hunters.
        bool const healer = PlayerbotAI::IsHeal(bot);
        bool const melee = PlayerbotAI::IsMelee(bot);
        bool const center = healer || (!melee && bot->getClass() != CLASS_HUNTER);
        float const distance = bot->GetExactDist2d(boss);
        if (center ? distance <= 3.0f : (distance <= 8.5f && (!melee || bot->IsWithinMeleeRange(boss))))
            return PrepareForSoulstormFear(botAI, boss);
        if (!IsMovingAllowed() || (center && distance <= 8.5f && bot->IsNonMeleeSpellCast(false)))
            return false;

        float const angle = boss->GetAngle(bot);
        float const radius = center ? 1.5f : (melee ? 3.0f : 7.0f);
        float const x = boss->GetPositionX() + radius * std::cos(angle);
        float const y = boss->GetPositionY() + radius * std::sin(angle);
        return MoveTo(
            bot->GetMapId(), x, y, boss->GetPositionZ(), false, false, true, false,
            healer && distance > 8.5f ? MovementPriority::MOVEMENT_FORCED : MovementPriority::MOVEMENT_COMBAT);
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

bool DevourerOfSoulsAction::LeaveWell()
{
    Unit* well = ForgeOfSouls::NearbyWell(bot);
    return well && StepOutOfArea(well->GetPosition(), 4.5f);
}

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
    bool const sweep = ForgeOfSouls::Sweeps(boss);
    if (!sweep || !boss->HasInArc(1.25f * halfCircle, bot))
    {
        // The boss can turn after the windup. Do not finish a long run into the new beam.
        if (sweep && bot->isMoving() && bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
        {
            float x, y, z;
            if (bot->GetMotionMaster()->GetDestination(x, y, z))
            {
                Position const destination(x, y, z);
                if (boss->GetPosition().HasInArc(1.25f * halfCircle, &destination))
                {
                    bot->StopMoving();
                    return true;
                }
            }
        }

        // The well pulses for four yards, even while the boss channels Mirrored Soul.
        if (LeaveWell())
            return true;

        if (ForgeOfSouls::CastingPhantomBlast(boss) && !PlayerbotAI::IsHeal(bot) &&
            !bot->IsNonMeleeSpellCast(false, false, true) && !bot->IsCrowdControlled() &&
            DungeonGuide::HasActiveParty(botAI))
            if (char const* interrupt = SoulguardInterrupt(bot))
                if (botAI->IsInterruptableSpellCasting(boss, interrupt) && botAI->CanCastSpell(interrupt, boss) &&
                    botAI->CastSpell(interrupt, boss))
                    return true;

        if (!ForgeOfSouls::MirrorsDamage(boss) && !PlayerbotAI::IsHeal(bot) && !AI_VALUE(Unit*, "current target"))
            return EncounterHelpers::SelectTarget(botAI, boss);

        return stopped;
    }

    // Leave the beam during its windup. An exposed caster cannot safely finish a long cast.
    if (bot->IsNonMeleeSpellCast(false, false, true))
        bot->InterruptNonMeleeSpells(false);

    float const side = boss->GetRelativeAngle(bot) <= halfCircle ? 1.0f : -1.0f;
    // From range a straight run to the rear passes through several ticks along the beam.
    // Cross its edge first. Use the usual rear flank if the platform blocks the sidestep.
    if (boss->GetExactDist2d(bot) > 12.0f && boss->HasInArc(0.6f * halfCircle, bot))
    {
        float const lateral = boss->GetOrientation() + side * 0.5f * halfCircle;
        float sx = bot->GetPositionX() + 10.0f * std::cos(lateral);
        float sy = bot->GetPositionY() + 10.0f * std::sin(lateral);
        float sz = bot->GetPositionZ();
        if (bot->GetMap()->CheckCollisionAndGetValidCoords(bot, bot->GetPositionX(), bot->GetPositionY(),
                                                          bot->GetPositionZ(), sx, sy, sz) &&
            std::abs(sz - bot->GetPositionZ()) < 2.0f && bot->GetExactDist2d(sx, sy) > 6.0f &&
            boss->GetExactDist2d(sx, sy) < 38.0f && bot->IsWithinLOS(sx, sy, sz + 1.0f) &&
            MoveTo(bot->GetMapId(), sx, sy, sz, false, false, true, false, MovementPriority::MOVEMENT_FORCED, true))
            return true;
    }

    float const angle = boss->GetOrientation() + side * flankAngle;
    float const x = boss->GetPositionX() + flankRange * std::cos(angle);
    float const y = boss->GetPositionY() + flankRange * std::sin(angle);
    return MoveTo(bot->GetMapId(), x, y, boss->GetPositionZ(), false, false, true, false,
                  MovementPriority::MOVEMENT_FORCED, true) ||
           stopped;
}
