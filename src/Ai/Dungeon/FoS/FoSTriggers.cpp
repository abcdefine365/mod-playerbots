/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "FoSTriggers.h"

#include "AttackersValue.h"
#include "Creature.h"
#include "DungeonGuide.h"
#include "InstanceScript.h"
#include "Playerbots.h"

namespace ForgeOfSouls
{
constexpr uint32 DungeonMap = 632;
constexpr uint32 BronjahmSlot = 0;
constexpr uint32 DevourerSlot = 1;
constexpr uint32 WellOfSouls = 36536;
constexpr uint32 MirroredSoul = 69051;
constexpr uint32 WailingAura = 68875;
constexpr uint32 WailingAuraAlt = 68876;

bool CanCoordinateSoulguards(PlayerbotAI* ai)
{
    Player* player = ai->GetBot();
    if (player->GetMapId() != DungeonMap || !player->IsAlive() || !player->IsInCombat() ||
        PlayerbotAI::IsHeal(player) || ai->HasGameClientMaster() || !DungeonGuide::HasActiveParty(ai) ||
        !ai->GetAiObjectContext()->GetValue<GuidVector>("prioritized targets")->Get().empty())
        return false;

    InstanceScript* instance = player->GetInstanceScript();
    return instance && instance->GetBossState(BronjahmSlot) != IN_PROGRESS &&
           instance->GetBossState(DevourerSlot) != IN_PROGRESS;
}

uint32 SoulguardPriority(Unit* attacker)
{
    switch (attacker->GetEntry())
    {
        case 36564:  // Bonecaster
            return 3;
        case 36620:  // Adept
            return 2;
        case 36516:  // Animator
            return 1;
        default:
            return 0;
    }
}

static Unit* ActiveBoss(Player* player, uint32 slot)
{
    if (!player || player->GetMapId() != DungeonMap || !player->IsInCombat())
        return nullptr;
    InstanceScript* instance = player->GetInstanceScript();
    if (!instance || instance->GetBossState(slot) != IN_PROGRESS)
        return nullptr;
    Creature* boss = instance->GetCreature(slot);
    return boss && boss->IsAlive() ? boss : nullptr;
}

Unit* Bronjahm(Player* player) { return ActiveBoss(player, BronjahmSlot); }

bool Soulstorm(Unit* boss)
{
    // The teleport roots the boss before the first damaging tick.
    return boss && (boss->HasUnitFlag(UNIT_FLAG_DISABLE_MOVE) || boss->HasAura(SPELL_SOULSTORM) ||
                    boss->HasAura(SPELL_SOULSTORM_VISUAL));
}

Unit* Devourer(Player* player) { return ActiveBoss(player, DevourerSlot); }

Unit* NearbyWell(Player* player)
{
    Creature* well = player->FindNearestCreature(WellOfSouls, 6.0f);
    return well && player->GetExactDist2d(well) < 4.5f ? well : nullptr;
}

bool MirrorsDamage(Unit* boss)
{
    return boss && (boss->HasAura(MirroredSoul) || boss->FindCurrentSpellBySpellId(MirroredSoul));
}

bool CastingPhantomBlast(Unit* boss)
{
    return boss && (boss->FindCurrentSpellBySpellId(68982) || boss->FindCurrentSpellBySpellId(70322));
}

bool Sweeps(Unit* boss)
{
    return boss && (boss->FindCurrentSpellBySpellId(SPELL_WAILING_SOULS) || boss->HasAura(WailingAura) ||
                    boss->HasAura(WailingAuraAlt));
}
}  // namespace ForgeOfSouls

bool SoulguardPackTrigger::IsActive()
{
    if (!ForgeOfSouls::CanCoordinateSoulguards(botAI))
        return false;

    for (Player* member : botAI->GetAllPlayersInGroup())
        if (member && member->IsInMap(bot))
            for (Unit* attacker : member->getAttackers())
                if (attacker && ForgeOfSouls::SoulguardPriority(attacker))
                    return true;
    return false;
}

bool MoveFromBronjahmTrigger::IsActive()
{
    Unit* boss = ForgeOfSouls::Bronjahm(bot);
    return boss && bot->HasAura(SPELL_CORRUPT_SOUL) && !ForgeOfSouls::Soulstorm(boss);
}

bool SwitchToSoulFragment::IsActive()
{
    Unit* boss = ForgeOfSouls::Bronjahm(bot);
    return boss && !ForgeOfSouls::Soulstorm(boss) && !bot->HasAura(SPELL_CORRUPT_SOUL) && !PlayerbotAI::IsHeal(bot) &&
           !PlayerbotAI::IsTank(bot) && boss->FindNearestCreature(NPC_CORRUPTED_SOUL_FRAGMENT, 50.0f);
}

bool BronjahmPositionTrigger::IsActive()
{
    Unit* boss = ForgeOfSouls::Bronjahm(bot);
    return boss && (ForgeOfSouls::Soulstorm(boss) || !bot->HasAura(SPELL_CORRUPT_SOUL));
}

bool DevourerOfSoulsTrigger::IsActive()
{
    Unit* boss = ForgeOfSouls::Devourer(bot);
    return boss && (ForgeOfSouls::MirrorsDamage(boss) || ForgeOfSouls::Sweeps(boss) || ForgeOfSouls::NearbyWell(bot) ||
                    (!PlayerbotAI::IsHeal(bot) &&
                     (ForgeOfSouls::CastingPhantomBlast(boss) || !AI_VALUE(Unit*, "current target"))));
}
