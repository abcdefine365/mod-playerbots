/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "StrandAction.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <vector>

#include "Creature.h"
#include "DataMap.h"
#include "Event.h"
#include "GameObject.h"
#include "IsleArtillery.h"
#include "Item.h"
#include "Map.h"
#include "MotionMaster.h"
#include "MovementTypedefs.h"
#include "ObjectAccessor.h"
#include "Playerbots.h"
#include "SpellHistory.h"
#include "SpellMgr.h"
#include "StrandState.h"
#include "Transport.h"
#include "Vehicle.h"
#include "VehicleActions.h"

namespace
{
constexpr float PierX = 2500.0f;
constexpr float BeachX = 1650.0f;
constexpr float EscortRange = 140.0f;
constexpr float EscortLeash = 25.0f;
constexpr float EscortMountRange = 28.0f;
constexpr float EscortPreference = 20.0f;
constexpr float PickupRange = 40.0f;
constexpr uint32 ChargeItem = 39213;
constexpr uint32 ChargeAura = 52418;
constexpr uint32 HurlBoulder = 52338;
constexpr uint32 Ram = 60206;
constexpr uint32 RocketBlast = 49872;
constexpr uint32 CaptureBanner = 21651;  // Lock 1479, slow open
constexpr uint32 OpenRelic = 6247;       // Lock 1634, quick open
constexpr std::array<uint32, 3> Flags = {BG_SA_RIGHT_FLAG, BG_SA_LEFT_FLAG, BG_SA_CENTRAL_FLAG};

bool Available(Creature* vehicle)
{
    if (!vehicle || !vehicle->IsAlive() || vehicle->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE))
        return false;
    Vehicle* kit = vehicle->GetVehicleKit();
    return kit && kit->HasEmptySeat(0) && kit->GetAvailableSeatCount() && !kit->IsVehicleInUse();
}

bool Clickable(GameObject* object)
{
    return object && object->isSpawned() && !object->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE) &&
           !object->HasGameObjectFlag(GO_FLAG_IN_USE);
}

// A combat flag can outlast the fight at the previous gate. Follow a passing engine if it is safe
// to leave the skirmish. Do not stop a cast, drop a target or pull a healer off the group.
bool CanRejoin(Player* guard, Creature* engine, float distance)
{
    if (distance < 8.0f || distance > 95.0f || !guard->getAttackers().empty() || guard->GetHealthPct() < 55.0f ||
        PlayerbotAI::IsHeal(guard) || guard->IsNonMeleeSpellCast(false))
        return false;

    Unit* victim = guard->GetVictim();
    return !victim || (victim->GetVictim() != guard && victim->GetVictim() != engine &&
                       !victim->IsWithinDistInMap(engine, EscortLeash));
}

Unit* InterceptTarget(Player* guard, Creature* engine)
{
    Unit* victim = guard->GetVictim();
    if (engine->getAttackers().empty() || (victim && victim->GetVictim() == guard) || PlayerbotAI::IsHeal(guard))
        return nullptr;

    if (guard->GetExactDist(engine) > 45.0f)
        return nullptr;
    Unit* target = IsleSiege::EscortThreat(guard, engine);
    // The approach runs toward lower X coordinates. A defender ahead is already on the route.
    // Keep the pursuit limit for enemies falling behind the vehicle.
    if (target && target->GetPositionX() >= engine->GetPositionX() && engine->GetExactDist(target) > EscortLeash &&
        guard->GetExactDist(target) > (PlayerbotAI::IsRanged(guard, true) ? 30.0f : 12.0f))
        return nullptr;

    return target;
}

struct Order
{
    ObjectGuid vehicle;
    ObjectGuid flag;
    ObjectGuid escort;
    ObjectGuid rendezvous;
};

struct StrandPlan final : DataMap::Base
{
    StrandState state;
    uint32 next = 0;
    BattlegroundStatus status = STATUS_NONE;
    uint32 west = BG_SA_GREEN_GATE;
    uint32 east = BG_SA_BLUE_GATE;
    std::array<bool, BG_SA_TITAN_RELIC> breached{};
    std::map<ObjectGuid, Order> orders;
    std::map<ObjectGuid, uint32> posts;
    std::array<ObjectGuid, 2> runners{};
    std::vector<ObjectGuid> engines;

    static StrandPlan& Get(BattlegroundSA& bg)
    {
        auto* plan = bg.GetBgMap()->CustomData.GetDefault<StrandPlan>("playerbots.strand");
        if (bg.GetStatus() != plan->status || bg.GetStartTime() >= plan->next)
            plan->Refresh(bg);
        return *plan;
    }

    uint32 Front(Player const* player) const
    {
        bool const right = player->GetPositionY() < -70.0f;
        // A breach unlocks the next tier for both lanes. The other lane still has a physical door.
        // Static navigation meshes do not encode that door's dynamic collision.
        if (player->GetTeamId() == state.attackers)
        {
            uint32 const outer = right ? BG_SA_BLUE_GATE : BG_SA_GREEN_GATE;
            uint32 const inner = right ? BG_SA_RED_GATE : BG_SA_PURPLE_GATE;
            if (!breached[outer] && player->GetPositionX() >= BG_SA_ObjSpawnlocs[outer][0] - 4.0f)
                return outer;
            if (!breached[inner] && player->GetPositionX() >= BG_SA_ObjSpawnlocs[inner][0] - 4.0f &&
                (breached[BG_SA_GREEN_GATE] || breached[BG_SA_BLUE_GATE]))
                return inner;
        }
        return right ? east : west;
    }

    uint32 Post(Player const* player) const
    {
        auto const itr = posts.find(player->GetGUID());
        return itr != posts.end() ? itr->second : (player->GetGUID().GetCounter() % 2 ? east : west);
    }

    void Refresh(BattlegroundSA& bg)
    {
        next = bg.GetStartTime() + IN_MILLISECONDS;
        status = bg.GetStatus();
        state.Read(bg);
        std::map<ObjectGuid, Order> previous;
        previous.swap(orders);
        posts.clear();
        runners = {};
        engines.clear();
        if (!state.active && (status != STATUS_WAIT_JOIN || state.attackers == TEAM_NEUTRAL || bg.GetStartMaxDist()))
            return;

        for (uint32 slot = BG_SA_GREEN_GATE; slot <= BG_SA_ANCIENT_GATE; ++slot)
        {
            GameObject* gate = state.active ? bg.GetBGObject(slot) : nullptr;
            breached[slot] = gate && gate->GetDestructibleState() == GO_DESTRUCTIBLE_DESTROYED;
        }
        bool const green = breached[BG_SA_GREEN_GATE];
        bool const blue = breached[BG_SA_BLUE_GATE];
        bool const purple = breached[BG_SA_PURPLE_GATE];
        bool const red = breached[BG_SA_RED_GATE];
        if (!green && !blue)
        {
            west = BG_SA_GREEN_GATE;
            east = BG_SA_BLUE_GATE;
        }
        else if (!purple && !red)
        {
            // Keep vehicles on a breached route, even if the other lane is closer.
            west = green ? BG_SA_PURPLE_GATE : BG_SA_RED_GATE;
            east = blue ? BG_SA_RED_GATE : BG_SA_PURPLE_GATE;
        }
        else if (!breached[BG_SA_YELLOW_GATE])
            west = east = BG_SA_YELLOW_GATE;
        else
            west = east = breached[BG_SA_ANCIENT_GATE] ? BG_SA_TITAN_RELIC : BG_SA_ANCIENT_GATE;

        std::vector<Player*> candidates;
        std::vector<ObjectGuid> defenders;
        std::vector<std::pair<float, ObjectGuid>> finishers;
        GameObject* relic = west == BG_SA_TITAN_RELIC ? bg.GetBGObject(BG_SA_TITAN_RELIC) : nullptr;
        for (auto const& ref : bg.GetBgMap()->GetPlayers())
        {
            Player* member = ref.GetSource();
            if (!member || !member->IsInWorld() || member->IsBeingTeleported())
                continue;

            PlayerbotAI* ai = GET_PLAYERBOT_AI(member);
            if (!ai || ai->HasGameClientMaster())
                continue;

            if (member->GetTeamId() != state.attackers)
                defenders.push_back(member->GetGUID());
            else if (relic && member->IsAlive() && !member->GetVehicle() && !member->GetTransport() &&
                     !ai->IsHeal(member) && Front(member) == BG_SA_TITAN_RELIC && member->GetExactDist(relic) < 85.0f)
                finishers.emplace_back(member->GetExactDist(relic), member->GetGUID());

            if (member->IsAlive() && !member->GetVehicle() && !member->GetTransport())
                candidates.push_back(member);
        }

        // Keep assignments stable through deaths and boarding. Stage reserves before the next gate takes fire.
        std::sort(defenders.begin(), defenders.end());
        for (size_t i = 0; i < defenders.size(); ++i)
        {
            uint32 post = i % 2 ? east : west;
            size_t const reserve = defenders.size() / 3;
            // Keep both yellow gunners on station. Stage a separate guard before the last approach opens.
            if (defenders.size() >= 12 && i >= defenders.size() - 3 && !breached[BG_SA_YELLOW_GATE])
                post = i + 1 == defenders.size() ? BG_SA_ANCIENT_GATE : BG_SA_YELLOW_GATE;
            else if (i < reserve && !green && !blue)
                post = i % 2 ? BG_SA_RED_GATE : BG_SA_PURPLE_GATE;
            else if (i >= reserve && i < reserve * 2 && (green || blue) && !purple && !red)
                post = BG_SA_YELLOW_GATE;
            else if (i < reserve && (purple || red) && !breached[BG_SA_YELLOW_GATE])
                post = BG_SA_ANCIENT_GATE;

            posts.emplace(defenders[i], post);
        }

        // Defenders may walk to the inside of their posts during preparation. No interactions until the timer starts.
        if (!state.active)
            return;

        auto assign = [&](WorldObject* target, bool attacker, float range, bool flag = false, uint32 post = 0)
        {
            Player* best = nullptr;
            float bestCost = range + 60.0f;
            for (Player* member : candidates)
            {
                if ((member->GetTeamId() == state.attackers) != attacker || orders.contains(member->GetGUID()) ||
                    (!attacker && Post(member) != post) ||
                    (member->IsInCombat() && member->GetExactDist(target) > 10.0f))
                    continue;
                if (attacker)
                {
                    // Preserve the charge for the gate. Defenders with residual charges can still man guns.
                    if (member->HasAura(ChargeAura))
                        continue;
                    uint32 const gate = Front(member);
                    if (gate != BG_SA_TITAN_RELIC && target->GetPositionX() < BG_SA_ObjSpawnlocs[gate][0] - 6.0f)
                        continue;
                }
                float const distance = member->GetExactDist(target);
                if (distance >= range)
                    continue;
                // Prefer a spare driver over pulling a close escort back to a respawned engine.
                // A distant depot behind the convoy can wait for another respawn.
                float cost = distance;
                auto const last = previous.find(member->GetGUID());
                if (attacker && !flag && last != previous.end() && last->second.escort &&
                    target->GetPositionX() > member->GetPositionX() + EscortLeash &&
                    (breached[BG_SA_GREEN_GATE] || breached[BG_SA_BLUE_GATE]))
                    continue;
                if (attacker && !flag && last != previous.end() && last->second.escort)
                    if (Creature* convoy = bg.GetBgMap()->GetCreature(last->second.escort);
                        convoy && convoy->IsAlive() && convoy->GetVehicleKit() &&
                        convoy->GetVehicleKit()->GetPassenger(0) && member->GetExactDist(convoy) < EscortLeash)
                    {
                        if (distance > EscortLeash && target->GetPositionX() > convoy->GetPositionX() + EscortLeash)
                            continue;
                        cost += 60.0f;
                    }
                if (cost < bestCost)
                {
                    best = member;
                    bestCost = cost;
                }
            }
            if (best)
            {
                Order& order = orders[best->GetGUID()];
                (flag ? order.flag : order.vehicle) = target->GetGUID();
            }
        };

        // Factory vehicles do not exist until the corresponding side graveyard changes hands.
        std::vector<std::pair<Creature*, float>> available;
        size_t drivers = 0;
        for (uint32 i = BG_SA_DEMOLISHER_1; i <= BG_SA_DEMOLISHER_8; ++i)
        {
            if (i >= BG_SA_DEMOLISHER_5 && state.graveyards[i >= BG_SA_DEMOLISHER_7 ? 1 : 0] != state.attackers)
                continue;
            Creature* engine = bg.GetBGCreature(i);
            if (!engine || !engine->IsAlive())
                continue;
            engines.push_back(engine->GetGUID());
            if (Available(engine))
                available.emplace_back(engine, i < BG_SA_DEMOLISHER_5 ? 102.0f : 125.0f);
            else if (engine->GetVehicleKit() && engine->GetVehicleKit()->GetPassenger(0))
                ++drivers;
        }

        if (west == BG_SA_TITAN_RELIC)
        {
            // A failed first push still needs a nearby resurrection point.
            if (state.graveyards[2] != state.attackers)
                if (GameObject* flag = bg.GetBGObject(BG_SA_CENTRAL_FLAG); Clickable(flag))
                    assign(flag, true, 165.0f, true);

            std::sort(finishers.begin(), finishers.end());
            size_t n = 0;
            for (auto const& [distance, guid] : finishers)
                if (!orders.contains(guid) && n < runners.size())
                    runners[n++] = guid;
            return;
        }

        // Fill the initial assault first. Once a full wave is driving through a breach,
        // let the closest infantry cover it before recruiting more drivers from the same lane.
        bool const reinforce = drivers >= 4 && (breached[BG_SA_GREEN_GATE] || breached[BG_SA_BLUE_GATE]);
        if (!reinforce)
            for (auto const& [engine, range] : available)
                assign(engine, true, range);

        for (size_t i = 0; i < Flags.size(); ++i)
            if (state.graveyards[i] != state.attackers)
                if (GameObject* flag = bg.GetBGObject(Flags[i]); Clickable(flag))
                    assign(flag, true, 165.0f, true);

        // Rank pairs together so a distant engine cannot take the guard already next to another driver.
        struct Pair
        {
            float cost;
            ObjectGuid guard;
            ObjectGuid engine;
        };
        std::map<ObjectGuid, ObjectGuid> boarding;
        for (auto const& [id, order] : orders)
            if (order.vehicle)
                boarding.emplace(order.vehicle, id);

        std::vector<Pair> pairs;
        for (ObjectGuid const& guid : engines)
        {
            Creature* engine = bg.GetBgMap()->GetCreature(guid);
            Unit* seat = engine && engine->GetVehicleKit() ? engine->GetVehicleKit()->GetPassenger(0) : nullptr;
            Player* driver = seat ? seat->ToPlayer() : nullptr;
            if (!seat && engine && boarding.contains(guid) && Available(engine))
                driver = ObjectAccessor::GetPlayer(bg.GetBgMap(), boarding.at(guid));
            if (!driver || driver->GetTeamId() != state.attackers)
                continue;

            uint32 const lane = Front(driver);
            for (Player* member : candidates)
            {
                ObjectGuid const id = member->GetGUID();
                if (member->GetTeamId() != state.attackers || orders.contains(id) || Front(member) != lane)
                    continue;
                float const distance = member->GetExactDist(engine);
                // A sapper can protect a passing driver on the same approach. Never wait at a
                // depot, ride back to a rear wave or interrupt the final run to place a charge.
                if (member->HasAura(ChargeAura))
                {
                    if (!seat || !engine->isMoving() || distance > 45.0f ||
                        engine->GetPositionX() > member->GetPositionX() + 8.0f)
                        continue;
                    GameObject* gate = bg.GetBGObject(lane);
                    if (!gate || member->GetExactDist(gate) <= 40.0f)
                        continue;
                }
                auto const last = previous.find(id);
                bool const following =
                    last != previous.end() && (last->second.escort == guid || last->second.rendezvous == guid);
                // Once the outer doors open, do not send the advance group back to a rear wave.
                if ((breached[BG_SA_GREEN_GATE] || breached[BG_SA_BLUE_GATE]) &&
                    engine->GetPositionX() > member->GetPositionX() + 35.0f && engine->getAttackers().empty())
                    continue;
                bool const intercept = seat && distance <= 45.0f && InterceptTarget(member, engine);
                if (distance >= EscortRange || (!seat && (distance > 75.0f || member->IsInCombat())) ||
                    (distance > EscortLeash && !intercept &&
                     (member->IsInCombat() || member->GetVictim() || member->IsNonMeleeSpellCast(false)) &&
                     !(seat && (following || distance < 45.0f) && CanRejoin(member, engine, distance))))
                    continue;

                float cost = distance + (seat ? 0.0f : 15.0f);
                if (following)
                    cost -= EscortPreference;
                // Do not trade an occupied vehicle within reach for a long ride to another wave.
                // A nearby interception still wins over routine guard duty.
                if (distance < 20.0f)
                    cost -= seat ? 55.0f : 25.0f;
                if (intercept)
                    cost -= (distance < 20.0f ? 120.0f : 75.0f);
                else if (seat && !engine->getAttackers().empty())
                {
                    // A rear engine can wait for its own escort. Send free riders up the open lane
                    // before the driver at the next gate is left to fight alone.
                    if (distance <= EscortLeash)
                        cost -= 90.0f;
                    else if (distance <= 85.0f && engine->GetPositionX() < member->GetPositionX() &&
                             !member->IsInCombat() && !member->GetVictim() && !member->IsNonMeleeSpellCast(false))
                        cost -= 65.0f;
                    else
                        cost -= 10.0f;
                }

                pairs.push_back({cost, id, guid});
            }
        }

        std::ranges::sort(pairs, {}, &Pair::cost);
        std::vector<ObjectGuid> covered;
        for (Pair const& pair : pairs)
        {
            if (orders.contains(pair.guard) || std::ranges::find(covered, pair.engine) != covered.end())
                continue;

            if (boarding.contains(pair.engine))
                orders[pair.guard].rendezvous = pair.engine;
            else
                orders[pair.guard].escort = pair.engine;
            covered.push_back(pair.engine);
        }
        if (reinforce)
            for (auto const& [engine, range] : available)
                assign(engine, true, range);

        for (uint32 i = BG_SA_GUN_1; i <= BG_SA_GUN_10; ++i)
            if (!breached[i / 2])
                if (Creature* gun = bg.GetBGCreature(i); Available(gun))
                    assign(gun, false, 110.0f, false, i / 2);
    }
};

void Dismount(Player* player)
{
    if (player->IsMounted())
    {
        WorldPacket cancel;
        player->GetSession()->HandleCancelMountAuraOpcode(cancel);
    }
}

bool Ready(Creature* base, SpellInfo const* spell)
{
    return spell && !base->IsNonMeleeSpellCast(false) && !base->GetSpellHistory()->HasCooldown(spell) &&
           !base->GetSpellHistory()->HasGlobalCooldown(spell);
}

bool Shoot(Player* player, Creature* base, WorldObject* target, bool cannon)
{
    uint32 const id = cannon ? RocketBlast : HurlBoulder;
    SpellInfo const* spell = sSpellMgr->GetSpellInfo(id);
    if (base->m_spells[0] != id || !Ready(base, spell) || base->HasUnitState(UNIT_STATE_CANNOT_TURN))
        return false;

    VehicleEntry const* mount = base->GetVehicleKit()->GetVehicleInfo();
    float const distance = base->GetExactDist2d(target);
    if (!mount || distance < spell->GetMinRange() || distance > spell->GetMaxRange())
        return false;

    // Demolishers can turn the chassis. Wall guns have a fixed home bearing.
    float const yaw = cannon ? base->GetAngle(target) - base->GetHomePosition().GetOrientation() : 0.0f;
    float const speed = cannon ? 42.0f : 55.0f;
    IsleArtillery::Limits const limits{mount->m_facingLimitRight,
                                       mount->m_facingLimitLeft,
                                       mount->m_pitchMin,
                                       mount->m_pitchMax,
                                       std::min(70.0f, spell->GetMaxRange()),
                                       speed};
    auto const pitch = IsleArtillery::Aim(limits, yaw, distance, target->GetPositionZ() - base->GetPositionZ(),
                                          float(Movement::gravity));
    if (!pitch)
        return false;

    base->SetInFront(target);
    SpellCastTargets targets;
    targets.SetSrc(base->GetPositionX(), base->GetPositionY(), base->GetPositionZ());
    targets.SetDst(target->GetPositionX(), target->GetPositionY(), target->GetPositionZ(), 0.0f, base->GetMapId());
    targets.SetSpeed(speed);
    targets.SetElevation(*pitch);
    uint32 const entry = target->GetEntry();
    SpellCastResult const result = base->CastSpell(targets, spell, nullptr, TRIGGERED_NONE);
    LOG_DEBUG("playerbots", "Strand {}: {} spell {} at {} from {:.1f} result {}", player->GetInstanceId(),
              player->GetName(), id, entry, distance, uint32(result));
    return result == SPELL_CAST_OK;
}

Creature* NearestEngine(Player* defender, StrandPlan const& plan, float range)
{
    Creature* best = nullptr;
    for (ObjectGuid const& guid : plan.engines)
    {
        Creature* engine = defender->GetMap()->GetCreature(guid);
        if (!engine || !engine->IsAlive() || !engine->GetVehicleKit() || !engine->GetVehicleKit()->GetPassenger(0) ||
            !defender->IsValidAttackTarget(engine) || !defender->CanSeeOrDetect(engine))
            continue;

        float const distance = defender->GetExactDist(engine);
        if (distance < range)
        {
            best = engine;
            range = distance;
        }
    }
    return best;
}

bool UseCannon(Player* player, Creature* base, StrandPlan const& plan, BattlegroundSA& bg)
{
    bool front = false;
    for (uint32 i = BG_SA_GUN_1; i <= BG_SA_GUN_10; ++i)
        if (plan.Post(player) == i / 2 && bg.GetBGCreature(i) == base)
            front = true;
    if (!front)
    {
        player->ExitVehicle();
        return true;
    }

    if (!Ready(base, sSpellMgr->GetSpellInfo(RocketBlast)))
        return true;
    if (Creature* engine = NearestEngine(player, plan, 72.0f))
        if (Shoot(player, base, engine, true))
            return true;

    for (auto const& ref : bg.GetBgMap()->GetPlayers())
    {
        Player* enemy = ref.GetSource();
        if (enemy && enemy->IsInWorld() && enemy->IsAlive() && enemy->GetTeamId() == plan.state.attackers &&
            base->IsWithinDistInMap(enemy, 70.0f) && player->CanSeeOrDetect(enemy) &&
            base->IsValidAttackTarget(enemy) && Shoot(player, base, enemy, true))
            break;
    }
    return true;
}

Position GatePoint(uint32 index, float offset)
{
    auto const& p = BG_SA_ObjSpawnlocs[index];
    return {p[0] + offset * std::cos(p[3]), p[1] + offset * std::sin(p[3]), p[2]};
}
}  // namespace

void StrandAction::UpdatePassage(PlayerbotAI* ai)
{
    Player* player = ai->GetBot();
    // A reaction delay can outlast the five-second boarding window after the side swap.
    if (!player->GetTransport() && player->GetPositionX() > PierX)
        KeepPassage(player);

    // Combat can persist from the last round. Stop a chase before it moves the passenger off the deck.
    Transport* ship = player->GetTransport();
    if (ship && ship->GetPositionX() > BeachX && player->isMoving() && !ai->HasGameClientMaster() &&
        KeepPassage(player) && (!player->IsInCombat() || player->GetBattleground()->GetStatus() == STATUS_WAIT_JOIN))
    {
        player->GetMotionMaster()->Clear();
        player->StopMoving();
    }
}

bool StrandAction::KeepPassage(Player* player)
{
    Battleground* bg = player->GetBattleground();
    if (!bg || !bg->ToBattlegroundSA() || !player->IsAlive() || player->GetVehicle() ||
        (bg->GetStatus() != STATUS_WAIT_JOIN && bg->GetStatus() != STATUS_IN_PROGRESS))
        return false;

    // At sea the deck raycast can temporarily miss the moving hull. Keep the original
    // passenger offset until the actual ship reaches its pause point at the beach.
    Transport* current = player->GetTransport();
    if (current)
    {
        switch (current->GetEntry())
        {
            case BG_SA_BOAT_ONE_A:
            case BG_SA_BOAT_ONE_H:
            case BG_SA_BOAT_TWO_A:
            case BG_SA_BOAT_TWO_H:
                return current->IsStaticTransport() && current->IsInWorld() && current->GetMap() == player->GetMap() &&
                       player->GetExactDist2d(current) < 20.0f;
            default:
                return false;
        }
    }

    // Only board from the actual spawn on the stationary ship, never catch up to it remotely.
    if (player->GetPositionX() > PierX && bg->GetStatus() == STATUS_WAIT_JOIN)
    {
        uint32 const slot = player->GetPositionY() < 0.0f ? BG_SA_BOAT_ONE : BG_SA_BOAT_TWO;
        GameObject* boat = bg->GetBGObject(slot);
        StaticTransport* ship = boat ? boat->ToStaticTransport() : nullptr;
        if (ship && !ship->GetPathProgress() && player->GetExactDist2d(ship) < 6.0f &&
            std::abs(player->GetPositionZ() - ship->GetPositionZ()) < 18.0f)
        {
            ship->AddPassenger(player, true);
            return true;
        }
    }
    return false;
}

bool StrandAction::isUseful()
{
    Battleground* bg = bot->GetBattleground();
    return bg && bg->ToBattlegroundSA() && bg->GetBgMap() == bot->GetMap() &&
           (bg->GetStatus() == STATUS_WAIT_JOIN || bg->GetStatus() == STATUS_IN_PROGRESS) && bot->IsAlive() &&
           !bot->IsBeingTeleported() && !botAI->HasGameClientMaster() && !bot->IsNonMeleeSpellCast(false);
}

bool StrandAction::Approach(Position const& destination, float stop)
{
    Unit* mover = bot->GetVehicleBase() ? bot->GetVehicleBase() : bot;
    if (mover->GetExactDist(destination) <= stop)
        return true;

    return MoveTo(bot->GetMapId(), destination.GetPositionX(), destination.GetPositionY(), destination.GetPositionZ(),
                  false, false, false, true, MovementPriority::MOVEMENT_COMBAT) ||
           mover->isMoving();
}

bool StrandAction::Interact(GameObject* object)
{
    if (!Clickable(object) || !bot->InSamePhase(object))
        return false;
    if (object->GetGOInfo()->GetLockId())
    {
        // Locked banners and the relic require OPEN_LOCK. Match the core's rotated model bounds,
        // since the origin of the relic is well above the floor on this map.
        uint32 const entry = object->GetEntry();
        uint32 const id = entry == BG_SA_ObjEntries[BG_SA_TITAN_RELIC] ? OpenRelic : CaptureBanner;
        SpellInfo const* spell = sSpellMgr->GetSpellInfo(id);
        if (!spell)
            return false;
        if (!object->IsAtInteractDistance(bot, spell))
            return Approach(object->GetPosition(), 1.0f);
        uint32 const now = bot->GetBattleground()->GetStartTime();
        if (now < _nextOpen)
            return false;
        _nextOpen = now + IN_MILLISECONDS;
        bot->StopMoving();
        Dismount(bot);
        SpellCastResult const result = bot->CastSpell(object, id, false);
        LOG_DEBUG("playerbots", "Strand {}: {} opens {} spell {} result {}", bot->GetInstanceId(), bot->GetName(),
                  entry, id, uint32(result));
        return result == SPELL_CAST_OK;
    }
    if (!bot->IsWithinDistInMap(object, object->GetInteractionDistance()))
        return Approach(object->GetPosition(), 1.0f);

    bot->StopMoving();
    Dismount(bot);
    WorldPacket use(CMSG_GAMEOBJ_USE);
    use << object->GetGUID();
    LOG_DEBUG("playerbots", "Strand {}: {} uses {}", bot->GetInstanceId(), bot->GetName(), object->GetEntry());
    bot->GetSession()->HandleGameObjectUseOpcode(use);
    return true;
}

bool StrandAction::Board(Creature* vehicle)
{
    if (!Available(vehicle))
        return false;
    if (bot->GetExactDist(vehicle) > INTERACTION_DISTANCE)
        return Approach(vehicle->GetPosition(), 2.0f);
    bot->StopMoving();
    Dismount(bot);
    uint32 const entry = vehicle->GetEntry();
    bool const clicked = vehicle->HandleSpellClick(bot);
    LOG_DEBUG("playerbots", "Strand {}: {} boards {} result {}", bot->GetInstanceId(), bot->GetName(), entry, clicked);
    return clicked;
}

ObjectGuid StrandAction::GetEscort(Player* player)
{
    // Replay samples must not refresh the plan.
    auto const* plan = player->GetMap()->CustomData.Get<StrandPlan>("playerbots.strand");
    if (plan && plan->state.active)
        if (auto const itr = plan->orders.find(player->GetGUID()); itr != plan->orders.end())
            return itr->second.escort;

    return ObjectGuid::Empty;
}

bool StrandAction::Escort(Creature* engine)
{
    if (!engine || !engine->IsAlive() || !engine->GetVehicleKit() || !engine->GetVehicleKit()->GetPassenger(0) ||
        !bot->IsWithinDistInMap(engine, EscortRange) || !bot->IsFriendlyTo(engine))
        return false;

    // Mounted escorts must reach the fight before dismounting to chase a defender.
    if (bot->IsMounted() && !bot->IsInCombat() && !bot->GetVictim() && bot->GetExactDist(engine) > 16.0f &&
        !engine->getAttackers().empty())
        return Approach(engine->GetPosition(), 3.0f);

    // Keep heals and self-defense. Other fighters can switch to a nearby attacker of the demolisher.
    if (Unit* threat = InterceptTarget(bot, engine))
    {
        if (bot->GetVictim() == threat || AI_VALUE(Unit*, "current target") == threat)
            return false;

        Unit* target = IsleSiege::PrepareGroundAttack(bot, threat);
        if (!target)
            return false;

        std::string const name = target->GetName();
        if (!Attack(target))
            return false;

        LOG_DEBUG("playerbots", "Strand {}: {} intercepts {} for a demolisher", bot->GetInstanceId(), bot->GetName(),
                  name);
        return true;
    }

    if (bot->GetVictim() || botAI->GetState() == BOT_STATE_COMBAT || bot->IsInCombat())
        return CanRejoin(bot, engine, bot->GetExactDist(engine)) && Approach(engine->GetPosition(), 4.0f);

    // A moving engine outruns a guard that stops at its last sampled position. Use the same open
    // approach as its driver until the engine stops or the guard reaches the front of the group.
    if (engine->isMoving() && bot->GetExactDist(engine) < 85.0f)
    {
        auto& bg = *bot->GetBattleground()->ToBattlegroundSA();
        uint32 const front = StrandPlan::Get(bg).Front(bot);
        if (front != BG_SA_TITAN_RELIC)
        {
            Position const goal = GatePoint(front, 5.0f);
            float const remaining = engine->GetExactDist(goal);
            float const travel = bot->GetExactDist(goal);
            // A mounted guard can overtake the driver between surveys. Hold the line for
            // the passing engine instead of doubling back to a position it has already left.
            if (remaining > 15.0f && travel + 5.0f <= remaining && bot->GetExactDist(engine) < 18.0f)
            {
                if (bot->isMoving() && bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
                    bot->StopMoving();
                return true;
            }
            if (remaining > 15.0f && travel + 5.0f > remaining)
            {
                if (travel > 55.0f && bot->GetExactDist(engine) > 20.0f && !bot->IsMounted() &&
                    botAI->DoSpecificAction("check mount state", Event(), true))
                    return true;
                return Approach(goal, 3.0f);
            }
        }
    }

    // Stop an old objective route instead of passing the engine while waiting for the next survey.
    if (bot->GetExactDist(engine) <= 8.0f)
    {
        if (bot->isMoving() && bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
            bot->StopMoving();
        return true;
    }

    // A foot soldier cannot close a long gap at the same speed as a demolisher.
    if (!bot->IsMounted() && bot->GetExactDist(engine) > EscortMountRange &&
        botAI->DoSpecificAction("check mount state", Event(), true))
        return true;

    return Approach(engine->GetPosition(), 3.0f);
}

bool StrandAction::Execute(Event /*event*/)
{
    if (!isUseful())
        return false;

    BattlegroundSA& bg = *bot->GetBattleground()->ToBattlegroundSA();
    StrandPlan const& plan = StrandPlan::Get(bg);
    bool const attacking = bot->GetTeamId() == plan.state.attackers;
    if (_lastInstance != bg.GetInstanceID() || !plan.state.active)
    {
        _lastInstance = bg.GetInstanceID();
        _nextCharge = 0;
        _nextOpen = 0;
        _lastPickup.reset();
    }

    if (attacking && bot->GetTransport())
    {
        StaticTransport* ship = bot->GetTransport()->ToStaticTransport();
        if (!ship || !KeepPassage(bot))
            return false;
        if (!plan.state.active || ship->GetPositionX() > BeachX || ship->GetPathProgress() != ship->GetPauseTime())
            return true;

        bool const east = bot->GetPositionY() < 0.0f;
        ship->RemovePassenger(bot, true);
        bot->GetMotionMaster()->Clear();
        LOG_DEBUG("playerbots", "Strand {}: {} leaves ship {} at {:.1f} {:.1f}", bg.GetInstanceID(), bot->GetName(),
                  ship->GetEntry(), bot->GetPositionX(), bot->GetPositionY());
        return Approach(east ? Position{1585.68f, -104.96f, 8.88f} : Position{1597.03f, 36.23f, 7.48f}, 2.0f);
    }

    if (!plan.state.active)
    {
        if (!attacking && !bot->GetVehicle() && !bot->GetTransport() && !bot->IsInCombat() &&
            plan.posts.contains(bot->GetGUID()) && bot->GetPositionX() < 1500.0f)
            return Approach(GatePoint(plan.Post(bot), -8.0f), 8.0f);
        return false;
    }
    if (bot->GetPositionX() > 1700.0f)
        return false;

    uint32 const front = plan.Front(bot);
    GameObject* objective = bg.GetBGObject(front);
    if (!objective)
        return false;

    if (Vehicle* kit = bot->GetVehicle())
    {
        Creature* base = kit->GetBase()->ToCreature();
        if (!base || kit->GetPassenger(0) != bot || !botAI->IsInVehicle(false, true))
            return false;
        if (!attacking && base->GetEntry() == NPC_ANTI_PERSONNAL_CANNON)
            return UseCannon(bot, base, plan, bg);
        if (!attacking || base->GetEntry() != NPC_DEMOLISHER_SA || !botAI->IsInVehicle(true))
            return false;

        if (front == BG_SA_TITAN_RELIC)
        {
            bot->ExitVehicle();
            return true;
        }

        float const distance = base->GetExactDist(objective);
        if (distance < 7.0f && base->m_spells[1] == Ram && Ready(base, sSpellMgr->GetSpellInfo(Ram)))
        {
            base->SetInFront(objective);
            if (base->CastSpell(base, Ram, TRIGGERED_NONE) == SPELL_CAST_OK)
                return true;
        }
        if (distance <= 68.0f)
            Shoot(bot, base, objective, false);
        if (distance > 6.0f)
            Approach(GatePoint(front, 3.0f), 1.0f);
        return true;
    }

    if (auto const itr = plan.orders.find(bot->GetGUID()); itr != plan.orders.end())
    {
        if (itr->second.vehicle && Board(bot->GetMap()->GetCreature(itr->second.vehicle)))
            return true;
        if (itr->second.flag && Interact(bot->GetMap()->GetGameObject(itr->second.flag)))
            return true;
        // Meet a reserved driver at the depot without boarding or counting the order as an occupied escort.
        if (itr->second.rendezvous && !bot->HasAura(ChargeAura) && !bot->IsInCombat() && !bot->GetVictim())
        {
            Creature* engine = bot->GetMap()->GetCreature(itr->second.rendezvous);
            if (engine && engine->IsFriendlyTo(bot) && Available(engine))
                return Approach(engine->GetPosition(), 5.0f);
        }
        if (itr->second.escort)
        {
            Creature* engine = bot->GetMap()->GetCreature(itr->second.escort);
            if (!bot->HasAura(ChargeAura))
                return Escort(engine);
            if (engine && engine->isMoving() && bot->GetExactDist(objective) > 40.0f &&
                engine->GetPositionX() <= bot->GetPositionX() + 8.0f && Escort(engine))
                return true;
        }
    }

    if (attacking && front == BG_SA_TITAN_RELIC &&
        (!bot->IsInCombat() || bot->IsWithinDistInMap(objective, 24.0f) ||
         std::find(plan.runners.begin(), plan.runners.end(), bot->GetGUID()) != plan.runners.end()))
        return Interact(objective);

    if (attacking && front != BG_SA_TITAN_RELIC && bot->HasAura(ChargeAura))
    {
        if (bot->GetExactDist(objective) <= 8.0f)
        {
            Item* charge = bot->GetItemByEntry(ChargeItem);
            if (!charge || bg.GetStartTime() < _nextCharge)
                return false;
            uint32 const spell = charge->GetTemplate()->Spells[0].SpellId;
            if (!spell || bot->CanUseItem(charge) != EQUIP_ERR_OK || bot->GetSpellHistory()->HasCooldown(spell))
                return false;
            bot->StopMoving();
            Dismount(bot);
            bot->SetFacingToObject(objective);
            WorldPacket use(CMSG_USE_ITEM);
            use << charge->GetBagSlot() << charge->GetSlot() << uint8(1) << spell << charge->GetGUID() << uint32(0)
                << uint8(0) << uint32(TARGET_FLAG_NONE);
            _nextCharge = bg.GetStartTime() + 8 * IN_MILLISECONDS;
            LOG_DEBUG("playerbots", "Strand {}: {} places {} near {}", bg.GetInstanceID(), bot->GetName(), spell,
                      objective->GetEntry());
            bot->GetSession()->HandleUseItemOpcode(use);
            return true;
        }
        if (bot->GetExactDist(objective) < 40.0f)
            return Approach(GatePoint(front, 4.0f), 1.0f);
    }

    if (!attacking && !bot->GetVictim() && !bot->IsInCombat())
        if (Creature* engine = NearestEngine(bot, plan, 50.0f))
            if (bot->IsWithinLOSInMap(engine))
            {
                Dismount(bot);
                return Attack(engine);
            }

    if (bot->IsInCombat() || bot->GetVictim() || botAI->GetState() == BOT_STATE_COMBAT)
        return false;

    if (attacking)
    {
        // Nearby piles have overlapping search areas. Clear both radii before retrying a failed pickup.
        bool const carrying = bot->HasAura(ChargeAura);
        if (_lastPickup && (carrying || bot->GetExactDist2d(*_lastPickup) > 2.0f * PickupRange))
            _lastPickup.reset();

        if (!carrying && !_lastPickup && bg.GetStartTime() >= _nextCharge && bot->GetExactDist(objective) > PickupRange)
            if (GameObject* pile = bot->FindNearestGameObject(BG_SA_ObjEntries[BG_SA_BOMB], PickupRange, true);
                Clickable(pile) && std::abs(pile->GetPositionZ() - bot->GetPositionZ()) < 12.0f)
            {
                if (bot->IsWithinDistInMap(pile, pile->GetInteractionDistance()))
                {
                    _lastPickup = pile->GetPosition();
                    _nextCharge = bg.GetStartTime() + 3 * IN_MILLISECONDS;
                }

                return Interact(pile);
            }

        // Fresh infantry must catch the column before it reaches the next gate.
        if (!carrying && !bot->IsMounted() && bot->GetExactDist(objective) > 60.0f &&
            botAI->DoSpecificAction("check mount state", Event(), true))
            return true;
        return Approach(GatePoint(front, 5.0f), 2.0f);
    }

    uint32 const guard = plan.Post(bot);
    Position const post = GatePoint(guard, -8.0f);
    if (bot->GetExactDist(post) < 12.0f)
        return false;
    return Approach(post, 8.0f);
}
