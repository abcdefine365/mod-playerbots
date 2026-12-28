/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "AKActions.h"

#include <algorithm>
#include <cmath>
#include <list>
#include <vector>

#include "AKTriggers.h"
#include "Creature.h"
#include "DungeonGuide.h"
#include "MotionMaster.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool AttackNadoxGuardianAction::Execute(Event /*event*/)
{
    Unit* target = FindThreatTarget(bot, "ahn'kahar guardian");
    if (!target || AI_VALUE(Unit*, "current target") == target)
    {
        return false;
    }
    return Attack(target);
}

bool AvoidTaldaramSphereAction::isUseful()
{
    return bot->IsInCombat() && botAI->CanMove() && !bot->GetVehicle() && !bot->IsFalling() &&
           DungeonGuide::HasActiveParty(botAI);
}

bool AvoidTaldaramSphereAction::Execute(Event /*event*/)
{
    // Spell 55926 triggers 55927 every 200 ms in an 18-yard radius. Leave room for the next tick.
    constexpr float danger = 20.0f;
    constexpr float maxStep = 22.0f;
    static std::vector<uint32> const entries = {30106, 31686, 31687};
    std::list<Creature*> spheres;
    bot->GetCreatureListWithEntryInGrid(spheres, entries, danger + maxStep);
    spheres.remove_if([](Creature* orb) { return !orb || !orb->IsAlive(); });
    float nearest = danger;
    for (Creature* orb : spheres)
        nearest = std::min(nearest, bot->GetExactDist2d(orb));
    if (nearest >= danger)
        return false;

    // Three spheres split at right angles. Prefer a gap between their paths over a retreat along one path.
    struct Path
    {
        float X, Y, Dx, Dy;
    };
    std::vector<Path> paths;
    for (Creature* orb : spheres)
    {
        float x, y, z;
        Path path{orb->GetPositionX(), orb->GetPositionY(), 0.0f, 0.0f};
        if (orb->GetMotionMaster()->GetDestination(x, y, z))
        {
            path.Dx = x - path.X;
            path.Dy = y - path.Y;
        }
        paths.push_back(path);
    }

    // Opposite exits can put the tank and healer over sixty yards apart during the next volley.
    // Prefer a reachable formation when several exits clear the damage radius.
    Player* anchor = nullptr;
    if (PlayerbotAI::IsTank(bot))
    {
        for (Player* member : botAI->GetAllPlayersInGroup())
            if (member && member != bot && member->IsAlive() && member->IsInMap(bot) && PlayerbotAI::IsHeal(member))
            {
                anchor = member;
                break;
            }
    }
    else
        anchor = DungeonGuide::Tank(bot);
    if (anchor && (!anchor->IsAlive() || !anchor->IsInMap(bot)))
        anchor = nullptr;

    Position best;
    float clearance = nearest;
    float bestScore = 0.0f;
    // Ranged players near the edge only need a short sidestep. Avoid dragging the group out of healing range.
    for (float step : {std::max(6.0f, maxStep - nearest), maxStep})
    {
        for (unsigned i = 0; i < 12; ++i)
        {
            float const angle = float(i) * float(M_PI) / 6.0f;
            float const x = bot->GetPositionX() + step * std::cos(angle);
            float const y = bot->GetPositionY() + step * std::sin(angle);
            float const z = bot->GetMapHeight(x, y, bot->GetPositionZ() + 2.0f, true, 6.0f);
            if (!std::isfinite(z) || std::abs(z - bot->GetPositionZ()) > 3.5f || !bot->IsWithinLOS(x, y, z))
                continue;

            float distance = danger + step;
            for (Path const& path : paths)
            {
                float const dx = x - path.X;
                float const dy = y - path.Y;
                float const lengthSq = path.Dx * path.Dx + path.Dy * path.Dy;
                float const t =
                    lengthSq > 0.1f ? std::clamp((dx * path.Dx + dy * path.Dy) / lengthSq, 0.0f, 1.0f) : 0.0f;
                distance = std::min(distance, std::hypot(dx - t * path.Dx, dy - t * path.Dy));
            }
            if (distance <= nearest + 1.0f)
                continue;

            float score = distance;
            if (distance >= danger)
            {
                // Safe exits always outrank partial improvements, even if the party is already split.
                score += 50.0f;
                if (anchor)
                {
                    float const separation = anchor->GetExactDist(x, y, z);
                    score -= std::min(25.0f, std::max(0.0f, separation - 24.0f));
                    if (!anchor->IsWithinLOS(x, y, z + 1.5f))
                        score -= 15.0f;
                }
            }
            if (score > bestScore)
            {
                bestScore = score;
                clearance = distance;
                best.Relocate(x, y, z);
            }
        }
        if (clearance >= danger || step == maxStep)
            break;
    }
    return clearance > nearest + 1.0f &&
           MoveTo(bot->GetMapId(), best.GetPositionX(), best.GetPositionY(), best.GetPositionZ(), false, false, true,
                  false, MovementPriority::MOVEMENT_COMBAT);
}

bool UseHealthyMushroomAction::Execute(Event /*event*/)
{
    auto const choice = AmanitarMushroomTrigger::Select(botAI);
    if (!choice.Target)
        return false;

    if (choice.Approach)
        return !bot->isMoving() && !bot->IsNonMeleeSpellCast(false) &&
               MoveTo(bot->GetMapId(), choice.Target->GetPositionX(), choice.Target->GetPositionY(),
                      choice.Target->GetPositionZ(), false, false, true, true, MovementPriority::MOVEMENT_COMBAT);

    return AI_VALUE(Unit*, "current target") != choice.Target && Attack(choice.Target, false);
}

bool AttackJedogaVolunteerAction::Execute(Event /*event*/)
{
    Unit* target = nullptr;
    GuidVector targets = AI_VALUE(GuidVector, "possible targets no los");

    for (auto i = targets.begin(); i != targets.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (unit && unit->GetEntry() == NPC_TWILIGHT_VOLUNTEER)
        {
            target = unit;
            break;
        }
    }

    if (!target || AI_VALUE(Unit*, "current target") == target)
    {
        return false;
    }
    return Attack(target);
}

bool AvoidShadowCrashAction::Execute(Event /*event*/)
{
    // Could check all enemy units in range as it's possible to pull multiple of these mobs.
    // They should really be killed 1 by 1, multipulls are messy so we just handle singles for now
    Unit* unit = FindThreatTarget(bot, "forgotten one");
    if (!unit) { return false; }

    float radius = 10.0f;
    float targetDist = radius + 2.0f;

    // Actively move if targeted by a shadow crash.
    // Spell check not needed, they don't have any other non-instant casts
    if (unit->HasUnitState(UNIT_STATE_CASTING))
    {
        // This doesn't seem to avoid casts very well, perhaps because this isn't checked while allies are casting.
        // The caster can lose its target before the spell finishes.
        if (Unit* victim = botAI->GetUnit(unit->GetTarget()))
        {
            float const distance = bot->GetExactDist2d(victim);
            if (distance < radius)
                return MoveAway(victim, targetDist - distance);
        }
    }

    // Otherwise ranged members passively spread, to avoid AoE overlap
    if (PlayerbotAI::IsMelee(bot)) { return false; }

    GuidVector members = AI_VALUE(GuidVector, "group members");
    for (auto& member : members)
    {
        Unit* unit = botAI->GetUnit(member);
        if (!unit || bot->GetGUID() == member)
        {
            continue;
        }
        float currentDist = bot->GetExactDist2d(unit);
        if (currentDist < radius)
        {
            return MoveAway(unit, targetDist - currentDist);
        }
    }
    return false;
}
