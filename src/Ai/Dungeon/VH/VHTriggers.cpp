/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "VHTriggers.h"

#include "AreaDefines.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

Unit* VioletHoldPortalTarget(PlayerbotAI* ai)
{
    Player* player = ai->GetBot();
    if (player->GetMapId() != MAP_VIOLET_HOLD || !player->IsInCombat() || ai->HasGameClientMaster() ||
        !PlayerbotAI::IsDps(player) || PlayerbotAI::IsTank(player) || PlayerbotAI::IsHeal(player))
        return nullptr;

    // Each live keeper or guardian brings another pack every 20 seconds. Leave the adds to the tank.
    auto* context = ai->GetAiObjectContext();
    for (ObjectGuid const& guid : AI_VALUE(GuidVector, "possible targets"))
    {
        Unit* enemy = ai->GetUnit(guid);
        if (enemy && enemy->EntryEquals(30660u, 30695u, 30893u) && enemy->IsInCombat() && enemy->IsAlive() &&
            player->IsValidAttackTarget(enemy) && !enemy->HasBreakableByDamageCrowdControlAura() &&
            player->IsWithinDistInMap(enemy, 40.0f) && player->IsWithinLOSInMap(enemy))
            return enemy;
    }
    return nullptr;
}

bool VioletHoldPortalTrigger::IsActive()
{
    Unit* target = VioletHoldPortalTarget(botAI);
    return target && AI_VALUE(Unit*, "current target") != target;
}

bool ErekemTargetTrigger::IsActive()
{
    return FindThreatTarget(bot, "erekem") && PlayerbotAI::IsDps(bot);
}

bool IchoronTargetTrigger::IsActive()
{
    return FindThreatTarget(bot, "ichoron") && !PlayerbotAI::IsHeal(bot);
}

bool VoidShiftTrigger::IsActive()
{
    if (!FindThreatTarget(bot, "zuramat the obliterator")) { return false; }

    return bot->HasAura(SPELL_VOID_SHIFTED) && !PlayerbotAI::IsHeal(bot);
}

bool ShroudOfDarknessTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "zuramat the obliterator");
    return boss && boss->HasAura(SPELL_SHROUD_OF_DARKNESS);
}

bool CyanigosaPositioningTrigger::IsActive()
{
    if (!FindThreatTarget(bot, "cyanigosa")) { return false; }

    // Include healers here for now, otherwise they stand in things
    return !PlayerbotAI::IsTank(bot) && !PlayerbotAI::IsRangedDps(bot);
}
