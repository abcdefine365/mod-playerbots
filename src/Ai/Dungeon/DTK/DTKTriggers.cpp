/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DTKTriggers.h"

#include "InstanceScript.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool DrakTharonKeep::Skeleton(Player* player)
{
    return player && player->HasAura(SPELL_GIFT_OF_THARONJA) && player->GetShapeshiftForm() == FORM_THARONJA_SKELETON;
}

bool DrakTharonKeep::Shielded(Unit* boss)
{
    // Arcane Field is an instant area spell. The beam and attack flags persist until all handlers die.
    return boss && boss->GetEntry() == NPC_NOVOS && boss->IsInCombat() &&
           (boss->HasAura(SPELL_NOVOS_BEAM) || boss->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE));
}

bool DrakTharonKeep::AboveStairs(Unit* unit)
{
    // The three stair summons start at Z=59.7. Their scripts bring them to Y=-770.86, Z=28.59.
    return unit && unit->EntryEquals(NPC_HULKING_CORPSE, NPC_RISEN_SHADOWCASTER, NPC_FETID_TROLL_CORPSE) &&
           (unit->GetPositionY() < -774.0f || unit->GetPositionZ() > 32.0f);
}

bool CorpseExplodeTrigger::IsActive()
{
    if (!FindThreatTarget(bot, "trollgore")) { return false; }

    float distance = 6.0f;  // 5 unit radius, 1 unit added as buffer
    GuidVector corpses = AI_VALUE(GuidVector, "nearest corpses");
    for (auto i = corpses.begin(); i != corpses.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (unit && unit->GetEntry() == NPC_DRAKKARI_INVADER)
        {
            if (bot->GetExactDist2d(unit) < distance)
            {
                return true;
            }
        }
    }
    return false;
}

bool ArcaneFieldTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "novos the summoner");
    return DrakTharonKeep::Shielded(boss);
}

bool DredRoarTrigger::IsActive()
{
    constexpr uint32 dredSlot = 3;
    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance || !bot->IsInCombat() || instance->GetBossState(dredSlot) != IN_PROGRESS)
        return false;
    if (bot->getClass() == CLASS_SHAMAN)
        return !AI_VALUE2(bool, "has totem", "tremor totem");
    return bot->getClass() == CLASS_PRIEST;
}

bool GiftOfTharonjaTrigger::IsActive() { return DrakTharonKeep::Skeleton(bot); }
