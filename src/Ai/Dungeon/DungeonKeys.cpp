/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonKeys.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "AreaDefines.h"
#include "Creature.h"
#include "GameObject.h"
#include "InstanceScript.h"
#include "Map.h"
#include "MotionMaster.h"
#include "MovementActions.h"
#include "ObjectMgr.h"
#include "Opcodes.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "WorldPacket.h"
#include "WorldSession.h"

namespace DungeonKeys
{
namespace
{
constexpr uint32 Stoutbeard = 26796;
constexpr uint32 Kolurg = 26798;
constexpr uint32 BridgeCollision = 192633;
constexpr float BridgeY = 743.60f;
constexpr float BridgeEntry = 1751.0f;
constexpr float BridgeExit = 1800.0f;

constexpr std::array<Landmark, 5> NexusRoute(uint32 commander)
{
    return {{{424.55f, 185.96f, -34.94f, commander},
             {494.73f, 89.13f, -16.04f, 26731},
             {637.67f, -289.12f, -9.13f, 26763},
             {264.96f, -225.42f, -9.02f, 26794},
             {301.45f, -5.46f, -15.48f, 26723}}};
}

// Taldaram and Jedoga start in the air. Aim for the floor where each lands.
constexpr Landmark Nadox{679.89f, -905.47f, 25.70f, 29309};
constexpr Landmark Taldaram{528.73f, -846.00f, 11.20f, 29308};
constexpr Landmark Amanitar{340.17f, -878.59f, -74.86f, 30258};
constexpr Landmark Jedoga{372.33f, -705.28f, -16.18f, 29310};
constexpr Landmark Volazj{519.91f, -441.81f, 26.44f, 29311};
constexpr Landmark SladRan{1775.13f, 674.98f, 129.30f, 29304};
constexpr Landmark Colossus{1672.96f, 743.49f, 143.34f, 29307};
constexpr Landmark Moorabi{1772.47f, 809.54f, 129.30f, 29305};
constexpr Landmark Eck{1645.0f, 938.0f, 107.3f, 29932};
constexpr Landmark GalDarah{1914.75f, 743.65f, 136.58f, 29306};
constexpr Landmark Svala{296.63f, -346.08f, 90.63f, 26668};
constexpr Landmark Gortok{320.79f, -453.15f, 104.81f, 26687};
constexpr Landmark Skadi{343.02f, -507.33f, 104.57f, 26693};
constexpr Landmark Ymiron{392.84f, -286.81f, 109.28f, 26861};

bool BridgeOpen(Player* player)
{
    GameObject* collision = player->FindNearestGameObject(BridgeCollision, 120.0f, true);
    return collision && collision->GetGoState() == GO_STATE_ACTIVE_ALTERNATIVE;
}

// The static mesh stops on each bank. Check the live bridge floor and line of sight along every step.
bool CrossBridge(Player* player, float limit)
{
    float const x = player->GetPositionX();
    float const y = player->GetPositionY();
    float const z = player->GetPositionZ();
    if (x < BridgeEntry - 2.0f || x >= BridgeExit - 0.5f || std::abs(y - BridgeY) > 4.0f ||
        std::abs(z - 119.4f) > 3.0f || x >= limit - 0.5f)
        return false;

    if (player->isMoving())
        return true;

    if (!BridgeOpen(player))
        return false;

    Map* map = player->GetMap();
    float const end = std::min({x + 6.0f, limit, BridgeExit});
    float floor = z;
    for (int i = 1; i <= 6; ++i)
    {
        float const fraction = float(i) / 6.0f;
        float const sampleX = x + fraction * (end - x);
        float const sampleY = y + fraction * (BridgeY - y);
        float const height = map->GetHeight(player->GetPhaseMask(), sampleX, sampleY, floor + 2.0f, true, 4.0f);
        if (!std::isfinite(height) || std::abs(height - floor) > 1.0f)
            return false;

        floor = height;
    }

    if (!player->IsWithinLOS(end, BridgeY, floor + 1.5f))
        return false;

    player->GetMotionMaster()->MovePoint(0, end, BridgeY, floor, FORCED_MOVEMENT_RUN, 0.0f, 0.0f, false);
    return true;
}

struct Device
{
    uint32 Entry;
    Position Location;
};

class KeyRoute final : public MovementAction
{
public:
    explicit KeyRoute(PlayerbotAI* ai) : MovementAction(ai, "dungeon keys") {}

    bool Nexus(InstanceScript& instance)
    {
        if (instance.GetBossState(3) == DONE || instance.GetBossState(0) != DONE || instance.GetBossState(1) != DONE ||
            instance.GetBossState(2) != DONE)
            return false;

        static std::array<Device, 3> const spheres = {{{188526, {281.92f, -25.45f, -16.94f}},
                                                       {188527, {322.15f, 14.68f, -16.80f}},
                                                       {188528, {281.78f, 15.21f, -16.62f}}}};
        constexpr uint32 firstOrb = 5;
        for (uint32 i = 0; i < spheres.size(); ++i)
            if (instance.GetBossState(firstOrb + i) != DONE)
                return Activate(spheres[i]);

        return false;
    }

    bool OldKingdom(InstanceScript& instance)
    {
        if (instance.GetBossState(0) != DONE || instance.GetBossState(1) == DONE)
            return false;

        // The devices are saved separately from the prince. Read the saved flags after a wipe or handover.
        if (instance.GetPersistentData(1) != DONE)
            return Activate({193094, {692.47f, -783.91f, 18.03f}});

        if (instance.GetPersistentData(0) != DONE)
            return Activate({193093, {655.73f, -719.05f, 18.03f}});

        return false;
    }

    bool Gundrak(InstanceScript& instance)
    {
        if (instance.GetBossState(3) == DONE)
            return false;

        static std::array<Device, 3> const altars = {{{192518, {1775.29f, 679.68f, 129.24f}},
                                                      {192519, {1772.22f, 804.96f, 129.24f}},
                                                      {192520, {1693.51f, 743.60f, 142.79f}}}};
        bool allDefeated = true;
        for (uint32 i = 0; i < altars.size(); ++i)
        {
            if (instance.GetBossState(i) != DONE)
            {
                allDefeated = false;
                continue;
            }

            if (bot->GetExactDist(altars[i].Location) > 120.0f)
                continue;

            GameObject* altar = bot->FindNearestGameObject(altars[i].Entry, 125.0f, true);
            if (altar && altar->GetGoState() == GO_STATE_READY && !altar->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE))
                return Activate(altars[i]);
        }

        if (!allDefeated || (bot->GetMap()->IsHeroic() && instance.GetBossState(4) != DONE))
            return false;

        if (bot->GetPositionX() >= BridgeExit - 0.5f && bot->GetPositionZ() < 150.0f)
            return false;

        if (CrossBridge(bot, BridgeExit))
            return true;

        // Wait on the west bank until the altar scripts finish moving the statues and collision.
        if (bot->GetPositionX() < BridgeEntry - 2.0f || std::abs(bot->GetPositionY() - BridgeY) > 4.0f ||
            std::abs(bot->GetPositionZ() - 119.4f) > 3.0f)
            Approach({BridgeEntry, BridgeY, 119.40f}, 1.5f);

        return true;
    }

    bool Pinnacle(InstanceScript& instance)
    {
        if (instance.GetData(0) == NOT_STARTED)
        {
            // Svala remains transformed after an evade, so the original area trigger cannot restart her scene.
            if (bot->FindNearestCreature(Svala.Boss, 100.0f))
                return false;

            return EnterArea(5140);
        }

        if (instance.GetData(0) != DONE)
        {
            // The introduction keeps Svala immune for over a minute. Let it finish without using up route retries.
            Creature* svala = bot->FindNearestCreature(Svala.Boss, 100.0f);
            return instance.GetData(0) == IN_PROGRESS && (!svala || svala->IsImmuneToPC());
        }

        if (instance.GetData(1) == NOT_STARTED)
            return Activate({188593, {238.52f, -460.83f, 105.48f}});

        if (instance.GetData(1) == DONE && instance.GetData(2) == NOT_STARTED)
            return EnterArea(4991);

        return false;
    }

private:
    void Approach(Position const& point, float radius = 2.5f)
    {
        if (!bot->isMoving() && botAI->CanMove() && bot->GetExactDist(point) > radius)
            MoveTo(bot->GetMapId(), point.GetPositionX(), point.GetPositionY(), point.GetPositionZ(), false, false,
                   true);
    }

    bool Activate(Device const& device)
    {
        GameObject* object = bot->FindNearestGameObject(device.Entry, 45.0f, true);
        if (!object)
            Approach(device.Location);
        else if (!object->IsWithinDistInMap(bot, object->GetInteractionDistance()) || !bot->IsWithinLOSInMap(object))
            Approach(*object, 1.5f);
        else if (object->GetGoState() == GO_STATE_READY)
            UseObject(bot, object);

        return true;
    }

    bool EnterArea(uint32 id)
    {
        AreaTrigger const* trigger = sObjectMgr->GetAreaTrigger(id);
        if (!trigger || trigger->map != bot->GetMapId())
            return false;

        if (!bot->IsInAreaTriggerRadius(trigger))
            Approach({trigger->x, trigger->y, trigger->z});
        else
        {
            WorldPacket packet(CMSG_AREATRIGGER);
            packet << id;
            bot->GetSession()->HandleAreaTriggerOpcode(packet);
        }
        return true;
    }
};
}  // namespace

std::span<Landmark const> Route(Player* player)
{
    static constexpr auto nexus = NexusRoute(0);
    static constexpr auto alliance = NexusRoute(Kolurg);
    static constexpr auto horde = NexusRoute(Stoutbeard);
    static constexpr Landmark kingdom[] = {Nadox, Taldaram, Jedoga, Volazj};
    static constexpr Landmark heroicKingdom[] = {Nadox, Taldaram, Amanitar, Jedoga, Volazj};
    static constexpr Landmark gundrak[] = {SladRan, Colossus, Moorabi, GalDarah};
    static constexpr Landmark heroicGundrak[] = {SladRan, Colossus, Moorabi, {1708.0f, 935.0f, 116.0f}, Eck, GalDarah};
    static constexpr Landmark pinnacle[] = {Svala, Gortok, Skadi, Ymiron};
    switch (player->GetMapId())
    {
        case MAP_THE_NEXUS:
            if (!player->GetMap()->IsHeroic())
                return nexus;

            if (InstanceScript* instance = player->GetInstanceScript())
                return instance->GetTeamIdInInstance() == TEAM_ALLIANCE ? alliance : horde;

            return {};
        case MAP_AHN_KAHET_THE_OLD_KINGDOM:
            if (player->GetMap()->IsHeroic())
                return heroicKingdom;

            return kingdom;
        case MAP_GUNDRAK:
            if (player->GetMap()->IsHeroic())
                return heroicGundrak;

            return gundrak;
        case MAP_UTGARDE_PINNACLE:
            return pinnacle;
        default:
            return {};
    }
}

bool Done(Player* player, uint32 bossEntry)
{
    InstanceScript* instance = player->GetInstanceScript();
    if (!instance)
        return false;

    // The four instances number their bosses independently of their visiting order.
    switch (bossEntry)
    {
        case Svala.Boss:
            return instance->GetData(0) == DONE;
        case Gortok.Boss:
            return instance->GetData(1) == DONE;
        case Skadi.Boss:
            return instance->GetData(2) == DONE;
        case Ymiron.Boss:
            return instance->GetData(3) == DONE;
        case 26731:
        case Nadox.Boss:
        case SladRan.Boss:
            return instance->GetBossState(0) == DONE;
        case 26763:
        case Taldaram.Boss:
        case Moorabi.Boss:
            return instance->GetBossState(1) == DONE;
        case 26794:
        case Jedoga.Boss:
        case Colossus.Boss:
            return instance->GetBossState(2) == DONE;
        case 26723:
        case Volazj.Boss:
        case GalDarah.Boss:
            return instance->GetBossState(3) == DONE;
        case Kolurg:
        case Stoutbeard:
        case Amanitar.Boss:
        case Eck.Boss:
            return instance->GetBossState(4) == DONE;
        default:
            return false;
    }
}

bool Update(PlayerbotAI* ai)
{
    Player* bot = ai ? ai->GetBot() : nullptr;
    if (!bot || !bot->IsInWorld() || !bot->IsAlive() || bot->IsBeingTeleported() || bot->IsInCombat() ||
        !bot->GetSession() || !bot->GetGroup())
        return false;

    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance)
        return false;

    switch (bot->GetMapId())
    {
        case MAP_THE_NEXUS:
            return KeyRoute(ai).Nexus(*instance);
        case MAP_AHN_KAHET_THE_OLD_KINGDOM:
            return KeyRoute(ai).OldKingdom(*instance);
        case MAP_GUNDRAK:
            return KeyRoute(ai).Gundrak(*instance);
        case MAP_UTGARDE_PINNACLE:
            return KeyRoute(ai).Pinnacle(*instance);
        default:
            return false;
    }
}

bool FollowBridge(PlayerbotAI* ai, Player* tank)
{
    Player* bot = ai ? ai->GetBot() : nullptr;
    if (!bot || !tank || bot->GetMapId() != MAP_GUNDRAK || !bot->IsInMap(tank) || !bot->GetGroup() ||
        bot->GetGroup() != tank->GetGroup() || bot->IsInCombat() || !ai->CanMove() ||
        tank->GetPositionX() < BridgeEntry)
        return false;

    return CrossBridge(bot, tank->GetPositionX());
}

bool UseObject(Player* player, GameObject* object)
{
    if (!player || !object || !player->GetSession() || !player->CanUseGameObjectNow() || !object->isSpawned() ||
        !object->IsWithinDistInMap(player, object->GetInteractionDistance()) || !player->IsWithinLOSInMap(object) ||
        !object->CanBeUsedDirectlyBy(player))
        return false;

    WorldPacket use(CMSG_GAMEOBJ_USE);
    use << object->GetGUID();
    player->GetSession()->HandleGameObjectUseOpcode(use);
    return true;
}
}  // namespace DungeonKeys
