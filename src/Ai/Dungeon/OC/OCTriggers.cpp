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
    // Spheres are passive hazards and can be absent from the attackable target list.
    return bot->GetMapId() == OCULUS_MAP_ID && bot->IsInCombat() && !bot->GetVehicle() && !PlayerbotAI::IsTank(bot) &&
           bot->FindNearestCreature(NPC_UNSTABLE_SPHERE, 14.0f);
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
