/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "HoRStrategy.h"

#include <algorithm>
#include <cmath>

#include "ChooseTargetActions.h"
#include "Creature.h"
#include "DungeonGuide.h"
#include "EncounterHelpers.h"
#include "HoRActionContext.h"
#include "HoRData.h"
#include "HoRTriggerContext.h"
#include "InstanceScript.h"
#include "Multiplier.h"
#include "Pet.h"
#include "Playerbots.h"

namespace
{
class FalricAuraMultiplier : public Multiplier
{
public:
    explicit FalricAuraMultiplier(PlayerbotAI* ai) : Multiplier(ai, "falric aura") {}

    float GetValue(Action* action) override
    {
        if (!action || bot->getClass() != CLASS_PALADIN || bot->GetMapId() != HallsOfReflection::MapId ||
            !bot->HasAura(48943, bot->GetGUID()))
            return 1.0f;
        InstanceScript* instance = bot->GetInstanceScript();
        if (!instance || instance->GetBossState(0) != IN_PROGRESS)
            return 1.0f;

        // The normal buff strategy otherwise replaces our aura before the first shadow tick.
        auto const name = action->getName();
        if (name == "devotion aura" || name == "retribution aura" || name == "concentration aura" ||
            name == "crusader aura" || name == "fire resistance aura" || name == "frost resistance aura")
            return 0.0f;
        return 1.0f;
    }
};

constexpr uint32 GhostlyPriest = 38175;
constexpr uint32 PhantomMage = 38172;
constexpr uint32 RisenWitchDoctor = 36941;
constexpr uint32 LumberingAbomination = 37069;
constexpr uint32 RagingGhoul = 36940;
constexpr float EscortRadius = 12.0f;
constexpr float DefenseRadius = 24.0f;
constexpr float FocusRange = 32.0f;

// Each new wave attacks the nearest player first. Leave the tank between the pursuer and the casters.
bool BehindEscort(PlayerbotAI* ai, Creature* escort, Creature* pursuer)
{
    constexpr float rearGap = 7.0f;
    Player* bot = ai->GetBot();
    if (!pursuer || !pursuer->IsVisible() || bot->GetExactDist(escort) < rearGap ||
        bot->GetExactDist(pursuer) + rearGap >= escort->GetExactDist(pursuer) || PlayerbotAI::IsTank(bot) ||
        !PlayerbotAI::IsRanged(bot, true) || bot->isMoving() || bot->IsNonMeleeSpellCast(false) || bot->IsFalling() ||
        bot->GetTransport() || bot->GetVehicle() || !ai->CanMove() || ai->HasStrategy("stay", BOT_STATE_COMBAT) ||
        !DungeonGuide::HasActiveParty(ai))
        return false;

    // A healer must be able to finish a rescue before the next move.
    if (PlayerbotAI::IsHeal(bot))
        for (Player* member : ai->GetAllPlayersInGroup())
            if (member && member->IsAlive() && member->IsInMap(bot) && member->HealthBelowPct(65))
                return false;

    return bot->IsWithinLOSInMap(escort);
}

// Two waves can overlap while a priest keeps the first pack alive.
char const* WaveDefense(Player* tank)
{
    constexpr uint32 footman = 38173, rifleman = 38176, mercenary = 38177;
    constexpr uint32 combinedWaves = 6;
    if (!tank->HealthBelowPct(60) || tank->getAttackers().size() < combinedWaves ||
        tank->IsNonMeleeSpellCast(false) || tank->IsCrowdControlled())
        return nullptr;

    uint32 active = 0;
    for (Unit* enemy : tank->getAttackers())
        if (enemy->IsAlive() && enemy->EntryEquals(GhostlyPriest, PhantomMage, footman, rifleman, mercenary))
            ++active;
    if (active < combinedWaves)
        return nullptr;

    switch (tank->getClass())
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

uint32 EscortTaunt(Player* tank)
{
    switch (tank->getClass())
    {
        case CLASS_PALADIN:
            return 62124; // Hand of Reckoning
        case CLASS_WARRIOR:
            return 355;
        case CLASS_DRUID:
            return 6795; // Growl
        case CLASS_DEATH_KNIGHT:
            return 56222; // Dark Command
        default:
            return 0;
    }
}

char const* HallsInterrupt(Player* player)
{
    switch (player->getClass())
    {
        case CLASS_ROGUE:
            return "kick";
        case CLASS_SHAMAN:
            return "wind shear";
        case CLASS_MAGE:
            return "counterspell";
        case CLASS_WARRIOR:
            return "shield bash";
        case CLASS_DEATH_KNIGHT:
            return "mind freeze";
        case CLASS_HUNTER:
            return "silencing shot";
        default:
            return nullptr;
    }
}

uint32 FocusPriority(uint32 entry, bool escape)
{
    if (escape)
    {
        switch (entry)
        {
            case RisenWitchDoctor:
                return 3;
            case LumberingAbomination:
                return 2;
            case RagingGhoul:
                return 1;
            default:
                return 0;
        }
    }
    if (entry == GhostlyPriest)
        return 2;
    return entry == PhantomMage ? 1 : 0;
}
class PursuitFocusMultiplier : public Multiplier
{
public:
    explicit PursuitFocusMultiplier(PlayerbotAI* ai) : Multiplier(ai, "pursuit focus") {}

    float GetValue(Action* action) override
    {
        if (!dynamic_cast<DpsAssistAction*>(action) || botAI->HasGameClientMaster() ||
            bot->GetMapId() != HallsOfReflection::MapId)
            return 1.0f;

        InstanceScript* instance = bot->GetInstanceScript();
        if (!instance || instance->GetBossState(HallsOfReflection::LichKing) != IN_PROGRESS)
            return 1.0f;

        Unit* target = AI_VALUE(Unit*, "current target");
        Creature* leader = instance->GetCreature(HallsOfReflection::EscapeLeader);
        if (leader && target && target->IsAlive() && target->IsInMap(bot) && target->IsInCombat() &&
            FocusPriority(target->GetEntry(), true) && bot->GetExactDist(target) < FocusRange &&
            leader->GetExactDist(target) < DefenseRadius && bot->IsWithinLOSInMap(target) &&
            bot->IsValidAttackTarget(target))
            return 0.0f;

        return 1.0f;
    }
};
}  // namespace

void WotlkDungeonHoRStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new FalricAuraMultiplier(botAI));
    multipliers.push_back(new PursuitFocusMultiplier(botAI));
}

void WotlkDungeonHoRStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("hor defend", {NextAction("hor defend", ACTION_RAID + 5)}));
}

void WotlkDungeonHoRStrategy::AppendTargetExclusions(GuidSet& exclusions, TargetValueExclusionType /*type*/)
{
    Player* bot = botAI->GetBot();
    if (!bot || bot->GetMapId() != HallsOfReflection::MapId)
        return;

    if (InstanceScript* instance = bot->GetInstanceScript())
        if (Creature* pursuer = instance->GetCreature(HallsOfReflection::LichKing))
            exclusions.insert(pursuer->GetGUID());
}

bool HoRDefendTrigger::IsActive()
{
    if (bot->GetMapId() != HallsOfReflection::MapId || !bot->IsInCombat())
        return false;

    InstanceScript* instance = bot->GetInstanceScript();
    return instance && instance->IsEncounterInProgress();
}

bool HoRDefendAction::isUseful() { return bot->GetMapId() == HallsOfReflection::MapId && bot->IsInCombat(); }

bool HoRDefendAction::PrepareForHorror(InstanceScript* instance)
{
    constexpr uint32 falric = 0;
    if (instance->GetBossState(falric) != IN_PROGRESS)
    {
        falricStart = 0;
        return false;
    }

    // Defiling Horror is instant. Reserve one defensive per twenty-second cycle.
    uint32 const now = getMSTime();
    if (!falricStart || falricInstance != bot->GetInstanceId() || getMSTimeDiff(lastObservation, now) > 30000)
    {
        falricStart = now;
        falricInstance = bot->GetInstanceId();
        defendedCycle = 0;
        supportCycle = 0;
    }
    lastObservation = now;
    uint32 const elapsed = getMSTimeDiff(falricStart, now);
    uint32 const cycle = elapsed / 20000 + 1;
    if (bot->IsNonMeleeSpellCast(false) || bot->IsCrowdControlled())
        return false;

    // Repeated shadow ticks can outlast personal cooldowns. Keep healing through the fear.
    uint32 const phase = elapsed % 20000;
    if (supportCycle != cycle && phase >= 10000)
    {
        uint32 spell = 0;
        Unit* recipient = bot;
        if (bot->getClass() == CLASS_PALADIN && !bot->HasAura(48943))
            spell = 48943; // Shadow Resistance Aura
        else if (bot->getClass() == CLASS_DRUID && PlayerbotAI::IsHeal(bot) && phase >= 16500)
        {
            spell = 53251; // Wild Growth
            if (Player* tank = DungeonGuide::Tank(bot); tank && tank->IsAlive() && bot->IsWithinDistInMap(tank, 35.0f))
                recipient = tank;
        }
        if (spell && bot->HasSpell(spell) && botAI->CanCastSpell(spell, recipient) && botAI->CastSpell(spell, recipient))
        {
            supportCycle = cycle;
            return true;
        }
    }
    if (defendedCycle == cycle || phase < 14500)
        return false;

    char const* spell = nullptr;
    switch (bot->getClass())
    {
        case CLASS_DRUID:
            spell = "barkskin";
            break;
        case CLASS_PALADIN:
            spell = "divine protection";
            break;
        case CLASS_WARRIOR:
            spell = "berserker rage";
            break;
        case CLASS_DEATH_KNIGHT:
            spell = "anti-magic shell";
            break;
        case CLASS_PRIEST:
            spell = "fear ward";
            break;
        case CLASS_SHAMAN:
            spell = "tremor totem";
            break;
        case CLASS_ROGUE:
            spell = "cloak of shadows";
            break;
        case CLASS_MAGE:
            spell = "ice barrier";
            break;
        default:
            return false;
    }

    if (!botAI->CanCastSpell(spell, bot) || !botAI->CastSpell(spell, bot))
        return false;
    defendedCycle = cycle;
    return true;
}

bool HoRDefendAction::Execute(Event /*event*/)
{
    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance || bot->GetMapId() != HallsOfReflection::MapId || !instance->IsEncounterInProgress())
        return false;

    if (instance->GetBossState(HallsOfReflection::Marwyn) == IN_PROGRESS && botAI->CanMove())
    {
        constexpr uint32 wellOfCorruption = 72362;
        constexpr float wellRadius = 3.75f;
        auto const wells = EncounterHelpers::GetDynamicObjectPositions(bot, 18.0f, wellOfCorruption);
        for (Position const& well : wells)
            if (well.GetExactDist2d(bot) < wellRadius)
            {
                if (bot->IsNonMeleeSpellCast(false))
                    bot->InterruptNonMeleeSpells(false);
                return StepOutOfArea(well, wellRadius, wells);
            }
    }

    if (PrepareForHorror(instance))
        return true;

    bool const escape = instance->GetBossState(HallsOfReflection::LichKing) == IN_PROGRESS;
    Creature* leader = nullptr;
    if (escape)
    {
        // The pursuer resets his own health. Only the summoned adds open each ice wall.
        Creature* pursuer = instance->GetCreature(HallsOfReflection::LichKing);
        if (pursuer)
        {
            if (bot->GetVictim() == pursuer)
                bot->AttackStop();
            if (AI_VALUE(Unit*, "current target") == pursuer)
                context->GetValue<Unit*>("current target")->Set(nullptr);
            if (Pet* pet = bot->GetPet())
                if (pet->GetVictim() == pursuer)
                    pet->AttackStop();
        }

        leader = instance->GetCreature(HallsOfReflection::EscapeLeader);
        if (!leader || !leader->IsAlive() || !leader->IsVisible())
            return false;

        // The whole party stays in combat even after a wall falls.
        // While the wall holds, let melee close on the same targets the group can select.
        // Otherwise they turn back at twelve yards before reaching a caster at twenty.
        float const leash = leader->isMoving() ? EscortRadius : DefenseRadius;
        if (bot->GetExactDist(leader) > leash || BehindEscort(botAI, leader, pursuer))
            return MoveTo(bot->GetMapId(), leader->GetPositionX(), leader->GetPositionY(), leader->GetPositionZ(),
                          false, false, true, false, MovementPriority::MOVEMENT_COMBAT);

        // The witch doctors hit several players at once. Center Wild Growth on the
        // injured group at the wall without preempting an emergency single-target heal.
        if (PlayerbotAI::IsHeal(bot) && bot->getClass() == CLASS_DRUID && bot->HasSpell(53251) &&
            !bot->IsNonMeleeSpellCast(false) && !bot->IsCrowdControlled())
        {
            Player* center = nullptr;
            uint32 injured = 0;
            for (Player* ally : botAI->GetAllPlayersInGroup())
            {
                if (!ally || !ally->IsAlive() || !ally->IsInMap(bot) || ally->GetExactDist(leader) > DefenseRadius)
                    continue;
                if (ally->HealthBelowPct(35))
                    return false;
                if (ally->HealthBelowPct(88) && ally->GetExactDist(leader) < EscortRadius)
                {
                    ++injured;
                    if (!center || ally->GetExactDist(leader) < center->GetExactDist(leader))
                        center = ally;
                }
            }
            if (injured >= 2 && center && botAI->CanCastSpell(53251, center) && botAI->CastSpell(53251, center))
                return true;
        }

        // Vomit Spray is an instant ten-yard cone. Cross behind the abomination before
        // it casts, keeping the escort reachable and the tank in control of its facing.
        if (!PlayerbotAI::IsTank(bot) && botAI->CanMove() && !bot->isMoving() && !bot->IsNonMeleeSpellCast(false))
            for (Player* ally : botAI->GetAllPlayersInGroup())
            {
                if (!ally || !ally->IsAlive() || !ally->IsInMap(bot))
                    continue;

                for (Unit* add : ally->getAttackers())
                {
                    if (add->GetEntry() != LumberingAbomination || !add->IsAlive() || add->GetVictim() == bot ||
                        !add->IsInMap(bot) || add->GetExactDist2d(bot) > 11.0f ||
                        !add->HasInArc(float(M_PI), bot))
                        continue;

                    float const side = add->GetRelativeAngle(bot) <= float(M_PI) ? 1.0f : -1.0f;
                    float const radius = PlayerbotAI::IsMelee(bot) ? 3.5f : 7.0f;
                    for (float sign : {side, -side})
                    {
                        float const angle = add->GetOrientation() + sign * 2.2f;
                        float const x = add->GetPositionX() + radius * std::cos(angle);
                        float const y = add->GetPositionY() + radius * std::sin(angle);
                        float const z = bot->GetMapHeight(x, y, bot->GetPositionZ() + 2.0f, true, 6.0f);
                        if (std::abs(z - bot->GetPositionZ()) < 3.0f && leader->GetExactDist(x, y, z) < leash &&
                            bot->IsWithinLOS(x, y, z + 1.0f) &&
                            MoveTo(bot->GetMapId(), x, y, z, false, false, true, false, MovementPriority::MOVEMENT_COMBAT))
                            return true;
                    }
                }
            }
    }

    if (!escape && PlayerbotAI::IsTank(bot))
    {
        if (!instance->IsBossDone(HallsOfReflection::Marwyn) && DungeonGuide::HasActiveParty(botAI))
            if (char const* defense = WaveDefense(bot))
                return botAI->CanCastSpell(defense, bot) && botAI->CastSpell(defense, bot);
        return false;
    }
    // An automatic focus must not suppress taunts and interrupts during the chase.
    if (!AI_VALUE(GuidVector, "prioritized targets").empty() && (!escape || botAI->HasGameClientMaster()))
        return false;

    // The next wave can engage while the back line is still at the previous spawn.
    // Use the tank's actual attackers, including casters outside a follower's combat list.
    Player* tank = nullptr;
    if (!escape && !instance->IsBossDone(HallsOfReflection::Marwyn) && DungeonGuide::HasActiveParty(botAI))
        tank = DungeonGuide::Tank(bot);
    if (tank && tank->IsAlive() && tank->IsInCombat() && tank->IsInMap(bot))
    {
        float const distance = bot->GetExactDist(tank);
        if (distance > DefenseRadius && distance < 60.0f && botAI->CanMove() && !bot->IsNonMeleeSpellCast(false) &&
            !bot->isMoving() && !bot->IsFalling() && !bot->GetVehicle() &&
            std::any_of(
                tank->getAttackers().begin(), tank->getAttackers().end(),
                [](Unit* attacker) { return attacker->IsAlive() && FocusPriority(attacker->GetEntry(), false); }))
        {
            // Close the gap without stacking the casters on top of the tank.
            float const angle = tank->GetAngle(bot);
            float const x = tank->GetPositionX() + EscortRadius * std::cos(angle);
            float const y = tank->GetPositionY() + EscortRadius * std::sin(angle);
            float const z = bot->GetMapHeight(x, y, tank->GetPositionZ() + 2.0f, true, 6.0f);
            if (std::abs(z - tank->GetPositionZ()) < 3.0f && bot->IsWithinLOS(x, y, z + 1.0f) &&
                MoveTo(bot->GetMapId(), x, y, z, false, false, true, false, MovementPriority::MOVEMENT_COMBAT))
                return true;
        }
    }
    else
        tank = nullptr;

    if (PlayerbotAI::IsHeal(bot))
        return false;

    // Dark Mending can restore the wave every six seconds. Interrupt the cast even when
    // the priest is already our target, without changing the healer's action priority.
    if (tank && !bot->IsCrowdControlled() && !bot->IsNonMeleeSpellCast(false, false, true))
        if (char const* interrupt = HallsInterrupt(bot))
            for (Player* member : botAI->GetAllPlayersInGroup())
            {
                if (!member || !member->IsAlive() || !member->IsInMap(bot))
                    continue;
                for (Unit* priest : member->getAttackers())
                    if (priest->GetEntry() == GhostlyPriest && priest->FindCurrentSpellBySpellId(72322) &&
                        bot->IsValidAttackTarget(priest) && bot->IsWithinLOSInMap(priest) &&
                        botAI->IsInterruptableSpellCasting(priest, interrupt) &&
                        botAI->CanCastSpell(interrupt, priest) && botAI->CastSpell(interrupt, priest))
                        return true;
            }

    Unit* current = AI_VALUE(Unit*, "current target");
    bool const nearby = current && current->IsAlive() &&
                        (!leader || (current->IsInMap(bot) && leader->GetExactDist(current) <= DefenseRadius));
    uint32 priority = nearby ? FocusPriority(current->GetEntry(), escape) : 0;
    // Prefer a wounded caster over a fresh one without changing targets on every damage tick.
    float remaining = nearby ? current->GetHealthPct() : 100.0f;
    Unit* focus = nullptr;
    auto consider = [&](Unit* attacker)
    {
        if (!attacker || !attacker->IsAlive() || !attacker->IsInCombat() || !attacker->IsInMap(bot))
            return;

        uint32 const candidate = FocusPriority(attacker->GetEntry(), escape);
        bool const finish = escape && candidate == priority && candidate && attacker != current &&
                            attacker->GetHealthPct() + 15.0f < remaining;
        if ((!finish && candidate <= priority) || bot->GetExactDist(attacker) > FocusRange ||
            (leader && leader->GetExactDist(attacker) > DefenseRadius) || !bot->IsValidAttackTarget(attacker) ||
            !bot->IsWithinLOSInMap(attacker))
            return;

        priority = candidate;
        remaining = attacker->GetHealthPct();
        focus = attacker;
    };
    if (tank)
        for (Unit* attacker : tank->getAttackers())
            consider(attacker);
    // Pursuit adds start on the nearest player. Include the rear guard without chasing past the escort.
    if (leader && !bot->IsCrowdControlled() && !bot->IsNonMeleeSpellCast(false))
        for (Player* member : botAI->GetAllPlayersInGroup())
        {
            if (!member || !member->IsAlive() || !member->IsInMap(bot))
                continue;
            for (Unit* enemy : member->getAttackers())
            {
                consider(enemy);
                if (bot->getClass() == CLASS_PALADIN && PlayerbotAI::IsTank(bot) &&
                    FocusPriority(enemy->GetEntry(), true) && enemy->GetVictim() == member &&
                    leader->GetExactDist(enemy) <= DefenseRadius && bot->IsValidAttackTarget(enemy) &&
                    bot->IsWithinLOSInMap(enemy))
                {
                    // The pursuit waves are undead. Stun the melee pack and peel casters off the back line.
                    if (bot->GetExactDist(enemy) < 9.0f && (enemy->GetEntry() == RisenWitchDoctor ||
                        member->getAttackers().size() >= 3) && botAI->CanCastSpell("holy wrath", bot) &&
                        botAI->CastSpell("holy wrath", bot))
                        return true;
                    if (member != bot && (PlayerbotAI::IsHeal(member) || member->getAttackers().size() >= 2) &&
                        botAI->CanCastSpell("righteous defense", member) && botAI->CastSpell("righteous defense", member))
                        return true;
                    if (enemy->GetEntry() == RisenWitchDoctor && enemy->IsNonMeleeSpellCast(false) &&
                        botAI->CanCastSpell("avenger's shield", enemy) && botAI->CastSpell("avenger's shield", enemy))
                        return true;
                }
                if (enemy->GetEntry() == LumberingAbomination && member != bot && PlayerbotAI::IsTank(bot) &&
                    enemy->GetVictim() == member && leader->GetExactDist(enemy) <= DefenseRadius &&
                    bot->IsValidAttackTarget(enemy) && bot->IsWithinLOSInMap(enemy))
                    if (uint32 taunt = EscortTaunt(bot))
                        if (botAI->CanCastSpell(taunt, enemy) && botAI->CastSpell(taunt, enemy))
                            return true;
                if (enemy->GetEntry() == RisenWitchDoctor && enemy->IsNonMeleeSpellCast(false) &&
                    leader->GetExactDist(enemy) <= DefenseRadius && bot->IsValidAttackTarget(enemy) &&
                    bot->IsWithinLOSInMap(enemy))
                    if (char const* interrupt = HallsInterrupt(bot))
                        if (botAI->IsInterruptableSpellCasting(enemy, interrupt) &&
                            botAI->CanCastSpell(interrupt, enemy) && botAI->CastSpell(interrupt, enemy))
                            return true;
            }
        }
    for (ObjectGuid const guid : AI_VALUE(GuidVector, "attackers"))
        consider(botAI->GetUnit(guid));
    return focus && Attack(focus);
}
