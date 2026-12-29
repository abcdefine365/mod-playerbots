/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonFormation.h"

#include <algorithm>
#include <cmath>
#include <list>

#include "AiObjectContext.h"
#include "CellImpl.h"
#include "CombatManager.h"
#include "Creature.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Map.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "MovementTypedefs.h"
#include "PathGenerator.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Spell.h"
#include "SpellMgr.h"
#include "Timer.h"
#include "UKTriggers.h"

namespace DungeonFormation
{
namespace
{
using GroupView = std::span<Player* const>;

bool Sight(Unit* unit, Position const& p)
{
    return unit->IsWithinLOS(p.GetPositionX(), p.GetPositionY(), p.GetPositionZ() + 1.5f);
}

Position Offset(Player* bot, Unit* center, float angle, float radius)
{
    float const x = center->GetPositionX() + radius * std::cos(angle);
    float const y = center->GetPositionY() + radius * std::sin(angle);
    return {x, y, bot->GetMap()->GetHeight(bot->GetPhaseMask(), x, y, bot->GetPositionZ() + 2.0f, true, 6.0f)};
}

// Collect only when a move is needed. Every sample must stay clear of a fresh pull.
class LocalStep
{
public:
    LocalStep(Player* bot, State& state, GroupView party) : Bot(bot), Motion(state), Party(party)
    {
        Acore::AnyUnfriendlyUnitInObjectRangeCheck check(bot, bot, 35.0f);
        Acore::UnitListSearcher<Acore::AnyUnfriendlyUnitInObjectRangeCheck> searcher(bot, Unsafe, check);
        Cell::VisitObjects(bot, searcher, 35.0f);
        Unsafe.remove_if(
            [](Unit* u)
            {
                return !u->IsCreature() || !u->IsAlive() ||
                       (u->IsInCombat() && !u->HasBreakableByDamageCrowdControlAura());
            });
    }

    bool Clear(Position const& p) const
    {
        if (!std::isfinite(p.GetPositionZ()) || std::abs(Bot->GetPositionZ() - p.GetPositionZ()) > 3.0f)
            return false;
        for (Unit* unit : Unsafe)
            if (!SafeApproach(unit->GetExactDist(Bot), unit->GetExactDist(p),
                              unit->IsInCombat() ? 6.0f : unit->ToCreature()->GetAttackDistance(Bot)))
                return false;

        for (Player* member : Party)
            if (member != Bot && member->IsAlive() && member->GetExactDist(p) < 1.2f &&
                member->GetExactDist(p) <= member->GetExactDist(Bot) && (IsRealPlayer(member) || IsSelfBot(member)))
                return false;
        return true;
    }

    bool Move(Step order, Position const& p)
    {
        float const distance = Bot->GetExactDist(p);
        if (distance < 1.0f || distance > 10.5f || !Clear(p) || !Sight(Bot, p))
            return false;

        PathGenerator path(Bot);
        if (!path.CalculatePath(p.GetPositionX(), p.GetPositionY(), p.GetPositionZ(), false) ||
            path.GetPathType() != PATHFIND_NORMAL)
            return false;

        Movement::PointsArray const& nodes = path.GetPath();
        if (nodes.size() < 2 || p.GetExactDist(nodes.back().x, nodes.back().y, nodes.back().z) > 1.0f)
            return false;

        // Resample short legs so the escort generator cannot recalculate a two-point path.
        Movement::PointsArray points;
        points.push_back(nodes.front());
        float length = 0.0f;
        float const height = Bot->GetCollisionHeight();
        Map* map = Bot->GetMap();
        uint32 const phase = Bot->GetPhaseMask();
        for (size_t i = 1; i < nodes.size(); ++i)
        {
            auto const& start = nodes[i - 1];
            auto const diff = nodes[i] - start;
            length += diff.length();
            if (length > distance + 2.0f)
                return false;
            int const count = std::max(2, static_cast<int>(std::ceil(diff.length())));
            for (int j = 1; j <= count; ++j)
            {
                auto const next = start + diff * (float(j) / float(count));
                auto const& prev = points.back();
                float const z = map->GetHeight(phase, next.x, next.y, next.z + 1.5f, true, 4.0f);
                if (std::abs(next.z - z) > 1.0f || std::abs(prev.z - z) > 1.0f || !Clear({next.x, next.y, z}) ||
                    map->IsInWater(phase, next.x, next.y, z, height))
                    return false;
                for (float lift : {0.6f, height})
                    if (!map->isInLineOfSight(prev.x, prev.y, prev.z + lift, next.x, next.y, z + lift, phase,
                                              LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing))
                        return false;
                points.emplace_back(next.x, next.y, z);
            }
        }
        uint32 const old = Bot->movespline->GetId();
        Bot->GetMotionMaster()->MoveSplinePath(&points, FORCED_MOVEMENT_RUN);
        if (old == Bot->movespline->GetId() || Bot->movespline->Finalized())
            return false;
        Motion.Spline = Bot->movespline->GetId();
        Motion.Instance = Bot->GetInstanceId();
        Motion.Last = order;
        Motion.Moved = getMSTime();
        return true;
    }

private:
    Player* Bot;
    State& Motion;
    GroupView Party;
    std::list<Unit*> Unsafe;
};

bool Cover(Player* bot, State& state, Player* tank, GroupView party)
{
    float const distance = bot->GetExactDist(tank);
    bool const threat = !bot->getAttackers().empty();
    Step const order =
        Support({distance, bot->IsWithinLOSInMap(tank), tank->HealthBelowPct(93) || distance > 36.0f, threat});
    if (order == Step::Hold || distance > 75.0f || std::abs(bot->GetPositionZ() - tank->GetPositionZ()) > 9.0f)
        return false;
    if (order == Step::Retreat && distance < 33.0f && bot->IsWithinLOSInMap(tank) && tank->HealthBelowPct(65))
        return false;

    float const angle = bot->GetAngle(tank);
    LocalStep step(bot, state, party);
    for (float width : {3.5f, 6.0f, 9.0f})
    {
        if (distance > 39.0f && width < 8.0f)
            continue;
        for (float turn : {0.0f, 0.75f, -0.75f, 1.4f, -1.4f, 2.0f, -2.0f})
        {
            Position const point = Offset(bot, bot, angle + turn, width);
            float const gap = tank->GetExactDist(point);
            if (gap < 4.0f || (gap > 32.0f && gap > distance - 3.0f) ||
                (order == Step::Retreat && gap > distance - 2.0f) || !Sight(tank, point))
                continue;
            if (step.Move(order, point))
                return true;
        }
    }
    return false;
}

// Garfrost warns the selected player before the projectile lands. Draw the
// six-yard impact away from allies without moving an unmarked party member.
bool PlaceBoulder(Player* bot, State& state, Unit* boss, Player* tank, Player* healer, GroupView party)
{
    Spell* cast = boss->GetCurrentSpell(CURRENT_GENERIC_SPELL);
    if (!cast || cast->GetSpellInfo()->Id != 68788 || cast->m_targets.GetUnitTarget() != bot ||
        (bot == healer && tank->HealthBelowPct(65)) || bot->GetExactDist(boss) > 45.0f)
        return false;

    LocalStep step(bot, state, party);
    float const angle = boss->GetAngle(bot);
    for (float turn : {1.5f, -1.5f, 0.8f, -0.8f, 0.0f, 2.1f, -2.1f})
    {
        Position const p = Offset(bot, bot, angle + turn, 8.5f);
        Player* other = bot == healer ? tank : healer;
        if (other->GetExactDist(p) > 32.0f || !Sight(other, p) || !Sight(boss, p) ||
            (bot == tank && boss->GetExactDist(p) > 11.0f))
            continue;
        if (std::any_of(party.begin(), party.end(),
                        [&](Player* ally)
                        {
                            return ally != bot && ally->IsAlive() &&
                                   !ClearLanding(ally->GetExactDist2d(bot), ally->GetExactDist2d(p));
                        }))
            continue;
        if (step.Move(Step::Boulder, p))
            return true;
    }
    return false;
}

// A boulder can hide the next forge after Garfrost jumps. A player without a
// visible victim may already be in the non-combat engine while still in combat.
bool RejoinForge(Player* bot, State& state, Unit* anchor, GroupView party)
{
    float const gap = bot->GetExactDist(anchor);
    if (gap > 80.0f || gap < 4.0f || std::abs(bot->GetPositionZ() - anchor->GetPositionZ()) > 8.0f)
        return false;

    LocalStep step(bot, state, party);
    float const angle = bot->GetAngle(anchor);
    // Prefer sight in a single leg. Allow a shorter approach around a wide rock
    // only when the endpoint is closer, so blind side steps cannot oscillate.
    for (bool sight : {true, false})
        for (float width : {8.0f, 4.0f})
            for (float turn : {0.0f, 0.7f, -0.7f, 1.35f, -1.35f, 1.8f, -1.8f})
            {
                Position const p = Offset(bot, bot, angle + turn, width);
                float const next = anchor->GetExactDist(p);
                if (next < 4.0f || next > gap + 3.0f || (gap > 32.0f && next > gap - 2.0f) ||
                    (!sight && next > gap - 1.0f) || Sight(anchor, p) != sight)
                    continue;
                if (step.Move(Step::Rejoin, p))
                    return true;
            }
    return false;
}

bool Anchor(Player* tank, State& state, Unit* target, Player* healer, GroupView party)
{
    if (target->GetVictim() != tank || target->isMoving() || !tank->IsWithinMeleeRange(target) ||
        tank->HealthBelowPct(80) || !healer->IsWithinLOSInMap(tank) || healer->GetExactDist(tank) > 29.0f)
        return false;

    unsigned threats = 0, facing = 0, exposed = 0;
    for (Unit* enemy : tank->getAttackers())
        if (enemy->IsAlive() && enemy->IsCreature() && enemy->IsWithinMeleeRange(tank))
        {
            ++threats;
            facing += tank->HasInArc(float(M_PI), enemy);
        }
    for (Player* member : party)
        if (member != tank && member->IsAlive() && member->GetExactDist(target) < 12.0f &&
            target->HasInArc(1.8f, member))
            ++exposed;
    if (KeepAnchor(threats, facing, !target->IsNonMeleeSpellCast(false)) || !exposed || threats > 3)
        return false;

    LocalStep step(tank, state, party);
    float const angle = target->GetAngle(healer);
    float const reach = std::clamp(tank->GetMeleeRange(target) - 1.0f, 2.5f, 4.0f);
    for (float turn : {float(M_PI), 2.4f, -2.4f})
    {
        Position const p = Offset(tank, target, angle + turn, reach);
        if (!Sight(healer, p) || healer->GetExactDist(p) > 31.0f || !Sight(target, p))
            continue;
        // Move the victim to change the actual enemy facing. Keep all melee attackers in front.
        bool safe = true;
        for (Unit* enemy : tank->getAttackers())
            if (enemy->IsAlive() && enemy->IsWithinMeleeRange(tank) &&
                (enemy->GetExactDist(p) > tank->GetMeleeRange(enemy) ||
                 std::cos(p.GetAngle(target) - p.GetAngle(enemy)) < 0.0f))
                safe = false;
        for (Player* member : party)
            if (member != tank && member->IsAlive() && member->GetExactDist(target) < 12.0f &&
                std::cos(target->GetAngle(&p) - target->GetAngle(member)) > 0.5f)
                safe = false;
        if (safe && step.Move(Step::Anchor, p))
            return true;
    }
    return false;
}
float Room(Player* bot, GroupView party, Position const& p)
{
    float result = 30.0f;
    for (Player* ally : party)
        if (ally != bot && ally->IsAlive())
            result = std::min(result, ally->GetExactDist(p));
    return result;
}

bool Stable(State& state, Unit* victim, uint32 now)
{
    auto const id = victim->GetGUID().GetRawValue();
    if (victim->isMoving() || state.Focus != id || std::cos(state.Facing - victim->GetOrientation()) < 0.86f)
    {
        state.Focus = id;
        state.Settled = now;
        state.Facing = victim->GetOrientation();
        return false;
    }
    return getMSTimeDiff(state.Settled, now) >= 900;
}

bool SafeQuarter(Player* bot, Unit* target, Player* tank, Position const& p)
{
    if (!Sight(target, p))
        return false;
    for (Unit* enemy : tank->getAttackers())
        if (enemy != target && enemy->IsAlive() && enemy->GetExactDist(p) < bot->GetMeleeRange(enemy) + 1.0f &&
            std::cos(enemy->GetAngle(&p) - enemy->GetOrientation()) > 0.0f)
            return false;
    return true;
}

bool Melee(Player* bot, State& state, Unit* target, Player* tank, GroupView party, bool flank)
{
    float const cosine = std::cos(target->GetOrientation() - target->GetAngle(bot));
    if (!bot->IsWithinMeleeRange(target) || !RearNeeded(cosine, target->GetVictim() == bot, true, flank))
        return false;
    float const reach = std::clamp(bot->GetMeleeRange(target) - 1.0f, 2.0f, 4.0f);
    float const angle = flank ? 1.92f : 2.40f;
    Position left = Offset(bot, target, target->GetOrientation() + angle, reach);
    Position right = Offset(bot, target, target->GetOrientation() - angle, reach);
    auto score = [&](Position const& p) { return bot->GetExactDist(p) - std::min(3.0f, Room(bot, party, p)); };
    if (score(right) < score(left))
        std::swap(left, right);

    LocalStep step(bot, state, party);
    for (Position const& p : {left, right})
        if (target->GetExactDist(p) < bot->GetMeleeRange(target) && SafeQuarter(bot, target, tank, p) &&
            step.Move(Step::Rear, p))
            return true;
    return false;
}

bool Ranged(Player* bot, State& state, Player* healer, Unit* target, GroupView party)
{
    float const distance = target->GetExactDist(bot);
    float const minimum = bot->getClass() == CLASS_HUNTER ? HunterFloor(bot, target) : 0.0f;
    float const room = Room(bot, party, bot->GetPosition());
    if (!LeaveLane(target->GetVictim() == bot, true, room, distance, minimum) || distance > 29.0f ||
        !bot->IsWithinLOSInMap(target) || !healer->IsWithinLOSInMap(bot))
        return false;

    auto const iterator = std::find(party.begin(), party.end(), bot);
    float const side = (iterator - party.begin()) % 2 ? -1.0f : 1.0f;
    float const radius = std::max({7.0f, minimum + 1.5f, std::min(27.0f, target->GetExactDist2d(bot))});
    float const bearing = target->GetAngle(bot);
    LocalStep step(bot, state, party);
    for (float shift : {side, -side, 1.5f * side, -1.5f * side})
    {
        // Prefer retaining the current attack distance. A narrow lane can be shared.
        Position const p = Offset(bot, target, bearing + shift * 5.0f / radius, radius);
        if (target->GetExactDist(p) <= minimum || Room(bot, party, p) < 3.5f || healer->GetExactDist(p) > 32.0f ||
            !Sight(healer, p) || !Sight(target, p))
            continue;
        if (step.Move(Step::Lane, p))
            return true;
    }
    return false;
}
}  // namespace

float HunterFloor(Player* bot, Unit* target)
{
    constexpr uint32 autoShot = 75;
    SpellInfo const* shot = sSpellMgr->GetSpellInfo(autoShot);
    if (!shot || !shot->RangeEntry)
        return bot->GetMeleeRange(target);
    return ShotFloor(bot->GetSpellMinRangeForTarget(target, shot), shot->RangeEntry->Flags == SPELL_RANGE_RANGED,
                     bot->GetMeleeRange(target), bot->GetCombatReach() + target->GetCombatReach());
}

void Finish(Player* bot, State& state)
{
    if (state.Spline && state.Instance == bot->GetInstanceId() && state.Spline == bot->movespline->GetId() &&
        !bot->movespline->Finalized() && !bot->IsFalling() && !bot->GetVehicle() && !bot->GetTransport() &&
        bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == ESCORT_MOTION_TYPE)
        bot->StopMoving();
    state = {};
}

bool Adjust(PlayerbotAI* ai, State& state, Player* tank, Player* healer, GroupView party)
{
    Player* bot = ai->GetBot();
    if (!tank->IsAlive() || !healer->IsAlive() || !tank->IsInCombat() || bot->GetMapId() == 578 ||
        bot->GetMapId() == 650 || tank->GetVehicle() || tank->GetTransport())
        return false;
    uint32 const now = getMSTime();
    if (bot->GetMapId() == 658 && (state.Last != Step::Boulder || getMSTimeDiff(state.Moved, now) >= 3000u))
    {
        // The tank may still be clearing the pack when the first throw starts.
        for (auto const& ref : bot->GetCombatManager().GetPvECombatRefs())
        {
            Unit* enemy = ref.second->GetOther(bot);
            if (enemy && enemy->GetEntry() == 36494 && enemy->IsAlive() && enemy->IsInMap(bot) &&
                PlaceBoulder(bot, state, enemy, tank, healer, party))
                return true;
        }
    }
    bool const recovery = bot == healer || state.Last == Step::Rejoin || state.Last == Step::Boulder;
    if (state.Moved && getMSTimeDiff(state.Moved, now) < (recovery ? 1800u : 6500u))
        return false;
    Unit* target = tank->GetVictim();
    if (!target || !target->IsCreature() || !target->IsAlive() || !target->IsInCombat() ||
        target->HasBreakableByDamageCrowdControlAura())
        return false;
    Shape const shape =
        FormationFor(target->GetEntry(), target->ToCreature()->IsDungeonBoss(), target->IsNonMeleeSpellCast(false));
    if (shape == Shape::Script || (shape == Shape::Front && Ingvar::NearbyAxe(bot, target)) ||
        (shape == Shape::Flank && bot->GetAuraCount(48095) >= 2))
        return false;
    if (bot == healer)
    {
        if (Cover(bot, state, tank, party))
            return true;
        // A tank standing inside a newly thrown rock can be invisible from every nearby
        // point. In healing range, Cover already tried the visible endpoints. Do not keep
        // closing the gap blindly and interrupting opportunities to cast.
        return shape == Shape::Shelter && bot->GetExactDist(tank) > 32.0f && !bot->IsWithinLOSInMap(tank) &&
               RejoinForge(bot, state, tank, party);
    }
    if (shape == Shape::Shelter && bot != tank && target->GetVictim() == tank && bot->getAttackers().empty())
    {
        unsigned const stacks = std::max(bot->GetAuraCount(70336), bot->GetAuraCount(68786));
        return LeaveShelter(stacks, bot->IsWithinLOSInMap(target), bot->GetExactDist(target),
                            bot->GetVictim() != nullptr) &&
               RejoinForge(bot, state, target, party);
    }
    if (bot == tank && (shape == Shape::Pack || shape == Shape::Front))
        return Anchor(bot, state, target, healer, party);
    if (bot == tank || shape == Shape::Shelter || target->GetVictim() != tank || !bot->getAttackers().empty() ||
        !Stable(state, target, now))
        return false;
    Unit* victim = bot->GetVictim();
    if (!victim)
        victim = ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();
    if (victim != target)
        return false;
    if (PlayerbotAI::IsRanged(bot, true))
        return shape == Shape::Pack && Ranged(bot, state, healer, target, party);
    return Melee(bot, state, target, tank, party, shape == Shape::Flank);
}

}  // namespace DungeonFormation
