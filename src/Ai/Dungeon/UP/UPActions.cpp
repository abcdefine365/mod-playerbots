/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "UPActions.h"

#include <algorithm>
#include <list>
#include <vector>

#include "AiObjectContext.h"
#include "Creature.h"
#include "DungeonGuide.h"
#include "DungeonKeys.h"
#include "GameObject.h"
#include "Group.h"
#include "LFG.h"
#include "ObjectAccessor.h"
#include "Playerbots.h"
#include "SpellHistory.h"
#include "SpellMgr.h"
#include "ThreatHelpers.h"
#include "UPTriggers.h"
#include "UseItemAction.h"

namespace
{
constexpr uint32 Harpoon = 37372;
constexpr uint32 HarpoonDrop = 192539;
constexpr uint32 LauncherSpell = 51355;
constexpr uint32 FirstLauncher = 192175;
constexpr uint32 LastLauncher = 192177;
constexpr float GauntletEnd = 476.0f;

Player* GuidedTank(Player* bot)
{
    Player* tank = DungeonGuide::Tank(bot);
    if (!tank || !tank->IsAlive())
        return nullptr;

    PlayerbotAI* driver = GET_PLAYERBOT_AI(tank);
    if (!driver || IsSelfBot(tank))
        return nullptr;

    auto* value = driver->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide");
    if (!value)
        return nullptr;

    DungeonGuide::State const& state = value->RefGet();
    return state.Control == DungeonGuide::Mode::Active && state.Group == tank->GetGroup()->GetGUID() &&
                   state.Instance == tank->GetInstanceId() && state.Map == tank->GetMapId()
               ? tank
               : nullptr;
}

// Elect one damage dealer. Keep a living carrier on the job and reassign after death or a party change.
bool IsHarpooner(Player* bot)
{
    Group* group = bot->GetGroup();
    if (!group || group->isRaidGroup() || group->GetMembersCount() != 5)
        return false;

    Player* best = nullptr;
    int bestScore = -1;
    for (auto const& slot : group->GetMemberSlots())
    {
        Player* member = ObjectAccessor::GetPlayer(*bot, slot.guid);
        if (!member || member->GetGroup() != group || !member->IsAlive() || !member->IsInMap(bot) ||
            member->IsBeingTeleported() || !member->IsInCombat() || IsSelfBot(member) || IsRealPlayer(member))
            continue;

        bool const dps = group->isLFGGroup() ? (slot.roles & lfg::PLAYER_ROLE_DAMAGE) != 0 : PlayerbotAI::IsDps(member);
        if (!dps || PlayerbotAI::IsTank(member) || PlayerbotAI::IsHeal(member))
            continue;

        bool const carrier = member->HasItemCount(Harpoon);
        ItemPosCountVec space;
        if (!carrier && member->CanStoreNewItem(NULL_BAG, NULL_SLOT, space, Harpoon, 1) != EQUIP_ERR_OK)
            continue;

        int const score = (carrier ? 2 : 0) + (PlayerbotAI::IsRanged(member) ? 1 : 0);
        if (!best || score > bestScore || (score == bestScore && member->GetGUID() < best->GetGUID()))
        {
            best = member;
            bestScore = score;
        }
    }
    return best == bot;
}

bool InFiringArc(GameObject* launcher, Creature* grauf)
{
    // The launcher triggers a 60-yard cone. Wait for Grauf's pass over the breach.
    return grauf->GetPositionX() > 505.0f && grauf->GetPositionY() < -530.0f && launcher->GetExactDist(grauf) < 57.0f &&
           launcher->HasInArc(float(M_PI / 2.0), grauf);
}

bool Available(GameObject* object)
{
    return object && object->isSpawned() && object->GetGoState() == GO_STATE_READY &&
           !object->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE) && !object->HasGameObjectFlag(GO_FLAG_IN_USE);
}
}  // namespace

bool AdvanceSkadiGauntletAction::isUseful()
{
    if (!SkadiGauntletTrigger::ActiveGrauf(bot) || bot->isMoving() || bot->IsNonMeleeSpellCast(false) ||
        bot->GetPositionX() >= GauntletEnd - 2.0f || !botAI->CanMove())
        return false;

    Player* tank = GuidedTank(bot);
    if (!tank || tank->GetPositionX() < 315.0f || tank->GetPositionY() > -480.0f)
        return false;

    if (tank != bot)
        return tank->GetPositionX() - bot->GetPositionX() > 12.0f;

    // Adds can pin the back line at the entrance while a charging tank outruns every heal.
    // Leave enough room for the next ten-yard step and a short lateral dodge.
    for (auto const& slot : tank->GetGroup()->GetMemberSlots())
    {
        Player* member = ObjectAccessor::GetPlayer(*tank, slot.guid);
        if (!member || !member->IsAlive())
            continue;
        bool const healer =
            tank->GetGroup()->isLFGGroup() ? (slot.roles & lfg::PLAYER_ROLE_HEALER) != 0 : PlayerbotAI::IsHeal(member);
        if (healer && (tank->GetExactDist(member) > 21.0f || !tank->IsWithinLOSInMap(member)))
            return false;
    }

    Unit* target = AI_VALUE(Unit*, "current target");
    return !target || !target->IsAlive() || target->GetEntry() == 26693 || target->GetEntry() == 26893 ||
           !bot->IsWithinDistInMap(target, 10.0f);
}

bool AdvanceSkadiGauntletAction::Execute(Event /*event*/)
{
    if (!isUseful())
        return false;

    float const x = std::min(GauntletEnd, bot->GetPositionX() + 10.0f);
    return MoveTo(bot->GetMapId(), x, -511.0f, 104.75f, false, false, true, false, MovementPriority::MOVEMENT_COMBAT);
}

bool UseSkadiHarpoonAction::isUseful()
{
    _object.Clear();
    Creature* grauf = SkadiGauntletTrigger::ActiveGrauf(bot);
    if (!grauf || !bot->CanUseGameObjectNow() || bot->IsNonMeleeSpellCast(false) || !IsHarpooner(bot))
        return false;

    Player* tank = GuidedTank(bot);
    if (!tank)
        return false;

    static std::vector<uint32> const objects = {HarpoonDrop, FirstLauncher, 192176, LastLauncher};
    std::list<GameObject*> nearby;
    bot->GetGameObjectListWithEntryInGrid(nearby, objects, 40.0f);
    GameObject* drop = nullptr;
    GameObject* launcher = nullptr;
    uint32 const count = bot->GetItemCount(Harpoon);
    for (GameObject* object : nearby)
    {
        if (!Available(object) || !tank->IsWithinDistInMap(object, 32.0f))
            continue;

        if (object->GetEntry() == HarpoonDrop)
        {
            if (count < 3 && (!drop || bot->GetExactDist(object) < bot->GetExactDist(drop)))
                drop = object;
        }
        else if (count && (!launcher || bot->GetExactDist(object) < bot->GetExactDist(launcher)))
            launcher = object;
    }

    GameObject* target = launcher && InFiringArc(launcher, grauf) ? launcher : drop;
    if (!target && launcher && !launcher->IsAtInteractDistance(bot, sSpellMgr->GetSpellInfo(LauncherSpell)))
        target = launcher;

    if (!target)
        return false;

    _object = target->GetGUID();
    return true;
}

bool UseSkadiHarpoonAction::Execute(Event /*event*/)
{
    Creature* grauf = SkadiGauntletTrigger::ActiveGrauf(bot);
    GameObject* target = botAI->GetGameObject(_object);
    if (!grauf || !Available(target) || !bot->CanUseGameObjectNow() || !IsHarpooner(bot) || !GuidedTank(bot))
        return false;

    if (target->GetEntry() == HarpoonDrop)
    {
        if (bot->GetItemCount(Harpoon) >= 3)
            return false;
        return DungeonKeys::UseObject(bot, target) ||
               (botAI->CanMove() && MoveTo(target, 1.5f, MovementPriority::MOVEMENT_COMBAT));
    }

    // The walkable edge is several yards from the launcher's origin. Use the same
    // interaction volume as Open Lock and let the item cast validate line of sight.
    if (!target->IsAtInteractDistance(bot, sSpellMgr->GetSpellInfo(LauncherSpell)))
        return botAI->CanMove() && MoveTo(target, 1.5f, MovementPriority::MOVEMENT_COMBAT);

    if (target->GetEntry() < FirstLauncher || target->GetEntry() > LastLauncher || !InFiringArc(target, grauf) ||
        bot->GetSpellHistory()->HasCooldown(LauncherSpell, Harpoon))
        return false;

    // Lock 1777 requires the item's Open Lock spell. A direct click on the launcher is rejected.
    Item* item = bot->GetItemByEntry(Harpoon);
    return item && UseItemAction(botAI, "use", true).UseItemOnGameObject(item, target->GetGUID());
}

bool AvoidFreezingCloudAction::Execute(Event /*event*/)
{
    Unit* closestTrigger = nullptr;
    GuidVector objects = AI_VALUE(GuidVector, "nearest hostile npcs");

    for (auto i = objects.begin(); i != objects.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (unit && unit->GetEntry() == NPC_BREATH_TRIGGER)
        {
            if (!closestTrigger || bot->GetExactDist2d(unit) < bot->GetExactDist2d(closestTrigger))
            {
                closestTrigger = unit;
            }
        }
    }

    if (!closestTrigger)
    {
        return false;
    }

    float distance = bot->GetExactDist2d(closestTrigger->GetPosition());
    float radius = 3.0f;
    // Large buffer for this - the radius of the breath is a lot smaller than the graphic, but it looks dumb
    // if the bot stands just outside the hitbox but still visibly in the cloud patches.
    float distanceExtra = 3.0f;

    if (distance < radius + distanceExtra - 1.0f)
    {
        return MoveAway(closestTrigger, radius + distanceExtra - distance);
    }

    return false;
}

bool AvoidSkadiWhirlwindAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "skadi the ruthless");
    if (!boss)
    {
        return false;
    }

    float distance = bot->GetExactDist2d(boss->GetPosition());
    float radius = 5.0f;
    float distanceExtra = 2.0f;

    if (distance < radius + distanceExtra)
    {
        if (PlayerbotAI::IsTank(bot))
        {
            // The boss chases tank during this, leads to jittery stutter-stepping
            // by the tank if we don't pre-move additional range. 2*radius seems ok
            return MoveAway(boss, (2.0f * radius) + distanceExtra - distance);
        }
        // else
        return MoveAway(boss, radius + distanceExtra - distance);
    }

    return false;
}
