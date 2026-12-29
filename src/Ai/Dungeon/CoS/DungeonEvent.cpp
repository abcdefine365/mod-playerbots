/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonEvent.h"

#include <algorithm>
#include <array>
#include <list>
#include <vector>

#include "AiObjectContext.h"
#include "AreaDefines.h"
#include "Creature.h"
#include "DungeonGuide.h"
#include "DungeonNav.h"
#include "GameObject.h"
#include "GossipDef.h"
#include "InstanceScript.h"
#include "Map.h"
#include "MovementActions.h"
#include "Opcodes.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "ScriptedGossip.h"
#include "SpellHistory.h"
#include "UseItemAction.h"
#include "WorldPacket.h"
#include "WorldSession.h"

namespace DungeonEvent
{
namespace
{
constexpr uint32 Brann = 28070;
constexpr uint32 Sinclari = 30658;
constexpr uint32 ChromieEntrance = 26527;
constexpr uint32 ChromieBridge = 27915;
constexpr uint32 Arthas = 26499;

// The corridor at Sjonnir's door dips south of the last bend on the Tribunal
// approach. Crossing the same latitude on the east side must not turn the tank back.
constexpr bool BeforeTribunalExit(float x, float y) { return x < 1100.0f && y < 640.0f; }

static_assert(BeforeTribunalExit(1050.0f, 617.0f));
static_assert(!BeforeTribunalExit(1126.4f, 643.2f));
static_assert(!BeforeTribunalExit(1135.8f, 638.5f));

// The instance scripts track these checkpoints separately from boss deaths.
enum CullingStage : uint32
{
    FindCrates = 0,
    CratesFound = 1,
    Introduction = 2,
    CityGate = 3,
    CityWaves = 4,
    MeathookDead = 5,
    SalrammDead = 6,
    TownHall = 7,
    EpochDead = 8,
    LastCity = 9,
    FinalGate = 10,
    Finished = 11
};

bool FollowDistricts(Player* player, Position const& destination)
{
    if (player->GetMapId() != MAP_THE_CULLING_OF_STRATHOLME || player->GetExactDist(&destination) < 100.0f)
        return false;

    InstanceScript* instance = player->GetInstanceScript();
    uint32 const stage = instance ? instance->GetData(0) : FindCrates;
    if (stage < CityGate)
        return false;

    // The cave mouth faces away from the city. A single path to the far end of the instance
    // can fail at the entrance and leave a returning player walking into the cave wall.
    static Position const road[] = {
        {1431.1f, 556.9f, 36.7f},   {1468.4f, 517.6f, 34.8f},   {1542.9f, 564.7f, 90.4f},   {1571.0f, 669.7f, 102.9f},
        {1629.0f, 807.4f, 120.2f},  {1695.0f, 955.1f, 120.4f},  {1737.1f, 1110.6f, 141.9f}, {1789.0f, 1263.5f, 139.8f},
        {1946.3f, 1289.9f, 145.7f}, {2047.1f, 1288.5f, 142.9f}, {2193.2f, 1224.8f, 137.7f}, {2365.5f, 1195.0f, 132.0f},
        {2426.1f, 1214.6f, 134.0f}, {2445.2f, 1196.9f, 147.3f}, {2411.6f, 1189.3f, 148.1f}, {2427.3f, 1120.9f, 148.1f},
        {2485.0f, 1113.9f, 149.9f}, {2540.5f, 1129.1f, 130.9f}, {2555.0f, 1220.3f, 125.8f}, {2507.9f, 1330.2f, 132.4f},
        {2453.8f, 1415.2f, 129.8f}, {2364.1f, 1391.9f, 131.1f}};
    // Do not lead wave pulls through the town hall or past the bookcase before Arthas opens it.
    std::span<Position const> const unlocked(road, stage >= LastCity ? std::size(road) : stage >= TownHall ? 16 : 12);
    auto closest = [&](Position const& point)
    {
        return std::min_element(unlocked.begin(), unlocked.end(), [&](Position const& a, Position const& b)
                                { return point.GetExactDist(&a) < point.GetExactDist(&b); });
    };
    auto const here = closest(player->GetPosition());
    auto const goal = closest(destination);
    return here + 1 < goal && DungeonGuide::WalkStep(player, *(here + 1));
}

bool IsOfferedStep(Creature const& npc, GossipMenu const& menu, uint32 index, GossipMenuItem const& item, uint32 stage)
{
    if (item.IsCoded || item.BoxMoney)
        return false;

    if (npc.GetEntry() == Arthas)
    {
        if (item.Sender != GOSSIP_SENDER_MAIN)
            return false;

        uint32 const action = item.OptionType;
        return (stage == CityGate && action == GOSSIP_ACTION_INFO_DEF + 1) ||
               (stage == TownHall && (action == GOSSIP_ACTION_INFO_DEF + 2 || action == GOSSIP_ACTION_INFO_DEF + 3)) ||
               (stage == EpochDead && action == GOSSIP_ACTION_INFO_DEF + 4) ||
               (stage == LastCity && action == GOSSIP_ACTION_INFO_DEF + 5) ||
               (stage == FinalGate && action == GOSSIP_ACTION_INFO_DEF + 6);
    }

    GossipMenuItemData const* data = menu.GetItemData(index);
    if (item.Sender || item.OptionType != GOSSIP_OPTION_GOSSIP || !data || data->GossipActionPoi)
        return false;

    uint32 const id = menu.GetMenuId();
    uint32 const next = data->GossipActionMenuId;
    switch (npc.GetEntry())
    {
        case Brann:
            return id == npc.GetGossipMenuId() && !next && (id == 9669 || id == 9670 || id == 10206 || id == 10012);
        case Sinclari:
            if (stage == IN_PROGRESS)
                return id == 9997 && !next;

            return stage == NOT_STARTED && ((id == 9997 && next == 9998) || (id == 9998 && !next));
        case ChromieEntrance:
            // The optional introduction skip only transports the speaker.
            return (id == 9586 && next == 9594) || (id == 9594 && next == 9595) || (id == 9595 && next == 9596);
        case ChromieBridge:
            return (id == 9610 && next == 9611) || (id == 9611 && next == 9612) || (id == 9612 && next == 9613);
        default:
            return false;
    }
}

class DisruptorAction final : public UseItemAction
{
public:
    explicit DisruptorAction(PlayerbotAI* ai) : UseItemAction(ai, "arcane disruptor", true) {}
    using UseItemAction::UseItemAuto;
};

class EventRoute final : public MovementAction
{
public:
    explicit EventRoute(PlayerbotAI* ai) : MovementAction(ai, "dungeon event") {}

    bool HallsOfStone(InstanceScript& instance)
    {
        constexpr uint32 krystallus = 0, maiden = 1, tribunal = 2, sjonnir = 3, escort = 4, door = 5;
        if (instance.GetBossState(door) == DONE || instance.GetBossState(sjonnir) == DONE)
            return false;

        // The first two bosses use GetData. Fresh escort and Tribunal boss slots can still be TO_BE_DECIDED.
        EncounterState const defense = instance.GetBossState(tribunal);
        EncounterState const brannState = instance.GetBossState(escort);
        if (defense != IN_PROGRESS && defense != DONE && brannState != IN_PROGRESS && brannState != DONE)
        {
            if (instance.GetData(krystallus) != DONE || instance.GetData(maiden) != DONE)
                return false;

            // Finish the corridor sweep before asking Brann to walk his escort path.
            auto* guide = botAI->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide");
            if (!guide || guide->RefGet().Step + 1 < Route(bot).size())
                return false;
        }

        Creature* brann = bot->GetMap()->GetCreature(instance.GetGuidData(Brann));
        if (defense == IN_PROGRESS)
            Approach({906.0f, 342.0f, 203.71f}, 4.0f);
        else if (defense == DONE && (!brann || !brann->IsAlive() || brann->GetPositionX() > 1150.0f))
        {
            // After the Tribunal, Brann respawns at Sjonnir's door. Walk back through the two bends.
            if (bot->GetPositionY() < 445.0f)
                Approach({1014.6f, 457.3f, 207.8f});
            else if (bot->GetPositionY() < 575.0f)
                Approach({1040.8f, 585.5f, 207.2f});
            else if (BeforeTribunalExit(bot->GetPositionX(), bot->GetPositionY()))
                Approach({1060.1f, 659.2f, 202.4f});
            else if (brann && brann->IsAlive() && brann->GetEntry() == Brann)
                Escort(*brann);
            else
                Approach({1199.69f, 667.15f, 196.32f});
        }
        else if (brann && brann->IsAlive() && brann->GetEntry() == Brann)
            Escort(*brann);
        else
            Approach({1077.41f, 474.16f, 207.80f});

        return true;
    }

    bool VioletHold(InstanceScript& instance)
    {
        constexpr uint32 status = 30, waveCount = 33, portalLocation = 34, sinclariId = 10;
        constexpr uint32 cyanigosa = 2, firstPrisoner = 3, lastPrisoner = 8;
        uint32 const state = instance.GetData(status);
        if (state == DONE || instance.GetBossState(cyanigosa) == DONE)
            return false;

        if (state == NOT_STARTED || (state == IN_PROGRESS && bot->GetPositionX() < 1820.0f))
        {
            Creature* lieutenant = instance.GetCreature(sinclariId);
            if (lieutenant && lieutenant->GetEntry() == Sinclari && lieutenant->IsAlive())
                Escort(*lieutenant, state);
            else if (state == NOT_STARTED)
                Approach({1830.95f, 799.46f, 44.42f});

            return true;
        }

        if (state != IN_PROGRESS || bot->isMoving())
            return true;

        // Intercept runners first, even if the next portal has opened across the room.
        static std::vector<uint32> const invaders = {30660, 30695, 30893, 30661, 30961, 30662, 30962, 30663,
                                                     30918, 30664, 30963, 30666, 30667, 30668, 32191};
        Position const seal{1830.5f, 803.9f, 44.36f};
        if (Creature* runner = FindWave(invaders, 130.0f, seal))
        {
            Approach(*runner);
            return true;
        }

        uint32 const wave = instance.GetData(waveCount);
        if (wave == 6 || wave == 12)
        {
            for (uint32 id = firstPrisoner; id <= lastPrisoner; ++id)
            {
                Creature* boss = instance.GetCreature(id);
                if (boss && boss->IsAlive() && bot->IsValidAttackTarget(boss))
                {
                    Approach(*boss);
                    return true;
                }
            }
        }

        static std::array<Position, 6> const portals = {{{1877.51f, 850.10f, 44.66f},
                                                         {1918.37f, 853.44f, 47.16f},
                                                         {1936.07f, 803.20f, 53.37f},
                                                         {1927.61f, 758.44f, 51.45f},
                                                         {1890.64f, 753.47f, 48.72f},
                                                         {1908.31f, 809.66f, 38.70f}}};
        uint32 const portal = instance.GetData(portalLocation);
        if (wave % 6 && portal < portals.size())
            Approach(portals[portal], 5.0f);
        else
            Approach({1892.29f, 805.70f, 38.44f}, 5.0f);

        return true;
    }

    bool Stratholme(InstanceScript& instance)
    {
        constexpr uint32 arthasEvent = 0, arthasGuid = 0;
        uint32 const stage = instance.GetData(arthasEvent);
        if (stage >= Finished)
            return false;

        if (bot->isMoving())
            return true;

        ObjectGuid const guid = instance.GetGuidData(arthasGuid);
        if (stage == FindCrates)
            RevealCrates();
        else if (stage == CratesFound)
            MeetChromie(ChromieBridge, {1813.30f, 1283.58f, 142.33f});
        else if (stage == CityWaves || stage == MeathookDead)
        {
            static std::vector<uint32> const waves = {27737, 28249, 28200, 28199, 27734,
                                                      28201, 27729, 27736, 26529, 26530};
            // Consecutive waves can spawn over 270 yards apart on opposite streets. Only follow Arthas' summons.
            if (Creature* enemy = FindWave(waves, 300.0f, *bot, guid))
                Approach(*enemy);
            else if (instance.GetBossState(stage == CityWaves ? 0 : 1) == NOT_STARTED)
                // Both wave bosses spawn by the town hall, beyond sight of the previous wave's street.
                Approach({2351.45f, 1197.81f, 130.45f}, 5.0f);
            else
                Approach({2193.2f, 1224.8f, 137.7f}, 6.0f);
        }
        else if (Creature* arthas = bot->GetMap()->GetCreature(guid))
        {
            if (arthas->IsAlive() && arthas->GetEntry() == Arthas)
                Escort(*arthas, stage);
        }
        else if (stage == Introduction)
            Approach({1938.0f, 1289.0f, 145.38f});
        else if (stage == CityGate)
            Approach({2050.0f, 1287.0f, 142.67f});
        else if (stage == SalrammDead || stage == TownHall)
            Approach({2365.0f, 1194.0f, 131.97f});
        else if (stage == EpochDead)
            Approach({2423.0f, 1119.0f, 148.07f});
        else if (stage == LastCity)
            Approach({2540.0f, 1129.0f, 130.86f});
        else
            Approach({2327.0f, 1412.0f, 127.69f});

        return true;
    }

private:
    bool Approach(Position const& point, float radius = 3.0f)
    {
        if (bot->GetExactDist(&point) <= radius)
            return true;

        if (!bot->isMoving() && botAI->CanMove() && !FollowDistricts(bot, point))
            DungeonGuide::WalkStep(bot, point);

        return false;
    }

    Creature* FindWave(std::vector<uint32> const& entries, float range, Position const& priority,
                       ObjectGuid owner = ObjectGuid::Empty)
    {
        std::list<Creature*> candidates;
        bot->GetCreatureListWithEntryInGrid(candidates, entries, range);
        Creature* closest = nullptr;
        for (Creature* enemy : candidates)
        {
            if (!enemy->IsAlive() || !bot->IsValidAttackTarget(enemy) ||
                (owner && (!enemy->IsSummon() || enemy->GetSummonerGUID() != owner)))
                continue;

            if (!closest || priority.GetExactDist(enemy) < priority.GetExactDist(closest))
                closest = enemy;
        }
        return closest;
    }

    void Escort(Creature& npc, uint32 stage = 0)
    {
        if (!Approach(npc) || bot->isMoving() || !npc.HasNpcFlag(UNIT_NPC_FLAG_GOSSIP))
            return;

        ObjectGuid const guid = npc.GetGUID();
        if (!bot->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_GOSSIP) || !bot->IsWithinLOSInMap(&npc))
            return;

        GossipMenu const& menu = bot->PlayerTalkClass->GetGossipMenu();
        if (menu.GetSenderGUID() == guid)
        {
            for (auto const& [index, item] : menu.GetMenuItems())
            {
                if (!IsOfferedStep(npc, menu, index, item, stage))
                    continue;

                // Sparse database choices and scripted menus both use the index the server just offered.
                WorldPacket* select = new WorldPacket(CMSG_GOSSIP_SELECT_OPTION);
                *select << guid << menu.GetMenuId() << uint32(index);
                bot->GetSession()->QueuePacket(select);
                return;
            }
        }

        WorldPacket hello(CMSG_GOSSIP_HELLO);
        hello << guid;
        bot->GetSession()->HandleGossipHelloOpcode(hello);
    }

    void MeetChromie(uint32 entry, Position const& position)
    {
        if (Creature* chromie = bot->FindNearestCreature(entry, 50.0f))
            Escort(*chromie);
        else
            Approach(position);
    }

    void RevealCrates()
    {
        constexpr uint32 disruptor = 37888, disruption = 49590, suspiciousCrate = 190094;
        Item* item = bot->GetItemByEntry(disruptor);
        if (!item)
        {
            MeetChromie(ChromieEntrance, {1550.08f, 574.41f, 92.79f});
            return;
        }

        GameObject* crate = bot->FindNearestGameObject(suspiciousCrate, 145.0f, true);
        if (!crate)
        {
            Approach({1629.68f, 731.37f, 112.85f});
            return;
        }

        if (Approach(*crate) && !bot->GetSpellHistory()->HasCooldown(disruption, disruptor))
            DisruptorAction(botAI).UseItemAuto(item);
    }
};
}  // namespace

bool Rejoin(PlayerbotAI* ai, Player* tank)
{
    Player* bot = ai ? ai->GetBot() : nullptr;
    return bot && tank && bot != tank && bot->IsInMap(tank) && bot->GetGroup() && bot->GetGroup() == tank->GetGroup() &&
           !bot->GetVehicle() && FollowDistricts(bot, tank->GetPosition());
}

std::span<Landmark const> Route(Player* player)
{
    // The two sides of the Krystallus tunnel overlap at different heights. Follow the lower loop both ways.
    static constexpr Landmark stone[] = {
        {1140.3f, 749.7f, 195.8f},
        {1135.4f, 684.7f, 196.8f},
        {1054.7f, 672.4f, 203.4f},
        {1053.8f, 736.3f, 200.2f},
        {1058.2f, 827.1f, 185.9f},
        {987.0f, 841.5f, 187.0f},
        {1008.6f, 759.9f, 208.7f, 27977},
        {987.0f, 841.5f, 187.0f},
        {1058.2f, 827.1f, 185.9f},
        {1053.8f, 736.3f, 200.2f},
        {1043.2f, 681.5f, 203.7f},
        {842.6f, 666.0f, 190.1f, 27975},
        // Clear the Dark Rune patrols along Brann's path 280701 before returning to his starting alcove.
        {1043.2f, 681.5f, 203.7f},
        {1040.8f, 585.5f, 207.2f},
        {1041.9f, 524.3f, 207.9f},
        {1038.5f, 470.5f, 207.7f},
        {998.9f, 437.2f, 207.4f},
        {973.3f, 421.4f, 206.0f},
        {951.7f, 416.1f, 206.0f},
        {946.6f, 386.1f, 206.0f},
        {951.7f, 416.1f, 206.0f},
        {998.9f, 437.2f, 207.4f},
        {1038.5f, 470.5f, 207.7f},
        {1295.2f, 667.2f, 189.7f, 27978}};
    static constexpr Landmark hold[] = {{1892.29f, 805.70f, 38.44f, 31134}};
    static constexpr Landmark culling[] = {{2193.2f, 1224.8f, 137.7f, 26533}};
    static constexpr Landmark townHall[] = {{2365.0f, 1194.0f, 131.97f, 26533}};
    static constexpr Landmark lastCity[] = {{2327.0f, 1412.0f, 127.69f, 26533}};
    switch (player->GetMapId())
    {
        case MAP_HALLS_OF_STONE:
            return stone;
        case MAP_VIOLET_HOLD:
            return hold;
        case MAP_THE_CULLING_OF_STRATHOLME:
            // Aim the guide's trash pulls toward the current district instead of back to Chromie.
            if (InstanceScript* instance = player->GetInstanceScript())
            {
                uint32 const stage = instance->GetData(0);
                if (stage >= LastCity)
                    return lastCity;
                if (stage >= SalrammDead)
                    return townHall;
            }
            return culling;
        default:
            return {};
    }
}

bool Update(PlayerbotAI* ai)
{
    Player* bot = ai ? ai->GetBot() : nullptr;
    if (!bot || !bot->IsInWorld() || !bot->IsAlive() || bot->IsBeingTeleported() || bot->IsInCombat() ||
        !bot->GetGroup() || !bot->GetSession())
        return false;

    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance)
        return false;

    switch (bot->GetMapId())
    {
        case MAP_HALLS_OF_STONE:
            return EventRoute(ai).HallsOfStone(*instance);
        case MAP_VIOLET_HOLD:
            return EventRoute(ai).VioletHold(*instance);
        case MAP_THE_CULLING_OF_STRATHOLME:
            return EventRoute(ai).Stratholme(*instance);
        default:
            return false;
    }
}
}  // namespace DungeonEvent
