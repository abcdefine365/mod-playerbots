/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "UKTriggers.h"

#include "Creature.h"
#include "Playerbots.h"
#include "Spell.h"
#include "ThreatHelpers.h"

bool KelesethFrostTombTrigger::IsActive()
{
    GuidVector members = AI_VALUE(GuidVector, "group members");
    for (auto& member : members)
    {
        Unit* unit = botAI->GetUnit(member);
        if (unit && unit->HasAura(SPELL_FROST_TOMB))
        {
            return true;
        }
    }
    return false;
}

bool DalronnDpsTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "dalronn the controller");
    if (!boss || !boss->isTargetableForAttack()) { return false; }

    // This doesn't cause issues with healers currently and they will continue to heal even when included here
    return !PlayerbotAI::IsTank(bot);
}

bool Ingvar::InSmash(Player* bot, Unit* boss)
{
    // Ingvar locks facing for the three-second cast. The stun and small raid hit are unavoidable here.
    return boss && boss->isTargetableForAttack() && boss->GetExactDist2d(bot) <= 12.0f &&
           boss->HasInArc(float(M_PI), bot) &&
           (boss->FindCurrentSpellBySpellId(SPELL_SMASH) || boss->FindCurrentSpellBySpellId(SPELL_DARK_SMASH));
}

Unit* Ingvar::NearbyAxe(Player* bot, Unit* boss)
{
    // The throw temporarily removes Ingvar's weapon. The moving dummy is not an attack target.
    if (!boss || !bot->GetMap()->IsHeroic() || !boss->isTargetableForAttack() ||
        boss->GetUInt32Value(UNIT_VIRTUAL_ITEM_SLOT_ID))
        return nullptr;

    Creature* axe = bot->FindNearestCreature(NPC_INGVAR_THROW, 8.0f);
    return axe && axe->HasAura(SPELL_THROW_AXE_H) && bot->GetExactDist2d(axe) < 7.0f ? axe : nullptr;
}

uint32 Ingvar::Decurse(Player* bot)
{
    if (PlayerbotAI::IsTank(bot))
        return 0;

    switch (bot->getClass())
    {
        case CLASS_MAGE:
            return 475;  // Remove Curse
        case CLASS_DRUID:
            return 2782;  // Remove Curse
        case CLASS_SHAMAN:
            return 51886;  // Cleanse Spirit
        default:
            return 0;
    }
}

bool Ingvar::CastAtRisk(Player* bot, Unit* boss)
{
    if (!boss || !bot->GetMap()->IsHeroic() || !bot->IsNonMeleeSpellCast(false))
        return false;

    Spell* roar = boss->FindCurrentSpellBySpellId(SPELL_DREADFUL_ROAR_H);
    if (!roar)
        return false;

    Spell* cast = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL);
    if (!cast)
        cast = bot->GetCurrentSpell(CURRENT_CHANNELED_SPELL);

    // Let a heal that will land before the roar finish. Otherwise avoid an eight-second school lock.
    return cast && cast->GetCastTimeRemaining() > 0 &&
           cast->GetCastTimeRemaining() + 150 >= roar->GetCastTimeRemaining();
}

bool IngvarShadowAxeTrigger::IsActive()
{
    if (!bot->IsInCombat() || !bot->GetMap()->IsHeroic())
        return false;

    Unit* boss = FindThreatTarget(bot, "ingvar the plunderer");
    if (!boss)
        return false;

    if (boss->HasUnitFlag2(UNIT_FLAG2_FEIGN_DEATH))
        return !PlayerbotAI::IsTank(bot) && (PlayerbotAI::IsRanged(bot) || PlayerbotAI::IsHeal(bot)) &&
               !bot->isMoving() && !bot->IsNonMeleeSpellCast(false);

    return Ingvar::NearbyAxe(bot, boss) != nullptr;
}

bool IngvarWoeStrikeTrigger::IsActive()
{
    if (!bot->IsInCombat() || !bot->GetMap()->IsHeroic())
        return false;

    Unit* boss = FindThreatTarget(bot, "ingvar the plunderer");
    Unit* victim = boss ? boss->GetVictim() : nullptr;
    if (!victim || !victim->HasAura(SPELL_WOE_STRIKE_H))
        return false;

    uint32 const spell = Ingvar::Decurse(bot);
    return spell && bot->HasSpell(spell);
}

bool IngvarDreadfulRoarTrigger::IsActive()
{
    return Ingvar::CastAtRisk(bot, FindThreatTarget(bot, "ingvar the plunderer"));
}

bool IngvarSmashTankTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "ingvar the plunderer");
    if (!boss)
        return false;
    if (bot->GetMap()->IsHeroic())
        return Ingvar::InSmash(bot, boss);

    return PlayerbotAI::IsTank(bot) &&
           (boss->FindCurrentSpellBySpellId(SPELL_SMASH) || boss->FindCurrentSpellBySpellId(SPELL_DARK_SMASH));
}

bool IngvarSmashTankReturnTrigger::IsActive()
{
    Unit* boss = FindThreatTarget(bot, "ingvar the plunderer");
    if (!boss || !PlayerbotAI::IsTank(bot))
        return false;

    // Only the current victim should return to the front. A chained roar does not prevent the return.
    return !bot->GetMap()->IsHeroic() ||
           (boss->isTargetableForAttack() && boss->GetVictim() == bot &&
            !boss->FindCurrentSpellBySpellId(SPELL_SMASH) && !boss->FindCurrentSpellBySpellId(SPELL_DARK_SMASH));
}

bool NotBehindIngvarTrigger::IsActive()
{
    Unit* ingvar = FindThreatTarget(bot, "ingvar the plunderer");
    if (!ingvar || PlayerbotAI::IsTank(bot) || PlayerbotAI::IsRanged(bot) || PlayerbotAI::IsHeal(bot) ||
        AI_VALUE(Unit*, "current target") != ingvar)
        return false;

    return !AI_VALUE2(bool, "behind", "current target");
}
