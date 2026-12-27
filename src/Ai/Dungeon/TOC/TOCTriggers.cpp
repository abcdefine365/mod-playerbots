/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "TOCTriggers.h"

#include "InstanceScript.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool Trial::IsJoust(Player* player)
{
    InstanceScript* instance = player->GetMapId() == MapId ? player->GetInstanceScript() : nullptr;
    return instance && instance->GetData(Progress) < Dismounted;
}

bool ToCLanceTrigger::IsActive()
{
    return !bot->GetVehicle() && Trial::IsJoust(bot) && !bot->HasItemOrGemWithIdEquipped(ITEM_LANCE, 1);
}

bool ToCUELanceTrigger::IsActive()
{
    InstanceScript* instance = bot->GetMapId() == Trial::MapId ? bot->GetInstanceScript() : nullptr;
    return instance && instance->GetData(Trial::Progress) >= Trial::Dismounted && !bot->GetVehicle() &&
           bot->HasItemOrGemWithIdEquipped(ITEM_LANCE, 1);
}

bool ToCMountedTrigger::IsActive()
{
    Unit* vehicle = bot->GetVehicleBase();
    return vehicle && vehicle->EntryEquals(NPC_ARGENT_BATTLEWORG, NPC_ARGENT_WARHORSE);
}

bool ToCMountNearTrigger::IsActive()
{
    return !bot->GetVehicle() && Trial::IsJoust(bot) && bot->HasAura(Trial::LanceEquipped);
}

bool ToCChampionsTrigger::IsActive()
{
    InstanceScript* instance = bot->GetMapId() == Trial::MapId ? bot->GetInstanceScript() : nullptr;
    return instance && instance->GetData(Trial::Progress) == Trial::Dismounted && bot->IsInCombat() &&
           !bot->GetVehicle() && !PlayerbotAI::IsHeal(bot) && !PlayerbotAI::IsTank(bot) &&
           !bot->HasItemOrGemWithIdEquipped(ITEM_LANCE, 1);
}

bool ToCEadricTrigger::IsActive() { return FindThreatTarget(bot, "eadric the pure"); }
