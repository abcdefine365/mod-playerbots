/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "AKStrategy.h"

#include "AKMultipliers.h"
#include "DungeonGuide.h"
#include "InstanceScript.h"
#include "Playerbots.h"

void WotlkDungeonOKStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    // Elder Nadox
    triggers.push_back(new TriggerNode("nadox guardian",
        { NextAction("attack nadox guardian", ACTION_RAID + 5) }));

    triggers.push_back(new TriggerNode("taldaram sphere", {NextAction("avoid taldaram sphere", ACTION_RAID + 5)}));
    triggers.push_back(new TriggerNode("amanitar mushroom", {NextAction("use healthy mushroom", ACTION_RAID + 5)}));

    // Jedoga Shadowseeker
    triggers.push_back(new TriggerNode("jedoga volunteer",
        { NextAction("attack jedoga volunteer", ACTION_RAID + 5) }));

    // Herald Volazj
    // Trash mobs before him have a big telegraphed shadow crash spell,
    // this can be avoided and is intended to be dodged
    triggers.push_back(new TriggerNode("shadow crash",
        { NextAction("avoid shadow crash", ACTION_MOVE + 5) }));
}

void WotlkDungeonOKStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new ElderNadoxMultiplier(botAI));
    multipliers.push_back(new AmanitarMultiplier(botAI));
    multipliers.push_back(new JedogaShadowseekerMultiplier(botAI));
    multipliers.push_back(new ForgottenOneMultiplier(botAI));
}

void WotlkDungeonOKStrategy::AppendTargetExclusions(GuidSet& exclusions, TargetValueExclusionType /*type*/)
{
    Player* bot = botAI->GetBot();
    if (!bot || !bot->IsInWorld() || bot->GetMapId() != MAP_AHN_KAHET_THE_OLD_KINGDOM || !bot->IsInCombat())
        return;

    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance || instance->GetBossState(4) != IN_PROGRESS || !DungeonGuide::HasActiveParty(botAI))
        return;

    // Keep the tank on Amanitar. The Mini action selects a healthy mushroom explicitly when needed.
    for (ObjectGuid guid : botAI->GetAiObjectContext()->GetValue<GuidVector>("attackers")->RefGet())
        if (guid.GetEntry() == 30435 || guid.GetEntry() == 30391)
            exclusions.insert(guid);
}
