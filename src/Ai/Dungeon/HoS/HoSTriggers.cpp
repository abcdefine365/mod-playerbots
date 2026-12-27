/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "HoSTriggers.h"

#include "Map.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool KrystallusGroundSlamTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "krystallus");
    if (!boss || !bot->IsInCombat() || bot->Unit::IsFalling())
        return false;

    if (bot->HasAura(SPELL_GROUND_SLAM) || bot->HasAura(DEBUFF_GROUND_SLAM))
        return true;

    // Ranged players arrive stacked on the ramp. Spread before the knockback carries the stack out of reach.
    if (PlayerbotAI::IsTank(bot) || (!PlayerbotAI::IsRanged(bot) && !PlayerbotAI::IsHeal(bot)) ||
        bot->IsNonMeleeSpellCast(false) || bot->isMoving() || bot->GetExactDist(boss) > 30.0f)
        return false;

    float const spacing = bot->GetMap()->IsHeroic() ? 15.0f : 9.0f;
    for (ObjectGuid const guid : AI_VALUE(GuidVector, "group members"))
    {
        Unit* ally = botAI->GetUnit(guid);
        if (ally && ally != bot && ally->IsAlive() && ally->IsInMap(bot) && bot->GetExactDist2d(ally) < spacing)
            return true;
    }
    return false;
}

bool SjonnirLightningRingTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "sjonnir the ironshaper");
    if (!boss) { return false; }

    return boss->HasUnitState(UNIT_STATE_CASTING) && boss->FindCurrentSpellBySpellId(SPELL_LIGHTNING_RING);
}
