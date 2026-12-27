/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DTKStrategy.h"

#include "DTKMultipliers.h"
#include "Playerbots.h"

void WotlkDungeonDTKStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    // Trollgore
    triggers.push_back(new TriggerNode("corpse explode",
        { NextAction("corpse explode spread", ACTION_MOVE + 5) }));

    // Novos the Summoner
    triggers.push_back(new TriggerNode("arcane field", {NextAction("avoid arcane field", ACTION_RAID + 6),
                                                        NextAction("novos positioning", ACTION_RAID + 5),
                                                        NextAction("novos target priority", ACTION_RAID + 4)}));

    // Dred can use Bellowing Roar at 67 and 34 percent health.
    if (botAI->GetBot()->getClass() == CLASS_SHAMAN)
        triggers.push_back(new TriggerNode("dred roar", {NextAction("tremor totem", ACTION_RAID + 1)}));
    if (botAI->GetBot()->getClass() == CLASS_PRIEST)
        triggers.push_back(new TriggerNode("dred roar", {NextAction("fear ward on main tank", ACTION_RAID + 1)}));

    // The Prophet Tharon'ja
    triggers.push_back(new TriggerNode("tharon'ja out of melee", {NextAction("reach melee", ACTION_RAID + 4)}));
    triggers.push_back(new TriggerNode("gift of tharon'ja", {NextAction("tharonja skeleton", ACTION_RAID + 3)}));
}

void WotlkDungeonDTKStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new DrakTharonRampMultiplier(botAI));
    multipliers.push_back(new NovosMultiplier(botAI));
    multipliers.push_back(new TharonjaMultiplier(botAI));
}
