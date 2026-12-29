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
    if (!boss || !botAI->CanMove() || bot->Unit::IsFalling() || bot->GetTransport() || bot->GetVehicle() ||
        bot->HasUnitState(UNIT_STATE_IN_FLIGHT) || botAI->HasStrategy("stay", BOT_STATE_COMBAT))
        return false;

    bool const slammed = bot->HasAura(SPELL_GROUND_SLAM) || bot->HasAura(DEBUFF_GROUND_SLAM);
    if (!slammed && (bot->IsNonMeleeSpellCast(false) || bot->isMoving() || PlayerbotAI::IsTank(bot)))
        return false;

    // Each party member casts a separate Shatter. In heroic mode a single point-blank hit can deal 25k.
    bool const heroic = bot->GetMap()->IsHeroic();
    SpellInfo const* spell = sSpellMgr->GetSpellInfo(heroic ? 61547 : 50811);
    float const radius = spell ? spell->Effects[EFFECT_0].CalcRadius(bot) : 30.0f;
    float const spacing = std::min(radius, heroic ? (slammed ? 22.0f : 15.0f) : 12.0f);
    std::vector<Unit*> allies;
    size_t slot = 0;
    Player* partner = nullptr;
    bool const healing = PlayerbotAI::IsHeal(bot);
    for (ObjectGuid const& member : AI_VALUE(GuidVector, "group members"))
    {
        Unit* unit = botAI->GetUnit(member);
        if (unit == bot)
            slot = allies.size();
        if (unit && unit != bot && unit->IsAlive() && bot->IsInMap(unit))
        {
            allies.push_back(unit);
            if (Player* memberPlayer = unit->ToPlayer())
                if (healing ? PlayerbotAI::IsTank(memberPlayer) : PlayerbotAI::IsHeal(memberPlayer))
                    partner = memberPlayer;
        }
    }

    // Compare the combined falloff, not just the nearest player. Two equally distant neighbors
    // can still be lethal after the knockback. Stop early enough to leave time for healing.
    auto risk = [&](float x, float y)
    {
        float nearest = spacing;
        float exposure = 0.0f;
        for (Unit* ally : allies)
        {
            float const distance = std::max(0.0f, ally->GetDistance2d(x, y) - bot->GetObjectSize());
            nearest = std::min(nearest, distance);
            exposure += std::max(0.0f, radius - distance);
        }
        return spacing - nearest + (heroic ? std::max(0.0f, exposure - 0.65f * radius) : 0.0f);
    };

    float const x = bot->GetPositionX(), y = bot->GetPositionY(), z = bot->GetPositionZ();
    float best = risk(x, y);
    if (best < 1.0f)
        return false;

    Position destination;
    bool found = false;
    // A knocked-back group may already be more than 30 yards away. Let each member fan out along
    // the slope, but avoid moving farther away from the boss or taking the tank out of healing range.
    float const bossRange = std::max(slammed ? 29.0f : 24.0f, boss->GetExactDist2d(bot) + 0.5f);
    float const healRange = partner ? std::max(37.0f, partner->GetExactDist(bot)) : 0.0f;
    float const stride = heroic ? 7.0f : 5.0f;
    float const angleOffset = boss->GetAngle(bot) + slot * float(2.0 * M_PI / 5.0);
    for (int i = 0; i < 8; ++i)
    {
        float const angle = angleOffset + i * float(M_PI / 4);
        float dx = x + stride * std::cos(angle), dy = y + stride * std::sin(angle), dz = z;
        if (!bot->GetMap()->CheckCollisionAndGetValidCoords(bot, x, y, z, dx, dy, dz) || std::abs(dz - z) > 2.5f ||
            boss->GetExactDist2d(dx, dy) > bossRange || !bot->IsWithinLOS(dx, dy, dz + 1.5f) ||
            (partner && (partner->GetExactDist(dx, dy, dz) > healRange || !partner->IsWithinLOS(dx, dy, dz + 1.5f))) ||
            !boss->IsWithinLOS(dx, dy, dz + 1.5f))
            continue;

        float const score = risk(dx, dy);
        if (score > best - 1.0f)
            continue;

        PathGenerator path(bot);
        if (!path.CalculatePath(dx, dy, dz) || path.GetPathType() != PATHFIND_NORMAL ||
            path.getPathLength() > stride + 3.0f)
            continue;

        best = score;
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
