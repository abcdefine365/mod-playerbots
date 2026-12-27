/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "FoSTriggers.h"

#include "Creature.h"
#include "InstanceScript.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

namespace ForgeOfSouls
{
constexpr uint32 DungeonMap = 632;
constexpr uint32 DevourerSlot = 1;
constexpr uint32 MirroredSoul = 69051;
constexpr uint32 WailingAura = 68875;
constexpr uint32 WailingAuraAlt = 68876;

Unit* Devourer(Player* player)
{
    if (!player || player->GetMapId() != DungeonMap || !player->IsInCombat())
        return nullptr;
    InstanceScript* instance = player->GetInstanceScript();
    if (!instance || instance->GetBossState(DevourerSlot) != IN_PROGRESS)
        return nullptr;
    Creature* boss = instance->GetCreature(DevourerSlot);
    return boss && boss->IsAlive() ? boss : nullptr;
}

bool MirrorsDamage(Unit* boss)
{
    return boss && (boss->HasAura(MirroredSoul) || boss->FindCurrentSpellBySpellId(MirroredSoul));
}

bool Sweeps(Unit* boss)
{
    return boss && (boss->FindCurrentSpellBySpellId(SPELL_WAILING_SOULS) || boss->HasAura(WailingAura) ||
                    boss->HasAura(WailingAuraAlt));
}
}  // namespace ForgeOfSouls

bool MoveFromBronjahmTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "bronjahm");
    if (!boss)
        return false;

    if (!boss->FindCurrentSpellBySpellId(SPELL_CORRUPT_SOUL))
        return false;

    if (!bot->HasAura(SPELL_CORRUPT_SOUL))
        return false;

    return true;
}

bool SwitchToSoulFragment::IsActive()
{
    if (!FindThreatTarget(bot, "bronjahm"))
        return false;

    Unit* corruptedSoul = bot->FindNearestCreature(NPC_CORRUPTED_SOUL_FRAGMENT, 50.0f);
    bool activeSoulExists = corruptedSoul && corruptedSoul->IsAlive();

    if (!activeSoulExists)
        return false;

    return true;
}

bool BronjahmPositionTrigger::IsActive()
{
    if (!FindThreatTarget(bot, "bronjahm"))
        return false;

    if (bot->HasAura(SPELL_CORRUPT_SOUL))
        return false;

    return true;
}

bool DevourerOfSoulsTrigger::IsActive()
{
    Unit* boss = ForgeOfSouls::Devourer(bot);
    return ForgeOfSouls::MirrorsDamage(boss) || ForgeOfSouls::Sweeps(boss);
}
