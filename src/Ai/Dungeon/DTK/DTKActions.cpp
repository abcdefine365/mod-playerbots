/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DTKActions.h"
#include "DTKTriggers.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

namespace
{
// SpellShapeshiftForm row 10 grants these temporary spells. The warrior's Taunt has a different spell ID.
constexpr uint32 SlayingStrike = 50799;
constexpr uint32 SkeletonTaunt = 49613;
constexpr uint32 BoneArmor = 49609;
constexpr uint32 TouchOfLife = 49617;
constexpr uint8 DrainHealth = 80;
}  // namespace

bool TharonjaSkeletonAction::isUseful() { return bot->IsInCombat() && DrakTharonKeep::Skeleton(bot); }

bool TharonjaSkeletonAction::Cast(uint32 spell, Unit* target)
{
    return bot->HasSpell(spell) && botAI->CanCastSpell(spell, target) && botAI->CastSpell(spell, target);
}

bool TharonjaSkeletonAction::Execute(Event /*event*/)
{
    if (!DrakTharonKeep::Skeleton(bot))
        return false;

    Unit* boss = FindThreatTarget(bot, "the prophet tharon'ja");
    if (!boss || !boss->IsAlive() || !bot->IsValidAttackTarget(boss))
        return false;

    if (PlayerbotAI::IsTank(bot) && boss->GetVictim() != bot && Cast(SkeletonTaunt, boss))
        return true;

    // Touch of Life drains the enemy. Bone Armor targets the skeleton itself.
    if (bot->HealthBelowPct(DrainHealth) && Cast(TouchOfLife, boss))
        return true;
    if (!bot->HasAura(BoneArmor) && Cast(BoneArmor, bot))
        return true;
    return Cast(SlayingStrike, boss);
}

bool CorpseExplodeSpreadAction::Execute(Event /*event*/)
{
    if (!FindThreatTarget(bot, "trollgore")) { return false; }

    float distance = 5.0f;
    float distanceExtra = 2.0f;
    GuidVector corpses = AI_VALUE(GuidVector, "nearest corpses");
    for (auto i = corpses.begin(); i != corpses.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (unit && unit->GetEntry() == NPC_DRAKKARI_INVADER)
        {
            float currentDistance = bot->GetExactDist2d(unit);
            if (currentDistance < distance + distanceExtra)
                return MoveAway(unit, distance + distanceExtra - currentDistance);
        }
    }
    return false;
}

bool AvoidArcaneFieldAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "novos the summoner");
    if (!boss) { return false; }

    float distance = 12.0f;  // 11 unit radius, 1 unit added as buffer
    if (bot->GetExactDist2d(boss) < distance)
    {
        return MoveAway(boss, distance - bot->GetExactDist2d(boss));
    }
    return false;
}

bool NovosDefaultPositionAction::isUseful()
{
    // Distance to tether to centre of room
    float threshold = 15.0f;
    return bot->GetDistance(NOVOS_PARTY_POSITION) > threshold;
}
bool NovosDefaultPositionAction::Execute(Event /*event*/)
{
    float clusterDistance = 4.0f;
    // Only reposition if we're not killing anything
    if (!bot->GetTarget())
    {
        return MoveNear(bot->GetMap()->GetId(),
            NOVOS_PARTY_POSITION.GetPositionX(),
            NOVOS_PARTY_POSITION.GetPositionY(),
            NOVOS_PARTY_POSITION.GetPositionZ(),
            clusterDistance, MovementPriority::MOVEMENT_NORMAL);
    }
    return false;
}

bool NovosTargetPriorityAction::Execute(Event /*event*/)
{
    // Designate a dps char to handle the stairs adds.
    // This is probably better as a melee, so just pick the first
    // melee dps in the party. If none exist, pick the first ranged.
    Player* stairsDps = nullptr;
    GuidVector members = AI_VALUE(GuidVector, "group members");
    for (auto& member : members)
    {
        Player* groupMember = botAI->GetPlayer(member);
        if (!groupMember || !groupMember->IsAlive() || !groupMember->IsInMap(bot))
            continue;

        if (PlayerbotAI::IsDps(groupMember))
        {
            if (PlayerbotAI::IsMelee(groupMember))
            {
                // Found our first melee dps, grab handle and break
                stairsDps = groupMember;
                break;
            }
            else
            {
                // Ranged dps, only set if none already assigned.
                // Don't break, we want to keep searching for a melee instead.
                if (!stairsDps)
                    stairsDps = groupMember;
            }
        }
    }

    Unit* selectedTargets[2] = {nullptr, nullptr};
    GuidVector targets = AI_VALUE(GuidVector, "possible targets no los");

    for (auto i = targets.begin(); i != targets.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (!unit || !unit->IsAlive() || !bot->IsValidAttackTarget(unit))
            continue;
        uint32 creatureId = unit->GetEntry();

        // Tank priority:
        // Hulking Corpse -> Crystal Handler
        if (PlayerbotAI::IsTank(bot))
        {
            if (creatureId == NPC_HULKING_CORPSE)
                selectedTargets[0] = unit;

            else if (creatureId == NPC_CRYSTAL_HANDLER)
                selectedTargets[1] = unit;

        }
        // Dedicated stairs dps is assigned.
        // Priority: Risen Shadowcaster -> Fetid Troll Corpse
        else if (stairsDps && bot == stairsDps)
        {
            if (creatureId == NPC_RISEN_SHADOWCASTER)
            {
                if (!selectedTargets[0] || bot->GetDistance(unit) < bot->GetDistance(selectedTargets[0]) - 5.0f)
                    selectedTargets[0] = unit;

            }
            else if (creatureId == NPC_FETID_TROLL_CORPSE)
            {
                if (!selectedTargets[1] || bot->GetDistance(unit) < bot->GetDistance(selectedTargets[1]) - 5.0f)
                    selectedTargets[1] = unit;
            }
        }
        // All other dps priority:
        // Crystal Handler -> Hulking Corpse
        else if (PlayerbotAI::IsDps(bot))
        {
            if (creatureId == NPC_CRYSTAL_HANDLER)
                selectedTargets[0] = unit;

            else if (creatureId == NPC_HULKING_CORPSE)
                selectedTargets[1] = unit;
        }
    }

    for (Unit* primaryTarget : selectedTargets)
    {
        // Attack the first valid target in the priority list
        if (primaryTarget)
        {
            if (AI_VALUE(Unit*, "current target") != primaryTarget)
            {
                return Attack(primaryTarget);
            }
            // Don't continue loop here, the target exists so we don't
            // want to move down the prio list. We just don't need to send attack
            // command again, just return false and exit the loop that way
            return false;
        }
    }
    return false;
}
