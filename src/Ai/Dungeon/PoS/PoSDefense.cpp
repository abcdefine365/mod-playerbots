/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "PoSDefense.h"

#include <cmath>

#include "ChooseTargetActions.h"
#include "DungeonGuide.h"
#include "GameObject.h"
#include "GenericSpellActions.h"
#include "InstanceScript.h"
#include "Map.h"
#include "Playerbots.h"
#include "PoSActions.h"
#include "PoSTriggers.h"
#include "Spell.h"
#include "SpellAuras.h"

namespace
{
constexpr uint32 PitMap = 658;
constexpr uint32 PitProgress = 4;
constexpr uint32 SecondAmbush = 4;
constexpr uint32 FallenWarrior = 36841;
constexpr uint32 WrathboneColdwraith = 36842;
constexpr uint32 Permafrost = 70336;
constexpr uint32 PermafrostNormal = 68786;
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
constexpr float CoverSide = 3.5f;
static_assert(CoverSide < CoverWidth);

bool FightingAmbush(Player* player)
{
    if (player->GetMapId() != PitMap || !player->IsInCombat() || PlayerbotAI::IsTank(player) ||
        PlayerbotAI::IsHeal(player))
        return false;

    InstanceScript* instance = player->GetInstanceScript();
    return instance && instance->GetData(PitProgress) == SecondAmbush;
}

char const* AmbushDefense(PlayerbotAI* ai)
{
    Player* player = ai->GetBot();
    if (player->GetMapId() != PitMap || !player->IsInCombat() || !player->GetMap()->IsHeroic() ||
        !PlayerbotAI::IsTank(player) || player->IsNonMeleeSpellCast(false) || player->IsCrowdControlled() ||
        player->getAttackers().size() < 4 || !DungeonGuide::HasActiveParty(ai))
        return nullptr;

    InstanceScript* instance = player->GetInstanceScript();
    if (!instance || instance->GetData(PitProgress) != SecondAmbush)
        return nullptr;

    // Both coldwraiths and all four warriors can connect before the healer enters combat.
    uint32 count = 0;
    for (Unit* enemy : player->getAttackers())
        if (enemy->IsAlive() && enemy->EntryEquals(FallenWarrior, WrathboneColdwraith))
            ++count;
    if (count < 4)
        return nullptr;

    switch (player->getClass())
    {
        case CLASS_PALADIN:
            return "divine protection";
        case CLASS_WARRIOR:
            return "shield wall";
        case CLASS_DEATH_KNIGHT:
            return "icebound fortitude";
        case CLASS_DRUID:
            return "barkskin";
        default:
            return nullptr;
    }
}

bool CanFocus(Player* player, Unit* enemy)
{
    return enemy && enemy->GetEntry() == WrathboneColdwraith && enemy->IsAlive() && enemy->IsInCombat() &&
           player->IsWithinDistInMap(enemy, 40.0f) && player->IsValidAttackTarget(enemy) &&
           !enemy->HasBreakableByDamageCrowdControlAura() && player->IsWithinLOSInMap(enemy);
}

bool Branded(Player* player)
{
    return player->GetMapId() == PitMap && (player->HasAura(OverlordsBrand) || player->HasAura(OverlordsBrandPeriodic));
}

bool HealingGarfrost(Player* player)
{
    InstanceScript* instance = player->GetInstanceScript();
    return PlayerbotAI::IsHeal(player) && instance && instance->GetData(0) == IN_PROGRESS;
}

bool NeedsCover(Player* player)
{
    Aura* frost = player->GetAura(Permafrost);
    if (!frost)
        frost = player->GetAura(PermafrostNormal);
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

bool PoSAmbushTrigger::IsActive()
{
    if (char const* defense = AmbushDefense(botAI))
        return botAI->CanCastSpell(defense, bot);
    return FightingAmbush(bot) && AI_VALUE(GuidVector, "prioritized targets").empty();
}

bool PoSAmbushAction::Execute(Event /*event*/)
{
    if (char const* defense = AmbushDefense(botAI))
        return botAI->CanCastSpell(defense, bot) && botAI->CastSpell(defense, bot);

    if (!FightingAmbush(bot) || !AI_VALUE(GuidVector, "prioritized targets").empty())
        return false;

    // The warriors use Shield Block. Focus one caster at a time while the tank holds the melee pack.
    Unit* focus = nullptr;
    for (ObjectGuid guid : AI_VALUE(GuidVector, "attackers"))
    {
        Unit* enemy = botAI->GetUnit(guid);
        if (CanFocus(bot, enemy) && (!focus || enemy->GetGUID() < focus->GetGUID()))
            focus = enemy;
    }
    return focus && AI_VALUE(Unit*, "current target") != focus && Attack(focus);
}

float PoSAmbushMultiplier::GetValue(Action* action)
{
    if (dynamic_cast<DpsAssistAction*>(action) && FightingAmbush(bot) &&
        AI_VALUE(GuidVector, "prioritized targets").empty() && CanFocus(bot, AI_VALUE(Unit*, "current target")))
        return 0.0f;

    return 1.0f;
}

bool PoSBrandTrigger::IsActive() { return bot->IsInCombat() && Branded(bot); }

bool PoSBrandAction::Execute(Event /*event*/) { return Branded(bot) && StopRedirects(bot); }

bool PoSCoverTrigger::IsActive() { return bot->GetMapId() == PitMap && bot->IsInCombat() && (NeedsCover(bot) || HealingGarfrost(bot)); }

bool PoSCoverAction::isUseful() { return bot->GetMapId() == PitMap && bot->IsInCombat() && (NeedsCover(bot) || HealingGarfrost(bot)); }

bool PoSCoverAction::Execute(Event /*event*/)
{
    InstanceScript* instance = bot->GetInstanceScript();
    Unit* boss = instance ? botAI->GetUnit(instance->GetGuidData(GarfrostGuid)) : nullptr;
    if (!boss || boss->GetEntry() != NPC_GARFROST || !boss->IsAlive() || !boss->IsInCombat() ||
        boss->GetVictim() == bot)
        return false;

    if (!botAI->CanMove() || bot->IsFalling() || bot->IsNonMeleeSpellCast(false, false, true) ||
        botAI->HasStrategy("stay", BOT_STATE_COMBAT))
        return false;
    Player* tank = HealingGarfrost(bot) ? DungeonGuide::Tank(bot) : nullptr;
    if (tank && tank->IsAlive())
    {
        bool const linked = bot->GetExactDist(tank) <= 35.0f && bot->IsWithinLOSInMap(tank);
        if (linked && EmergencyHeal(tank))
            return false;
        if (!linked && !bot->isMoving())
        {
            float const bearing = tank->GetAngle(bot);
            for (float offset : {0.8f, -0.8f, 1.4f, -1.4f, 2.0f, -2.0f})
            {
                float const x = tank->GetPositionX() + 12.0f * std::cos(bearing + offset);
                float const y = tank->GetPositionY() + 12.0f * std::sin(bearing + offset);
                float const z =
                    bot->GetMap()->GetHeight(bot->GetPhaseMask(), x, y, bot->GetPositionZ() + 2.0f, true, 6.0f);
                if (std::abs(z - bot->GetPositionZ()) < 3.0f && bot->GetExactDist(x, y, z) < MaxDetour &&
                    boss->GetExactDist(x, y, z) > 6.0f && tank->IsWithinLOS(x, y, z + 1.0f) &&
                    bot->IsWithinLOS(x, y, z + 1.0f) &&
                    MoveTo(PitMap, x, y, z, false, false, true, false, MovementPriority::MOVEMENT_COMBAT))
                    return true;
            }
        }
    }
    if (!NeedsCover(bot))
        return false;

    float bestDistance = MaxDetour;
    Position destination;
    bool const protectTank = tank && tank->IsAlive();
    auto consider = [&](float x, float y, float floor)
    {
        float const detour = bot->GetExactDist(x, y, floor);
        if (detour >= bestDistance)
            return;

        float const z = bot->GetMapHeight(x, y, floor);
        if (z == INVALID_HEIGHT || std::abs(z - floor) > 3.0f ||
            boss->GetExactDist(x, y, z) <= boss->GetMeleeRange(bot))
            return;
        if (protectTank && (tank->GetExactDist(x, y, z) > 32.0f || !tank->IsWithinLOS(x, y, z + 1.5f)))
            return;
        bestDistance = detour;
        destination.Relocate(x, y, z);
    };
    auto takeCover = [&]()
    {
        return bestDistance < MaxDetour &&
               MoveTo(PitMap, destination.GetPositionX(), destination.GetPositionY(), destination.GetPositionZ(), false,
                      false, true, false, MovementPriority::MOVEMENT_COMBAT);
    };

    GameObject* closest = nullptr;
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
        consider(x, y, rock->GetPositionZ());
        if (protectTank && (!closest || bot->GetExactDistSq(rock) < bot->GetExactDistSq(closest)))
            closest = rock;
    }

    if (takeCover())
        return true;
    if (!closest)
        return false;

    // The center can block the healer's view of the tank. Both offsets stay
    // inside the four-yard shadow and still require a clear path and healing lane.
    float const distance = closest->GetExactDist2d(boss);
    float const dx = (closest->GetPositionX() - boss->GetPositionX()) / distance;
    float const dy = (closest->GetPositionY() - boss->GetPositionY()) / distance;
    bestDistance = MaxDetour;
    for (float side : {CoverSide, -CoverSide})
    {
        float const x = closest->GetPositionX() + 2.0f * dx - side * dy;
        float const y = closest->GetPositionY() + 2.0f * dy + side * dx;
        if (bot->IsWithinLOS(x, y, closest->GetPositionZ() + 1.5f))
            consider(x, y, closest->GetPositionZ());
    }
    return takeCover();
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
