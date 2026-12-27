/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "OCActions.h"

#include <algorithm>
#include <cmath>
#include <list>

#include "DungeonMount.h"
#include "LastSpellCastValue.h"
#include "OCTriggers.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool AvoidUnstableSphereAction::Execute(Event /*event*/)
{
    if (!botAI->CanMove() || bot->GetVehicle() || bot->IsFalling())
        return false;

    // Spheres wander for ten seconds. Their timer then warns of a twelve-yard blast at eighteen seconds.
    constexpr float clearance = 13.5f;
    std::list<Creature*> spheres;
    bot->GetCreatureListWithEntryInGrid(spheres, NPC_UNSTABLE_SPHERE, 29.0f);
    spheres.remove_if(
        [](Creature* sphere)
        {
            Aura* timer = sphere->GetAura(SPELL_UNSTABLE_SPHERE_TIMER);
            return !sphere->IsAlive() || !timer || timer->GetDuration() > 4500;
        });
    if (spheres.empty())
        return false;

    auto distance = [this](Creature* sphere) { return bot->GetExactDist2d(sphere); };
    Creature* nearest = *std::min_element(spheres.begin(), spheres.end(),
                                          [distance](Creature* a, Creature* b) { return distance(a) < distance(b); });
    if (distance(nearest) >= clearance)
        return false;

    // Choose a short way out of overlapping blasts. A negative MoveAway distance moves toward the sphere.
    float const away = nearest->GetAngle(bot);
    float const z = bot->GetPositionZ();
    for (float step : {5.0f, 9.5f, 14.0f})
    {
        for (int side : {0, 1, -1, 2, -2, 3, -3, 4})
        {
            float const angle = away + side * static_cast<float>(M_PI_4);
            float const x = bot->GetPositionX() + step * std::cos(angle);
            float const y = bot->GetPositionY() + step * std::sin(angle);
            if (std::any_of(spheres.begin(), spheres.end(),
                            [x, y](Creature* sphere) { return sphere->GetExactDist2d(x, y) < clearance; }))
                continue;

            float const floor = bot->GetMapHeight(x, y, z + 2.0f, true, 5.0f);
            if (!std::isfinite(floor) || std::abs(z - floor) > 2.0f || !bot->IsWithinLOS(x, y, floor + 1.0f))
                continue;

            return MoveTo(bot->GetMapId(), x, y, floor, false, false, true, false, MovementPriority::MOVEMENT_FORCED);
        }
    }

    return false;
}

bool OccFlyDrakeAction::Execute(Event /*event*/)
{
    if (!DungeonMount::Riding(bot))
        return false;

    Unit* drake = bot->GetVehicleBase();
    if (Creature* boss = DungeonMount::EregosTarget(bot); boss && boss->HasAura(SPELL_PLANAR_SHIFT))
    {
        // Climb together while the anomalies converge, then return to casting range.
        Position retreat(1100.0f, 1050.0f, 720.0f);
        DungeonMount::Approach(drake, retreat);
        return true;
    }

    Player* master = botAI->GetMaster();
    if (!master || !botAI->HasGameClientMaster() || !bot->IsInMap(master) || !DungeonMount::Riding(master))
        return false;

    Unit* masterVehicle = master->GetVehicleBase();
    if (drake->GetExactDist(masterVehicle) < 20.0f)
        return false;

    float angle = botAI->GetGroupSlotIndex(bot) * (2 * M_PI - M_PI_2) / 5 + M_PI_2;
    drake->GetMotionMaster()->MoveFollow(masterVehicle, 12.0f, angle);
    drake->SendMovementFlagUpdate();
    return true;
}

bool OccDrakeAttackAction::Execute(Event /*event*/)
{
    if (!DungeonMount::Riding(bot))
        return false;

    Unit* vehicleBase = bot->GetVehicleBase();
    // The core kills a rider on hitting a grounded hostile with a non-area drake spell.
    auto valid = [vehicleBase](Unit* unit)
    {
        return unit && unit->IsInWorld() && unit->IsInMap(vehicleBase) && unit->IsAlive() && unit->CanFly() &&
               unit->IsInCombat() && vehicleBase->IsValidAttackTarget(unit) && !unit->HasAura(SPELL_PLANAR_SHIFT);
    };

    Unit* target = DungeonMount::EregosTarget(bot);
    if (!valid(target))
        target = AI_VALUE(Unit*, "current target");

    if (!valid(target))
    {
        target = nullptr;
        for (ObjectGuid const& guid : AI_VALUE(GuidVector, "possible targets"))
        {
            Unit* unit = botAI->GetUnit(guid);
            if (!valid(unit))
                continue;

            target = unit;
            break;
        }
    }

    return target ? AttackFlying(target) : DungeonMount::FinishLanding(botAI);
}

bool OccDrakeAttackAction::AttackFlying(Unit* target)
{
    Unit* vehicleBase = bot->GetVehicleBase();
    if (!vehicleBase || !target || !target->IsInMap(vehicleBase) || !target->IsAlive() || !target->CanFly() ||
        !target->IsInCombat() || !vehicleBase->IsValidAttackTarget(target) || target->HasAura(SPELL_PLANAR_SHIFT))
        return false;

    if (vehicleBase->GetExactDist(target) > 52.0f)
    {
        DungeonMount::Approach(vehicleBase, target->GetPosition());
        return true;
    }

    if (vehicleBase->isMoving())
        vehicleBase->StopMoving();

    if (!vehicleBase->HasInArc(CAST_ANGLE_IN_FRONT, target))
    {
        vehicleBase->SetFacingToObject(target);
        return true;
    }

    switch (vehicleBase->GetEntry())
    {
        case NPC_AMBER_DRAKE:
            return AmberDrakeAction(vehicleBase, target);
        case NPC_EMERALD_DRAKE:
            return EmeraldDrakeAction(vehicleBase, target);
        case NPC_RUBY_DRAKE:
            return RubyDrakeAction(vehicleBase, target);
        default:
            return false;
    }
}

bool OccDrakeAttackAction::CastDrakeSpellAction(Unit* target, uint32 spellId, uint32 cooldown)
{
    Unit* vehicleBase = bot->GetVehicleBase();
    if (vehicleBase && vehicleBase->HasSpell(spellId) && botAI->CanCastVehicleSpell(spellId, target) &&
        botAI->CastVehicleSpell(spellId, target))
    {
        if (cooldown && bot->GetVehicleBase() == vehicleBase &&
            vehicleBase->GetSpellHistory()->GetRemainingCooldown(spellId) < cooldown)
            vehicleBase->GetSpellHistory()->AddCooldown(spellId, 0, Milliseconds(cooldown));
        return true;
    }
    return false;
}

bool OccDrakeAttackAction::AmberDrakeAction(Unit* vehicleBase, Unit* target)
{
    // The third ability only unlocks on a fresh summon after Urom dies.
    if (!vehicleBase->HasSpell(SPELL_TEMPORAL_RIFT))
        return CastDrakeSpellAction(target, SPELL_SHOCK_LANCE, 0);

    Aura* shockCharges = target->GetAura(SPELL_SHOCK_CHARGE, vehicleBase->GetGUID());
    if (shockCharges && shockCharges->GetStackAmount() > 8)
    {
        // At 9 charges, better to detonate and re-channel rather than stacking the last charge due to gcd
        // If stacking Amber drakes, may need to drop this even lower as the charges stack so fast
        return CastDrakeSpellAction(target, SPELL_SHOCK_LANCE, 0);
    }

    // Deal with enrage after shock charges, as Stop Time adds 5 charges and they may get wasted
    if (target->HasAura(SPELL_ENRAGED_ASSAULT) && !target->HasAura(SPELL_STOP_TIME) &&
        !vehicleBase->GetSpellHistory()->HasCooldown(SPELL_STOP_TIME))
    {
        return CastDrakeSpellAction(target, SPELL_STOP_TIME, 60 * IN_MILLISECONDS);
    }

    if (!vehicleBase->FindCurrentSpellBySpellId(SPELL_TEMPORAL_RIFT))
    {
        return CastDrakeSpellAction(target, SPELL_TEMPORAL_RIFT, 0);
    }

    return false;
}

bool OccDrakeAttackAction::EmeraldDrakeAction(Unit* vehicleBase, Unit* target)
{
    Aura* poisonStacks = target->GetAura(SPELL_LEECHING_POISON, vehicleBase->GetGUID());
    if (!poisonStacks || (poisonStacks->GetStackAmount() < 3 || poisonStacks->GetDuration() < 4000))
    {
        return CastDrakeSpellAction(target, SPELL_LEECHING_POISON, 0);
    }

    if (!vehicleBase->GetSpellHistory()->HasCooldown(SPELL_TOUCH_THE_NIGHTMARE) &&
        (!target->HasAura(SPELL_TOUCH_THE_NIGHTMARE) || vehicleBase->HealthAbovePct(90)))
    {
        return CastDrakeSpellAction(target, SPELL_TOUCH_THE_NIGHTMARE, 10000);
    }

    Unit* healingTarget = nullptr;
    GuidVector members = AI_VALUE(GuidVector, "group members");
    for (auto& member : members)
    {
        Unit* unit = botAI->GetUnit(member);
        if (!unit || bot->GetGUID() == member)
        {
            continue;
        }

        Unit* drake = unit->GetVehicleBase();
        if (!drake || !drake->IsAlive() || !drake->IsInMap(vehicleBase) || drake->IsFullHealth() ||
            !drake->EntryEquals(NPC_AMBER_DRAKE, NPC_EMERALD_DRAKE, NPC_RUBY_DRAKE))
            continue;

        if (!healingTarget || drake->GetHealthPct() < healingTarget->GetHealthPct() - 15.0f)
        {
            healingTarget = drake;
        }
    }

    Spell* currentSpell = vehicleBase->FindCurrentSpellBySpellId(SPELL_DREAM_FUNNEL);
    if (healingTarget && vehicleBase->HasSpell(SPELL_DREAM_FUNNEL))
    {
        if (!currentSpell || currentSpell->m_targets.GetUnitTarget() != healingTarget)
        {
            float distance = vehicleBase->GetExactDist(healingTarget);
            float range = 55.0f;
            if (distance > range)
            {
                DungeonMount::Approach(vehicleBase, healingTarget->GetPosition());
                return true;
            }
            return CastDrakeSpellAction(healingTarget, SPELL_DREAM_FUNNEL, 0);
        }
    }
    // Fill GCDs with Leeching Poison to refresh timer, rather than idling
    if (!currentSpell)
    {
        return CastDrakeSpellAction(target, SPELL_LEECHING_POISON, 0);
    }

    return false;
}

bool OccDrakeAttackAction::RubyDrakeAction(Unit* vehicleBase, Unit* target)
{
    Aura* evasiveCharges = vehicleBase->GetAura(SPELL_EVASIVE_CHARGES);
    Aura* evasiveManeuvers = vehicleBase->GetAura(SPELL_EVASIVE_MANEUVERS);

    if (evasiveCharges)
    {
        if (evasiveManeuvers && !vehicleBase->GetSpellHistory()->HasCooldown(SPELL_MARTYR) &&
            evasiveManeuvers->GetDuration() > 10000 && evasiveCharges->GetStackAmount() >= 5)
        {
            return CastDrakeSpellAction(vehicleBase, SPELL_MARTYR, 10000);
        }

        if (!vehicleBase->GetSpellHistory()->HasCooldown(SPELL_EVASIVE_MANEUVERS) &&
            evasiveCharges->GetStackAmount() >= 10)
        {
            return CastDrakeSpellAction(vehicleBase, SPELL_EVASIVE_MANEUVERS, 5000);
        }
    }

    return CastDrakeSpellAction(target, SPELL_SEARING_WRATH, 0);
}

bool AvoidArcaneExplosionAction::Execute(Event /*event*/)
{
    if (!FindThreatTarget(bot, "mage-lord urom"))
    {
        return false;
    }

    Position const* closestPos = nullptr;

    for (auto& position : uromSafePositions)
    {
        if (!closestPos || bot->GetExactDist(position) < bot->GetExactDist(closestPos))
        {
            closestPos = &position;
        }
    }

    if (!closestPos)
    {
        return false;
    }

    return MoveNear(bot->GetMapId(), closestPos->GetPositionX(), closestPos->GetPositionY(), closestPos->GetPositionZ(),
                    2.0f, MovementPriority::MOVEMENT_COMBAT);
}

bool TimeBombSpreadAction::Execute(Event /*event*/)
{
    float radius = 10.0f;
    float distanceExtra = 2.0f;

    GuidVector members = AI_VALUE(GuidVector, "group members");
    for (auto& member : members)
    {
        if (bot->GetGUID() == member)
        {
            continue;
        }

        Unit* unit = botAI->GetUnit(member);
        if (unit && bot->GetExactDist2d(unit) < radius)
        {
            return MoveAway(unit, radius + distanceExtra - bot->GetExactDist2d(unit));
        }
    }
    return false;
}
