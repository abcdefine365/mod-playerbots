/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonFormation.h"

#include <algorithm>
#include <cmath>
#include <list>

#include "CellImpl.h"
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
#include "Timer.h"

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
}  // namespace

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
    if (state.Moved && getMSTimeDiff(state.Moved, now) < (bot == healer ? 1800u : 6500u))
        return false;
    Unit* target = tank->GetVictim();
    if (!target || !target->IsCreature() || !target->IsAlive() || !target->IsInCombat() ||
        target->HasBreakableByDamageCrowdControlAura())
        return false;
    if (target->IsNonMeleeSpellCast(false) && target->ToCreature()->IsDungeonBoss())
        return false;
    if (bot == healer)
        return Cover(bot, state, tank, party);
    if (bot == tank && !target->ToCreature()->IsDungeonBoss())
        return Anchor(bot, state, target, healer, party);
    return false;
}

}  // namespace DungeonFormation
