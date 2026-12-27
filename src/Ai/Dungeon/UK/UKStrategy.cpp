/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "UKStrategy.h"

#include "Map.h"
#include "Playerbots.h"
#include "UKMultipliers.h"

void WotlkDungeonUKStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    // Prince Keleseth
    triggers.push_back(new TriggerNode("keleseth frost tomb",
             { NextAction("attack frost tomb", ACTION_RAID + 1) }));

    // Skarvald the Constructor & Dalronn the Controller
    triggers.push_back(new TriggerNode("dalronn priority",
             { NextAction("attack dalronn", ACTION_RAID + 1) }));

    // Ingvar the Plunderer
    Map* map = botAI->GetBot()->FindMap();
    bool const heroic = map && map->IsHeroic();
    if (heroic)
    {
        triggers.push_back(
            new TriggerNode("ingvar shadow axe", {NextAction("ingvar avoid axe", ACTION_EMERGENCY + 1)}));
        triggers.push_back(new TriggerNode("ingvar woe strike", {NextAction("ingvar decurse", ACTION_RAID + 2)}));
        triggers.push_back(new TriggerNode("ingvar dreadful roar", {NextAction("ingvar stop cast", ACTION_RAID + 4)}));
    }
    triggers.push_back(new TriggerNode(
        "ingvar smash tank", {NextAction("ingvar dodge smash", heroic ? ACTION_EMERGENCY + 2 : ACTION_MOVE + 5)}));
    triggers.push_back(new TriggerNode("ingvar smash tank return",
            { NextAction("ingvar smash return", ACTION_MOVE + 5) }));
    triggers.push_back(new TriggerNode("not behind ingvar",
            { NextAction("set behind", ACTION_MOVE + 1) }));

}

void WotlkDungeonUKStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new PrinceKelesethMultiplier(botAI));
    multipliers.push_back(new SkarvaldAndDalronnMultiplier(botAI));
    multipliers.push_back(new IngvarThePlundererMultiplier(botAI));
}
