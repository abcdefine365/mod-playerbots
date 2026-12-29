/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonMount.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

#include "DungeonGuide.h"
#include "DungeonKeys.h"
#include "DungeonNav.h"
#include "DungeonPolicy.h"
#include "GameObject.h"
#include "GossipDef.h"
#include "InstanceScript.h"
#include "Map.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "MoveSplineInit.h"
#include "OCActions.h"
#include "OCMultipliers.h"
#include "OCTriggers.h"
#include "Opcodes.h"
#include "Playerbots.h"
#include "ScriptedGossip.h"
#include "TOCActions.h"
#include "TOCTriggers.h"
#include "WorldSession.h"

namespace
{
// instance_oculus uses its own encounter array, not InstanceScript::GetBossState.
enum OculusData : uint32
{
    Drakos = 0,
    Varos = 1,
    Urom = 2,
    Eregos = 3,
    Constructs = 5
};

struct Drake
{
    uint32 item;
    uint32 giver;
    uint32 spell;
};

constexpr Drake Amber = {ITEM_AMBER_ESSENCE, NPC_ETERNOS_OC, SPELL_AMBER_ESSENCE};
constexpr Drake Emerald = {ITEM_EMERALD_ESSENCE, NPC_VERDISA_OC, SPELL_EMERALD_ESSENCE};
constexpr Drake Ruby = {ITEM_RUBY_ESSENCE, NPC_BELGARISTRASZ_OC, SPELL_RUBY_ESSENCE};

bool OpenMenu(Player* player, ObjectGuid guid)
{
    if (!player->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_GOSSIP))
        return false;

    WorldPacket hello(CMSG_GOSSIP_HELLO);
    hello << guid;
    player->GetSession()->HandleGossipHelloOpcode(hello);
    return player->PlayerTalkClass->GetGossipMenu().GetSenderGUID() == guid;
}

bool SelectMenu(Player* player, ObjectGuid guid, uint32 menuId, uint32 option)
{
    GossipMenu const& menu = player->PlayerTalkClass->GetGossipMenu();
    if (menu.GetSenderGUID() != guid || menu.GetMenuId() != menuId)
        return false;

    auto const& choices = menu.GetMenuItems();
    auto it = choices.find(option);
    if (it == choices.end() || it->second.IsCoded || it->second.BoxMoney)
        return false;

    WorldPacket select(CMSG_GOSSIP_SELECT_OPTION);
    select << guid << menuId << option;
    player->GetSession()->HandleGossipSelectOptionOpcode(select);
    return true;
}

bool SelectEssence(Player* player, ObjectGuid guid, uint32 action)
{
    GossipMenu const& menu = player->PlayerTalkClass->GetGossipMenu();
    for (auto const& [index, choice] : menu.GetMenuItems())
        if (choice.Sender == GOSSIP_SENDER_MAIN && choice.OptionType == action)
            return SelectMenu(player, guid, menu.GetMenuId(), index);

    return false;
}

Drake ChooseDrake(Player* bot)
{
    if (PlayerbotAI::IsTank(bot))
        return Ruby;
    if (PlayerbotAI::IsHeal(bot))
        return Emerald;
    return Amber;
}

Position const ConstructLandings[] = {{1071.59f, 1103.8f, 432.963f},
                                      {1124.4f, 1109.75f, 432.963f},
                                      {1129.71f, 993.231f, 432.963f},
                                      {1076.91f, 994.304f, 432.963f}};

Position NextPlatform(Player* tank, InstanceScript* instance)
{
    if (instance->GetData(Varos) != DONE)
    {
        uint32 killed = instance->GetData(Constructs);
        if (killed >= 10)
            return {1285.6f, 1070.36f, 439.515f};

        // Two outer groups of three, then four individual constructs on the inner ring.
        if (killed < 3)
            return {1036.0f, 890.0f, 439.515f};
        if (killed < 6)
            return {1018.0f, 1201.0f, 439.515f};

        return ConstructLandings[killed - 6];
    }

    if (instance->GetData(Urom) != DONE)
    {
        // Urom teleports between packs without setting IN_PROGRESS until the fourth pull.
        if (Creature* mage = tank->GetMap()->GetCreature(instance->GetGuidData(Urom)))
            return mage->GetPosition();
        return {uromCoords[0][0], uromCoords[0][1], uromCoords[0][2]};
    }

    // Assemble at the center of Eregos's patrol to keep the tank's opening spell in range.
    return {1077.04f, 1086.21f, 655.5f};
}

enum class Formation
{
    Boarding,
    Regroup,
    Landing,
    Attacking
};

bool FlightReady(PlayerbotAI* ai, Position const& destination, Formation phase)
{
    bool waiting = false;
    for (Player* member : ai->GetAllPlayersInGroup())
    {
        if (!member || !member->IsInWorld() || !ai->GetBot()->IsInMap(member) || !member->IsAlive())
            return false;

        // A faster rider may already be on foot when the last drake starts its descent.
        if (!DungeonMount::Riding(member))
        {
            if (phase == Formation::Attacking || member->GetExactDist(destination) > 20.0f)
                return false;
            continue;
        }

        Unit* drake = member->GetVehicleBase();
        if (phase == Formation::Regroup && drake->GetExactDist2d(destination) <= 8.0f &&
            std::abs(drake->GetPositionZ() - 473.0f) < 2.0f && (member->IsInCombat() || drake->IsInCombat()) &&
            ai->GetBot()->IsWithinDistInMap(drake, ai->GetBot()->GetVisibilityRange()))
            waiting = true;
        if (phase == Formation::Landing && drake->GetExactDist2d(destination) > 8.0f)
            return false;
        if (phase == Formation::Attacking && drake->GetExactDist(destination) > 15.0f)
            return false;
    }
    return phase != Formation::Regroup || waiting;
}

bool DefendFlight(PlayerbotAI* ai)
{
    // A patrol can catch a rider who is still climbing while the others cross an open gap.
    constexpr uint32 ringGuardian = 27638;
    Unit* drake = ai->GetBot()->GetVehicleBase();
    Unit* target = nullptr;
    for (Player* member : ai->GetAllPlayersInGroup())
    {
        if (!member || !member->IsInMap(drake) || !member->IsAlive())
            continue;

        for (Unit* ally : {static_cast<Unit*>(member), member->GetVehicleBase()})
        {
            if (!ally)
                continue;

            for (Unit* enemy : ally->getAttackers())
            {
                if (enemy->GetEntry() != ringGuardian || !enemy->IsAlive() || !enemy->CanFly() ||
                    !drake->IsValidAttackTarget(enemy) || !drake->IsWithinDistInMap(enemy, 150.0f))
                    continue;

                if (!target || enemy->GetGUID() < target->GetGUID())
                    target = enemy;
            }
        }
    }

    if (!target)
        return false;

    OccDrakeAttackAction(ai).AttackFlying(target);
    return true;
}

bool SafeToLeave(Unit* drake)
{
    float z = drake->GetPositionZ();
    float floor = drake->GetMap()->GetHeight(drake->GetPhaseMask(), drake->GetPositionX(), drake->GetPositionY(),
                                             z + 2.0f, true, 8.0f);
    return std::abs(z - floor) < 4.0f;
}

bool WaitForTankLanding(Player* bot, Player* tank, InstanceScript* instance)
{
    // Only followers wait. The tank must be free to dismount even if every other rider is still mounted.
    uint32 const killed = instance->GetData(Constructs);
    return killed >= 6 && killed < 10 && tank && tank != bot && tank->IsAlive() && tank->IsInMap(bot) &&
           DungeonMount::Riding(tank) && tank->GetVehicleBase()->GetExactDist2d(ConstructLandings[killed - 6]) <= 8.0f;
}

bool SupportPreviousLanding(PlayerbotAI* ai, Unit* drake, InstanceScript* instance, bool autonomous)
{
    if (!autonomous || instance->GetData(Varos) == DONE || !drake->movespline->Finalized())
        return false;

    uint32 const killed = instance->GetData(Constructs);
    for (uint32 i = 0; i < std::size(ConstructLandings); ++i)
    {
        float const distance = drake->GetExactDist(ConstructLandings[i]);
        if (distance > 8.0f || !DungeonGuide::SupportLanding(killed, i, distance, autonomous, SafeToLeave(drake)))
            continue;

        for (Player* ally : ai->GetAllPlayersInGroup())
        {
            if (!ally || !ally->IsAlive() || !ally->IsInCombat() || ally->GetVehicle() || ally->IsFalling() ||
                !ally->IsWithinDistInMap(drake, 45.0f) || std::abs(ally->GetPositionZ() - drake->GetPositionZ()) > 6.0f)
                continue;
            for (Unit* enemy : ally->getAttackers())
                if (enemy->IsCreature() && enemy->IsAlive() && !enemy->CanFly() &&
                    ai->GetBot()->IsValidAttackTarget(enemy) && ally->IsWithinDistInMap(enemy, 30.0f))
                    return true;
        }
    }
    return false;
}

bool ClearSpireLeg(Unit* drake, Position const& to, Position const* turn = nullptr)
{
    // A ray between the pillars can pass through the hollow center. Stay on the outer ring.
    Position const from = turn ? *turn : drake->GetPosition();
    float const x = from.GetPositionX() - 1100.0f;
    float const y = from.GetPositionY() - 1050.0f;
    float const dx = to.GetPositionX() - from.GetPositionX();
    float const dy = to.GetPositionY() - from.GetPositionY();
    float const t = std::clamp(-(x * dx + y * dy) / std::max(1.0f, from.GetExactDist2dSq(to)), 0.0f, 1.0f);
    if (t > 0.0f && std::hypot(x + t * dx, y + t * dy) < 40.0f)
        return false;

    auto clear = [&](float start, float end)
    {
        return drake->GetMap()->isInLineOfSight(
            from.GetPositionX(), from.GetPositionY(), from.GetPositionZ() + start, to.GetPositionX(), to.GetPositionY(),
            to.GetPositionZ() + end, drake->GetPhaseMask(), LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing);
    };
    if (!clear(0.0f, 0.0f))
        return false;

    // Use the drake's actual hit sphere for departure and check the future leg from its turn.
    if (!turn)
        return drake->IsWithinLOS(to.GetPositionX(), to.GetPositionY(), to.GetPositionZ() + 1.0f);

    float const height = drake->GetCollisionHeight();
    return clear(height, height + 1.0f);
}

bool FlightDestination(Unit* drake, float& x, float& y, float& z)
{
    // Visible flight legs use raw splines, so MotionMaster alone has no destination.
    if (!drake->movespline->Finalized())
    {
        auto const end = drake->movespline->FinalDestination();
        x = end.x;
        y = end.y;
        z = end.z;
        return true;
    }
    return drake->GetMotionMaster()->GetDestination(x, y, z);
}

bool SelectSpireLeg(Unit* drake, Position& goal)
{
    float const z = goal.GetPositionZ();
    Position const turns[] = {{1010.0f, 1110.0f, z}, {1040.0f, 968.0f, z},  {1140.0f, 965.0f, z},
                              {1205.0f, 1050.0f, z}, {1205.0f, 1075.0f, z}, {1110.0f, 1150.0f, z}};

    // Finish the chosen leg before reconsidering the route, even when another corner comes into view.
    float x, y, endZ;
    if (FlightDestination(drake, x, y, endZ))
    {
        if (goal.GetExactDist(x, y, endZ) < 1.0f)
            return false;
        for (Position const& turn : turns)
            if (turn.GetExactDist(x, y, endZ) < 1.0f)
                return false;
    }

    if (ClearSpireLeg(drake, goal))
        return true;

    // Prefer one turn and keep the visible endpoints for a possible second turn.
    constexpr size_t count = std::size(turns);
    bool reachable[count] = {};
    bool exits[count] = {};
    Position const* best = nullptr;
    // A crossing from the west lift to the east ring already spans 340 yards
    // before the mandatory detour around the spire.
    float shortest = std::numeric_limits<float>::max();
    for (size_t i = 0; i < count; ++i)
    {
        Position const& turn = turns[i];
        float const first = drake->GetExactDist(turn);
        float const distance = first + turn.GetExactDist(goal);
        if (first < 2.0f || distance >= shortest)
            continue;

        reachable[i] = ClearSpireLeg(drake, turn);
        exits[i] = ClearSpireLeg(drake, goal, &turn);
        if (!reachable[i] || !exits[i])
            continue;

        shortest = distance;
        best = &turn;
    }

    // Two constructs can die on the same pull. Check only adjacent corners of the ring.
    if (!best)
    {
        for (size_t i = 0; i < count; ++i)
        {
            if (!reachable[i])
                continue;

            for (size_t j : {(i + count - 1) % count, (i + 1) % count})
            {
                if (!exits[j])
                    continue;

                float const distance =
                    drake->GetExactDist(turns[i]) + turns[i].GetExactDist(turns[j]) + turns[j].GetExactDist(goal);
                if (distance >= shortest || !ClearSpireLeg(drake, turns[j], &turns[i]))
                    continue;

                shortest = distance;
                best = &turns[i];
            }
        }
    }
    if (!best)
    {
        // A rider that climbed next to a pillar may see none of the distant ring turns.
        // Test a short departure and its exit together. Do not drift toward the central void.
        float const xOffset = drake->GetPositionX() - 1100.0f, yOffset = drake->GetPositionY() - 1050.0f;
        if (std::abs(z - 473.0f) > 1.0f || std::abs(drake->GetPositionZ() - z) > 2.0f ||
            std::hypot(xOffset, yOffset) > 75.0f || !drake->movespline->Finalized())
            return false;

        float const outward = std::atan2(yOffset, xOffset);
        for (float offset : {0.0f, 0.6f, -0.6f, 1.2f, -1.2f})
        {
            Position const side(drake->GetPositionX() + 10.0f * std::cos(outward + offset),
                                drake->GetPositionY() + 10.0f * std::sin(outward + offset), z);
            if (!ClearSpireLeg(drake, side))
                continue;
            if (ClearSpireLeg(drake, goal, &side))
            {
                goal = side;
                return true;
            }
            for (size_t i = 0; i < count; ++i)
                if (exits[i] && ClearSpireLeg(drake, turns[i], &side))
                {
                    goal = side;
                    return true;
                }
        }
        return false;
    }

    goal = *best;
    return true;
}

void FlyTo(Unit* drake, Position const& stop)
{
    Position point = stop;
    Position const platform(uromCoords[3][0], uromCoords[3][1], uromCoords[3][2]);
    Position const opening(1140.0f, 1115.0f, 518.0f);
    // Leave Urom's chamber through the same opening before climbing to Eregos above the ceiling.
    if (stop.GetPositionZ() > 600.0f && drake->GetExactDist(platform) < 50.0f && drake->GetExactDist2d(opening) > 2.0f)
    {
        point = opening;
        // Riders on the west side must pass inside the pillar before turning toward the exit.
        if (!drake->IsWithinLOS(opening.GetPositionX(), opening.GetPositionY(), opening.GetPositionZ() + 1.0f))
            point.Relocate(platform.GetPositionX(), platform.GetPositionY(), opening.GetPositionZ());
    }
    else if (drake->GetExactDist2d(stop) > 8.0f)
    {
        // Climb clear of the current platform before crossing an open gap.
        float cruise = stop.GetPositionZ() < 450.0f ? 473.0f : 562.0f;
        cruise = std::max(cruise, stop.GetPositionZ());
        point.m_positionZ = cruise;
        InstanceScript* instance = drake->GetInstanceScript();
        uint32 const killed = instance && instance->GetData(Varos) != DONE ? instance->GetData(Constructs) : 0;

        // Urom's last platform is inside the spire. Descend outside the wall before entering the opening.
        bool const inner = stop.GetExactDist(platform) < 8.0f;
        if (inner && std::abs(drake->GetPositionZ() - opening.GetPositionZ()) < 4.0f &&
            drake->GetExactDist2d(stop) < 55.0f)
            point.m_positionZ = opening.GetPositionZ();
        else if (inner && drake->GetExactDist2d(opening) < 3.0f)
            point = opening;
        // Returning riders can keep their essence. Move beyond the floor above the entrance before climbing.
        else if (drake->GetExactDist(1055.93f, 986.85f, 361.07f) < 34.0f &&
                 drake->GetExactDist2d(1040.0f, 968.0f) > 2.0f)
            point.Relocate(1040.0f, 968.0f, 375.0f);
        else if (drake->GetPositionZ() + 3.0f < cruise)
        {
            point.m_positionX = drake->GetPositionX();
            point.m_positionY = drake->GetPositionY();
            // Returning riders can also mount below the entrance roof before Varos.
            bool const entranceRoof = drake->GetExactDist(1126.0f, 980.0f, 361.0f) < 35.0f;
            // A returning rider can remount under the north side of the lower ring.
            bool const lowerRing = drake->GetExactDist(1067.2f, 1112.7f, 361.1f) < 35.0f;
            // A returning rider can be below the far edge of the ring, outside either roof radius.
            bool const underRing = killed >= 6 && killed <= 10 && drake->GetPositionZ() < 445.0f;
            if (instance && (instance->GetData(Varos) == DONE || entranceRoof || lowerRing || underRing) &&
                !drake->IsWithinLOS(point.GetPositionX(), point.GetPositionY(), cruise + 1.0f))
            {
                // Leave the platform overhang before the next vertical climb.
                // The route may point farther under the roof. Move away from the
                // spire instead, then retry the vertical ray after each clear step.
                float const bearing = std::atan2(drake->GetPositionY() - 1050.0f,
                                                drake->GetPositionX() - 1100.0f);
                // A rider can mount on a slope with the drake's origin at floor level.
                // Find an open climb above a nearby turn before flying out from under the roof.
                for (float offset : {0.0f, 0.6f, -0.6f, 1.2f, -1.2f, 1.8f, -1.8f, 2.4f, -2.4f, 3.14f})
                {
                    Position turn(drake->GetPositionX() + 8.0f * std::cos(bearing + offset),
                                  drake->GetPositionY() + 8.0f * std::sin(bearing + offset),
                                  std::min(cruise, drake->GetPositionZ() + 3.0f));
                    Position const above(turn.GetPositionX(), turn.GetPositionY(), cruise);
                    if (ClearSpireLeg(drake, turn) && ClearSpireLeg(drake, above, &turn))
                    {
                        point = turn;
                        break;
                    }
                }

                if (!underRing && point.GetExactDist2d(drake) < 0.1f)
                    for (float offset : {0.0f, 0.6f, -0.6f, 1.2f, -1.2f})
                    {
                        Position side(drake->GetPositionX() + 6.0f * std::cos(bearing + offset),
                                      drake->GetPositionY() + 6.0f * std::sin(bearing + offset),
                                      drake->GetPositionZ());
                        if (ClearSpireLeg(drake, side))
                        {
                            point = side;
                            break;
                        }
                    }
            }
            // A chase or a double pull can leave the rider under a different platform's overhang.
            if (!entranceRoof && killed >= 7 && killed <= 10 && point.GetExactDist2d(drake) < 0.1f &&
                !drake->IsWithinLOS(point.GetPositionX(), point.GetPositionY(), cruise + 1.0f))
            {
                // Only consider previously cleared landings. A chase can end beyond a pad's radius.
                float nearest = std::numeric_limits<float>::max();
                for (uint32 i = 0; i < killed - 6; ++i)
                {
                    Position pad = ConstructLandings[i];
                    float const distance = drake->GetExactDist(pad);
                    if (distance >= nearest)
                        continue;

                    pad.m_positionZ += 5.0f;
                    Position const above(pad.GetPositionX(), pad.GetPositionY(), cruise);
                    if (!ClearSpireLeg(drake, above, &pad))
                        continue;

                    if (ClearSpireLeg(drake, pad))
                    {
                        nearest = distance;
                        point = pad;
                        continue;
                    }

                    // On a sloping pad the first body ray can hit the floor at the drake's feet.
                    // Lift straight up only if the entire space is clear, then recheck the crossing.
                    if (!drake->IsWithinLOS(pad.GetPositionX(), pad.GetPositionY(), pad.GetPositionZ() + 1.0f))
                        continue;

                    Position lift = drake->GetPosition();
                    lift.m_positionZ += 3.0f;
                    float const floor =
                        drake->GetMap()->GetHeight(drake->GetPhaseMask(), lift.GetPositionX(), lift.GetPositionY(),
                                                   lift.GetPositionZ(), true, 4.0f);
                    if (std::abs(floor - drake->GetPositionZ()) < 0.25f &&
                        drake->IsWithinLOS(lift.GetPositionX(), lift.GetPositionY(), lift.GetPositionZ() + 1.0f) &&
                        ClearSpireLeg(drake, pad, &lift))
                    {
                        nearest = distance;
                        point = lift;
                    }
                }
            }
        }
        else if (inner)
            point.Relocate(opening.GetPositionX(), opening.GetPositionY(), cruise);
        else if (instance && instance->GetData(Varos) != DONE && !SelectSpireLeg(drake, point))
            return;

        // After a wipe the party can return from the entrance while Urom is on the opposite
        // side. Keep the normal approach when visible, including the final descent into the tower.
        if (instance && instance->GetData(Varos) == DONE && instance->GetData(Urom) != DONE &&
            std::abs(drake->GetPositionZ() - cruise) < 3.0f && point.GetPositionZ() == cruise &&
            !drake->IsWithinLOS(point.GetPositionX(), point.GetPositionY(), cruise + 1.0f) &&
            !SelectSpireLeg(drake, point))
            return;
    }

    DungeonMount::Approach(drake, point);
}

bool FlightWindow(InstanceScript* instance)
{
    return instance && instance->GetData(Drakos) == DONE && instance->GetData(Varos) != IN_PROGRESS &&
           instance->GetData(Urom) != IN_PROGRESS && instance->GetData(Eregos) != IN_PROGRESS &&
           instance->GetData(Eregos) != DONE;
}
}  // namespace

void DungeonMount::Approach(Unit* drake, Position const& point)
{
    if (drake->GetExactDist(point) < 1.0f)
        return;

    MotionMaster* motion = drake->GetMotionMaster();
    float x, y, z;
    if (FlightDestination(drake, x, y, z) && point.GetExactDist(x, y, z) < 1.0f)
        return;

    if (!drake->IsWithinLOS(point.GetPositionX(), point.GetPositionY(), point.GetPositionZ() + 1.0f))
        return;

    if (!drake->CanFly() || drake->HasUnitState(UNIT_STATE_NOT_MOVE) || drake->IsMovementPreventedByCasting())
        return;

    // A ground mesh path can drop the vehicle onto a lower ring. Fly the visible segment.
    motion->Clear();
    Movement::MoveSplineInit flight(drake);
    flight.SetFly();
    flight.MoveTo(point.GetPositionX(), point.GetPositionY(), point.GetPositionZ(), false);
    flight.Launch();
}

Creature* DungeonMount::EregosTarget(Player* player)
{
    InstanceScript* instance = player->GetInstanceScript();
    if (!instance || player->GetMapId() != OCULUS_MAP_ID || instance->GetData(Eregos) != IN_PROGRESS)
        return nullptr;

    return player->GetMap()->GetCreature(instance->GetGuidData(Eregos));
}

namespace
{
bool OnDrakosPlatform(Player* player)
{
    float const z = player->GetPositionZ();
    if (std::abs(z - 360.0f) >= 8.0f)
        return false;

    float const x = player->GetPositionX();
    float const y = player->GetPositionY();
    return x < 1000.0f ||
           (x < 1010.0f && DungeonGuide::DrakosLip(x, y, z, player->GetMapHeight(x, y, z + 2.0f, true, 5.0f)));
}

bool StepOffPortalRim(PlayerbotAI* ai)
{
    // A combat retreat can finish on the steep trim outside the last turn. There is no path down its face.
    Player* bot = ai->GetBot();
    float const z = bot->GetPositionZ();
    if (z < 363.5f || z > 370.0f || bot->GetExactDist2d(1072.0f, 1135.8f) > 18.0f || bot->GetVehicle() ||
        bot->GetTransport() || bot->IsBeingTeleported() || bot->IsFlying() || bot->IsFalling() || bot->isMoving() ||
        !bot->movespline->Finalized() || bot->IsNonMeleeSpellCast(false) || !ai->CanMove())
        return false;

    float const angle = bot->GetAngle(1100.0f, 1050.0f);
    float const x = bot->GetPositionX() + 8.0f * std::cos(angle);
    float const y = bot->GetPositionY() + 8.0f * std::sin(angle);
    float const floor = bot->GetMapHeight(x, y, z, true, 12.0f);
    if (!std::isfinite(floor) || std::abs(floor - 361.07f) > 0.75f || !bot->IsWithinLOS(x, y, floor + 1.0f))
        return false;

    bot->GetMotionMaster()->MoveJump(x, y, floor, bot->GetSpeed(MOVE_RUN), 6.5f);
    return true;
}

bool CrossNexusPortal(PlayerbotAI* ai, Player* tank, bool returning = false)
{
    // The entrance orb goes back outside. The far end of the eastern ring has the portal to Drakos.
    constexpr uint32 nexusPortal = 189985;
    Position const approach(1048.0f, 1106.0f, 361.07f);
    if (!returning && !OnDrakosPlatform(tank) && tank->GetExactDist(approach) > 15.0f)
        return false;

    Player* bot = ai->GetBot();
    bool arrived = true;
    for (Player* member : ai->GetAllPlayersInGroup())
    {
        if (!member || !member->IsAlive() || !member->IsInMap(bot) || member->IsInCombat())
            return false;
        if (!OnDrakosPlatform(member))
            arrived = false;
    }

    if (OnDrakosPlatform(bot))
        return !arrived;

    if (bot->IsBeingTeleported() || bot->IsNonMeleeSpellCast(false))
        return false;

    if (bot->GetExactDist(approach) > 55.0f)
        return returning && DungeonGuide::WalkStep(bot, approach);

    GameObject* portal = bot->FindNearestGameObject(nexusPortal, 55.0f);
    if (!portal || !portal->isSpawned())
        return true;

    if (!portal->IsWithinDistInMap(bot, portal->GetInteractionDistance()))
    {
        if (!bot->isMoving() && ai->CanMove())
            DungeonGuide::WalkStep(bot, approach);
        return true;
    }

    bot->StopMoving();
    WorldPacket use(CMSG_GAMEOBJ_USE);
    use << portal->GetGUID();
    bot->GetSession()->HandleGameObjectUseOpcode(use);
    ai->SetNextCheckDelay(1000);
    return true;
}

bool GuideDrakes(PlayerbotAI* ai, Player* tank, InstanceScript* instance)
{
    Player* bot = ai->GetBot();
    if (instance->GetData(Drakos) != DONE)
        return instance->GetData(Drakos) != IN_PROGRESS && (StepOffPortalRim(ai) || CrossNexusPortal(ai, tank));

    // A released member can return to the entrance after the party has already killed Drakos.
    // The essence vendors on his platform are out of reach from the lower ring.
    if (!bot->GetVehicle() && !OnDrakosPlatform(bot) && std::abs(bot->GetPositionZ() - 361.0f) < 10.0f &&
        !bot->HasItemCount(Amber.item, 1) && !bot->HasItemCount(Emerald.item, 1) && !bot->HasItemCount(Ruby.item, 1))
        return StepOffPortalRim(ai) || CrossNexusPortal(ai, tank, true);

    if (instance->GetData(Eregos) == DONE && DungeonMount::Riding(bot))
    {
        // Normal and heroic rewards share the western landing.
        Unit* drake = bot->GetVehicleBase();
        Position cache(1015.06f, 1051.09f, 605.619f);
        if (drake->GetExactDist(cache) > 2.5f)
            DungeonMount::Approach(drake, cache);
        else if (SafeToLeave(drake))
            bot->ExitVehicle();
        return true;
    }

    if (!FlightWindow(instance))
        return false;

    Position stop = NextPlatform(tank, instance);
    Unit* drake = bot->GetVehicleBase();
    if (!drake)
    {
        if (bot->GetExactDist(stop) < 20.0f)
            return false;

        MountDrakeAction(ai).Execute(Event());
        return true;
    }

    if (!DungeonMount::Riding(bot))
        return false;
    if (DefendFlight(ai))
        return true;
    if (drake->IsInCombat())
        return false;

    if (drake->GetExactDist(stop) > 2.5f)
    {
        // Gather above the landing before any one drake can pull a pack on the ground.
        bool landing = instance->GetData(Urom) != DONE && drake->GetExactDist2d(stop) <= 8.0f;
        if (FlightReady(ai, stop, landing ? Formation::Landing : Formation::Boarding))
            FlyTo(drake, stop);
        return true;
    }

    if (instance->GetData(Urom) != DONE)
    {
        if (SafeToLeave(drake) && !WaitForTankLanding(bot, tank, instance))
            bot->ExitVehicle();
        return true;
    }

    if (tank == bot && FlightReady(ai, stop, Formation::Attacking))
    {
        Creature* boss = bot->GetMap()->GetCreature(instance->GetGuidData(Eregos));
        if (boss && boss->CanFly() && boss->IsAlive() && drake->IsValidAttackTarget(boss) &&
            !boss->HasAura(SPELL_PLANAR_SHIFT))
        {
            uint32 spell = SPELL_SEARING_WRATH;
            if (drake->GetEntry() == NPC_EMERALD_DRAKE)
                spell = SPELL_LEECHING_POISON;
            else if (drake->GetEntry() == NPC_AMBER_DRAKE)
                spell = SPELL_SHOCK_LANCE;

            if (drake->HasSpell(spell) && ai->CanCastVehicleSpell(spell, boss))
                ai->CastVehicleSpell(spell, boss);
        }
    }
    return true;
}
}  // namespace

bool DungeonMount::Update(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if (!bot->IsAlive() || bot->IsInCombat() || !bot->GetInstanceScript())
        return false;

    Player* tank = DungeonGuide::Tank(bot);
    if (!tank || !bot->IsInMap(tank))
        return false;

    if (bot->GetMapId() == Trial::MapId)
        return ToCMountAction(ai).StartRound(tank);

    return bot->GetMapId() == OCULUS_MAP_ID && GuideDrakes(ai, tank, bot->GetInstanceScript());
}

bool DungeonMount::FinishLanding(PlayerbotAI* ai, bool autonomous)
{
    Player* bot = ai->GetBot();
    if (ai->HasGameClientMaster() || !DungeonMount::Riding(bot))
        return false;

    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance || instance->GetData(Urom) == DONE)
        return false;

    if (DefendFlight(ai))
        return true;

    // A ground pull can start before the last drake reaches the platform.
    Position stop = NextPlatform(bot, instance);
    Unit* drake = bot->GetVehicleBase();
    // The construct count can advance while other enemies still attack a rider on foot.
    if (SupportPreviousLanding(ai, drake, instance, autonomous))
    {
        bot->ExitVehicle();
        return true;
    }
    // A ground pack can engage the first rider while others are still crossing the gap.
    // Extend the approach only toward a fighting ally hovering above this landing.
    float const gap = drake->GetExactDist2d(stop);
    bool const waiting = autonomous && gap >= 40.0f && FlightReady(ai, stop, Formation::Regroup);
    if (DungeonGuide::CloseDrakeGap(gap, drake->GetPositionZ(), stop.GetPositionZ(), autonomous, waiting) &&
        (waiting || FlightReady(ai, stop, Formation::Boarding)))
    {
        FlyTo(drake, stop);
        return true;
    }

    if (drake->GetExactDist2d(stop) > 14.0f || std::abs(drake->GetPositionZ() - stop.GetPositionZ()) > 58.0f)
        return false;

    // Combat alone is not a landing signal. Finish only when the party reached this platform.
    if (!FlightReady(ai, stop, Formation::Landing) && !SafeToLeave(drake))
        return false;

    if (drake->GetExactDist(stop) > 2.5f)
        FlyTo(drake, stop);
    else if (SafeToLeave(drake) && !WaitForTankLanding(bot, DungeonGuide::Tank(bot), instance))
        bot->ExitVehicle();

    return true;
}

bool DungeonMount::ChooseStage(Player* player, Creature* announcer, uint32 menuId, uint32 option)
{
    ObjectGuid guid = announcer->GetGUID();
    return OpenMenu(player, guid) && SelectMenu(player, guid, menuId, option);
}

bool DungeonMount::Riding(Player* player)
{
    Unit* base = player->GetVehicleBase();
    return base && player->GetMapId() == OCULUS_MAP_ID &&
           base->EntryEquals(NPC_AMBER_DRAKE, NPC_EMERALD_DRAKE, NPC_RUBY_DRAKE);
}

bool DungeonMount::CanBoard(Player* player)
{
    InstanceScript* instance = player->GetMapId() == OCULUS_MAP_ID ? player->GetInstanceScript() : nullptr;
    return FlightWindow(instance) && !player->IsInCombat() && player->IsAlive() && !player->GetVehicle() &&
           !player->IsNonMeleeSpellCast(false);
}

bool MountDrakeAction::isPossible() { return DungeonMount::CanBoard(bot); }

bool MountDrakeAction::Execute(Event /*event*/)
{
    if (!isPossible())
        return false;

    // Keep an existing choice. An exchange removes the previous item before checking bag space.
    for (Drake const& drake : {Amber, Emerald, Ruby})
    {
        Item* essence = bot->GetItemByEntry(drake.item);
        if (!essence)
            continue;

        if (bot->GetSpellHistory()->HasCooldown(drake.spell, drake.item) || bot->IsInFlight() || bot->IsFlying() ||
            bot->IsFalling())
            return false;

        // A healer can mount while waiting for passengers to recover. Essence spells require dismounting first.
        if (bot->IsMounted())
        {
            WorldPacket cancel(CMSG_CANCEL_MOUNT_AURA);
            bot->GetSession()->HandleCancelMountAuraOpcode(cancel);
            if (bot->IsMounted())
                return false;
        }

        botAI->RemoveShapeshift();
        bot->StopMoving();
        if (!UseItemAuto(essence))
            return false;

        botAI->SetNextCheckDelay(1500);
        return true;
    }

    return OccFlyDrakeAction(botAI).CollectEssence();
}

bool OccFlyDrakeAction::CollectEssence()
{
    Drake drake = ChooseDrake(bot);
    Creature* giver = bot->FindNearestCreature(drake.giver, 85.0f);
    if (!giver || !giver->IsGossip())
        return false;

    ItemPosCountVec dest;
    if (bot->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, drake.item, 1) != EQUIP_ERR_OK)
        return false;

    if (!giver->IsWithinDistInMap(bot, INTERACTION_DISTANCE) || !bot->IsWithinLOSInMap(giver))
    {
        // A knockback can leave the last passenger against the south rim, outside the path to Eternos.
        if (drake.giver == NPC_ETERNOS_OC && bot->GetExactDist(950.0f, 1022.8f, 360.0f) < 8.0f &&
            bot->GetPositionY() < 1028.0f && !bot->isMoving() && bot->movespline->Finalized() && botAI->CanMove() &&
            !bot->IsFalling() && !bot->GetTransport() && !botAI->HasStrategy("stay", BOT_STATE_NON_COMBAT) &&
            DungeonGuide::HasActiveParty(botAI))
            if (Player* tank = DungeonGuide::Tank(bot);
                tank && tank->IsInMap(bot) && DungeonMount::Riding(tank) &&
                DungeonKeys::GroundedRendezvousStep(bot, Position(961.0f, 1040.0f, 360.0f)))
                return true;

        return MoveTo(giver, 1.5f);
    }

    bot->StopMoving();
    ObjectGuid guid = giver->GetGUID();
    if (!OpenMenu(bot, guid))
        return false;

    if (drake.giver == NPC_BELGARISTRASZ_OC && !SelectEssence(bot, guid, GOSSIP_ACTION_INFO_DEF))
        return false;

    return SelectEssence(bot, guid, GOSSIP_ACTION_INFO_DEF + 3) && bot->HasItemCount(drake.item, 1);
}

bool DismountDrakeAction::Execute(Event /*event*/)
{
    Player* master = botAI->GetMaster();
    if (!master || !botAI->HasGameClientMaster() || !bot->IsInMap(master) || master->GetVehicleBase() ||
        !master->IsAlive() || master->IsFalling() || !DungeonMount::Riding(bot))
        return false;

    Unit* drake = bot->GetVehicleBase();
    if (drake->GetExactDist(master) > 4.0f)
    {
        DungeonMount::Approach(drake, master->GetPosition());
        return true;
    }

    if (!SafeToLeave(drake))
        return false;

    bot->ExitVehicle();
    return true;
}
