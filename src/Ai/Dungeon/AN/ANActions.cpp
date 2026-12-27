/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "ANActions.h"
#include "ANTriggers.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool AnubarakBurrowAction::isUseful()
{
    constexpr uint32 azjolNerub = 601;
    return bot->GetMapId() == azjolNerub && bot->IsInCombat();
}

bool AnubarakBurrowAction::Execute(Event /*event*/)
{
    constexpr uint32 guardian = 29216;
    constexpr uint32 venomancer = 29217;
    constexpr float regroupRadius = 18.0f;
    constexpr float pursuitLimit = 28.0f;
    Position const center = {550.62f, 253.59f, 223.97f};

    // The last large add's death shortens the burrow phase. Keep melee inside the 32-yard arena.
    if (!PlayerbotAI::IsHeal(bot))
    {
        Unit* current = AI_VALUE(Unit*, "current target");
        Unit* focus = nullptr;
        for (ObjectGuid const guid : AI_VALUE(GuidVector, "attackers"))
        {
            Unit* unit = botAI->GetUnit(guid);
            if (!unit || !unit->IsAlive() || !unit->IsInCombat() || !unit->IsInMap(bot) ||
                (unit->GetEntry() != guardian && unit->GetEntry() != venomancer) ||
                unit->GetExactDist2d(&center) > pursuitLimit || !bot->IsValidAttackTarget(unit) ||
                !bot->IsWithinLOSInMap(unit))
                continue;
            if (!focus || (unit->GetEntry() == venomancer && focus->GetEntry() != venomancer) ||
                (unit == current && unit->GetEntry() == focus->GetEntry()))
                focus = unit;
        }
        if (focus)
            return current != focus && Attack(focus);
    }
    if (bot->GetExactDist2d(&center) <= regroupRadius)
        return false;
    return MoveTo(bot->GetMapId(), center.GetPositionX(), center.GetPositionY(), center.GetPositionZ(), false, false,
                  true, false, MovementPriority::MOVEMENT_COMBAT);
}

bool AttackWebWrapAction::isUseful() { return !PlayerbotAI::IsHeal(bot); }
bool AttackWebWrapAction::Execute(Event /*event*/)
{
    Unit* webWrap = nullptr;
    GuidVector targets = AI_VALUE(GuidVector, "possible targets no los");

    for (auto i = targets.begin(); i != targets.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (unit && unit->GetEntry() == NPC_WEB_WRAP)
        {
            webWrap = unit;
            break;
        }
    }
    if (!webWrap || AI_VALUE(Unit*, "current target") == webWrap)
    {
        return false;
    }

    return Attack(webWrap);
}

bool WatchersTargetAction::isUseful() { return !PlayerbotAI::IsHeal(bot); }
bool WatchersTargetAction::Execute(Event /*event*/)
{
    // Always prioritise web wraps
    Unit* currTarget = AI_VALUE(Unit*, "current target");
    if (currTarget && currTarget->GetEntry() == NPC_WEB_WRAP) { return false; }

    // Do not search all units in range!
    // There are many adds we don't want to aggro in close proximity,
    // only check in-combat adds now.
    GuidVector attackers = AI_VALUE(GuidVector, "attackers");
    Unit* priorityTargets[4] = {nullptr, nullptr, nullptr, nullptr};

    for (auto& attacker : attackers)
    {
        Unit* npc = botAI->GetUnit(attacker);
        if (!npc)
        {
            continue;
        }
        switch (npc->GetEntry())
        {
            // Focus skirmishers first
            case NPC_WATCHER_SKIRMISHER:
                priorityTargets[0] = npc;
                break;
            // Then shadowcaster. This doesn't work so well for the shadowcaster
            // + skirmisher pack - ideally we would kill the watcher second.
            // But don't want to make this unnecessarily complex and rigid...
            // Will revisit if this causes problems in heroic.
            case NPC_WATCHER_SHADOWCASTER:
                priorityTargets[1] = npc;
                break;
            // Named watcher next
            case NPC_WATCHER_SILTHIK:
            case NPC_WATCHER_GASHRA:
            case NPC_WATCHER_NARJIL:
                priorityTargets[2] = npc;
                break;
            // Warrior last
            case NPC_WATCHER_WARRIOR:
                priorityTargets[3] = npc;
                break;
        }
    }

    for (Unit* target : priorityTargets)
    {
        // Attack the first valid split target in the priority list
        if (target)
        {
            if (currTarget != target)
            {
                return Attack(target);
            }
            // Don't continue loop here, the target exists so we don't
            // want to move down the prio list. We just don't need to send attack
            // command again, just return false and exit the loop that way
            return false;
        }
    }

    return false;
}

bool AnubarakDodgePoundAction::isUseful() { return !AI_VALUE2(bool, "behind", "current target"); }
bool AnubarakDodgePoundAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "anub'arak");
    if (!boss) { return false; }

    float distance = bot->GetExactDist2d(boss->GetPosition());
    // Extra units to move into the boss, instead of being just 1 pixel past his midpoint.
    // Can be adjusted - this value tends to mirror how a human would play,
    // and visibly ensures you won't get hit while not creating excessive movements.
    float distanceExtra = 2.0f;
    return Move(bot->GetAngle(boss), distance + distanceExtra);
}
