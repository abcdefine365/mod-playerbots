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
        if (unit && unit->GetEntry() == NPC_WEB_WRAP && unit->IsAlive() && unit->IsInMap(bot) &&
            bot->IsValidAttackTarget(unit) && bot->IsWithinLOSInMap(unit))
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

bool WatchersTargetAction::isUseful() { return Krikthir::InRoom(bot) && !PlayerbotAI::IsTank(bot); }

bool WatchersTargetAction::Execute(Event /*event*/)
{
    Unit* current = AI_VALUE(Unit*, "current target");
    if ((current && current->IsAlive() && current->GetEntry() == NPC_WEB_WRAP) ||
        !AI_VALUE(GuidVector, "prioritized targets").empty())
        return false;

    // The three watcher packs stand side by side. Do not run past the tank into the next formation.
    Unit* tank = AI_VALUE(Unit*, "main tank");
    if (tank && tank != bot && tank->IsAlive() && tank->IsInMap(bot) && tank->GetPositionY() > 660.0f &&
        bot->GetPositionY() + 8.0f < tank->GetPositionY() && bot->IsWithinDistInMap(tank, 45.0f) &&
        !bot->IsNonMeleeSpellCast(false) && !bot->IsCrowdControlled() && !bot->IsRooted())
        return MoveTo(tank, 2.0f, MovementPriority::MOVEMENT_COMBAT);

    if (!PlayerbotAI::IsDps(bot))
        return false;

    Unit* focus = nullptr;
    uint32 best = 0;
    for (ObjectGuid const guid : AI_VALUE(GuidVector, "attackers"))
    {
        Unit* npc = botAI->GetUnit(guid);
        if (!npc || !npc->IsAlive() || !npc->IsInCombat() || !npc->IsInMap(bot))
            continue;

        uint32 priority = Krikthir::WatcherPriority(npc->GetEntry());
        if (!priority || npc->HasBreakableByDamageCrowdControlAura() || !bot->IsValidAttackTarget(npc) ||
            !bot->IsWithinLOSInMap(npc))
            continue;

        // Protect the healer first, even when the other pack still has a skirmisher.
        Unit* victim = npc->GetVictim();
        Player* player = victim ? victim->ToPlayer() : nullptr;
        if (player && bot->GetGroup() && player->GetGroup() == bot->GetGroup() && PlayerbotAI::IsHeal(player))
            priority += 4;

        if (priority > best || (priority == best && npc == current))
        {
            focus = npc;
            best = priority;
        }
    }

    return focus && focus != current && Attack(focus);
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
