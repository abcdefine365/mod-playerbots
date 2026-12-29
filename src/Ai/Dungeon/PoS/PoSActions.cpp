/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "PoSActions.h"

#include <algorithm>
#include <cmath>

#include "DynamicObject.h"
#include "EncounterHelpers.h"
#include "Map.h"
#include "Playerbots.h"
#include "PoSTriggers.h"
#include "Spell.h"
#include "SpellAuras.h"
#include "ThreatHelpers.h"

bool IckAndKrickAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "ick");
    if (!boss)
        return false;

    std::vector<Unit*> orbs;
    bool orb = false;

    // First gather all orbs
    GuidVector npcs1 = AI_VALUE(GuidVector, "nearest hostile npcs");
    for (auto& npc : npcs1)
    {
        Unit* unit = botAI->GetUnit(npc);
        if (unit && unit->IsAlive() && unit->HasAura(SPELL_EXPLODING_ORB_VISUAL))
        {
            orb = true;
            break;
        }
    }

    Spell* mark = boss->FindCurrentSpellBySpellId(SPELL_PURSUIT);
    bool const pursuit = bot->HasAura(SPELL_PURSUIT) || (mark && mark->m_targets.GetUnitTarget() == bot);
    bool poisonNova = boss->HasUnitState(UNIT_STATE_CASTING) && (boss->FindCurrentSpellBySpellId(SPELL_POISON_NOVA_POS) || boss->FindCurrentSpellBySpellId(SPELL_POISON_NOVA_POS_HC));
    bool explosiveBarrage = orb || (boss->HasUnitState(UNIT_STATE_CASTING) && (boss->FindCurrentSpellBySpellId(SPELL_EXPLOSIVE_BARRAGE_ICK) || boss->FindCurrentSpellBySpellId(SPELL_EXPLOSIVE_BARRAGE_KRICK)));
    bool isTank = PlayerbotAI::IsTank(bot);

    if (poisonNova && PoisonNova(poisonNova, boss))
        return true;

    if (pursuit && Pursuit(pursuit, boss))
        return true;

    if (explosiveBarrage && ExplosiveBarrage(boss))
        return true;

    if (boss->GetEntry() == NPC_ICK && boss->IsInCombat())
        for (uint32 spell : {SPELL_KRICK_WASTE, SPELL_KRICK_WASTE_HC})
            if (Aura* waste = bot->GetAura(spell))
                return LeavePool(boss, waste);

    if (isTank && boss->GetVictim() == bot && !mark && !pursuit && !poisonNova && !explosiveBarrage)
    {
        if (TankPosition(boss))
            return true;
    }

    return false;
}

bool IckAndKrickAction::TankPosition(Unit* boss)
{
    if (botAI->HasAggro(boss))
    {
        float distance = bot->GetExactDist2d(ICKANDKRICK_TANK_POSITION.GetPositionX(), ICKANDKRICK_TANK_POSITION.GetPositionY());
        if (distance > 7.0f)
        {
            // Calculate direction vector
            float dirX = ICKANDKRICK_TANK_POSITION.GetPositionX() - bot->GetPositionX();
            float dirY = ICKANDKRICK_TANK_POSITION.GetPositionY() - bot->GetPositionY();
            float length = sqrt(dirX * dirX + dirY * dirY);
            dirX /= length;
            dirY /= length;

            // Move in increments of 3.0f
            float moveX = bot->GetPositionX() + dirX * 3.0f;
            float moveY = bot->GetPositionY() + dirY * 3.0f;

            // Do not lead the melee group back into a four-yard pool at the tank marker.
            uint32 const waste = bot->GetMap()->IsHeroic() ? SPELL_KRICK_WASTE_HC : SPELL_KRICK_WASTE;
            for (Position const& pool : EncounterHelpers::GetDynamicObjectPositions(bot, 32.0f, waste))
                if (pool.GetExactDist2d(&ICKANDKRICK_TANK_POSITION) < 6.0f || pool.GetExactDist2d(moveX, moveY) < 5.0f)
                    return false;

            return MoveTo(bot->GetMapId(), moveX, moveY, bot->GetPositionZ(), false, false, false, false, MovementPriority::MOVEMENT_COMBAT);
        }
    }

    return false;
}

bool IckAndKrickAction::Pursuit(bool pursuit, Unit* boss)
{
    if (!pursuit || !botAI->CanMove() || bot->IsFalling() || bot->GetExactDist2d(boss) >= 20.0f ||
        botAI->HasStrategy("stay", BOT_STATE_COMBAT))
        return false;

    // Prefer open ground away from the chase. Do not kite through a nearby ally or a waste pool.
    uint32 const waste = bot->GetMap()->IsHeroic() ? SPELL_KRICK_WASTE_HC : SPELL_KRICK_WASTE;
    auto const pools = EncounterHelpers::GetDynamicObjectPositions(bot, 32.0f, waste);
    auto const party = botAI->GetAllPlayersInGroup();
    float const bearing = boss->GetAngle(bot);
    float const radius = bot->GetExactDist2d(&ICKANDKRICK_TANK_POSITION);
    for (float turn : {0.0f, 0.7f, -0.7f, 1.2f, -1.2f, 1.6f, -1.6f})
    {
        float const x = bot->GetPositionX(), y = bot->GetPositionY(), z = bot->GetPositionZ();
        float dx = x + 11.0f * std::cos(bearing + turn), dy = y + 11.0f * std::sin(bearing + turn), dz = z;
        if (!bot->GetMap()->CheckCollisionAndGetValidCoords(bot, x, y, z, dx, dy, dz) || std::abs(dz - z) > 3.0f ||
            boss->GetExactDist2d(dx, dy) < bot->GetExactDist2d(boss) + 1.0f ||
            ICKANDKRICK_TANK_POSITION.GetExactDist2d(dx, dy) > std::max(29.0f, radius))
            continue;
        bool clear = true;
        for (float fraction : {0.25f, 0.5f, 0.75f, 1.0f})
        {
            float const px = x + fraction * (dx - x), py = y + fraction * (dy - y);
            for (auto const& pool : pools)
                if (pool.GetExactDist2d(px, py) < std::min(5.0f, pool.GetExactDist2d(x, y)))
                    clear = false;
            for (Player* ally : party)
                if (ally && ally != bot && ally->IsAlive() && ally->IsInMap(bot) &&
                    ally->GetExactDist2d(px, py) < std::min(3.0f, ally->GetExactDist2d(bot)))
                    clear = false;
        }
        if (!clear)
            continue;
        EncounterHelpers::StandDown(botAI);
        if (MoveTo(bot->GetMapId(), dx, dy, dz, false, false, false, false, MovementPriority::MOVEMENT_COMBAT))
            return true;
    }
    return false;
}

bool IckAndKrickAction::PoisonNova(bool poisonNova, Unit* boss)
{
    if (!poisonNova)
        return false;
    float const distance = bot->GetExactDist2d(boss);
    if (distance >= 21.0f)
        return true;
    return botAI->CanMove() && !bot->IsFalling() && MoveAway(boss, 21.0f - distance);
}

bool IckAndKrickAction::ExplosiveBarrage(Unit* boss)
{
    std::vector<Unit*> orbs;
    Unit* closestOrb = nullptr;
    float closestDistance = std::numeric_limits<float>::max();

    GuidVector npcs1 = AI_VALUE(GuidVector, "nearest hostile npcs");
    for (auto& npc : npcs1)
    {
        Unit* unit = botAI->GetUnit(npc);
        if (unit && unit->IsAlive() && unit->HasAura(SPELL_EXPLODING_ORB_VISUAL))
        {
            orbs.push_back(unit);
            float dist = bot->GetDistance(unit);
            if (dist < closestDistance)
            {
                closestDistance = dist;
                closestOrb = unit;
            }
        }
    }

    if (!orbs.empty() && closestOrb && bot->GetExactDist2d(closestOrb) < 7.0f)
    {
        // Get player positions to avoid moving toward them
        std::vector<Position> playerPositions;
        Group* group = bot->GetGroup();
        if (group)
        {
            for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
            {
                if (Player* member = ref->GetSource())
                {
                    if (member != bot && member->IsAlive() && bot->GetMap() == member->GetMap() &&
                        bot->GetExactDist2d(member) < 20.0f)
                    {
                        playerPositions.push_back(member->GetPosition());
                    }
                }
            }
        }

        // Calculate several potential escape positions
        const int NUM_ANGLES = 16;  // Check 16 different directions
        const float SAFE_DISTANCE = 7.0f;
        const float MAX_BOSS_DISTANCE = 30.0f;  // Maximum allowed distance from boss
        const float ANGLE_INCREMENT = 2 * M_PI / NUM_ANGLES;

        Position bestPos;
        bool foundValidPos = false;
        float bestScore = -1.0f;

        for (int i = 0; i < NUM_ANGLES; i++)
        {
            float angle = i * ANGLE_INCREMENT;
            Position potentialPos;
            potentialPos.Relocate(bot->GetPositionX() + SAFE_DISTANCE * cos(angle),
                                  bot->GetPositionY() + SAFE_DISTANCE * sin(angle),
                                  bot->GetPositionZ());

            // Check if position is valid (not in a wall)
            if (!bot->IsWithinLOS(potentialPos.GetPositionX(), potentialPos.GetPositionY(),
                                  potentialPos.GetPositionZ()))
                continue;

            // Check if position is within maximum allowed distance from boss
            if (boss && boss->GetDistance2d(potentialPos.GetPositionX(), potentialPos.GetPositionY()) > MAX_BOSS_DISTANCE)
                continue;

            // Score this position based on:
            // 1. Distance from all orbs (farther is better)
            // 2. Distance from other players (farther is better)
            // 3. Distance from boss (closer is better, but still safe)
            float score = 0.0f;

            // Check distance from all orbs
            float minOrbDist = std::numeric_limits<float>::max();
            for (Unit* orb : orbs)
            {
                float orbDist = orb->GetDistance2d(potentialPos.GetPositionX(), potentialPos.GetPositionY());
                minOrbDist = std::min(minOrbDist, orbDist);
            }
            score += minOrbDist * 2.0f;  // Weight orb distance more heavily

            // Check distance from other players
            for (Position const& playerPos : playerPositions)
            {
                float playerDist = sqrt(pow(potentialPos.GetPositionX() - playerPos.GetPositionX(), 2) +
                                        pow(potentialPos.GetPositionY() - playerPos.GetPositionY(), 2));
                score += std::min(playerDist, 10.0f);  // Cap player distance contribution
            }

            // Factor in proximity to boss (closer is better, as long as we're safe from orbs)
            if (boss)
            {
                float bossDist = boss->GetDistance2d(potentialPos.GetPositionX(), potentialPos.GetPositionY());
                // Add points for being closer to boss (inverse relationship)
                // but only if we're safely away from orbs
                if (minOrbDist > SAFE_DISTANCE)
                {
                    score += (MAX_BOSS_DISTANCE - bossDist) * 0.5f;
                }
            }

            // If this is the best position so far, remember it
            if (score > bestScore)
            {
                bestScore = score;
                bestPos = potentialPos;
                foundValidPos = true;
            }
        }

        // If we found a valid position, move there
        if (foundValidPos)
        {
            EncounterHelpers::StandDown(botAI);
            return MoveTo(bot->GetMapId(), bestPos.GetPositionX(), bestPos.GetPositionY(), bot->GetPositionZ(), false,
                          false, false, true, MovementPriority::MOVEMENT_COMBAT);
        }
        else
        {
            return FleePosition(closestOrb->GetPosition(), 7.0f, 250U);
        }
    }

    return false;
}

bool TyrannusAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "scourgelord tyrannus");
    if (!boss)
        return false;

    // Rimefang's impact spell is instant. Only react to the persistent area currently affecting us.
    if (bot->GetMapId() == 658 && boss->GetEntry() == NPC_TYRANNUS && boss->IsInCombat())
        for (uint32 spell : {RIMEFANG_ICY_BLAST_AREA, RIMEFANG_ICY_BLAST_AREA_HC})
            if (Aura* ice = bot->GetAura(spell))
                return LeavePool(boss, ice);

    bool rangedSpread = false;

    if (PlayerbotAI::IsRanged(bot) && boss->HealthBelowPct(99))
        rangedSpread = true;

    if (rangedSpread && RangedSpread(rangedSpread))
        return true;

    return false;
}

bool PitPoolAction::LeavePool(Unit* boss, Aura* aura)
{
    if (aura->IsRemoved() || aura->IsExpired() || aura->GetType() != DYNOBJ_AURA_TYPE || !IsMovingAllowed() ||
        IsWaitingForLastMove(MovementPriority::MOVEMENT_COMBAT))
        return false;

    DynamicObject* pool = aura->GetDynobjOwner();
    if (!pool || !pool->IsInWorld() || !pool->IsInMap(bot) || pool->GetRadius() <= 0.0f || pool->GetRadius() > 8.0f ||
        bot->GetDistance(pool) > pool->GetRadius())
        return false;

    float const edge = pool->GetRadius() + pool->GetObjectSize() + bot->GetObjectSize();
    auto const patches = EncounterHelpers::GetDynamicObjectPositions(bot, 32.0f, pool->GetSpellId());
    if (StepOutOfArea(pool->GetPosition(), edge, patches))
        return true;

    // A pool can cover the whole rear melee arc. Temporarily give up attack range to leave it.
    // Keep the tank's existing facing and let ranged players use the normal area escape.
    if (!PlayerbotAI::IsMelee(bot) || PlayerbotAI::IsTank(bot) || boss->GetVictim() == bot)
        return false;

    float const direction = pool->GetExactDist2d(bot) < 0.5f ? boss->GetAngle(bot) : pool->GetAngle(bot);
    float const sideX = bot->GetPositionX() - boss->GetPositionX();
    float const sideY = bot->GetPositionY() - boss->GetPositionY();
    for (int step : {0, 1, -1, 2, -2, 3, -3, 4, -4})
    {
        float const angle = direction + step * float(M_PI) / 8.0f;
        float x = pool->GetPositionX() + (edge + 0.75f) * std::cos(angle);
        float y = pool->GetPositionY() + (edge + 0.75f) * std::sin(angle);
        float z = bot->GetPositionZ();
        if (!bot->GetMap()->CheckCollisionAndGetValidCoords(bot, bot->GetPositionX(), bot->GetPositionY(),
                                                            bot->GetPositionZ(), x, y, z))
            continue;

        Position const spot(x, y, z);
        if (bot->GetExactDist(spot) > 12.0f || std::abs(z - bot->GetPositionZ()) > 2.0f ||
            (x - boss->GetPositionX()) * sideX + (y - boss->GetPositionY()) * sideY < 0.0f ||
            pool->GetExactDist2d(spot) < edge || !bot->IsWithinLOS(x, y, z + 1.0f) ||
            std::any_of(
                patches.begin(), patches.end(),
                [&](Position const& patch) { return patch.GetExactDist2d(spot) < edge; }))
            continue;

        if (MoveTo(bot->GetMapId(), x, y, z, false, false, true, false, MovementPriority::MOVEMENT_COMBAT))
        {
            RecordFlee(pool->GetPosition(), edge, bot->GetAngle(&spot));
            return true;
        }
    }
    return false;
}

bool TyrannusAction::RangedSpread(bool rangedSpread)
{
    float radius = 10.0f;
    float moveIncrement = 3.0f;

    GuidVector members = AI_VALUE(GuidVector, "group members");
    if (PlayerbotAI::IsRanged(bot) && rangedSpread)
    {
        // Ranged: spread from other members
        for (auto& member : members)
        {
            Unit* unit = botAI->GetUnit(member);
            if (!unit || !unit->IsAlive() || unit == bot)
                continue;

            float dist = bot->GetExactDist2d(unit);
            if (dist < radius)
            {
                float moveDistance = std::min(moveIncrement, radius - dist + 1.0f);
                return FleePosition(unit->GetPosition(), moveDistance, 250U);
            }
        }
    }

    return false;
}
