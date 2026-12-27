/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "BattlegroundStrategy.h"

#include "BattleGroundTactics.h"
#include "Battleground.h"
#include "ChooseTargetActions.h"
#include "Creature.h"
#include "GenericSpellActions.h"
#include "Multiplier.h"
#include "Playerbots.h"
#include "PvpValues.h"
#include "ReachTargetActions.h"
#include "StrandAction.h"
#include "Vehicle.h"
#include "VehicleActions.h"

namespace
{
class ConvoyFocusMultiplier final : public Multiplier
{
public:
    explicit ConvoyFocusMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "convoy focus") {}

    float GetValue(Action* action) override
    {
        if (!dynamic_cast<AttackEnemyPlayerAction*>(action) || bot->GetVictim() || bot->GetVehicle() ||
            bot->GetTransport() || botAI->HasGameClientMaster())
            return 1.0f;

        Battleground* bg = bot->GetBattleground();
        if (!bg || bg->GetStatus() != STATUS_IN_PROGRESS || bg->GetBgMap() != bot->GetMap())
            return 1.0f;

        if (bg->ToBattlegroundSA() && StrandAction::CanRideThrough(bot) &&
            !context->GetValue<Unit*>("current target")->Get())
            return 0.0f;
        if (bot->IsInCombat() || !bot->getAttackers().empty())
            return 1.0f;

        ObjectGuid guid;
        if (bg->ToBattlegroundSA())
        {
            // Spare riders should pass the old fight instead of opening a new one behind the column.
            if (StrandAction::IsReinforcing(bot))
            {
                Unit* enemy = action->GetTarget();
                if (enemy && enemy->GetVictim() != bot && !bot->IsWithinDistInMap(enemy, 8.0f))
                    return 0.0f;
            }
            guid = StrandAction::GetEscort(bot);
        }
        else if (bg->ToBattlegroundIC())
            guid = IsleSiege::GetGroundStatus(bot).escort;
        if (!guid)
            return 1.0f;

        Creature* engine = bot->GetMap()->GetCreature(guid);
        if (!engine || !engine->IsAlive() || !engine->GetVehicleKit() || !engine->GetVehicleKit()->GetPassenger(0) ||
            !bot->IsWithinDistInMap(engine, 140.0f))
            return 1.0f;

        Unit* enemy = action->GetTarget();
        if (!enemy || enemy->GetVictim() == bot || enemy->GetVictim() == engine ||
            enemy->IsWithinDistInMap(engine, 18.0f) || bot->IsWithinDistInMap(enemy, 8.0f))
            return 1.0f;
        return 0.0f;
    }
};

class AlteracFocusMultiplier : public Multiplier
{
public:
    explicit AlteracFocusMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "alterac focus") {}

    float GetValue(Action* action) override
    {
        if (!dynamic_cast<AttackAction*>(action) || dynamic_cast<ValleyGeneralAction*>(action) ||
            dynamic_cast<MeleeAction*>(action))
            return 1.0f;

        Battleground* bg = bot->GetBattleground();
        if (!bg || bg->GetStatus() != STATUS_IN_PROGRESS || !bg->ToBattlegroundAV() ||
            bg->GetBgMap() != bot->GetMap() || botAI->HasGameClientMaster())
            return 1.0f;

        uint32 const boss = bot->GetTeamId() == TEAM_HORDE ? AV_NPC_A_BOSS : AV_NPC_H_BOSS;
        Unit* next = action->GetTarget();
        if (!next || !next->IsCreature())
            return 1.0f;

        // A marshal can start the whole encounter. Reserve the first attack for the main tank.
        if (!next->IsInCombat() &&
            (next->GetEntry() == BG_AV_CreatureInfo[boss] || ValleyGeneralAction::IsMarshal(next)) &&
            !ValleyGeneralAction::MayPull(bot))
            return 0.0f;

        Unit* victim = bot->GetVictim();
        Creature* general = victim ? victim->ToCreature() : nullptr;
        if (!general || general->GetEntry() != BG_AV_CreatureInfo[boss] || !general->IsAlive() ||
            !general->IsInCombat() || general->IsInEvadeMode() || botAI->IsHeal(bot) ||
            (botAI->IsTank(bot) && !ValleyGeneralAction::IsMainTank(bot)))
            return 1.0f;

        // Only block an assist that would split damage in the general's room.
        Position const& home = general->GetHomePosition();
        if (bot->GetExactDist(home) > 40.0f || general->GetExactDist(home) > 40.0f ||
            !ValleyGeneralAction::IsMarshal(next) || !bot->IsValidAttackTarget(general) ||
            !bot->IsWithinLOSInMap(general))
            return 1.0f;

        return 0.0f;
    }
};

class WarsongTacticsMultiplier : public Multiplier
{
public:
    WarsongTacticsMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "warsong tactics") {}

    float GetValue(Action* action) override
    {
        Battleground* bg = bot->GetBattleground();
        if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS)
            return 1.0f;
        if (auto* attack = dynamic_cast<AttackAction*>(action))
        {
            if (BGTactics::ShouldYieldWsgTactics(botAI) || !IsWsgEscortTargetAllowed(botAI, attack->GetTarget()))
                return 0.0f;
            if (dynamic_cast<AttackEnemyPlayerAction*>(action))
            {
                ObjectGuid guid = context->GetValue<ObjectGuid>("wsg support target")->Get();
                Unit* support = guid.IsEmpty() ? nullptr : botAI->GetUnit(guid);
                if (IsWsgSupportTarget(botAI, support))
                    return 0.0f;
            }
        }
        // Class-specific reach actions can outrank regroup; don't chase a target that left the carrier behind.
        if (auto* reach = dynamic_cast<ReachTargetAction*>(action))
        {
            if (reach->GetTargetName() == "current target" && ShouldRegroupWsgEscort(botAI))
                return 0.0f;
        }
        if (action->GetTargetName() == "current target" && !IsWsgEscortTargetAllowed(botAI, action->GetTarget()) &&
            dynamic_cast<CastSpellAction*>(action) && !dynamic_cast<CastHealingSpellAction*>(action) &&
            ShouldRegroupWsgEscort(botAI))
            return 0.0f;
        return 1.0f;
    }
};
}  // namespace

void WarsongStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new WarsongTacticsMultiplier(botAI));
}

void BGStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("often", { NextAction("bg join", relevance)}));
    triggers.push_back(new TriggerNode("bg invite active", { NextAction("bg status check", relevance)}));
    triggers.push_back(new TriggerNode("timer", { NextAction("bg strategy check", relevance)}));
}

BGStrategy::BGStrategy(PlayerbotAI* botAI) : PassThroughStrategy(botAI) {}

void BattlegroundStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("bg waiting", { NextAction("bg move to start", ACTION_BG)}));
    triggers.push_back(new TriggerNode("bg active", { NextAction("bg move to objective", ACTION_BG)}));
    triggers.push_back(new TriggerNode("often", { NextAction("bg check objective", ACTION_BG + 1)}));
    triggers.push_back(new TriggerNode("dead", { NextAction("bg reset objective force", ACTION_EMERGENCY)}));
}

void WarsongStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(
        new TriggerNode("wsg flag state changed", {NextAction("bg refresh wsg objective", ACTION_BG + 3.0f)}));
    triggers.push_back(new TriggerNode("wsg support threat", {NextAction("attack wsg support", ACTION_HIGH + 1.0f)}));
    triggers.push_back(new TriggerNode("wsg escort separated", {NextAction("wsg regroup", ACTION_HIGH + 2.0f)}));
    triggers.push_back(new TriggerNode(
        "bg active", {NextAction("bg wsg route", ACTION_BG + 1.4f), NextAction("bg wsg approach", ACTION_BG + 1.3f),
                      NextAction("bg wsg corridor", ACTION_BG + 1.2f), NextAction("bg wsg direct", ACTION_BG + 1.1f)}));
    triggers.push_back(new TriggerNode("bg active", {NextAction("bg check flag", ACTION_EMERGENCY + 1.0f)}));
    triggers.push_back(
        new TriggerNode("enemy flagcarrier near", {NextAction("attack enemy flag carrier", ACTION_RAID + 1.0f)}));
    // A nearby escort must be able to resume following before routine actions consume the tick.
    // Regroup and active interception still outrank the short follow.
    triggers.push_back(new TriggerNode("bg active", {NextAction("bg protect fc", ACTION_HIGH + 0.5f)}));
    triggers.push_back(new TriggerNode("often", {NextAction("bg use buff", ACTION_BG)}));
    triggers.push_back(new TriggerNode("low health", {NextAction("bg use buff", ACTION_MOVE)}));
    triggers.push_back(new TriggerNode("low mana", {NextAction("bg use buff", ACTION_MOVE)}));
    triggers.push_back(new TriggerNode("player has flag", {NextAction("bg wsg route", ACTION_EMERGENCY + 0.4f),
                                                           NextAction("bg wsg approach", ACTION_EMERGENCY + 0.3f),
                                                           NextAction("bg wsg corridor", ACTION_EMERGENCY + 0.2f),
                                                           NextAction("bg wsg direct", ACTION_EMERGENCY + 0.1f)}));
}

void AlteracStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new AlteracFocusMultiplier(botAI));
}

void AlteracStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("bg active", {NextAction("valley general", ACTION_MOVE + 1.0f)}));
    triggers.push_back(new TriggerNode("timer bg", { NextAction("bg reset objective force", ACTION_EMERGENCY)}));
}

void ArathiStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("bg active", { NextAction("bg check flag", ACTION_EMERGENCY)}));
    triggers.push_back(new TriggerNode("often", { NextAction("bg use buff", ACTION_BG)}));
    triggers.push_back(new TriggerNode("low health", { NextAction("bg use buff", ACTION_MOVE)}));
    triggers.push_back(new TriggerNode("low mana", { NextAction("bg use buff", ACTION_MOVE)}));
}

void EyeStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("bg active", { NextAction("bg check flag", ACTION_EMERGENCY)}));
    triggers.push_back(new TriggerNode("often", { NextAction("bg use buff", ACTION_BG)}));
    triggers.push_back(new TriggerNode("low health", { NextAction("bg use buff", ACTION_MOVE)}));
    triggers.push_back(new TriggerNode("low mana", { NextAction("bg use buff", ACTION_MOVE)}));
    triggers.push_back(new TriggerNode("enemy flagcarrier near", { NextAction("attack enemy flag carrier", ACTION_RAID)}));
    triggers.push_back(new TriggerNode("player has flag",{ NextAction("bg move to objective", ACTION_EMERGENCY)}));
}

//TODO: Do Priorities
void StrandStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new ConvoyFocusMultiplier(botAI));
}

void StrandStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("bg waiting", {NextAction("strand objective", ACTION_MOVE + 2.0f)}));
    triggers.push_back(new TriggerNode("bg active", {NextAction("strand objective", ACTION_MOVE + 2.0f)}));
    triggers.push_back(new TriggerNode("in vehicle", {NextAction("strand objective", ACTION_INTERRUPT + 1.0f)}));
}

void IsleStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new ConvoyFocusMultiplier(botAI));
}

void IsleStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("bg active", {NextAction("isle assault keep", ACTION_MOVE + 2.0f)}));
    triggers.push_back(new TriggerNode("bg active", {NextAction("isle escort vehicle", ACTION_MOVE + 3.0f)}));
    triggers.push_back(new TriggerNode("bg active", {NextAction("isle intercept vehicle", ACTION_MOVE + 3.5f)}));
    triggers.push_back(new TriggerNode("bg active", {NextAction("isle use bomb", ACTION_MOVE + 4.0f)}));
    triggers.push_back(new TriggerNode("bg active", {NextAction("isle gunship", ACTION_INTERRUPT + 1.0f)}));
    triggers.push_back(new TriggerNode("bg active", {NextAction("isle keep cannon", ACTION_MOVE + 9.5f)}));
    triggers.push_back(new TriggerNode("bg active", { NextAction("bg check flag", ACTION_MOVE)}));
    triggers.push_back(new TriggerNode("bg active", {NextAction("enter vehicle", ACTION_MOVE + 8.0f)}));
    triggers.push_back(new TriggerNode("in vehicle", {NextAction("leave vehicle", ACTION_MOVE + 7.0f)}));
    triggers.push_back(new TriggerNode("in vehicle", {NextAction("isle launch", ACTION_MOVE + 6.5f)}));
    triggers.push_back(new TriggerNode("in vehicle", {NextAction("bg move to objective", ACTION_MOVE + 6.0f)}));
    triggers.push_back(new TriggerNode("in vehicle", { NextAction("hurl boulder", ACTION_MOVE + 9.0f)}));
    triggers.push_back(new TriggerNode("in vehicle", { NextAction("fire cannon", ACTION_MOVE + 9.0f)}));
    triggers.push_back(new TriggerNode("in vehicle", { NextAction("napalm", ACTION_MOVE + 9.0f)}));
    triggers.push_back(new TriggerNode("enemy is close", { NextAction("steam blast", ACTION_MOVE + 9.0f)}));
    triggers.push_back(new TriggerNode("in vehicle", { NextAction("ram", ACTION_MOVE + 9.0f)}));
    triggers.push_back(new TriggerNode("enemy is close", { NextAction("ram", ACTION_MOVE + 9.1f)}));
    triggers.push_back(new TriggerNode("enemy out of melee", { NextAction("steam rush", ACTION_MOVE + 9.2f)}));
    triggers.push_back(new TriggerNode("in vehicle", { NextAction("incendiary rocket", ACTION_MOVE + 9.0f)}));
    triggers.push_back(new TriggerNode("in vehicle", { NextAction("rocket blast", ACTION_MOVE + 9.0f)}));
    // Blade Salvo shares the global cooldown and channels for ten seconds. Only Glaive Throw damages gates.
    triggers.push_back(new TriggerNode("in vehicle", { NextAction("glaive throw", ACTION_MOVE + 9.0f)}));
}

void ArenaStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(
        new TriggerNode("no possible targets", { NextAction("arena tactics", ACTION_BG)}));
}
