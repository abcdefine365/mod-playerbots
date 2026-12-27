/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "TOCStrategy.h"

#include "AiObjectContext.h"
#include "Creature.h"
#include "ObjectAccessor.h"
#include "Playerbots.h"
#include "TOCMultipliers.h"
#include "TOCTriggers.h"

void WotlkDungeonToCStrategy::InitTriggers(std::vector<TriggerNode*>& triggers)
{
    triggers.push_back(new TriggerNode("toc lance", {NextAction("toc lance", ACTION_RAID + 5)}));
    triggers.push_back(new TriggerNode("toc ue lance", {NextAction("toc ue lance", ACTION_RAID + 2)}));
    triggers.push_back(new TriggerNode("toc mount near", {NextAction("toc mount", ACTION_RAID + 4)}));
    triggers.push_back(new TriggerNode("toc mounted", {NextAction("toc mounted", ACTION_RAID + 6)}));
    triggers.push_back(new TriggerNode("toc champions", {NextAction("toc champions", ACTION_RAID + 1)}));
    triggers.push_back(new TriggerNode("toc eadric", {NextAction("toc eadric", ACTION_RAID + 3)}));
}

void WotlkDungeonToCStrategy::InitMultipliers(std::vector<Multiplier*>& multipliers)
{
    multipliers.push_back(new ToCJoustMultiplier(botAI));
}

void WotlkDungeonToCStrategy::AppendTargetExclusions(GuidSet& exclusions, TargetValueExclusionType type)
{
    if (type != TargetValueExclusionType::TankTarget && type != TargetValueExclusionType::DpsTarget)
        return;

    Player* bot = botAI->GetBot();
    if (!bot || !bot->IsInWorld() || bot->GetMapId() != Trial::MapId || !bot->IsInCombat())
        return;

    // Confess summons one of several Memories. Killing it removes Paletress's reflective shield.
    constexpr uint32 ReflectiveShield = 66515;
    AiObjectContext* context = botAI->GetAiObjectContext();
    for (ObjectGuid guid : AI_VALUE_REF(GuidVector, "attackers"))
    {
        Creature* memory = ObjectAccessor::GetCreature(*bot, guid);
        if (!memory || !memory->IsSummon() || !memory->IsAlive() || !bot->IsValidAttackTarget(memory) ||
            memory->HasBreakableByDamageCrowdControlAura())
            continue;

        ObjectGuid owner = memory->GetSummonerGUID();
        if (owner.GetEntry() != NPC_PALETRESS && owner.GetEntry() != NPC_PALETRESS_H)
            continue;

        Creature* paletress = ObjectAccessor::GetCreature(*bot, owner);
        if (paletress && paletress->HasAura(ReflectiveShield))
            exclusions.insert(owner);
    }
}
