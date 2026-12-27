/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "HoSActions.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "HoSTriggers.h"
#include "Map.h"
#include "PathGenerator.h"
#include "Playerbots.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "ThreatHelpers.h"

bool ShatterSpreadAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "krystallus");
    if (!boss || !botAI->CanMove() || bot->Unit::IsFalling())
        return false;

    bool const slammed = bot->HasAura(SPELL_GROUND_SLAM) || bot->HasAura(DEBUFF_GROUND_SLAM);
    if (!slammed && (bot->IsNonMeleeSpellCast(false) || bot->isMoving() || PlayerbotAI::IsTank(bot)))
        return false;

    // Shatter damage decreases with distance. Trade some separation for staying in healing range on the ledge.
    constexpr uint32 shatterEffect = 50811;
    SpellInfo const* spell = sSpellMgr->GetSpellInfo(shatterEffect);
    float const separation = spell ? std::min(12.0f, spell->Effects[EFFECT_0].CalcRadius(bot)) : 12.0f;
    std::vector<Unit*> allies;
    size_t slot = 0;
    Player* healer = nullptr;
    for (ObjectGuid const& member : AI_VALUE(GuidVector, "group members"))
    {
        Unit* unit = botAI->GetUnit(member);
        if (unit == bot)
            slot = allies.size();
        if (unit && unit != bot && unit->IsAlive() && bot->IsInMap(unit))
        {
            allies.push_back(unit);
            if (unit->IsPlayer() && PlayerbotAI::IsHeal(unit->ToPlayer()))
                healer = unit->ToPlayer();
        }
    }

    auto clearance = [&](float x, float y)
    {
        float distance = separation;
        for (Unit* ally : allies)
            distance = std::min(distance, ally->GetExactDist2d(x, y));
        return distance;
    };

    float const x = bot->GetPositionX(), y = bot->GetPositionY(), z = bot->GetPositionZ();
    float best = clearance(x, y);
    if (best >= separation)
        return false;

    Position destination;
    bool found = false;
    // A knocked-back group may already be more than 30 yards away. Let each member fan out along
    // the slope, but avoid moving farther away from the boss or taking the tank out of healing range.
    float const bossRange = std::max(slammed ? 29.0f : 24.0f, boss->GetExactDist2d(bot) + 0.5f);
    float const angleOffset = boss->GetAngle(bot) + slot * float(2.0 * M_PI / 5.0);
    for (int i = 0; i < 8; ++i)
    {
        float const angle = angleOffset + i * float(M_PI / 4);
        float dx = x + 5.0f * std::cos(angle), dy = y + 5.0f * std::sin(angle), dz = z;
        if (!bot->GetMap()->CheckCollisionAndGetValidCoords(bot, x, y, z, dx, dy, dz) || std::abs(dz - z) > 2.5f ||
            boss->GetExactDist2d(dx, dy) > bossRange || !bot->IsWithinLOS(dx, dy, dz + 1.5f) ||
            (healer && healer->GetExactDist(dx, dy, dz) > 37.0f) || !boss->IsWithinLOS(dx, dy, dz + 1.5f))
            continue;

        float const distance = clearance(dx, dy);
        if (distance < best + 0.5f)
            continue;

        PathGenerator path(bot);
        if (!path.CalculatePath(dx, dy, dz) || path.GetPathType() != PATHFIND_NORMAL || path.getPathLength() > 8.0f)
            continue;

        best = distance;
        destination.Relocate(dx, dy, dz);
        found = true;
    }

    return found && MoveTo(bot->GetMapId(), destination.GetPositionX(), destination.GetPositionY(),
                           destination.GetPositionZ(), false, false, true, true, MovementPriority::MOVEMENT_COMBAT);
}

bool AvoidLightningRingAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "sjonnir the ironshaper");
    if (!boss) { return false; }

    float distance = bot->GetExactDist2d(boss->GetPosition());
    float radius = 10.0f;
    float distanceExtra = 2.0f;

    if (distance < radius + distanceExtra)
    {
        return MoveAway(boss, radius + distanceExtra - distance);
    }

    return false;
}
