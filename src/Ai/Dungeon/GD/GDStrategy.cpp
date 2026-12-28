/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "GDStrategy.h"

#include <algorithm>

#include "AiObjectContext.h"
#include "AreaDefines.h"
#include "GDMultipliers.h"
#include "GDTriggers.h"
#include "Group.h"
#include "Map.h"
#include "Playerbots.h"
#include "RtiTargetValue.h"
#include "ThreatHelpers.h"

void WotlkDungeonGDStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    // Slad'ran
    triggers.push_back(new TriggerNode("poison nova",
        { NextAction("avoid poison nova", ACTION_RAID + 5) }));
    triggers.push_back(new TriggerNode("snake wrap",
        { NextAction("attack snake wrap", ACTION_RAID + 4) }));
    triggers.push_back(new TriggerNode("slad'ran stack on tank",
        { NextAction("slad'ran stack on tank", ACTION_RAID + 1) }));
    triggers.push_back(new TriggerNode("slad'ran tank hold",
        { NextAction("slad'ran tank hold", ACTION_RAID + 1) }));

    // Gal'darah
    triggers.push_back(new TriggerNode("whirling slash",
        { NextAction("avoid whirling slash", ACTION_RAID + 5) }));
}

void WotlkDungeonGDStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new GundrakBridgeMultiplier(botAI));
    multipliers.push_back(new SladranMultiplier(botAI));
    multipliers.push_back(new GaldarahMultiplier(botAI));
}

void WotlkDungeonGDStrategy::AppendTargetExclusions(GuidSet& exclusions, TargetValueExclusionType type)
{
    Player* bot = botAI->GetBot();
    if (type != TargetValueExclusionType::DpsTarget || !bot || !bot->IsInWorld() || bot->GetMapId() != MAP_GUNDRAK ||
        !bot->GetMap()->IsHeroic() || !bot->IsInCombat() || !bot->IsAlive() || !bot->GetGroup() ||
        !PlayerbotAI::IsDps(bot) || PlayerbotAI::IsTank(bot) || PlayerbotAI::IsHeal(bot) ||
        bot->HasAura(SPELL_SNAKE_WRAP))
        return;

    Unit* boss = FindThreatTarget(bot, "slad'ran");
    if (!boss || !boss->IsAlive() || !boss->IsInCombat() || !bot->IsValidAttackTarget(boss) ||
        !bot->IsWithinDistInMap(boss, 40.0f) || !bot->IsWithinLOSInMap(boss) ||
        boss->HasBreakableByDamageCrowdControlAura() || boss->FindCurrentSpellBySpellId(SPELL_POISON_NOVA))
        return;

    auto* values = botAI->GetAiObjectContext();
    if (!values->GetValue<GuidVector>("prioritized targets")->Get().empty() ||
        bot->GetGroup()->GetTargetIcon(RtiTargetValue::moonIndex) == boss->GetGUID() ||
        values->GetValue<Unit*>("rti cc target")->Get() == boss || GundrakSladran::GetAssignedSnakeWrap(botAI))
        return;

    GuidVector const attackers = values->GetValue<GuidVector>("attackers")->Get();
    if (std::find(attackers.begin(), attackers.end(), boss->GetGUID()) == attackers.end())
        return;

    // Heroic constrictors spawn three at a time every few seconds. Keep cleave and tank
    // pickups available while the assigned rescuer handles wraps and other DPS focus the boss.
    ObjectGuid const skull = bot->GetGroup()->GetTargetIcon(RtiTargetValue::skullIndex);
    Unit* marked = values->GetValue<Unit*>("rti target")->Get();
    for (ObjectGuid guid : attackers)
    {
        if (guid == skull || (marked && guid == marked->GetGUID()))
            continue;

        if (guid.GetEntry() == NPC_SLADRAN_VIPER || guid.GetEntry() == NPC_SLADRAN_CONSTRICTOR ||
            guid.GetEntry() == NPC_SNAKE_WRAP)
            exclusions.insert(guid);
    }
}
