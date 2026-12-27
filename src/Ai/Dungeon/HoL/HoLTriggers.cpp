/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "HoLTriggers.h"

#include <list>

#include "Creature.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool StormforgedLieutenantTrigger::IsActive()
{
    if (PlayerbotAI::IsTank(bot))
    {
        Unit* general = FindThreatTarget(bot, "general bjarngrim");
        return general && general->IsInCombat() && general->GetVictim() && general->GetVictim() != bot;
    }

    if (!PlayerbotAI::IsDps(bot)) { return false; }

    GuidVector targets = AI_VALUE(GuidVector, "possible targets");

    for (auto& target : targets)
    {
        Unit* unit = botAI->GetUnit(target);
        if (unit && unit->IsInCombat() &&
            unit->GetEntry() == NPC_STORMFORGED_LIEUTENANT)
        {
            return true;
        }
    }
    return false;
}

Unit* ChargedFlurryTrigger::FindRuneshaper(Player* player)
{
    if (!player->IsInCombat() || PlayerbotAI::IsTank(player) || !player->IsAlive() || player->GetMapId() != 602)
        return nullptr;

    // The periodic strike has a five-yard radius. Ranged players can separate before the first pulse.
    std::list<Creature*> nearby;
    player->GetCreatureListWithEntryInGrid(nearby, 28836, 13.0f);
    Unit* nearest = nullptr;
    for (Creature* unit : nearby)
    {
        if (!unit->IsAlive() || !unit->IsInCombat() || !player->IsWithinLOSInMap(unit))
            continue;

        bool const spinning = unit->HasAura(53049) || unit->HasAura(61581);
        float const distance = player->GetExactDist(unit);
        if ((!spinning && PlayerbotAI::IsMelee(player)) || distance >= (spinning ? 8.0f : 11.0f))
            continue;
        if (!nearest || distance < player->GetExactDist(nearest))
            nearest = unit;
    }
    return nearest;
}

bool ChargedFlurryTrigger::IsActive() { return FindRuneshaper(bot) != nullptr; }

bool BjarngrimWhirlwindTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "general bjarngrim");
    if (!boss) { return false; }

    // The boss applies Whirlwind as a triggered aura.
    return boss->HasAura(SPELL_WHIRLWIND_BJARNGRIM) || boss->FindCurrentSpellBySpellId(SPELL_WHIRLWIND_BJARNGRIM);
}

bool VolkhanTrigger::IsActive()
{
    return FindThreatTarget(bot, "volkhan") && PlayerbotAI::IsDps(bot);
}

bool IonarStaticOverloadTrigger::IsActive()
{
    GuidVector members = AI_VALUE(GuidVector, "group members");
    for (auto& member : members)
    {
        Unit* unit = botAI->GetUnit(member);
        if (unit && unit->HasAura(SPELL_STATIC_OVERLOAD))
        {
            return true;
        }
    }
    return false;
}

bool IonarBallLightningTrigger::IsActive()
{
    if (PlayerbotAI::IsMelee(bot)) { return false; }

    Unit* boss = FindThreatTarget(bot, "ionar");
    if (!boss) { return false; }

    return boss->HasUnitState(UNIT_STATE_CASTING) && boss->FindCurrentSpellBySpellId(SPELL_BALL_LIGHTNING);
}

bool IonarTankAggroTrigger::IsActive()
{
    if (!PlayerbotAI::IsTank(bot)) { return false; }

    if (!FindThreatTarget(bot, "ionar")) { return false; }

    return AI_VALUE2(bool, "has aggro", "current target");
}

bool IonarDisperseTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "ionar");
    if (!boss) { return false; }

    return !bot->CanSeeOrDetect(boss) || boss->FindCurrentSpellBySpellId(SPELL_DISPERSE);
}

bool LokenRangedTrigger::IsActive()
{
    return !PlayerbotAI::IsMelee(bot) && FindThreatTarget(bot, "loken");
}

bool LokenLightningNovaTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "loken");
    if (!boss) { return false; }

    return boss->HasUnitState(UNIT_STATE_CASTING) && boss->FindCurrentSpellBySpellId(SPELL_LIGHTNING_NOVA);
}
