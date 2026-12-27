/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "CoSTriggers.h"

#include "AreaDefines.h"
#include "Creature.h"
#include "DungeonGuide.h"
#include "Group.h"
#include "InstanceScript.h"
#include "Map.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool CullingEscortTrigger::Destination(PlayerbotAI* ai, Position& goal)
{
    Player* player = ai->GetBot();
    if (!player->IsInCombat() || player->GetMapId() != MAP_THE_CULLING_OF_STRATHOLME || !player->IsAlive() ||
        ai->HasGameClientMaster() || IsSelfBot(player) || !ai->CanMove() || player->Unit::IsFalling() ||
        player->IsNonMeleeSpellCast(false))
        return false;

    constexpr uint32 arthasEvent = 0, arthasGuid = 0, townHall = 7, salramm = 1;
    InstanceScript* instance = player->GetInstanceScript();
    if (!instance || (instance->GetData(arthasEvent) != townHall && instance->GetBossState(salramm) != IN_PROGRESS))
        return false;

    Player* tank = DungeonGuide::Tank(player);
    if (!tank || !tank->IsAlive() || IsSelfBot(tank))
        return false;
    PlayerbotAI* driver = GET_PLAYERBOT_AI(tank);
    if (!driver || driver->HasGameClientMaster())
        return false;
    auto* guide = driver->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide");
    if (!guide)
        return false;
    DungeonGuide::State const& state = guide->RefGet();
    if (state.Human || state.Control != DungeonGuide::Mode::Active || state.Group != player->GetGroup()->GetGUID() ||
        state.Instance != player->GetInstanceId() || state.Map != player->GetMapId())
        return false;

    // The rifts put both floors in combat. Follow Arthas up the actual stairs even while the normal
    // out-of-combat guide is suspended. His escort waypoints 21 to 26 go through the east landing.
    if (instance->GetData(arthasEvent) == townHall)
    {
        Creature* arthas = player->GetMap()->GetCreature(instance->GetGuidData(arthasGuid));
        if (!arthas || !arthas->IsAlive() || arthas->GetEntry() != 26499 || arthas->HasNpcFlag(UNIT_NPC_FLAG_GOSSIP))
            return false;
        if (arthas->GetPositionZ() > 144.0f)
        {
            if (player->GetPositionZ() < 146.5f)
            {
                if (player->GetPositionX() < 2362.0f)
                    goal.Relocate(2366.56f, 1197.76f, 134.38f);
                else if (player->GetPositionX() < 2389.0f)
                    goal.Relocate(2394.01f, 1205.15f, 134.13f);
                else if (player->GetPositionX() < 2438.0f)
                    goal.Relocate(2442.02f, 1219.20f, 134.00f);
                else
                    goal.Relocate(2447.10f, 1191.18f, 148.08f);
                return true;
            }
            if (player->GetExactDist(arthas) > 25.0f ||
                (player->GetExactDist(arthas) > 12.0f && !player->IsWithinLOSInMap(arthas)))
            {
                goal = arthas->GetPosition();
                return true;
            }
            return false;
        }
    }

    // Keep Salramm's ghouls and the ground-floor pack in healing range.
    if (player == tank || player->GetExactDist(tank) < 27.0f)
        return false;
    goal = tank->GetPosition();
    return true;
}

bool CullingEscortTrigger::IsActive()
{
    Position goal;
    return Destination(botAI, goal);
}

bool ExplodeGhoulTrigger::IsActive()
{
    constexpr uint32 salramm = 1;
    InstanceScript* instance = bot->GetInstanceScript();
    return bot->IsInCombat() && bot->GetMapId() == MAP_THE_CULLING_OF_STRATHOLME && instance &&
           instance->GetBossState(salramm) == IN_PROGRESS;
}

bool EpochRangedTrigger::IsActive() { return !PlayerbotAI::IsMelee(bot) && FindThreatTarget(bot, "chrono-lord epoch"); }
