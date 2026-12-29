/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "HoLActions.h"

#include "DungeonFormation.h"
#include "HoLTriggers.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool AvoidChargedFlurryAction::Execute(Event /*event*/)
{
    Unit* source = ChargedFlurryTrigger::FindRuneshaper(bot);
    if (!source || !botAI->CanMove() || bot->isMoving())
        return false;

    return MoveAway(source, 14.0f - bot->GetExactDist2d(source));
}

bool BjarngrimTargetAction::Execute(Event /*event*/)
{
    if (PlayerbotAI::IsTank(bot))
    {
        // The lieutenants can keep the tank occupied while the general runs at a healer.
        Unit* general = FindThreatTarget(bot, "general bjarngrim");
        Player* victim =
            general && general->IsInCombat() && general->GetVictim() ? general->GetVictim()->ToPlayer() : nullptr;
        if (!victim || victim == bot || !bot->GetGroup() || victim->GetGroup() != bot->GetGroup() ||
            PlayerbotAI::IsTank(victim) || !bot->IsValidAttackTarget(general) || !bot->IsWithinLOSInMap(general) ||
            !AI_VALUE(GuidVector, "prioritized targets").empty())
            return false;

        auto taunt = [this, general](char const* spell)
        { return botAI->CanCastSpell(spell, general) && botAI->CastSpell(spell, general); };
        switch (bot->getClass())
        {
            case CLASS_WARRIOR:
                return taunt("taunt");
            case CLASS_DRUID:
                return taunt("growl");
            case CLASS_DEATH_KNIGHT:
                return taunt("dark command");
            case CLASS_PALADIN:
                return taunt("hand of reckoning");
            default:
                return false;
        }
    }

    Unit* target = nullptr;

    // Target is not findable from threat table using AI_VALUE2(),
    // therefore need to search manually for the unit name
    GuidVector npcs = AI_VALUE(GuidVector, "possible targets");

    for (auto& npc : npcs)
    {
        Unit* unit = botAI->GetUnit(npc);
        if (unit && unit->GetEntry() == NPC_STORMFORGED_LIEUTENANT)
        {
            target = unit;
            break;
        }
    }

    Unit* currentTarget = AI_VALUE(Unit*, "current target");
    // There are two, we don't want to ping-pong between them if we're attacking one already
    if (target && currentTarget && currentTarget->GetEntry() == NPC_STORMFORGED_LIEUTENANT)
    {
        return false;
    }

    if (AI_VALUE(Unit*, "current target") == target)
    {
        return false;
    }

    return Attack(target);
}

bool AvoidWhirlwindAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "general bjarngrim");
    if (!boss) { return false; }

    float distance = bot->GetExactDist2d(boss->GetPosition());
    float radius = 8.0f;
    float distanceExtra = 2.0f;

    if (distance < radius + distanceExtra)
    {
        return MoveAway(boss, radius + distanceExtra - distance);
    }

    return false;
}

bool VolkhanTargetAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "volkhan");
    if (!boss || AI_VALUE(Unit*, "current target") == boss)
    {
        return false;
    }

    return Attack(boss);
}

bool StaticOverloadSpreadAction::Execute(Event /*event*/)
{
    float radius = 8.0f;
    float distanceExtra = 2.0f;

    GuidVector members = AI_VALUE(GuidVector, "group members");
    for (auto& member : members)
    {
        if (bot->GetGUID() == member)
        {
            continue;
        }

        Unit* unit = botAI->GetUnit(member);
        if (unit && unit->HasAura(SPELL_STATIC_OVERLOAD)
            && bot->GetExactDist2d(unit) < radius)
        {
            return MoveAway(unit, radius + distanceExtra - bot->GetExactDist2d(unit));
        }
    }
    return false;
}

bool BallLightningSpreadAction::Execute(Event /*event*/)
{
    float radius = 6.0f;
    float distanceExtra = 1.0f;

    GuidVector members = AI_VALUE(GuidVector, "group members");
    for (auto& member : members)
    {
        if (bot->GetGUID() == member)
        {
            continue;
        }
        Unit* unit = botAI->GetUnit(member);
        if (unit && bot->GetExactDist2d(unit) < radius + distanceExtra)
        {
            return MoveAway(unit, radius + distanceExtra - bot->GetExactDist2d(unit));
        }
    }
    return false;
}

bool IonarTankPositionAction::isUseful() { return bot->GetExactDist2d(IONAR_TANK_POSITION) > 10.0f; }
bool IonarTankPositionAction::Execute(Event /*event*/)
{
    return MoveTo(bot->GetMapId(), IONAR_TANK_POSITION.GetPositionX(), IONAR_TANK_POSITION.GetPositionY(), IONAR_TANK_POSITION.GetPositionZ(),
                  false, false, false, true, MovementPriority::MOVEMENT_COMBAT);
}

bool DispersePositionAction::isUseful() { return bot->GetExactDist2d(DISPERSE_POSITION) > 8.0f; }
bool DispersePositionAction::Execute(Event /*event*/)
{
    return MoveTo(bot->GetMapId(), DISPERSE_POSITION.GetPositionX(), DISPERSE_POSITION.GetPositionY(), DISPERSE_POSITION.GetPositionZ(),
                  false, false, false, true, MovementPriority::MOVEMENT_COMBAT);
}

namespace
{
float LokenRadius(Player* bot, Unit* boss)
{
    return bot->getClass() == CLASS_HUNTER ? DungeonFormation::HunterFloor(bot, boss) + 1.5f : 1.5f;
}

bool CanReturn(PlayerbotAI* ai, Player* bot, Unit* boss)
{
    return boss && !boss->FindCurrentSpellBySpellId(SPELL_LIGHTNING_NOVA) && ai->CanMove() &&
           !bot->IsNonMeleeSpellCast(false, false, true) && !bot->IsFalling() && !bot->isMoving() &&
           !ai->HasStrategy("stay", BOT_STATE_COMBAT);
}
}  // namespace

bool LokenStackAction::isUseful()
{
    Unit* boss = FindThreatTarget(bot, "loken");
    if (!CanReturn(botAI, bot, boss))
        return false;
    float const gap = bot->GetExactDist2d(boss) - LokenRadius(bot, boss);
    return gap > 0.75f || (bot->getClass() == CLASS_HUNTER && gap < -1.0f);
}

bool LokenStackAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "loken");
    if (!CanReturn(botAI, bot, boss))
        return false;
    float const gap = bot->GetExactDist2d(boss) - LokenRadius(bot, boss);
    if (bot->getClass() == CLASS_HUNTER && gap < -1.0f)
        return MoveAway(boss, -gap);
    return gap > 0.75f && Move(bot->GetAngle(boss), std::min(gap, 10.0f));
}

bool AvoidLightningNovaAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "loken");
    if (!boss) { return false; }

    float distance = bot->GetExactDist2d(boss->GetPosition());
    float radius = 20.0f;
    float distanceExtra = 2.0f;

    if (distance < radius + distanceExtra)
    {
        return MoveAway(boss, radius + distanceExtra - distance);
    }

    return false;
}
