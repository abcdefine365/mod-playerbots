/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "VHTriggers.h"

#include <cmath>

#include "AreaDefines.h"
#include "DungeonGuide.h"
#include "Group.h"
#include "InstanceScript.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

Player* VioletHoldRegroupTrigger::TankToRejoin(PlayerbotAI* ai)
{
    Player* player = ai->GetBot();
    if (player->GetMapId() != MAP_VIOLET_HOLD || !player->IsInCombat() || player->isMoving() || !ai->CanMove() ||
        player->IsNonMeleeSpellCast(false) || player->IsFalling() || ai->HasGameClientMaster() || IsSelfBot(player) ||
        !PlayerbotAI::IsDps(player) || PlayerbotAI::IsTank(player) || PlayerbotAI::IsHeal(player))
        return nullptr;

    // During portal waves Blink can leave a ranged attacker on the far side of the stairs.
    constexpr uint32 status = 30, waveCount = 33;
    InstanceScript* instance = player->GetInstanceScript();
    if (!instance || instance->GetData(status) != IN_PROGRESS || instance->GetData(waveCount) % 6 == 0)
        return nullptr;

    Unit* target = ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Get();
    if (target && target->IsAlive() && player->IsWithinLOSInMap(target))
        return nullptr;

    Player* tank = DungeonGuide::Tank(player);
    if (!tank || !tank->IsAlive() || !tank->IsInCombat() || player->IsWithinLOSInMap(tank) ||
        std::abs(player->GetPositionZ() - tank->GetPositionZ()) < 4.0f)
        return nullptr;

    PlayerbotAI* driver = GET_PLAYERBOT_AI(tank);
    if (!driver || IsSelfBot(tank))
        return nullptr;

    auto* value = driver->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide");
    if (!value)
        return nullptr;

    DungeonGuide::State const& state = value->RefGet();
    return state.Control == DungeonGuide::Mode::Active && !state.Human &&
                   state.Group == player->GetGroup()->GetGUID() && state.Map == player->GetMapId() &&
                   state.Instance == player->GetInstanceId()
               ? tank
               : nullptr;
}

bool VioletHoldRegroupTrigger::IsActive() { return TankToRejoin(botAI) != nullptr; }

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
