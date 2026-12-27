/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "OCTriggers.h"

#include "DungeonMount.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool DrakosUnstableSphereTrigger::IsActive()
{
    // Doesn't seem to be much point trying to get melee to dodge this,
    // they get hit anyway and it just causes a lot of running around and chaos
    if (PlayerbotAI::IsTank(bot))
    {
        return false;
    }

    GuidVector targets = AI_VALUE(GuidVector, "nearest hostile npcs");
    for (auto& target : targets)
    {
        Unit* unit = botAI->GetUnit(target);
        if (unit && unit->GetEntry() == NPC_UNSTABLE_SPHERE)
        {
            return true;
        }
    }
    return false;
}

bool DrakeMountTrigger::IsActive()
{
    Player* master = botAI->GetMaster();
    return master && botAI->HasGameClientMaster() && bot->IsInMap(master) && DungeonMount::Riding(master) &&
           DungeonMount::CanBoard(bot);
}

bool DrakeDismountTrigger::IsActive()
{
    Player* master = botAI->GetMaster();
    return master && botAI->HasGameClientMaster() && bot->IsInMap(master) && !master->GetVehicleBase() &&
           DungeonMount::Riding(bot);
}

bool GroupFlyingTrigger::IsActive()
{
    if (!DungeonMount::Riding(bot))
        return false;

    if (Creature* boss = DungeonMount::EregosTarget(bot))
        return boss->HasAura(SPELL_PLANAR_SHIFT);

    Player* master = botAI->GetMaster();
    return master && botAI->HasGameClientMaster() && bot->IsInMap(master) && DungeonMount::Riding(master);
}

bool DrakeCombatTrigger::IsActive()
{
    return DungeonMount::Riding(bot) &&
           (bot->IsInCombat() || bot->GetVehicleBase()->IsInCombat() || DungeonMount::EregosTarget(bot));
}

bool VarosCloudstriderTrigger::IsActive() { return FindThreatTarget(bot, "varos cloudstrider"); }

bool UromArcaneExplosionTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "mage-lord urom");
    return boss && boss->FindCurrentSpellBySpellId(SPELL_EMPOWERED_ARCANE_EXPLOSION);
}

bool UromTimeBombTrigger::IsActive() { return bot->HasAura(SPELL_TIME_BOMB); }
