/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "ANActions.h"

#include <algorithm>
#include <cmath>
#include <list>

#include "ANTriggers.h"
#include "Creature.h"
#include "DungeonDescent.h"
#include "DungeonGuide.h"
#include "Group.h"
#include "InstanceScript.h"
#include "Map.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool AnubarakBurrowAction::isUseful()
{
    constexpr uint32 azjolNerub = 601;
    return bot->GetMapId() == azjolNerub && bot->IsInCombat();
}

bool AnubarakBurrowAction::Execute(Event /*event*/)
{
    if (DungeonDescent::NeedsArenaEntry(botAI))
        return MoveTo(bot->GetMapId(), 550.0f, 267.0f, 224.0f, false, false, true, false,
                      MovementPriority::MOVEMENT_COMBAT);

    constexpr uint32 guardian = 29216;
    constexpr uint32 venomancer = 29217;
    constexpr float regroupRadius = 18.0f;
    constexpr float pursuitLimit = 28.0f;
    Position const center = {550.62f, 253.59f, 223.97f};

    // Impale Target shows 53455 for four seconds before the four-yard burst on either difficulty.
    // Stay on the arena floor and check every warning before choosing a side to step toward.
    constexpr uint32 impaleTarget = 29184, warning = 53455;
    std::list<Creature*> spikes;
    bot->GetCreatureListWithEntryInGrid(spikes, impaleTarget, 16.0f);
    spikes.remove_if(
        [this](Creature* spike)
        { return !spike->HasAura(warning) || std::abs(spike->GetPositionZ() - bot->GetPositionZ()) > 4.0f; });
    for (Creature* spike : spikes)
    {
        if (bot->GetExactDist2d(spike) >= 5.0f || !IsMovingAllowed())
            continue;

        for (float offset : {0.0f, 1.57f, -1.57f, 3.14f})
        {
            float const angle = spike->GetAngle(bot) + offset;
            Position const safe(spike->GetPositionX() + 7.0f * std::cos(angle),
                                spike->GetPositionY() + 7.0f * std::sin(angle), center.GetPositionZ());
            if (safe.GetExactDist2d(&center) > pursuitLimit ||
                !bot->IsWithinLOS(safe.GetPositionX(), safe.GetPositionY(), safe.GetPositionZ() + 1.5f) ||
                std::any_of(spikes.begin(), spikes.end(),
                            [&safe](Creature* other) { return other->GetExactDist2d(&safe) < 6.0f; }))
                continue;
            return MoveTo(bot->GetMapId(), safe.GetPositionX(), safe.GetPositionY(), safe.GetPositionZ(), false, false,
                          true, false, MovementPriority::MOVEMENT_FORCED);
        }
    }

    // During the final burrow the healer can pick up several adds while the tank is still by the door.
    // Check the healer's actual attackers before selecting the next large add for damage.
    if (bot->GetMap()->IsHeroic() && PlayerbotAI::IsTank(bot) && DungeonGuide::HasActiveParty(botAI))
    {
        for (Player* healer : botAI->GetAllPlayersInGroup())
        {
            if (!healer || healer == bot || !healer->IsAlive() || !healer->IsInMap(bot) ||
                !PlayerbotAI::IsHeal(healer) || healer->GetExactDist2d(&center) > pursuitLimit)
                continue;

            Unit* threat = nullptr;
            for (Unit* enemy : healer->getAttackers())
            {
                if (!enemy->EntryEquals(guardian, venomancer, 29213, 29214) || enemy->GetVictim() != healer ||
                    !enemy->IsAlive() || !bot->IsValidAttackTarget(enemy) || !bot->IsWithinLOSInMap(enemy) ||
                    enemy->HasBreakableByDamageCrowdControlAura() || enemy->GetExactDist2d(&center) > pursuitLimit)
                    continue;
                if (!threat || enemy->GetEntry() == guardian || enemy->GetEntry() == venomancer)
                    threat = enemy;
            }
            if (!threat)
                break;

            if (bot->getClass() == CLASS_PALADIN && healer->getAttackers().size() > 1 &&
                botAI->CanCastSpell("righteous defense", healer) && botAI->CastSpell("righteous defense", healer))
                return true;

            auto taunt = [this, threat](char const* spell)
            { return botAI->CanCastSpell(spell, threat) && botAI->CastSpell(spell, threat); };
            if ((bot->getClass() == CLASS_PALADIN && taunt("hand of reckoning")) ||
                (bot->getClass() == CLASS_WARRIOR && taunt("taunt")) ||
                (bot->getClass() == CLASS_DEATH_KNIGHT && taunt("dark command")) ||
                (bot->getClass() == CLASS_DRUID && taunt("growl")))
                return true;

            if (bot->GetExactDist2d(&center) > 12.0f && bot->GetExactDist2d(healer) > 18.0f && IsMovingAllowed() &&
                !bot->isMoving() &&
                std::none_of(spikes.begin(), spikes.end(),
                             [&center](Creature* spike) { return spike->GetExactDist2d(&center) < 6.0f; }))
                return MoveTo(bot->GetMapId(), center.GetPositionX(), center.GetPositionY(), center.GetPositionZ(),
                              false, false, true, false, MovementPriority::MOVEMENT_COMBAT);
            break;
        }
    }

    // The last large add's death shortens the burrow phase. Keep melee inside the 32-yard arena.
    if (!PlayerbotAI::IsHeal(bot))
    {
        Unit* current = AI_VALUE(Unit*, "current target");
        Unit* focus = nullptr;
        for (ObjectGuid const guid : AI_VALUE(GuidVector, "attackers"))
        {
            Unit* unit = botAI->GetUnit(guid);
            if (!unit || !unit->IsAlive() || !unit->IsInCombat() || !unit->IsInMap(bot) ||
                (unit->GetEntry() != guardian && unit->GetEntry() != venomancer) ||
                unit->GetExactDist2d(&center) > pursuitLimit || !bot->IsValidAttackTarget(unit) ||
                !bot->IsWithinLOSInMap(unit))
                continue;
            if (!focus || (unit->GetEntry() == venomancer && focus->GetEntry() != venomancer) ||
                (unit == current && unit->GetEntry() == focus->GetEntry()))
                focus = unit;
        }
        if (focus)
            return current != focus && Attack(focus);
    }
    if (bot->GetExactDist2d(&center) <= regroupRadius)
        return false;
    return MoveTo(bot->GetMapId(), center.GetPositionX(), center.GetPositionY(), center.GetPositionZ(), false, false,
                  true, false, MovementPriority::MOVEMENT_COMBAT);
}

bool AttackWebWrapAction::isUseful() { return !PlayerbotAI::IsHeal(bot); }
bool AttackWebWrapAction::Execute(Event /*event*/)
{
    Unit* webWrap = nullptr;
    GuidVector targets = AI_VALUE(GuidVector, "possible targets no los");

    for (auto i = targets.begin(); i != targets.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (unit && unit->GetEntry() == NPC_WEB_WRAP && unit->IsAlive() && unit->IsInMap(bot) &&
            bot->IsValidAttackTarget(unit) && bot->IsWithinLOSInMap(unit))
        {
            webWrap = unit;
            break;
        }
    }
    if (!webWrap || AI_VALUE(Unit*, "current target") == webWrap)
    {
        return false;
    }

    return Attack(webWrap);
}

namespace
{
bool CounterWatcherPack(PlayerbotAI* ai, Unit* skirmisher, Unit* caster, Unit* watcher)
{
    Player* player = ai->GetBot();
    if (player->IsNonMeleeSpellCast(false) || player->IsCrowdControlled())
        return false;

    auto cast = [ai](char const* spell, Unit* target)
    { return ai->CanCastSpell(spell, target) && ai->CastSpell(spell, target); };
    auto interrupt = [ai, caster, &cast](char const* spell)
    {
        return caster && caster->IsNonMeleeSpellCast(true) && ai->IsInterruptableSpellCasting(caster, spell) &&
               cast(spell, caster);
    };

    // Fixate ignores threat. Stun the skirmisher and save taunts for the stun-immune watcher.
    bool const stun = skirmisher && !skirmisher->IsCrowdControlled();
    bool const tank = PlayerbotAI::IsTank(player);
    bool const taunt = tank && watcher && watcher->GetVictim() && watcher->GetVictim() != player;
    bool const burst = tank && watcher && (skirmisher || caster) && player->GetHealthPct() < 80.0f;
    switch (player->getClass())
    {
        case CLASS_SHAMAN:
            return !PlayerbotAI::IsHeal(player) && interrupt("wind shear");
        case CLASS_MAGE:
            return interrupt("counterspell");
        case CLASS_ROGUE:
            return interrupt("kick") ||
                   (stun && player->GetComboPoints(skirmisher) >= 2 && cast("kidney shot", skirmisher)) ||
                   (stun && skirmisher->GetVictim() == player && cast("evasion", player));
        case CLASS_DEATH_KNIGHT:
            return interrupt("mind freeze") || interrupt("strangulate") || (taunt && cast("dark command", watcher)) ||
                   (burst && cast("icebound fortitude", player));
        case CLASS_WARRIOR:
            return interrupt("shield bash") || (taunt && cast("taunt", watcher)) ||
                   (burst && cast("shield block", player)) || (stun && cast("concussion blow", skirmisher));
        case CLASS_PALADIN:
            return (taunt && cast("hand of reckoning", watcher)) || (burst && cast("divine protection", player)) ||
                   (stun && !PlayerbotAI::IsHeal(player) && cast("hammer of justice", skirmisher));
        case CLASS_DRUID:
            return (taunt && cast("growl", watcher)) ||
                   (watcher && (skirmisher || caster) && (tank || !player->getAttackers().empty()) &&
                    cast("barkskin", player)) ||
                   (tank && stun && cast("bash", skirmisher));
        default:
            return false;
    }
}

bool StabilizeWatcherVictim(PlayerbotAI* ai)
{
    Player* healer = ai->GetBot();
    if (healer->getClass() != CLASS_DRUID || !PlayerbotAI::IsHeal(healer) || healer->IsCrowdControlled() ||
        healer->IsNonMeleeSpellCast(false) || healer->GetHealthPct() < 30.0f)
        return false;

    Group* group = healer->GetGroup();
    if (!group || group->isRaidGroup())
        return false;

    // Fixate can put the next lethal hit on a damage dealer while the tank has full health.
    Player* patient = nullptr;
    float lowest = 65.0f;
    for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
    {
        Player* member = ref->GetSource();
        if (!member || !member->IsAlive() || !member->IsInCombat() || member->GetHealthPct() >= lowest ||
            !healer->IsWithinDistInMap(member, 38.0f) || !healer->IsWithinLOSInMap(member))
            continue;

        for (Unit* attacker : member->getAttackers())
            if (attacker && Krikthir::WatcherPriority(attacker->GetEntry()))
            {
                patient = member;
                lowest = member->GetHealthPct();
                break;
            }
    }
    if (!patient)
        return false;

    auto cast = [ai, patient](char const* spell)
    { return ai->CanCastSpell(spell, patient) && ai->CastSpell(spell, patient); };
    return cast("swiftmend") || cast("nourish") || cast("regrowth");
}
}  // namespace

bool WatchersTargetAction::isUseful()
{
    return Krikthir::InRoom(bot) && (bot->GetMap()->IsHeroic() || !PlayerbotAI::IsTank(bot));
}

bool WatchersTargetAction::Execute(Event /*event*/)
{
    if (bot->GetMap()->IsHeroic() && StabilizeWatcherVictim(botAI))
        return true;

    Unit* current = AI_VALUE(Unit*, "current target");
    if ((current && current->IsAlive() && current->GetEntry() == NPC_WEB_WRAP) ||
        !AI_VALUE(GuidVector, "prioritized targets").empty())
        return false;

    // The three watcher packs stand side by side. Do not run past the tank into the next formation.
    Unit* tank = AI_VALUE(Unit*, "main tank");
    if (tank && tank != bot && tank->IsAlive() && tank->IsInMap(bot) && tank->GetPositionY() > 660.0f &&
        bot->GetPositionY() + 8.0f < tank->GetPositionY() && bot->IsWithinDistInMap(tank, 45.0f) &&
        !bot->IsNonMeleeSpellCast(false) && !bot->IsCrowdControlled() && !bot->IsRooted())
        return MoveTo(tank, 2.0f, MovementPriority::MOVEMENT_COMBAT);

    bool const heroic = bot->GetMap()->IsHeroic();
    if (!heroic && !PlayerbotAI::IsDps(bot))
        return false;

    Unit* focus = nullptr;
    Unit* skirmisher = nullptr;
    Unit* caster = nullptr;
    Unit* watcher = nullptr;
    uint32 best = 0;
    for (ObjectGuid const guid : AI_VALUE(GuidVector, "attackers"))
    {
        Unit* npc = botAI->GetUnit(guid);
        if (!npc || !npc->IsAlive() || !npc->IsInCombat() || !npc->IsInMap(bot))
            continue;

        uint32 priority = Krikthir::WatcherPriority(npc->GetEntry());
        if (!priority || npc->HasBreakableByDamageCrowdControlAura() || !bot->IsValidAttackTarget(npc) ||
            !bot->IsWithinLOSInMap(npc))
            continue;

        if (npc->GetEntry() == NPC_WATCHER_SKIRMISHER)
            skirmisher = npc;
        else if (npc->GetEntry() == NPC_WATCHER_SHADOWCASTER)
            caster = npc;
        else if (npc->EntryEquals(NPC_WATCHER_GASHRA, NPC_WATCHER_NARJIL, NPC_WATCHER_SILTHIK))
            watcher = npc;

        // Protect the healer first, even when the other pack still has a skirmisher.
        Unit* victim = npc->GetVictim();
        Player* player = victim ? victim->ToPlayer() : nullptr;
        if (player && bot->GetGroup() && player->GetGroup() == bot->GetGroup() && PlayerbotAI::IsHeal(player))
            priority += 4;

        if (priority > best || (priority == best && npc == current))
        {
            focus = npc;
            best = priority;
        }
    }

    if (heroic && (watcher || skirmisher || caster) && CounterWatcherPack(botAI, skirmisher, caster, watcher))
        return true;

    // Silthik runs to the entrance side while the shadowcaster stays near Gashra.
    // Give melee a nearby target instead of chasing the caster into the next pack.
    if (heroic && watcher && watcher->GetEntry() == NPC_WATCHER_SILTHIK && caster && !PlayerbotAI::IsHeal(bot) &&
        !PlayerbotAI::IsRanged(bot) && bot->GetPositionY() > 675.0f &&
        caster->GetPositionY() + 10.0f < bot->GetPositionY() && (focus == caster || current == caster))
    {
        if (skirmisher && skirmisher->IsWithinDistInMap(bot, 12.0f) &&
            !skirmisher->HasBreakableByDamageCrowdControlAura())
            return current != skirmisher && Attack(skirmisher);

        if (watcher->IsWithinDistInMap(bot, 10.0f))
            return current != watcher && Attack(watcher);
    }

    return PlayerbotAI::IsDps(bot) && focus && focus != current && Attack(focus);
}

bool AnubarakDodgePoundAction::isUseful()
{
    return bot->GetMapId() == MAP_AZJOL_NERUB && bot->IsInCombat() && botAI->CanMove() && !bot->IsFalling();
}

bool AnubarakDodgePoundAction::Execute(Event /*event*/)
{
    InstanceScript* instance = bot->GetInstanceScript();
    Creature* boss = instance ? instance->GetCreature(2) : nullptr;
    if (!boss || !boss->IsAlive() || !boss->FindCurrentSpellBySpellId(SPELL_POUND) ||
        bot->GetExactDist2d(boss) > 18.0f || !boss->HasInArc(float(M_PI), bot))
        return false;

    // The boss locks his facing during Pound. Step out of that cone even when targeting a beetle.
    float const facing = boss->GetOrientation();
    float const side = std::sin(boss->GetAngle(bot) - facing) < 0.0f ? -1.0f : 1.0f;
    for (float offset : {side * 2.0f, float(M_PI), -side * 2.0f})
    {
        float const x = boss->GetPositionX() + 5.0f * std::cos(facing + offset);
        float const y = boss->GetPositionY() + 5.0f * std::sin(facing + offset);
        float const z = bot->GetMapHeight(x, y, boss->GetPositionZ() + 2.0f, true, 6.0f);
        if (std::abs(z - boss->GetPositionZ()) < 3.0f && bot->IsWithinLOS(x, y, z + 1.0f) &&
            MoveTo(bot->GetMapId(), x, y, z, false, false, true, false, MovementPriority::MOVEMENT_COMBAT))
            return true;
    }
    return false;
}
