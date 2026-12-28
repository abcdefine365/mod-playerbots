/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "AKTriggers.h"

#include <algorithm>
#include <list>
#include <vector>

#include "AiObjectContext.h"
#include "AreaDefines.h"
#include "Creature.h"
#include "DungeonGuide.h"
#include "Group.h"
#include "InstanceScript.h"
#include "ObjectAccessor.h"
#include "Playerbots.h"
#include "ThreatHelpers.h"

bool TaldaramSphereTrigger::IsActive()
{
    constexpr uint32 prince = 1;
    if (!bot->IsInCombat() || bot->GetMapId() != MAP_AHN_KAHET_THE_OLD_KINGDOM || !bot->GetMap()->IsHeroic())
        return false;

    InstanceScript* instance = bot->GetInstanceScript();
    return instance && instance->GetBossState(prince) == IN_PROGRESS;
}

bool NadoxGuardianTrigger::IsActive()
{
    if (PlayerbotAI::IsHeal(bot)) { return false; }

    return FindThreatTarget(bot, "elder nadox") && FindThreatTarget(bot, "ahn'kahar guardian");
}

bool AmanitarMushroomTrigger::GuidedDamageDealer(PlayerbotAI* ai)
{
    Player* player = ai->GetBot();
    if (player->GetMapId() != MAP_AHN_KAHET_THE_OLD_KINGDOM || !player->GetMap()->IsHeroic() || !player->IsInCombat() ||
        !player->GetGroup() || !player->GetInstanceScript() ||
        player->GetInstanceScript()->GetBossState(4) != IN_PROGRESS || ai->HasGameClientMaster() || IsSelfBot(player) ||
        !PlayerbotAI::IsDps(player) || PlayerbotAI::IsTank(player) || PlayerbotAI::IsHeal(player))
        return false;

    Player* tank = DungeonGuide::Tank(player);
    PlayerbotAI* driver = tank ? GET_PLAYERBOT_AI(tank) : nullptr;
    if (!driver || IsSelfBot(tank) || !tank->IsAlive() || !tank->IsInCombat())
        return false;

    auto* value = driver->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide");
    if (!value)
        return false;

    DungeonGuide::State const& state = value->RefGet();
    return state.Control == DungeonGuide::Mode::Active && !state.Human &&
           state.Group == player->GetGroup()->GetGUID() && state.Map == player->GetMapId() &&
           state.Instance == player->GetInstanceId();
}

AmanitarMushroomTrigger::Choice AmanitarMushroomTrigger::Select(PlayerbotAI* ai)
{
    if (!GuidedDamageDealer(ai))
        return {};

    constexpr uint32 healthy = 30391, poisonous = 30435, mini = 57055;
    Player* player = ai->GetBot();
    std::vector<Player*> affected;
    for (auto const& slot : player->GetGroup()->GetMemberSlots())
    {
        Player* member = ObjectAccessor::GetPlayer(*player, slot.guid);
        if (!member || IsRealPlayer(member) || IsSelfBot(member))
            return {};

        if (member->IsAlive() && member->HasAura(mini))
            affected.push_back(member);
    }

    if (affected.empty())
        return {};

    static std::vector<uint32> const entries{healthy, poisonous};
    std::list<Creature*> mushrooms;
    player->GetCreatureListWithEntryInGrid(mushrooms, entries, 28.0f);
    Choice best;
    float bestScore = -100.0f;
    for (Creature* mushroom : mushrooms)
    {
        if (mushroom->GetEntry() != healthy || !mushroom->IsAlive() || !player->IsValidAttackTarget(mushroom) ||
            !player->IsWithinLOSInMap(mushroom))
            continue;

        // Potent Fungus is released on death. Do not shoot a distant mushroom before anyone can benefit.
        int const patients = int(
            std::count_if(affected.begin(), affected.end(), [mushroom](Player* member)
                          { return member->GetExactDist(mushroom) <= 3.0f && member->IsWithinLOSInMap(mushroom); }));
        float const distance = player->GetExactDist(mushroom);
        bool const approach = patients == 0;
        if (approach && (!player->HasAura(mini) || !ai->CanMove() || distance > 12.0f))
            continue;

        if (!approach && PlayerbotAI::IsMelee(player) && !player->IsWithinMeleeRange(mushroom))
            continue;

        if (approach && std::any_of(mushrooms.begin(), mushrooms.end(),
                                    [player, mushroom](Creature* other)
                                    {
                                        return other->GetEntry() == poisonous && other->IsAlive() &&
                                               (other->GetExactDist(mushroom) < 5.0f ||
                                                other->IsInBetween(player, mushroom, 3.5f));
                                    }))
            continue;

        float const score = 40.0f * patients - distance;
        if (score > bestScore)
        {
            best = {mushroom, approach};
            bestScore = score;
        }
    }
    return best;
}

bool AmanitarMushroomTrigger::IsActive()
{
    Choice const choice = Select(botAI);
    return choice.Target && (choice.Approach ? !bot->isMoving() : AI_VALUE(Unit*, "current target") != choice.Target);
}

bool JedogaVolunteerTrigger::IsActive()
{
    if (!FindThreatTarget(bot, "jedoga shadowseeker")) { return false; }

    GuidVector targets = AI_VALUE(GuidVector, "possible targets no los");

    for (auto i = targets.begin(); i != targets.end(); ++i)
    {
        Unit* unit = botAI->GetUnit(*i);
        if (unit && unit->GetEntry() == NPC_TWILIGHT_VOLUNTEER)
        {
            return true;
        }
    }
    return false;
}

bool ShadowCrashTrigger::IsActive()
{
    return FindThreatTarget(bot, "forgotten one") && !PlayerbotAI::IsMelee(bot);
}
