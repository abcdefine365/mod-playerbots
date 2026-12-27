/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "TOCTriggers.h"

#include "InstanceScript.h"
#include "Item.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

namespace
{
uint32 FactionLance(Player* player)
{
    constexpr uint32 allianceLance = 46069;
    constexpr uint32 hordeLance = 46070;
    return player->GetTeamId(true) == TEAM_ALLIANCE ? allianceLance : hordeLance;
}
}  // namespace

bool Trial::IsJoust(Player* player)
{
    InstanceScript* instance = player->GetMapId() == MapId ? player->GetInstanceScript() : nullptr;
    return instance && instance->GetData(Progress) < Dismounted;
}

bool Trial::HasLanceEquipped(Player* player)
{
    Item* main = player->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND);
    return main && (main->GetEntry() == ITEM_LANCE || main->GetEntry() == FactionLance(player));
}

Item* Trial::CarriedLance(Player* player)
{
    // All three tournament lances grant the same riding aura. Let the core validate level and faction.
    for (uint32 entry : {uint32(ITEM_LANCE), FactionLance(player)})
        if (Item* lance = player->GetItemByEntry(entry); lance && Player::IsInventoryPos(lance->GetPos()) &&
                                                         !lance->IsInTrade() &&
                                                         player->CanUseItem(lance) == EQUIP_ERR_OK)
            return lance;

    return nullptr;
}

bool ToCLanceTrigger::IsActive() { return !bot->GetVehicle() && Trial::IsJoust(bot) && !Trial::HasLanceEquipped(bot); }

bool ToCUELanceTrigger::IsActive()
{
    InstanceScript* instance = bot->GetMapId() == Trial::MapId ? bot->GetInstanceScript() : nullptr;
    return instance && instance->GetData(Trial::Progress) >= Trial::Dismounted && !bot->GetVehicle() &&
           Trial::HasLanceEquipped(bot);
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
           !Trial::HasLanceEquipped(bot);
}

bool ToCEadricTrigger::IsActive() { return FindThreatTarget(bot, "eadric the pure"); }
