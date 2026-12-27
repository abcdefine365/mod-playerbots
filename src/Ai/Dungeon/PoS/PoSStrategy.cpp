/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "PoSStrategy.h"

#include "PoSDefense.h"
#include "PoSMultipliers.h"

void WotlkDungeonPoSStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("pos ambush", {NextAction("pos ambush", ACTION_RAID + 5)}));
    triggers.push_back(new TriggerNode("pos brand", {NextAction("pos brand", ACTION_RAID + 10)}));
    triggers.push_back(new TriggerNode("pos cover", {NextAction("pos cover", ACTION_RAID + 10)}));

    triggers.push_back(new TriggerNode("ick and krick", {NextAction("ick and krick", ACTION_RAID + 5)}));

    triggers.push_back(new TriggerNode("tyrannus", {NextAction("tyrannus", ACTION_RAID + 5)}));
}

void WotlkDungeonPoSStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new IckAndKrickMultiplier(botAI));
    multipliers.push_back(new PoSAmbushMultiplier(botAI));
    multipliers.push_back(new PoSBrandMultiplier(botAI));
}
