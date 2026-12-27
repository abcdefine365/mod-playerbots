/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "HoRStrategy.h"

#include "Creature.h"
#include "HoRActionContext.h"
#include "HoRData.h"
#include "HoRTriggerContext.h"
#include "InstanceScript.h"
#include "Pet.h"
#include "Playerbots.h"

namespace
{
constexpr uint32 GhostlyPriest = 38175;
constexpr uint32 PhantomMage = 38172;
constexpr uint32 RisenWitchDoctor = 36941;
constexpr uint32 LumberingAbomination = 37069;
constexpr uint32 RagingGhoul = 36940;
constexpr float EscortRadius = 12.0f;
constexpr float DefenseRadius = 24.0f;
constexpr float FocusRange = 32.0f;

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
}  // namespace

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

bool HoRDefendAction::Execute(Event /*event*/)
{
    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance || bot->GetMapId() != HallsOfReflection::MapId || !instance->IsEncounterInProgress())
        return false;

    bool const escape = instance->GetBossState(HallsOfReflection::LichKing) == IN_PROGRESS;
    Creature* leader = nullptr;
    if (escape)
    {
        // The pursuer resets his own health. Only the summoned adds open each ice wall.
        if (Creature* pursuer = instance->GetCreature(HallsOfReflection::LichKing))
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
        if (bot->GetExactDist(leader) > EscortRadius)
            return MoveTo(bot->GetMapId(), leader->GetPositionX(), leader->GetPositionY(), leader->GetPositionZ(),
                          false, false, true, false, MovementPriority::MOVEMENT_COMBAT);
    }

    if (PlayerbotAI::IsHeal(bot) || PlayerbotAI::IsTank(bot) || !AI_VALUE(GuidVector, "prioritized targets").empty())
        return false;

    Unit* current = AI_VALUE(Unit*, "current target");
    uint32 priority = current && current->IsAlive() ? FocusPriority(current->GetEntry(), escape) : 0;
    Unit* focus = nullptr;
    for (ObjectGuid const guid : AI_VALUE(GuidVector, "attackers"))
    {
        Unit* attacker = botAI->GetUnit(guid);
        if (!attacker || !attacker->IsAlive() || !attacker->IsInCombat() || !attacker->IsInMap(bot))
            continue;

        uint32 const candidate = FocusPriority(attacker->GetEntry(), escape);
        if (candidate <= priority || bot->GetExactDist(attacker) > FocusRange ||
            (leader && leader->GetExactDist(attacker) > DefenseRadius) || !bot->IsValidAttackTarget(attacker) ||
            !bot->IsWithinLOSInMap(attacker))
            continue;

        priority = candidate;
        focus = attacker;
    }
    return focus && Attack(focus);
}
