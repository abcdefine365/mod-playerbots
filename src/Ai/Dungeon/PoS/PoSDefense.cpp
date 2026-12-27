/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "PoSDefense.h"

#include "GameObject.h"
#include "GenericSpellActions.h"
#include "InstanceScript.h"
#include "Playerbots.h"
#include "PoSActions.h"
#include "PoSTriggers.h"
#include "Spell.h"
#include "SpellAuras.h"

namespace
{
constexpr uint32 PitMap = 658;
constexpr uint32 Permafrost = 70336;
constexpr uint32 SaroniteRock = 196485;
constexpr uint32 GarfrostGuid = 12;
constexpr uint32 OverlordsBrand = 69172;
constexpr uint32 OverlordsBrandPeriodic = 69173;
constexpr uint8 CoverStacks = 7;
constexpr uint8 EmergencyHealth = 40;
constexpr float CoverWidth = 4.0f;
constexpr float BehindRock = 5.0f;
constexpr float MaxDetour = 30.0f;
constexpr float MinRockRange = 6.0f;

bool Branded(Player* player)
{
    return player->GetMapId() == PitMap && (player->HasAura(OverlordsBrand) || player->HasAura(OverlordsBrandPeriodic));
}

bool NeedsCover(Player* player)
{
    Aura* frost = player->GetAura(Permafrost);
    return frost && frost->GetStackAmount() >= CoverStacks && !PlayerbotAI::IsTank(player);
}

bool EmergencyHeal(Unit* target) { return target && target->IsAlive() && target->HealthBelowPct(EmergencyHealth); }

bool StopRedirects(Player* player)
{
    bool stopped = player->AttackStop();
    if (player->GetCurrentSpell(CURRENT_AUTOREPEAT_SPELL))
    {
        player->InterruptSpell(CURRENT_AUTOREPEAT_SPELL);
        stopped = true;
    }

    for (CurrentSpellTypes slot : {CURRENT_GENERIC_SPELL, CURRENT_CHANNELED_SPELL})
    {
        Spell* spell = player->GetCurrentSpell(slot);
        if (!spell)
            continue;
        SpellInfo const* info = spell->GetSpellInfo();
        if (!info)
            continue;
        if (info->IsPositive() &&
            (!info->HasEffect(SPELL_EFFECT_HEAL) || EmergencyHeal(spell->m_targets.GetUnitTarget())))
            continue;
        player->InterruptSpell(slot);
        stopped = true;
    }
    return stopped;
}
}  // namespace

bool PoSBrandTrigger::IsActive() { return bot->IsInCombat() && Branded(bot); }

bool PoSBrandAction::Execute(Event /*event*/) { return Branded(bot) && StopRedirects(bot); }

bool PoSCoverTrigger::IsActive() { return bot->GetMapId() == PitMap && bot->IsInCombat() && NeedsCover(bot); }

bool PoSCoverAction::isUseful() { return bot->GetMapId() == PitMap && bot->IsInCombat() && NeedsCover(bot); }

bool PoSCoverAction::Execute(Event /*event*/)
{
    InstanceScript* instance = bot->GetInstanceScript();
    Unit* boss = instance ? botAI->GetUnit(instance->GetGuidData(GarfrostGuid)) : nullptr;
    if (!boss || boss->GetEntry() != NPC_GARFROST || !boss->IsAlive() || !boss->IsInCombat() ||
        boss->GetVictim() == bot)
        return false;

    float bestDistance = MaxDetour;
    Position destination;
    for (ObjectGuid const guid : AI_VALUE(GuidVector, "nearest game objects no los"))
    {
        GameObject* rock = botAI->GetGameObject(guid);
        if (!rock || rock->GetEntry() != SaroniteRock || !rock->IsInMap(bot) || rock->IsInvisibleDueToDespawn())
            continue;

        // Permafrost ignores cover in melee range. Match the spell's four-yard test outside it.
        if (!boss->IsWithinMeleeRange(bot) && rock->IsInBetween(boss, bot, CoverWidth))
            return !PlayerbotAI::IsHeal(bot);

        float const distance = rock->GetExactDist2d(boss);
        if (distance < MinRockRange)
            continue;

        float const x = rock->GetPositionX() + BehindRock * (rock->GetPositionX() - boss->GetPositionX()) / distance;
        float const y = rock->GetPositionY() + BehindRock * (rock->GetPositionY() - boss->GetPositionY()) / distance;
        float const detour = bot->GetExactDist(x, y, rock->GetPositionZ());
        if (detour >= bestDistance)
            continue;

        float const z = bot->GetMapHeight(x, y, rock->GetPositionZ());
        if (z == INVALID_HEIGHT)
            continue;
        bestDistance = detour;
        destination.Relocate(x, y, z);
    }

    return bestDistance < MaxDetour &&
           MoveTo(PitMap, destination.GetPositionX(), destination.GetPositionY(), destination.GetPositionZ(), false,
                  false, true, false, MovementPriority::MOVEMENT_COMBAT);
}

float PoSBrandMultiplier::GetValue(Action* action)
{
    if (!Branded(bot) || dynamic_cast<TyrannusAction*>(action))
        return 1.0f;

    // Normal heals restore the boss at 5.5 times their value. Preserve emergency heals and defensive buffs.
    if (auto* heal = dynamic_cast<CastHealingSpellAction*>(action))
        return EmergencyHeal(heal->GetTarget()) ? 1.0f : 0.0f;
    if (dynamic_cast<CastBuffSpellAction*>(action))
        return 1.0f;
    if (dynamic_cast<AttackAction*>(action) || dynamic_cast<CastSpellAction*>(action))
        return 0.0f;
    return 1.0f;
}
