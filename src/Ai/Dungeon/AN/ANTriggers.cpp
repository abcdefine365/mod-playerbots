/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "ANTriggers.h"

#include "Creature.h"
#include "DungeonDescent.h"
#include "InstanceScript.h"
#include "Map.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

namespace Krikthir
{
bool InRoom(Player* player)
{
    constexpr uint32 krikthirSlot = 0;
    if (player->GetMapId() != 601 || !player->IsInCombat() || player->GetPositionZ() < 760.0f ||
        player->GetPositionY() < 625.0f || player->GetPositionY() > 735.0f)
        return false;

    InstanceScript* instance = player->GetInstanceScript();
    return instance && !instance->IsBossDone(krikthirSlot);
}

uint32 WatcherPriority(uint32 entry)
{
    switch (entry)
    {
        case NPC_WATCHER_SKIRMISHER:
            return 4;
        case NPC_WATCHER_SHADOWCASTER:
            return 3;
        case NPC_WATCHER_SILTHIK:
        case NPC_WATCHER_GASHRA:
        case NPC_WATCHER_NARJIL:
            return 2;
        case NPC_WATCHER_WARRIOR:
            return 1;
        default:
            return 0;
    }
}
}  // namespace Krikthir

bool AnubarakBurrowTrigger::IsActive()
{
    if (bot->IsInCombat() && DungeonDescent::NeedsArenaEntry(botAI))
        return true;

    constexpr uint32 anubarakSlot = 2;
    constexpr uint32 submerge = 53421;
    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance || !bot->IsInCombat() || instance->GetBossState(anubarakSlot) != IN_PROGRESS)
        return false;
    Creature* boss = instance->GetCreature(anubarakSlot);
    return boss && boss->IsAlive() && (boss->HasAura(submerge) || boss->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE));
}

bool KrikthirWebWrapTrigger::IsActive()
{
    // A Webspinner also patrols the approach above the watcher room.
    if (!bot->IsInCombat() || !PlayerbotAI::IsDps(bot))
        return false;

    GuidVector targets = AI_VALUE(GuidVector, "possible targets no los");

    for (auto i = targets.begin(); i != targets.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (unit && unit->GetEntry() == NPC_WEB_WRAP && unit->IsAlive() && unit->IsInMap(bot))
        {
            return true;
        }
    }

    return false;
}

bool KrikthirWatchersTrigger::IsActive()
{
    return Krikthir::InRoom(bot) && (bot->GetMap()->IsHeroic() || !PlayerbotAI::IsTank(bot));
}

bool AnubarakPoundTrigger::IsActive()
{
    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance || !bot->IsInCombat() || instance->GetBossState(2) != IN_PROGRESS)
        return false;

    Creature* boss = instance->GetCreature(2);
    return boss && boss->IsAlive() && boss->FindCurrentSpellBySpellId(SPELL_POUND) &&
           bot->GetExactDist2d(boss) <= 18.0f && boss->HasInArc(float(M_PI), bot);
}
