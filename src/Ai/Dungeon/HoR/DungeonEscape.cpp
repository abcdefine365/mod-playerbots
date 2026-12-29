/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonEscape.h"

#include <algorithm>
#include <array>

#include "Creature.h"
#include "DungeonGuide.h"
#include "DungeonKeys.h"
#include "DungeonNav.h"
#include "GossipDef.h"
#include "HoRData.h"
#include "HoRStrategy.h"
#include "InstanceScript.h"
#include "MovementActions.h"
#include "ObjectMgr.h"
#include "Opcodes.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "PoSStrategy.h"
#include "ScriptedGossip.h"
#include "Timer.h"
#include "WorldPacket.h"
#include "WorldSession.h"

namespace DungeonEscape
{
namespace
{
constexpr uint32 PitOfSaron = 658;
constexpr uint32 Garfrost = 0;
constexpr uint32 Ick = 1;
constexpr uint32 Tyrannus = 2;
constexpr uint32 PitProgress = 4;
constexpr uint32 PitGeneralGuid = 13;
constexpr uint32 KrickSceneDone = 2;
constexpr uint32 FirstAmbush = 3;
constexpr uint32 SecondAmbush = 4;
constexpr uint32 TunnelOpen = 5;
constexpr uint32 TyrannusIntro = 6;

constexpr uint32 AmbushOneTrigger = 5578;
constexpr uint32 AmbushTwoTrigger = 5579;
constexpr uint32 TunnelTrigger = 5580;
constexpr uint32 TunnelExit = 5581;
constexpr uint32 TyrannusTriggerId = 5633;
constexpr uint32 ThroneTrigger = 5605;
constexpr uint32 EscapeMenu = 10909;
constexpr uint32 IntroOption = GOSSIP_ACTION_INFO_DEF + 1;
constexpr uint32 RetryDelayMs = 5000;
constexpr float WaypointRadius = 7.0f;
constexpr float AmbushGatherRadius = 10.0f;
constexpr float LeaderDistance = 3.0f;
constexpr float CenterRadius = 16.0f;

// Keep the tank on the ramp and inside the tunnel. A direct path cuts across the pit.
std::array<Position, 2> const Ramp = {{
    {880.0f, 55.0f, 528.0f},
    {914.0f, 75.0f, 553.0f},
}};
std::array<Position, 4> const UpperRoad = {{
    {937.8f, 21.2f, 574.6f},
    {932.2f, -11.3f, 583.5f},
    {926.1f, -46.63f, 591.2f},
    {927.11f, -72.6f, 592.2f},
}};
std::array<Position, 8> const Tunnel = {{
    {999.66f, -137.53f, 616.74f},
    {1045.06f, -116.86f, 628.81f},
    {1060.01f, -71.27f, 633.75f},
    {1069.47f, -39.89f, 633.69f},
    {1068.65f, -9.91f, 633.79f},
    {1070.0f, 27.0f, 631.0f},
    {1071.36f, 71.42f, 631.02f},
    {1064.38f, 99.1f, 631.0f},
}};
Position const Arena = {1009.29f, 163.15f, 628.16f};
Position const FirstLeaderSpawn = {5263.22f, 1950.96f, 707.70f};
Position const WaveCenter = {5306.99f, 1998.10f, 709.34f};
Position const GeneralSpawn = {5413.92f, 2116.50f, 707.70f};
Position const EscapeStart = {5576.81f, 2235.55f, 733.01f};

class FrozenHallsRoute : public MovementAction
{
public:
    FrozenHallsRoute(PlayerbotAI* ai, Progress& state) : MovementAction(ai, "frozen halls route"), progress(state)
    {
        if (progress.instanceId != bot->GetInstanceId())
            progress = {bot->GetInstanceId()};
    }

    bool Pit(InstanceScript& instance)
    {
        if (instance.GetData(Garfrost) != DONE || instance.GetData(Ick) != DONE)
            return false;

        if (instance.GetData(Tyrannus) == DONE)
            return true;

        // Only the instance can advance a checkpoint. Each ambush has its own kill counter.
        uint32 const stage = instance.GetData(PitProgress);
        // A full wipe at Tyrannus leaves the intro completed. A straight path from the
        // entrance to the arena ends below the cliff. Walk the cleared road and tunnel again.
        constexpr uint32 returnRoad = 100;
        constexpr uint32 returnTunnel = 101;
        if (stage == TyrannusIntro && (bot->GetPositionZ() < 570.0f ||
            progress.checkpoint == returnRoad || progress.checkpoint == returnTunnel))
        {
            if (progress.checkpoint != returnTunnel)
            {
                Checkpoint(returnRoad);
                static std::array<Position, 11> const road = {{
                    {810.0f, 111.0f, 509.0f}, {831.5f, 86.4f, 510.2f}, {843.1f, 68.8f, 514.5f},
                    {862.0f, 58.0f, 517.9f}, {866.4f, 55.0f, 520.3f}, Ramp[0], Ramp[1],
                    UpperRoad[0], UpperRoad[1], UpperRoad[2], UpperRoad[3],
                }};
                if (!Traverse(road))
                    return true;
                Checkpoint(returnTunnel);
            }
            if (!TraverseTunnel())
                return true;
        }
        Checkpoint(stage);

        // Six enemies can engage at once on the upper road. Keep the healer within reach
        // between steps, even when the rest of the party can see a long stretch of the ramp.
        if (stage >= KrickSceneDone && stage <= SecondAmbush && !botAI->HasGameClientMaster())
            for (Player* member : botAI->GetAllPlayersInGroup())
                if (member && member->GetExactDist(bot) > AmbushGatherRadius)
                    return true;

        switch (stage)
        {
            case KrickSceneDone:
                // The direct line from Ick crosses the rock above the road and splits the party.
                if (bot->GetPositionY() > 89.0f && !Approach({831.5f, 86.4f, 510.2f}, 4.0f))
                    break;
                if (bot->GetPositionY() > 73.0f && !Approach({843.1f, 68.8f, 514.5f}, 4.0f))
                    break;
                Area(AmbushOneTrigger);
                break;
            case FirstAmbush:
                if (Traverse(Ramp))
                    Area(AmbushTwoTrigger);
                break;
            case SecondAmbush:
                if (Traverse(UpperRoad))
                    Area(TunnelTrigger);
                break;
            case TunnelOpen:
                if (TraverseTunnel())
                    Area(TyrannusTriggerId);
                break;
            case TyrannusIntro:
                // Evading Tyrannus removes the general. Re-enter the normal starter
                // trigger so the instance can summon him and replay the introduction.
                if (!instance.GetGuidData(PitGeneralGuid))
                    Area(TyrannusTriggerId);
                else
                    Approach(Arena, CenterRadius);
                break;
            default:
                break;
        }
        return true;
    }

    void Halls(InstanceScript& instance)
    {
        using namespace HallsOfReflection;
        if (instance.GetBossState(LichKing) == DONE)
            return;

        if (instance.GetBossState(Marwyn) != DONE)
        {
            Creature* leader = instance.GetCreature(FirstLeader);
            if (instance.GetPersistentData(IntroComplete) ||
                (progress.checkpoint == IntroOption && (!leader || !leader->HasNpcFlag(UNIT_NPC_FLAG_GOSSIP))))
                Approach(WaveCenter, CenterRadius);
            else if (!leader || !leader->IsVisible())
                Approach(FirstLeaderSpawn, WaypointRadius);
            else if (leader->HasNpcFlag(UNIT_NPC_FLAG_GOSSIP))
            {
                if (Speak(*leader, false))
                    Checkpoint(IntroOption);
            }
            else if (leader->GetExactDist(&WaveCenter) <= CenterRadius)
                Approach(WaveCenter, CenterRadius);
            return;
        }

        if (!instance.GetPersistentData(GeneralDefeated))
        {
            Approach(GeneralSpawn, WaypointRadius);
            return;
        }

        if (!instance.GetPersistentData(ThroneIntro))
        {
            Checkpoint(ThroneTrigger);
            Area(ThroneTrigger);
            return;
        }

        Creature* leader = instance.GetCreature(EscapeLeader);
        if (leader && leader->IsAlive() && leader->IsVisible())
        {
            if (instance.GetBossState(LichKing) == IN_PROGRESS)
                Approach(*leader, WaypointRadius);
            else if (leader->HasNpcFlag(UNIT_NPC_FLAG_GOSSIP))
                Speak(*leader, true);
        }
        else
            Approach(EscapeStart, WaypointRadius);
    }

private:
    Progress& progress;

    void Checkpoint(uint32 stage)
    {
        if (progress.checkpoint != stage)
            progress = {bot->GetInstanceId(), stage};
    }

    bool CanRequest()
    {
        uint32 const now = getMSTime();
        if (progress.lastRequest && getMSTimeDiff(progress.lastRequest, now) < RetryDelayMs)
            return false;
        progress.lastRequest = now;
        return true;
    }

    void WalkToward(Position const& point)
    {
        if (bot->GetMapId() == PitOfSaron)
            DungeonGuide::WalkEncounterStep(botAI, point);
        else
            MoveTo(bot->GetMapId(), point.GetPositionX(), point.GetPositionY(), point.GetPositionZ(), false, false,
                   true);
    }

    bool Approach(Position const& point, float radius)
    {
        if (bot->GetExactDist(&point) <= radius)
            return true;
        WalkToward(point);
        return false;
    }

    template <std::size_t N>
    bool Traverse(std::array<Position, N> const& path)
    {
        while (progress.waypoint < N)
        {
            if (!Approach(path[progress.waypoint], WaypointRadius))
                return false;
            ++progress.waypoint;
        }
        return true;
    }

    bool TraverseTunnel()
    {
        ResumeTunnel();
        while (progress.waypoint < Tunnel.size() && bot->GetExactDist(Tunnel[progress.waypoint]) <= WaypointRadius)
            ++progress.waypoint;
        if (progress.waypoint >= Tunnel.size())
            return true;

        Position const& stop = Tunnel[progress.waypoint];
        if (DungeonGuide::WalkEncounterStep(botAI, stop) || progress.waypoint + 1 >= Tunnel.size() || bot->isMoving() ||
            bot->IsInCombat() || bot->IsFalling() || bot->GetTransport() || bot->GetVehicle() || !botAI->CanMove() ||
            bot->IsNonMeleeSpellCast(false) || bot->IsCrowdControlled() || bot->IsRooted() ||
            bot->HasUnitState(UNIT_STATE_IN_FLIGHT) || !DungeonGuide::HasActiveParty(botAI))
            return false;

        // Icicles and a chase can put the tank past a stop whose return path is closed.
        // Try only the adjacent walk, leaving both area triggers to their normal handlers.
        auto ground = [](Position const& p) -> DungeonGuide::GroundPoint
        { return {p.GetPositionX(), p.GetPositionY(), p.GetPositionZ()}; };
        Position const& next = Tunnel[progress.waypoint + 1];
        if (DungeonGuide::OnForwardSegment(ground(bot->GetPosition()), ground(stop), ground(next), WaypointRadius) &&
            CanRequest() &&
            (DungeonGuide::WalkEncounterStep(botAI, next) || DungeonKeys::GroundedRendezvousStep(bot, next)) &&
            bot->isMoving())
            ++progress.waypoint;
        return false;
    }

    void ResumeTunnel()
    {
        if (progress.waypoint >= Tunnel.size())
            return;

        // A fight can carry the tank beyond several landmarks before the party regroups.
        // Keep walking forward after the exit, even between the two trigger volumes.
        for (uint32 id : {TunnelExit, TyrannusTriggerId})
            if (AreaTrigger const* trigger = sObjectMgr->GetAreaTrigger(id))
                if (bot->IsInAreaTriggerRadius(trigger))
                {
                    progress.waypoint = uint32(Tunnel.size());
                    return;
                }

        float nearest = 30.0f;
        for (uint32 i = progress.waypoint; i < Tunnel.size(); ++i)
        {
            float const distance = bot->GetExactDist(&Tunnel[i]);
            if (distance < nearest)
            {
                nearest = distance;
                progress.waypoint = i;
            }
        }
    }

    void Area(uint32 id)
    {
        AreaTrigger const* trigger = sObjectMgr->GetAreaTrigger(id);
        if (!trigger || trigger->map != bot->GetMapId())
            return;
        if (!bot->IsInAreaTriggerRadius(trigger))
        {
            WalkToward(Position(trigger->x, trigger->y, trigger->z));
            return;
        }
        if (!CanRequest())
            return;

        WorldPacket request(CMSG_AREATRIGGER);
        request << id;
        bot->GetSession()->HandleAreaTriggerOpcode(request);
    }

    bool Speak(Creature& leader, bool escape)
    {
        ObjectGuid const guid = leader.GetGUID();
        if (!bot->PlayerTalkClass)
            return false;
        if (!bot->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_GOSSIP))
        {
            Approach(leader, LeaderDistance);
            return false;
        }
        if (!CanRequest())
            return false;

        WorldPacket hello(CMSG_GOSSIP_HELLO);
        hello << guid;
        bot->GetSession()->HandleGossipHelloOpcode(hello);

        GossipMenu const& menu = bot->PlayerTalkClass->GetGossipMenu();
        if (menu.GetSenderGUID() != guid || (escape && menu.GetMenuId() != EscapeMenu))
            return false;

        // The intro is scripted. The second leader has a database menu with sender zero.
        auto const& choices = menu.GetMenuItems();
        auto const choice =
            std::find_if(choices.begin(), choices.end(),
                         [escape](auto const& entry)
                         {
                             auto const& item = entry.second;
                             if (item.IsCoded || item.BoxMoney)
                                 return false;
                             if (escape)
                                 return entry.first == 0 && item.Sender == 0 && item.OptionType == GOSSIP_OPTION_GOSSIP;
                             return item.Sender == GOSSIP_SENDER_MAIN && item.OptionType == IntroOption;
                         });
        if (choice == choices.end())
            return false;

        WorldPacket select(CMSG_GOSSIP_SELECT_OPTION);
        select << guid << menu.GetMenuId() << uint32(choice->first);
        bot->GetSession()->HandleGossipSelectOptionOpcode(select);
        return true;
    }
};
}  // namespace

bool Update(PlayerbotAI* ai)
{
    Player* bot = ai ? ai->GetBot() : nullptr;
    if (!bot || !bot->IsInWorld() || !bot->IsAlive() || bot->IsInCombat() || !bot->GetSession() ||
        (bot->GetMapId() != PitOfSaron && bot->GetMapId() != HallsOfReflection::MapId))
        return false;

    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance)
        return false;
    if (bot->GetMapId() == PitOfSaron)
    {
        auto* strategy = dynamic_cast<WotlkDungeonPoSStrategy*>(ai->GetStrategy("wotlk-pos", BOT_STATE_NON_COMBAT));
        return strategy && FrozenHallsRoute(ai, strategy->escape).Pit(*instance);
    }
    auto* strategy = dynamic_cast<WotlkDungeonHoRStrategy*>(ai->GetStrategy("wotlk-hor", BOT_STATE_NON_COMBAT));
    if (!strategy)
        return false;
    FrozenHallsRoute(ai, strategy->escape).Halls(*instance);
    return true;
}
}  // namespace DungeonEscape
