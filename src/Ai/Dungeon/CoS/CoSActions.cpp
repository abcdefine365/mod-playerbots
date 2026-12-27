/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "CoSActions.h"

#include "CoSTriggers.h"
#include "Creature.h"
#include "MotionMaster.h"
#include "PathGenerator.h"
#include "Playerbots.h"
#include "Spell.h"
#include "ThreatHelpers.h"

namespace
{
constexpr float GhoulClearance = 12.0f;
constexpr uint32 ExplodeGhoul = 52480;
constexpr uint32 HeroicExplodeGhoul = 58825;

bool IsDangerousGhoul(Player* player, Creature* ghoul, Unit* boss)
{
    return ghoul && boss && ghoul->IsInWorld() && ghoul->IsAlive() && ghoul->GetEntry() == NPC_GHOUL_MINION &&
           ghoul->IsSummon() && ghoul->GetSummonerGUID() == boss->GetGUID() &&
           player->IsWithinDistInMap(ghoul, GhoulClearance);
}
}  // namespace

bool CullingEscortAction::Execute(Event /*event*/)
{
    Position goal;
    if (!CullingEscortTrigger::Destination(botAI, goal))
        return false;

    float x, y, z;
    if (bot->isMoving() && bot->GetMotionMaster()->GetDestination(x, y, z) &&
        goal.GetExactDist(x, y, z) + 2.0f < bot->GetExactDist(goal))
        return true;

    PathGenerator path(bot);
    if (!path.CalculatePath(goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(), false) ||
        path.GetPathType() != PATHFIND_NORMAL || path.getPathLength() > bot->GetExactDist(goal) * 2.0f + 15.0f)
        return false;

    if (bot->isMoving())
        bot->StopMoving();
    return MoveTo(bot->GetMapId(), goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(), false, false, true,
                  true, MovementPriority::MOVEMENT_COMBAT);
}

bool ExplodeGhoulSpreadAction::isUseful()
{
    _ghoul.Clear();
    Unit* boss = FindThreatTarget(bot, "salramm the fleshcrafter");
    if (!boss || !botAI->CanMove())
        return false;

    if (Spell* cast = boss->FindCurrentSpellBySpellId(DUNGEON_MODE(bot, ExplodeGhoul, HeroicExplodeGhoul)))
    {
        Creature* ghoul = botAI->GetCreature(cast->m_targets.GetUnitTargetGUID());
        if (!IsDangerousGhoul(bot, ghoul, boss))
            return false;

        _ghoul = ghoul->GetGUID();
        return true;
    }

    // The explosion is instant. Keep ranged players clear of live summons without dragging the boss away.
    if (PlayerbotAI::IsTank(bot) || PlayerbotAI::IsMelee(bot))
        return false;

    float closest = GhoulClearance;
    GuidVector const targets = AI_VALUE(GuidVector, "possible targets");
    for (ObjectGuid guid : targets)
    {
        Creature* ghoul = botAI->GetCreature(guid);
        if (IsDangerousGhoul(bot, ghoul, boss) && bot->GetExactDist(ghoul) < closest)
        {
            closest = bot->GetExactDist(ghoul);
            _ghoul = guid;
        }
    }
    return !_ghoul.IsEmpty();
}

bool ExplodeGhoulSpreadAction::Execute(Event /*event*/)
{
    Creature* ghoul = botAI->GetCreature(_ghoul);
    if (!IsDangerousGhoul(bot, ghoul, FindThreatTarget(bot, "salramm the fleshcrafter")))
        return false;

    float const distance = GhoulClearance - bot->GetExactDist2d(ghoul);
    return distance > 0.0f && MoveAway(ghoul, distance);
}

bool EpochStackAction::isUseful()
{
    // Minimum hunter range is 5, but values too close to this seem to cause issues..
    // Hunter bots will try and melee in between ranged attacks, or just melee entirely at 5 as they are in range.
    // 7.5 or 8.0 solves this for this boss.
    // Unfortunately at this range the boss will charge. So I guess just don't stack as a hunter..
    return !(bot->getClass() == CLASS_HUNTER) && AI_VALUE2(float, "distance", "current target") > 5.0f;
}
bool EpochStackAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "chrono-lord epoch");
    if (!boss)
    {
        return false;
    }

    float maxMovement = 10.0f;
    return Move(bot->GetAngle(boss), fmin(bot->GetExactDist2d(boss), maxMovement));
}
