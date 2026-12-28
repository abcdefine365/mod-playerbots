/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonDescent.h"

#include <array>
#include <cmath>

#include "AttackersValue.h"
#include "Creature.h"
#include "DungeonDepths.h"
#include "DungeonGuide.h"
#include "InstanceScript.h"
#include "Map.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "MoveSplineInit.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "Timer.h"

namespace DungeonDescent
{
namespace
{
constexpr uint32 AzjolNerub = 601;
constexpr uint32 Hadronox = 1;
constexpr uint32 Anubarak = 2;
constexpr float ApproachRadius = 16.0f;
constexpr float JumpRange = 11.0f;
constexpr float JumpSpeed = 6.5f;
constexpr float HoleTolerance = 0.5f;
constexpr float PoolLevel = 289.0f;
constexpr float WaterTolerance = 4.0f;
constexpr float MinDepth = 4.0f;
constexpr float EntryDepth = 1.0f;
Position const Ledge = {530.5f, 555.5f, 645.5f};
// The upper web opens farther east than the shaft below it. Aim through both openings.
std::array<Position, 3> const Openings = {{
    {529.75f, 551.75f, PoolLevel},
    {529.0f, 552.0f, PoolLevel},
    {530.5f, 551.0f, PoolLevel},
}};

bool PrepareWatchers(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if (bot->IsInCombat() || bot->IsNonMeleeSpellCast(false) || !bot->IsStandState() || bot->GetPositionZ() < 770.0f ||
        bot->GetPositionY() < 680.0f || bot->GetPositionY() > 735.0f)
        return false;

    bool const tank = PlayerbotAI::IsTank(bot);
    if (bot->getClass() == CLASS_DRUID)
    {
        if (tank && bot->GetShapeshiftForm() != FORM_DIREBEAR && bot->GetShapeshiftForm() != FORM_BEAR &&
            ai->CanCastSpell("dire bear form", bot) && ai->CastSpell("dire bear form", bot))
            return true;

        if (!tank && PlayerbotAI::IsHeal(bot) && bot->GetPowerPct(POWER_MANA) > 45.0f)
        {
            Player* leader = DungeonGuide::Tank(bot);
            if (leader && leader->GetPositionY() < 705.0f && !ai->HasAura("rejuvenation", leader) &&
                bot->IsWithinLOSInMap(leader) && ai->CanCastSpell("rejuvenation", leader))
                return ai->CastSpell("rejuvenation", leader);
        }
    }

    if (!tank || ai->HasGameClientMaster())
        return false;

    auto& guide = ai->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide")->RefGet();
    if (guide.Human || guide.Control != DungeonGuide::Mode::Active || guide.Request || guide.Map != AzjolNerub ||
        guide.Instance != bot->GetInstanceId())
        return false;

    // Stop between the entrance pack and Silthik before the next ordinary step reaches melee range.
    // Regroup on each new approach, but never wait indefinitely for a cooldown or a straggler.
    if (bot->GetPositionY() > 698.0f)
    {
        guide.PatrolWait = 0;
        return false;
    }
    if (bot->GetPositionY() < 689.0f || bot->GetPositionX() < 538.0f || bot->GetPositionX() > 555.0f)
        return false;

    Creature* skirmisher = bot->FindNearestCreature(28734, 34.0f);
    if (!skirmisher || skirmisher->IsInCombat() || skirmisher->GetPositionX() < 540.0f ||
        skirmisher->GetPositionY() > 675.0f || std::abs(skirmisher->GetPositionZ() - bot->GetPositionZ()) > 8.0f ||
        !skirmisher->IsHostileTo(bot) || !AttackersValue::IsPossibleTarget(skirmisher, bot) ||
        !bot->IsWithinLOSInMap(skirmisher))
        return false;

    uint32 const now = getMSTime();
    if (!guide.PatrolWait)
        guide.PatrolWait = now;
    uint32 const elapsed = getMSTimeDiff(guide.PatrolWait, now);
    if (elapsed >= 10000)
        return false;
    if (bot->isMoving())
        bot->StopMoving();
    if (elapsed < 2000)
        return true;

    auto const members = ai->GetAllPlayersInGroup();
    if (members.size() != 5)
        return false;
    for (Player* member : members)
        if (!member || !member->IsAlive() || !member->IsStandState() || member->IsInCombat() || member->IsFalling() ||
            member->IsRooted() || member->IsCrowdControlled() || member->IsInFlight() ||
            member->IsNonMeleeSpellCast(false) || member->GetHealthPct() < 85.0f ||
            !member->IsWithinDistInMap(bot, 12.0f) || !member->IsWithinLOSInMap(bot) ||
            (PlayerbotAI::IsHeal(member) && member->GetPowerPct(POWER_MANA) < 50.0f))
            return true;

    return DungeonDepths::PullAtRange(ai, skirmisher);
}

bool ClearDrop(Player* bot, Position const& point, float& surface)
{
    float const x = point.GetPositionX();
    float const y = point.GetPositionY();
    float ground = INVALID_HEIGHT;
    surface = bot->GetMap()->GetWaterOrGroundLevel(bot->GetPhaseMask(), x, y, PoolLevel, &ground);
    if (ground <= INVALID_HEIGHT || std::abs(surface - PoolLevel) > WaterTolerance || surface - ground < MinDepth)
        return false;

    // A web, rock or closed floor above the pool must prevent the jump.
    float const floor = bot->GetMapHeight(x, y, bot->GetPositionZ(), true, MAX_FALL_DISTANCE);
    return floor > INVALID_HEIGHT && floor <= surface - MinDepth;
}
}  // namespace

bool NeedsArenaEntry(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if (bot->GetMapId() != AzjolNerub || bot->GetPositionY() < 273.0f || bot->GetPositionY() > 289.0f ||
        bot->GetExactDist(550.0f, 278.0f, 225.0f) > 16.0f || !bot->IsAlive() || bot->IsFalling() || bot->GetVehicle() ||
        bot->IsCrowdControlled() || bot->IsRooted() || !DungeonGuide::HasActiveParty(ai))
        return false;

    InstanceScript* instance = bot->GetInstanceScript();
    Creature* boss = instance ? instance->GetCreature(Anubarak) : nullptr;
    return boss && boss->IsAlive() && boss->IsInCombat() && bot->IsWithinLOS(550.0f, 267.0f, 225.5f);
}

bool Update(PlayerbotAI* ai)
{
    Player* bot = ai ? ai->GetBot() : nullptr;
    if (!bot || !bot->IsInWorld() || bot->GetMapId() != AzjolNerub || !bot->IsAlive() || !bot->GetGroup())
        return false;

    InstanceScript* instance = bot->GetInstanceScript();
    if (instance && bot->GetMap()->IsHeroic() && !instance->IsBossDone(0) && PrepareWatchers(ai))
        return true;

    if (!instance || instance->GetBossState(Hadronox) != DONE || instance->GetBossState(Anubarak) == DONE)
        return false;
    // The door closes five seconds after the pull. A healer may still be out of combat.
    if (!bot->IsInCombat() && NeedsArenaEntry(ai) && DungeonGuide::WalkStep(bot, Position(550.0f, 267.0f, 224.0f)))
        return true;
    if (bot->Unit::IsFalling())
        return true;
    if (bot->GetExactDist(&Ledge) > ApproachRadius || bot->IsInCombat() || bot->GetVehicle() || bot->GetTransport())
        return false;

    MotionMaster* motion = bot->GetMotionMaster();
    if (!motion || bot->HasUnitState(UNIT_STATE_NOT_MOVE) || bot->IsMovementPreventedByCasting())
        return true;
    if (motion->GetCurrentMovementGeneratorType() == EFFECT_MOTION_TYPE && !bot->movespline->Finalized())
        return true;

    for (Position const& opening : Openings)
    {
        float const distance = bot->GetExactDist2d(&opening);
        if (distance > JumpRange)
            continue;

        float surface;
        if (!ClearDrop(bot, opening, surface))
            continue;

        float const x = opening.GetPositionX();
        float const y = opening.GetPositionY();
        if (distance <= HoleTolerance)
        {
            // The normal fall spline observes gravity and terminal velocity. End in water, above the pool floor.
            motion->Clear();
            Movement::MoveSplineInit fall(bot);
            fall.MoveTo(x, y, surface - EntryDepth, false);
            fall.SetFall();
            fall.Launch();
            return true;
        }

        if (distance <= JumpRange && bot->IsWithinLOS(x, y, bot->GetPositionZ() + 1.0f))
        {
            motion->MoveJump(x, y, bot->GetPositionZ(), bot->GetSpeed(MOVE_RUN), JumpSpeed);
            return true;
        }
    }

    if (!bot->isMoving() && bot->GetExactDist(&Ledge) > HoleTolerance)
        motion->MovePoint(0, Ledge);
    return true;
}
}  // namespace DungeonDescent
