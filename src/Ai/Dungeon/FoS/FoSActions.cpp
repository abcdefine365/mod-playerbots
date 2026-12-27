/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "FoSActions.h"

#include <cmath>

#include "EncounterHelpers.h"
#include "FoSTriggers.h"
#include "Playerbots.h"
#include "Spell.h"
#include "ThreatHelpers.h"

bool MoveFromBronjahmAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "bronjahm");
    if (!boss)
        return false;

    if (bot->GetExactDist2d(boss) < 10.0f)
        return FleePosition(boss->GetPosition(), 15.0f, 2000U);
    else
        return true;

    return false;
}

bool AttackCorruptedSoulFragmentAction::Execute(Event /*event*/)
{
    GuidVector targets = AI_VALUE(GuidVector, "possible targets");

    // If no valid skull target, search for corrupted soul fragment
    for (auto i = targets.begin(); i != targets.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (!unit || !unit->IsAlive())
            continue;

        if (unit->GetEntry() == NPC_CORRUPTED_SOUL_FRAGMENT)
        {
            // Mark corrupted soul fragment with skull if in group and not already marked
            if (Group* group = bot->GetGroup())
            {
                ObjectGuid currentSkullGuid = group->GetTargetIcon(7);
                if (currentSkullGuid.IsEmpty() || currentSkullGuid != unit->GetGUID())
                {
                    group->SetTargetIcon(7, bot->GetGUID(), unit->GetGUID());  // 7 = skull
                }
            }
            break;
        }

    }

    return false;
}

bool BronjahmGroupPositionAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "bronjahm");
    if (!boss)
        return false;

    Aura* aura = botAI->GetAura("soulstorm", boss);
    bool hasAura = aura;

    Unit* corruptedSoul = bot->FindNearestCreature(NPC_CORRUPTED_SOUL_FRAGMENT, 50.0f);
    bool activeSoulExists = corruptedSoul && corruptedSoul->IsAlive();

    if (PlayerbotAI::IsTank(bot) && botAI->HasAggro(boss))
    {
        // If any corrupted soul exists, handle positioning carefully
        if (activeSoulExists)
        {
            GuidVector npcs = AI_VALUE(GuidVector, "nearest hostile npcs");
            for (auto& npc : npcs)
            {
                Unit* unit = botAI->GetUnit(npc);
                if (unit && unit->GetEntry() == NPC_CORRUPTED_SOUL_FRAGMENT)
                {
                    // Soul exists - check positions
                    float soulToBossDist = unit->GetExactDist2d(boss);
                    float tankToBossDist = bot->GetExactDist2d(boss);
                    float soulToTankDist = unit->GetExactDist2d(bot);

                    // Handle edge case: if soul is between tank and boss
                    // This happens when: (tankToBossDist > soulToBossDist) AND (soulToTankDist < tankToBossDist)
                    if (tankToBossDist > soulToBossDist && soulToTankDist < tankToBossDist)
                    {
                        // Calculate position 5 yards behind boss from the soul's perspective
                        float angle = boss->GetAngle(unit);                                  // Angle from boss to soul
                        float oppositeAngle = Position::NormalizeOrientation(angle + M_PI);  // Opposite direction

                        // Calculate position 5 yards behind boss
                        float x = boss->GetPositionX() + 5.0f * cos(oppositeAngle);
                        float y = boss->GetPositionY() + 5.0f * sin(oppositeAngle);
                        float z = boss->GetPositionZ();

                        return MoveTo(bot->GetMapId(), x, y, z, false, false, false, true,
                                      MovementPriority::MOVEMENT_NORMAL);
                    }

                    // If soul is near boss, flee from boss
                    if (soulToBossDist < 10.0f)
                        return FleePosition(unit->GetPosition(), 13.0f, 1000U);

                    // If soul exists but none of the above conditions, don't move to tank position yet
                    bot->SetFacingToObject(boss);
                    return true;
                }
            }
        }
        else
        {
            // No souls exist, safe to move to tank position
            if (bot->GetExactDist2d(BRONJAHM_TANK_POSITION) > 5.0f)
            {
                return MoveTo(bot->GetMapId(), BRONJAHM_TANK_POSITION.GetPositionX(),
                              BRONJAHM_TANK_POSITION.GetPositionY(), BRONJAHM_TANK_POSITION.GetPositionZ(), false,
                              false, false, true, MovementPriority::MOVEMENT_NORMAL);
            }
        }
    }
    else
    {
        float maxMovement = 10.0f;

        if (bot->GetExactDist2d(boss) > maxMovement && !activeSoulExists && (hasAura || boss->FindCurrentSpellBySpellId(SPELL_SOULSTORM_VISUAL) || boss->FindCurrentSpellBySpellId(SPELL_SOULSTORM_VISUAL2)))
        {
            if (PlayerbotAI::IsRanged(bot))
            {
                return Move(bot->GetAngle(boss), fmin(bot->GetExactDist2d(boss) - 6.5f, maxMovement));
            }
            else
            {
                return Move(bot->GetAngle(boss), fmin(bot->GetExactDist2d(boss) - 2.0f, maxMovement));
            }
        }
        else
            return false;
    }

    return false;
}

bool BronjahmGroupPositionAction::isUseful() { return true; }

bool DevourerOfSoulsAction::Execute(Event /*event*/)
{
    Unit* boss = ForgeOfSouls::Devourer(bot);
    if (!boss)
        return false;

    bool stopped = false;
    if (ForgeOfSouls::MirrorsDamage(boss))
    {
        stopped = EncounterHelpers::StopAttackingAndChanneling(bot);
        if (Spell* cast = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL))
        {
            if (cast->GetSpellInfo() && !cast->GetSpellInfo()->IsPositive())
            {
                bot->InterruptSpell(CURRENT_GENERIC_SPELL);
                stopped = true;
            }
        }

        // Recall controlled pets without a permanent change to their stances.
        for (Unit* minion : bot->m_Controlled)
        {
            if (EncounterHelpers::IsControllableMinion(minion) &&
                (minion->GetVictim() == boss || minion->IsNonMeleeSpellCast(false)))
            {
                EncounterHelpers::CallBackPets(bot);
                stopped = true;
                break;
            }
        }
    }

    // The boss can rotate in either direction. Cross to the nearer rear flank as the arc approaches.
    constexpr float halfCircle = static_cast<float>(M_PI);
    constexpr float flankAngle = 0.75f * halfCircle;
    constexpr float flankRange = 7.0f;
    if (!ForgeOfSouls::Sweeps(boss) || !boss->HasInArc(halfCircle, bot))
        return stopped;

    float const angle = boss->GetOrientation() + (boss->GetRelativeAngle(bot) <= halfCircle ? flankAngle : -flankAngle);
    float const x = boss->GetPositionX() + flankRange * std::cos(angle);
    float const y = boss->GetPositionY() + flankRange * std::sin(angle);
    return MoveTo(bot->GetMapId(), x, y, boss->GetPositionZ(), false, false, true, false,
                  MovementPriority::MOVEMENT_COMBAT) ||
           stopped;
}
