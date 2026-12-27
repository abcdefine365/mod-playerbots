/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "VehicleActions.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <list>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "BattleGroundTactics.h"
#include "BattlegroundIC.h"
#include "Creature.h"
#include "DataMap.h"
#include "GameObject.h"
#include "GameTime.h"
#include "IsleArtillery.h"
#include "IsleGateChoice.h"
#include "Item.h"
#include "ItemVisitors.h"
#include "Map.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "MoveSplineInit.h"
#include "MovementTypedefs.h"
#include "ObjectAccessor.h"
#include "ObjectDefines.h"
#include "Playerbots.h"
#include "PositionValue.h"
#include "PvpTriggers.h"
#include "QuestValues.h"
#include "ServerFacade.h"
#include "SpellHistory.h"
#include "SpellMgr.h"
#include "Transport.h"
#include "Unit.h"
#include "Vehicle.h"

namespace
{
std::string const IsleAssignmentsKey = "playerbots.isle.vehicles";
constexpr float PickupRange = 160.0f;
// The hangar overlooks the workshop but has no short drive or walk down to it.
constexpr float MaxPickupHeightDifference = 40.0f;
constexpr uint32 RefreshInterval = 2 * IN_MILLISECONDS;
constexpr uint32 StalledInterval = 12 * IN_MILLISECONDS;
constexpr uint32 LaunchSpell = 66218;
constexpr uint32 CatapultTrip = 120 * IN_MILLISECONDS;

struct LaunchRoute
{
    Position Start;
    Position Landing;
};

LaunchRoute const& CatapultRoute(TeamId team)
{
    static LaunchRoute const north = {{1109.0f, -764.0f, 46.5f}, {1240.0f, -762.0f, 48.92f}};
    static LaunchRoute const south = {{455.0f, -838.0f, 41.1f}, {333.0f, -823.0f, 48.92f}};
    return team == TEAM_ALLIANCE ? north : south;
}

bool IsKeepOpen(BattlegroundIC* island, TeamId team)
{
    GameObject* portcullis = island->GetBGObject(team == TEAM_ALLIANCE ? BG_IC_GO_HORDE_KEEP_PORTCULLIS
                                                                       : BG_IC_GO_DOODAD_PORTCULLISACTIVE02);
    return portcullis && portcullis->isSpawned() && portcullis->getLootState() == GO_ACTIVATED;
}

constexpr uint32 Seaforium = 46847;
constexpr uint32 HugeSeaforium = 47030;
constexpr uint32 CarrySeaforium = 66271;
constexpr uint32 CarryHugeSeaforium = 68377;
constexpr uint32 RetryBomb = 10 * IN_MILLISECONDS;
constexpr float BombClearance = 15.0f;
constexpr uint32 EscortCount = 3;
constexpr float GateDefenceRange = 70.0f;
constexpr float EscortRange = 200.0f;
constexpr float EscortSupportRange = 85.0f;
constexpr float EscortLeash = 25.0f;
constexpr float InterceptRange = 35.0f;

bool IsSiegeVehicle(Unit* base)
{
    if (!base)
        return false;

    switch (base->GetEntry())
    {
        case NPC_SIEGE_ENGINE_H:
        case NPC_SIEGE_ENGINE_A:
        case NPC_DEMOLISHER:
        case NPC_GLAIVE_THROWER_H:
        case NPC_GLAIVE_THROWER_A:
            return true;
        default:
            return false;
    }
}

struct GateRoute
{
    uint32 Slot;
    Position Park;
};

using GateRoutes = std::array<GateRoute, 3>;
GateRoutes const& EnemyGates(TeamId team)
{
    static GateRoutes const horde = {{{BG_IC_GO_HORDE_GATE_1, {1091.273f, -763.619f, 42.352f}},
                                      {BG_IC_GO_HORDE_GATE_3, {1211.677f, -626.181f, 46.085f}},
                                      {BG_IC_GO_HORDE_GATE_2, {1181.0f, -869.0f, 48.6f}}}};
    static GateRoutes const alliance = {{{BG_IC_GO_ALLIANCE_GATE_3, {478.3f, -830.2f, 40.0f}},
                                         {BG_IC_GO_ALLIANCE_GATE_1, {373.0f, -731.0f, 48.9f}},
                                         {BG_IC_GO_ALLIANCE_GATE_2, {374.0f, -935.0f, 48.9f}}}};
    return team == TEAM_ALLIANCE ? horde : alliance;
}

bool ControlsHangar(BattlegroundIC* island, TeamId team)
{
    return island->GetNodeState(NODE_TYPE_HANGAR) ==
           (team == TEAM_ALLIANCE ? NODE_STATE_CONTROLLED_A : NODE_STATE_CONTROLLED_H);
}

bool CapturingHangar(BattlegroundIC* island, TeamId team)
{
    ICNodePoint const& point = island->GetICNodePoint(NODE_TYPE_HANGAR);
    return point.needChange && point.faction == team;
}

enum class FlightPhase
{
    Approach,
    Board,
    Deck,
    Cannon,
    Jump,
    Falling,
    Gliding,
    EmergencyFall,
    Return,
    Disembark
};

struct GunshipFlight
{
    struct Salvo
    {
        ObjectGuid Gate;
        ObjectGuid Cannon;
        uint32 CheckAt;
        bool Confirmed = false;
    };

    ObjectGuid Gunner;
    ObjectGuid Portal;
    ObjectGuid Ship;
    std::optional<uint32> StagingPad;
    FlightPhase Phase = FlightPhase::Approach;
    uint32 Deadline = 0;
    uint32 Retry = 0;
    uint32 Shots = 0;
    uint32 Misses = 0;
    std::optional<Milliseconds> JumpStart;
    uint32 ReturnAttempts = 0;
    uint32 BoardAttempts = 0;
    uint32 NextAimLog = 0;
    bool SupplyOnLanding = false;
    uint32 LostDeckAt = 0;
    Position Landing;
    std::vector<Salvo> Pending;

    void CheckImpacts(BattlegroundIC* island)
    {
        uint32 const now = island->GetStartTime();
        std::erase_if(Pending,
                      [this, island, now](Salvo const& shot)
                      {
                          if (now < shot.CheckAt)
                              return false;

                          Misses = shot.Confirmed ? 0 : Misses + 1;
                          LOG_DEBUG("playerbots", "Isle {}: gunship impact check gate {} confirmed {} misses {}",
                                    island->GetInstanceID(), shot.Gate.GetEntry(), shot.Confirmed, Misses);
                          return true;
                      });

        if (Misses >= 3)
            Phase = FlightPhase::Return;
    }

    void Finish(uint32 now)
    {
        // A cancelled approach should not lock out another nearby volunteer for half a capture.
        uint32 const delay = Misses >= 3 ? 120 : (Phase == FlightPhase::Approach && !BoardAttempts ? 4 : 30);
        *this = {};
        Retry = now + delay * IN_MILLISECONDS;
    }

    void Select(BattlegroundIC* island, TeamId team, std::vector<Player*>& infantry, bool reserveGunner)
    {
        uint32 const now = island->GetStartTime();
        bool const controlled = ControlsHangar(island, team);
        bool const staging = reserveGunner && !controlled && CapturingHangar(island, team);
        if (Gunner)
        {
            std::erase_if(infantry, [this](Player* member) { return member->GetGUID() == Gunner; });
            if (Phase == FlightPhase::Approach &&
                (now >= Deadline || (!controlled && !(staging && StagingPad)) || IsKeepOpen(island, team)))
            {
                LOG_DEBUG("playerbots", "Isle {}: team {} releases crew {} at {} deadline {} controlled {} staging {}",
                          island->GetInstanceID(), uint32(team), Gunner.GetCounter(), now, Deadline, controlled,
                          staging);
                Finish(now);
            }
            return;
        }

        if (now < Retry || (!controlled && !staging) || IsKeepOpen(island, team))
            return;

        // A whole group can be tied up in combat by the time the portals appear. When a
        // squad is already at the banner, send just one volunteer to a pad away from it.
        // A small group keeps defending until the last 20 seconds as before.
        GameObject* rally = nullptr;
        if (staging && island->GetICNodePoint(NODE_TYPE_HANGAR).timer > 20 * IN_MILLISECONDS)
        {
            rally = island->GetBGObject(BG_IC_GO_HANGAR_BANNER);
            if (!rally || std::ranges::count_if(infantry,
                                                [rally](Player* member)
                                                {
                                                    return !member->IsInCombat() && !member->GetTransport() &&
                                                           member->GetExactDist(rally) < 45.0f;
                                                }) < 6)
                return;
        }

        // Only one gunner may approach a future pad. Keep the jumper with the flag defenders.
        // The portal script uses the original faction to select the ship.
        float nearest = staging ? 145.0f : 95.0f;
        for (uint32 i = 0; i < MAX_HANGAR_TELEPORTERS_SPAWNS; ++i)
        {
            GameObject* portal = controlled ? island->GetBGObject(BG_IC_GO_HANGAR_TELEPORTER_1 + i) : nullptr;
            if (controlled && (!portal || !portal->isSpawned()))
                continue;

            Position const& goal = portal ? portal->GetPosition() : BG_IC_HangarTeleporters[i];
            if (rally && rally->GetExactDist(goal) < 60.0f)
                continue;

            for (Player* member : infantry)
            {
                if (member->GetTeamId() != team || member->IsInCombat() || member->GetTransport() ||
                    member->IsNonMeleeSpellCast(false) ||
                    std::abs(member->GetPositionZ() - goal.GetPositionZ()) > 12.0f)
                    continue;

                float const distance = member->GetExactDist(goal);
                if (distance < nearest)
                {
                    nearest = distance;
                    Gunner = member->GetGUID();
                    if (portal)
                        Portal = portal->GetGUID();
                    else
                        StagingPad = i;
                }
            }
        }

        if (Gunner)
        {
            Deadline = now + 25 * IN_MILLISECONDS;
            if (StagingPad)
            {
                Deadline += island->GetICNodePoint(NODE_TYPE_HANGAR).timer;
                LOG_DEBUG("playerbots", "Isle {}: team {} reserves gunner at hangar pad {} crew {} capture in {} ms",
                          island->GetInstanceID(), uint32(team), *StagingPad, Gunner.GetCounter(),
                          island->GetICNodePoint(NODE_TYPE_HANGAR).timer);
            }
            else
                LOG_DEBUG("playerbots", "Isle {}: team {} selects {} crew {} distance {:.1f}", island->GetInstanceID(),
                          uint32(team), reserveGunner ? "gunner" : "jumper", Gunner.GetCounter(), nearest);
            std::erase_if(infantry, [this](Player* member) { return member->GetGUID() == Gunner; });
        }
    }
};

bool IsAvailable(Creature* vehicle);

constexpr float KeepShotSpeed = 42.0f;

bool IsBrokenCannon(Creature* gun)
{
    return gun->GetEntry() == NPC_BROKEN_KEEP_CANNON && gun->IsAlive() && gun->HasNpcFlag(UNIT_NPC_FLAG_SPELLCLICK) &&
           !gun->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE);
}

std::optional<float> KeepElevation(Creature* gun, Unit* target, SpellInfo const* spell)
{
    Vehicle* kit = gun->GetVehicleKit();
    VehicleEntry const* mount = kit ? kit->GetVehicleInfo() : nullptr;
    if (!mount || !spell || !gun->IsValidAttackTarget(target) ||
        spell->GetEffect(EFFECT_0).Effect != SPELL_EFFECT_TRIGGER_MISSILE)
        return std::nullopt;

    float const distance = gun->GetExactDist2d(target);
    if (distance < spell->GetMinRange())
        return std::nullopt;

    // At maximum range the explosion can still hit a vehicle just beyond the impact point.
    if (distance > spell->GetMaxRange())
    {
        SpellInfo const* missile = sSpellMgr->GetSpellInfo(spell->GetEffect(EFFECT_0).TriggerSpell);
        if (!missile || distance - spell->GetMaxRange() >= missile->GetEffect(EFFECT_0).CalcRadius(gun))
            return std::nullopt;
    }

    IsleArtillery::Limits const limits{mount->m_facingLimitRight, mount->m_facingLimitLeft, mount->m_pitchMin,
                                       mount->m_pitchMax,         spell->GetMaxRange(),     KeepShotSpeed};
    float const yaw = gun->GetAngle(target) - gun->GetHomePosition().GetOrientation();
    return IsleArtillery::Aim(limits, yaw, std::min(distance, limits.Range),
                              target->GetPositionZ() - gun->GetPositionZ(), float(Movement::gravity));
}

struct KeepDefense
{
    ObjectGuid Gunner;
    ObjectGuid Cannon;
    ObjectGuid Target;
    uint32 Deadline = 0;
    uint32 LastTarget = 0;
    uint32 Retry = 0;
    uint32 Shots = 0;
    bool Seated = false;
    bool Repairing = false;
    uint32 BrokenSince = 0;
    float ClosestApproach = 160.0f;

    void Finish(uint32 now)
    {
        *this = {};
        Retry = now + 30 * IN_MILLISECONDS;
    }

    void Update(BattlegroundIC* island, TeamId team, std::vector<Player*>& infantry,
                std::vector<Unit*> const& attackers, Player* defender)
    {
        uint32 const now = island->GetStartTime();
        if (Gunner && !defender)
            Finish(now);

        if (!Gunner && (now < Retry || attackers.empty()))
            return;

        TeamId const enemy = team == TEAM_ALLIANCE ? TEAM_HORDE : TEAM_ALLIANCE;
        bool const homeOpen = IsKeepOpen(island, enemy);
        bool const assault = IsKeepOpen(island, team);
        if (!Gunner && !homeOpen && !assault)
        {
            GameObject* gate = island->GetBGObject(EnemyGates(enemy).front().Slot);
            if (!gate ||
                !std::ranges::any_of(attackers, [gate](Unit* unit) { return unit->GetExactDist2d(gate) < 210.0f; }))
                return;

            // Choose one defender from the courtyard. Keep the rest on their current objectives.
            for (Player* member : infantry)
            {
                if (member->IsInCombat() || member->GetTransport() || member->GetPositionZ() < 47.0f ||
                    (team == TEAM_ALLIANCE ? member->GetPositionX() >= 408.0f : member->GetPositionX() <= 1156.0f) ||
                    member->GetExactDist2d(gate) > 180.0f)
                    continue;

                if (!defender || member->GetExactDist(gate) < defender->GetExactDist(gate))
                    defender = member;
            }

            if (!defender)
                return;

            uint32 const first = team == TEAM_ALLIANCE ? BG_IC_NPC_KEEP_CANNON_1 : BG_IC_NPC_KEEP_CANNON_13;
            uint32 const last = team == TEAM_ALLIANCE ? BG_IC_NPC_KEEP_CANNON_12 : BG_IC_NPC_KEEP_CANNON_25;
            Creature* best = nullptr;
            uint32 bestCoverage = 0;
            float bestDistance = 0.0f;
            for (uint32 i = first; i <= last; ++i)
            {
                Creature* gun = island->GetBGCreature(i);
                if (!gun || !gun->InSamePhase(defender))
                    continue;

                // Broken turrets lose their vehicle kit and faction. Ownership comes from the team's spawn slots.
                if (IsBrokenCannon(gun)
                        ? gun->HasAura(SPELL_REPAIR_TURRET_CHANNEL)
                        : (gun->GetEntry() != NPC_KEEP_CANNON || !IsAvailable(gun) || !gun->IsFriendlyTo(defender)))
                    continue;

                // A turret closest to the door may be out of range of a stationary thrower.
                // Prefer a real firing solution, then coverage of the usual siege position.
                // A broken gun remains a candidate for repair when no usable gun covers it.
                uint32 coverage = 0;
                if (gun->GetEntry() == NPC_KEEP_CANNON)
                    if (SpellInfo const* shot = sSpellMgr->GetSpellInfo(gun->m_spells[0]))
                    {
                        if (std::ranges::any_of(attackers, [gun, shot](Unit* unit)
                                                { return KeepElevation(gun, unit, shot).has_value(); }))
                            coverage = 2;
                        else if (gun->GetExactDist2d(EnemyGates(enemy).front().Park) <= shot->GetMaxRange())
                            coverage = 1;
                    }

                float const distance = gun->GetExactDist2d(gate);
                if (!best || coverage > bestCoverage || (coverage == bestCoverage && distance < bestDistance))
                {
                    best = gun;
                    bestCoverage = coverage;
                    bestDistance = distance;
                }
            }

            if (!best)
                return;

            Gunner = defender->GetGUID();
            Cannon = best->GetGUID();
            Deadline = now + 55 * IN_MILLISECONDS;
            LastTarget = now;
            LOG_DEBUG("playerbots", "Isle {}: {} heads to keep cannon at {:.0f} {:.0f}, coverage {}",
                      island->GetInstanceID(), defender->GetName(), best->GetPositionX(), best->GetPositionY(),
                      bestCoverage);
        }

        if (!Gunner)
            return;

        std::erase_if(infantry, [this](Player* member) { return member->GetGUID() == Gunner; });
        Target.Clear();
        Creature* gun = island->GetBgMap()->GetCreature(Cannon);
        // A distant breach must not interrupt a working home gun or its repair while siege engines
        // are still at the wall. Do not recruit a replacement once the assault has started.
        bool const releaseForAssault =
            assault &&
            (!Shots || !gun ||
             std::ranges::none_of(attackers, [gun](Unit* unit) { return gun->GetExactDist2d(unit) <= 100.0f; }));
        if (homeOpen || releaseForAssault || !gun || (gun->GetEntry() != NPC_KEEP_CANNON && !IsBrokenCannon(gun)) ||
            !gun->IsAlive() || now >= Deadline || gun->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE))
        {
            Deadline = now;
            return;
        }

        if (IsBrokenCannon(gun))
        {
            if (!BrokenSince)
            {
                BrokenSince = now;
                LOG_DEBUG("playerbots", "Isle {}: keep cannon {} broken, defender {}", island->GetInstanceID(),
                          gun->GetGUID().GetCounter(), defender->GetName());
            }
            Seated = false;
            return;
        }

        BrokenSince = 0;
        float bestScore = 0.0f;
        SpellInfo const* shot = sSpellMgr->GetSpellInfo(gun->m_spells[0]);
        for (Unit* target : attackers)
        {
            float const distance = gun->GetExactDist2d(target);
            // A convoy can stop several times to shoot on the way in. Let the gunner wait
            // while it closes, but not indefinitely for a stationary target outside the arc.
            if (Seated && distance + 2.0f < ClosestApproach)
            {
                ClosestApproach = distance;
                LastTarget = now;
            }
            else if (!Seated && distance < 240.0f)
                LastTarget = now;
            if (!KeepElevation(gun, target, shot))
                continue;

            float const score = distance + (target->isMoving() ? 50.0f : 0.0f);
            if (!Target || score < bestScore)
            {
                Target = target->GetGUID();
                LastTarget = now;
                bestScore = score;
            }
        }

        if (now - LastTarget >= 15 * IN_MILLISECONDS)
            Deadline = now;
    }
};

constexpr float CounterFireSpeed = 55.0f;
constexpr float CounterFireRange = 100.0f;

struct TurretShot
{
    Position Aim;
    float Elevation;
};

std::optional<TurretShot> AimAtTurret(Unit* base, Unit* gun)
{
    if (!base->IsCreature() || !base->GetVehicleKit() || base->GetExactDist2d(gun) > CounterFireRange ||
        !base->IsValidAttackTarget(gun) || base->HasUnitState(UNIT_STATE_CANNOT_TURN))
        return std::nullopt;

    VehicleEntry const* mount = base->GetVehicleKit()->GetVehicleInfo();
    SpellInfo const* spell = sSpellMgr->GetSpellInfo(base->ToCreature()->m_spells[0]);
    if (!mount || !spell || spell->GetEffect(EFFECT_0).Effect != SPELL_EFFECT_TRIGGER_MISSILE)
        return std::nullopt;

    SpellInfo const* missile = sSpellMgr->GetSpellInfo(spell->GetEffect(EFFECT_0).TriggerSpell);
    if (!missile || !missile->HasEffect(SPELL_EFFECT_SCHOOL_DAMAGE))
        return std::nullopt;

    // The chassis can turn. Try the parapet and then the base of the turret. At the uphill
    // firing position a few yards can put the upper aim point beyond the maximum pitch.
    IsleArtillery::Limits const limits{
        0.0f, 0.0f, mount->m_pitchMin, mount->m_pitchMax, missile->GetMaxRange(), CounterFireSpeed};
    float const radius = missile->GetEffect(EFFECT_0).CalcRadius(base);
    float const angle = gun->GetAngle(base);
    for (auto const& [forward, up] : {std::pair{0.0f, 0.6f}, std::pair{0.0f, 0.0f}, std::pair{0.7f, 0.3f},
                                      std::pair{0.8f, 0.0f}, std::pair{0.5f, -0.3f}})
    {
        Position aim{gun->GetPositionX() + std::cos(angle) * radius * forward,
                     gun->GetPositionY() + std::sin(angle) * radius * forward, gun->GetPositionZ() + up * radius};
        auto const pitch = IsleArtillery::Aim(limits, 0.0f, base->GetExactDist2d(aim),
                                              aim.GetPositionZ() - base->GetPositionZ(), float(Movement::gravity));
        if (pitch && base->IsWithinLOS(aim.GetPositionX(), aim.GetPositionY(), aim.GetPositionZ()))
            return TurretShot{aim, *pitch};
    }

    return std::nullopt;
}

// Divert at most one ranged driver when a manned turret threatens the convoy. Do not change
// the gate or the driver's movement order. Resume the siege if the turret is not taking damage.
struct CounterFire
{
    ObjectGuid DriverBase;
    ObjectGuid Turret;
    uint32 Health = 0;
    uint32 LastDamage = 0;
    uint32 Retry = 0;

    void Select(std::vector<Unit*> const& convoy, std::vector<Unit*> const& guns, uint32 now)
    {
        DriverBase.Clear();
        if (now < Retry)
            return;

        Unit* best = nullptr;
        float score = 0.0f;
        for (Unit* gun : guns)
        {
            if (!std::ranges::any_of(convoy, [gun](Unit* base) { return base->GetExactDist2d(gun) <= 85.0f; }))
                continue;

            for (Unit* base : convoy)
            {
                if (base->isMoving() ||
                    (base->GetEntry() != NPC_DEMOLISHER && base->GetEntry() != NPC_GLAIVE_THROWER_A &&
                     base->GetEntry() != NPC_GLAIVE_THROWER_H))
                    continue;

                float const distance = base->GetExactDist2d(gun);
                float const cost = distance + (base->GetEntry() == NPC_DEMOLISHER ? 40.0f : 0.0f);
                if ((!best || cost < score) && AimAtTurret(base, gun))
                {
                    score = cost;
                    best = gun;
                    DriverBase = base->GetGUID();
                }
            }
        }

        if (!best)
        {
            Turret.Clear();
            return;
        }

        if (Turret != best->GetGUID() || Health > best->GetHealth())
            LastDamage = now;
        Turret = best->GetGUID();
        Health = best->GetHealth();
        if (now - LastDamage >= 12 * IN_MILLISECONDS)
        {
            DriverBase.Clear();
            Turret.Clear();
            Retry = now + 30 * IN_MILLISECONDS;
        }
    }
};

// A fighter leaving the depot can still have a combat flag after the last opponent dies.
bool CanCloseConvoyGap(Player* guard, Unit* vehicle)
{
    return !guard->GetVictim() && guard->getAttackers().empty() && guard->GetHealthPct() >= 55.0f &&
           !guard->IsNonMeleeSpellCast(false) && guard->GetExactDist(vehicle) <= EscortSupportRange;
}

Unit* ConvoyThreat(Player* guard, Unit* vehicle)
{
    if (!guard->IsWithinDistInMap(vehicle, EscortLeash) || vehicle->getAttackers().empty())
        return nullptr;

    // A summon can keep attacking beside its owner. Prefer a visible player actually hitting
    // this vehicle when the guard can respond in place. Never chase that player off the route.
    if (vehicle->getAttackers().size() > 1)
    {
        Unit* player = nullptr;
        for (Unit* attacker : vehicle->getAttackers())
        {
            if (!attacker || !attacker->IsPlayer() || !attacker->IsAlive() ||
                !vehicle->IsWithinDistInMap(attacker, 40.0f) ||
                (!guard->IsWithinMeleeRange(attacker) &&
                 (guard->GetExactDist(attacker) > 30.0f || !PlayerbotAI::IsRanged(guard, true))) ||
                !guard->IsValidAttackTarget(attacker) || !guard->CanSeeOrDetect(attacker) ||
                !guard->IsWithinLOSInMap(attacker))
                continue;

            if (guard->GetVictim() == attacker)
                return attacker;
            if (!player || guard->GetExactDist(attacker) < guard->GetExactDist(player))
                player = attacker;
        }
        if (player)
            return player;
    }

    Unit* threat = IsleSiege::EscortThreat(guard, vehicle);
    if (!threat || vehicle->IsWithinDistInMap(threat, EscortLeash))
        return threat;

    // Return fire from beside the vehicle. A distant caster must not pull melee guards away.
    if (guard->IsWithinDistInMap(vehicle, 15.0f) && guard->IsWithinDistInMap(threat, 30.0f) &&
        PlayerbotAI::IsRanged(guard, true))
        return threat;

    return nullptr;
}

// Cache one survey per attacking team and instance. All retained references are GUIDs.
class IsleSiegePlan final : public DataMap::Base
{
public:
    static std::string const& Key(TeamId team)
    {
        static std::string const keys[] = {"playerbots.isle.siege.alliance", "playerbots.isle.siege.horde"};
        return keys[team == TEAM_ALLIANCE ? 0 : 1];
    }

    static IsleSiegePlan& Get(BattlegroundIC* island, TeamId team)
    {
        auto* plan = island->GetBgMap()->CustomData.GetDefault<IsleSiegePlan>(Key(team));
        if (island->GetStartTime() >= plan->_next)
            plan->Refresh(island, team);

        return *plan;
    }

    GameObject* Target(BattlegroundIC* island) const
    {
        if (!_route)
            return nullptr;

        GameObject* gate = island->GetBGObject(_route->Slot);
        return gate && gate->GetDestructibleState() != GO_DESTRUCTIBLE_DESTROYED ? gate : nullptr;
    }

    Position const& Park() const { return _route->Park; }

    static bool InEnemyCourtyard(Player* player, GameObject* front, GameObject* north, GameObject* south)
    {
        return front && north && south && player->GetPositionY() <= north->GetPositionY() &&
               player->GetPositionY() >= south->GetPositionY() &&
               (player->GetBgTeamId() == TEAM_ALLIANCE ? player->GetPositionX() >= front->GetPositionX()
                                                       : player->GetPositionX() <= front->GetPositionX());
    }

    GameObject* InsideGate(BattlegroundIC* island, Player* player) const
    {
        // A second pickup outlives the landing reservation. A resurrected carrier can also be outside.
        // Determine the side of the walls from the courtyard bounded by the three enemy gates.
        TeamId const team = player->GetBgTeamId();
        auto const& routes = EnemyGates(team);
        GameObject* front = island->GetBGObject(routes[0].Slot);
        GameObject* north = island->GetBGObject(routes[1].Slot);
        GameObject* south = island->GetBGObject(routes[2].Slot);
        if (!InEnemyCourtyard(player, front, north, south))
            return nullptr;

        GameObject* best = nullptr;
        for (GameObject* gate : {front, north, south})
        {
            if (gate->isSpawned() && gate->GetDestructibleState() != GO_DESTRUCTIBLE_DESTROYED &&
                (!best || player->GetExactDist(gate) < player->GetExactDist(best)))
                best = gate;
        }
        return best;
    }

    GunshipFlight& Flight(ObjectGuid guid) { return guid == _drop.Gunner ? _drop : _flight; }
    GunshipFlight& Drop() { return _drop; }
    KeepDefense& Defense() { return _defense; }
    CounterFire const& Battery() const { return _battery; }

    ObjectGuid Escort(ObjectGuid guid) const
    {
        auto const it = _escorts.find(guid);
        return it == _escorts.end() ? ObjectGuid::Empty : it->second;
    }

    Position const& MeetingPoint() const { return _meetingPoint; }

    bool MeetsConvoy(ObjectGuid guid) const { return std::ranges::find(_advance, guid) != _advance.end(); }

    GameObject* Depot(BattlegroundIC* island, Player* member) const
    {
        auto const it = _rally.find(member->GetGUID());
        if (it == _rally.end())
            return nullptr;
        auto const& node = island->GetICNodePoint(it->second);
        if (node.faction != member->GetBgTeamId() ||
            (!node.needChange && island->GetStartTime() >= _departure[it->second]))
            return nullptr;

        return island->GetBGObject(it->second == NODE_TYPE_DOCKS ? BG_IC_GO_DOCKS_BANNER : BG_IC_GO_WORKSHOP_BANNER);
    }

    ObjectGuid Intercept(ObjectGuid guid) const
    {
        auto const it = _intercepts.find(guid);
        return it == _intercepts.end() ? ObjectGuid::Empty : it->second;
    }

    ObjectGuid Supply(ObjectGuid guid) const
    {
        if (auto landing = _landings.find(guid); landing != _landings.end())
            return landing->second.first;

        auto const it = _supplies.find(guid);
        return it == _supplies.end() ? ObjectGuid::Empty : it->second;
    }

    void PrepareLanding(BattlegroundIC* island, Player* driver, Position const& landing)
    {
        uint32 const first = driver->GetBgTeamId() == TEAM_ALLIANCE ? BG_IC_GO_HUGE_SEAFORIUM_BOMBS_H_1
                                                                    : BG_IC_GO_HUGE_SEAFORIUM_BOMBS_A_1;
        GameObject* best = nullptr;
        for (uint32 i = first; i < first + 4; ++i)
        {
            GameObject* pile = island->GetBGObject(i);
            if (pile && pile->isSpawned() && pile->getLootState() == GO_READY &&
                (!best || pile->GetExactDist(landing) < best->GetExactDist(landing)))
                best = pile;
        }

        if (best)
            _landings[driver->GetGUID()] = {best->GetGUID(), island->GetStartTime() + 60 * IN_MILLISECONDS};
    }

    bool WaitForPickup(ObjectGuid guid, uint32 now) const
    {
        auto const it = _retry.find(guid);
        return it != _retry.end() && now < it->second;
    }

    void DelayPickup(ObjectGuid guid, uint32 now) { _retry[guid] = now + RetryBomb; }

    struct Withdrawal
    {
        Position origin;
        Position cover;
        Position destination;
    };

    void Evacuate(Player* player, Position const& destination, uint32 now)
    {
        ObjectGuid const guid = player->GetGUID();
        _landings.erase(guid);
        DelayPickup(guid, now);
        Position const origin = player->GetPosition();
        Position cover = origin;
        // If a fight starts during placement, take a short step away from the gate instead
        // of trying to run all the way to the supply pile through the fight.
        player->MovePositionToFirstCollision(cover, std::min(18.0f, origin.GetExactDist2d(destination)),
                                             origin.GetAngle(&destination) - player->GetOrientation());
        _retreat[guid] = {origin, cover, destination};
    }

    Withdrawal const* Retreat(ObjectGuid guid) const
    {
        auto const it = _retreat.find(guid);
        return it == _retreat.end() ? nullptr : &it->second;
    }

private:
    void Refresh(BattlegroundIC* island, TeamId team)
    {
        uint32 const now = island->GetStartTime();
        _next = now + RefreshInterval;
        auto const previousEscorts = std::move(_escorts);
        _escorts.clear();
        _rally.clear();
        _advance.clear();
        _intercepts.clear();
        _supplies.clear();
        std::erase_if(_retry, [now](auto const& entry) { return entry.second <= now; });
        std::erase_if(_landings, [now](auto const& entry) { return entry.second.second <= now; });
        std::erase_if(_retreat, [this](auto const& entry) { return !_retry.contains(entry.first); });

        auto const& routes = EnemyGates(team);
        IsleGateChoice::Gates survey{};
        std::array<GameObject*, 3> gates{};
        for (size_t i = 0; i < gates.size(); ++i)
        {
            GameObject* gate = island->GetBGObject(routes[i].Slot);
            if (!gate || !gate->isSpawned() || !gate->GetGOValue()->Building.MaxHealth ||
                gate->GetDestructibleState() == GO_DESTRUCTIBLE_DESTROYED)
                continue;

            gates[i] = gate;
            auto const& building = gate->GetGOValue()->Building;
            survey[i].Health = 100.0f * building.Health / building.MaxHealth;
            survey[i].Available = building.Health > 0;
        }

        std::vector<Player*> infantry;
        std::vector<Unit*> convoy;
        size_t carriers = 0;
        bool gunnerPresent = false;
        bool jumperPresent = false;
        std::vector<Unit*> attackers;
        std::vector<Unit*> guns;
        Player* defender = nullptr;
        for (auto const& ref : island->GetBgMap()->GetPlayers())
        {
            Player* member = ref.GetSource();
            if (member && (member->GetGUID() == _flight.Gunner || member->GetGUID() == _drop.Gunner) &&
                member->IsAlive() && member->GetBgTeamId() == team)
            {
                PlayerbotAI* ai = GET_PLAYERBOT_AI(member);
                if (member->GetGUID() == _flight.Gunner)
                    gunnerPresent = ai && (!ai->HasGameClientMaster() || _flight.JumpStart);
                else
                    jumperPresent = ai && (!ai->HasGameClientMaster() || _drop.JumpStart);
            }
            if (!member || !member->IsInWorld() || member->IsBeingTeleported())
                continue;

            if (!member->IsAlive())
            {
                _landings.erase(member->GetGUID());
                _retreat.erase(member->GetGUID());
                continue;
            }

            if (member->GetBgTeamId() != team)
            {
                Unit* vehicle = member->GetVehicleBase();
                if (IsSiegeVehicle(vehicle) && member->GetVehicle() && member->GetVehicle()->GetPassenger(0) == member)
                    attackers.push_back(vehicle);
                else if (vehicle && vehicle->GetEntry() == NPC_KEEP_CANNON && member->GetVehicle() &&
                         member->GetVehicle()->GetPassenger(0) == member)
                    guns.push_back(vehicle);
                for (size_t i = 0; i < gates.size(); ++i)
                    if (gates[i] && member->IsWithinDistInMap(gates[i], GateDefenceRange))
                        ++survey[i].Defenders;
                continue;
            }

            if (member->GetGUID() == _defense.Gunner)
            {
                PlayerbotAI* ai = GET_PLAYERBOT_AI(member);
                if (ai && !ai->HasGameClientMaster())
                    defender = member;
            }

            Unit* base = member->GetVehicleBase();
            if (IsSiegeVehicle(base))
            {
                if (member->GetVehicle() && member->GetVehicle()->GetPassenger(0) == member)
                    convoy.push_back(base);
                continue;
            }

            PlayerbotAI* ai = GET_PLAYERBOT_AI(member);
            if (member->HasAura(CarrySeaforium) || member->HasAura(CarryHugeSeaforium))
                ++carriers;
            else if (!base && ai && !ai->HasGameClientMaster() && !PlayerbotAI::IsHeal(member) &&
                     !_landings.contains(member->GetGUID()) && !EnterVehicleAction::GetIsleAssignment(member) &&
                     !_retreat.contains(member->GetGUID()))
                infantry.push_back(member);
        }

        if (_flight.Gunner && !gunnerPresent)
            _flight.Finish(now);
        if (_drop.Gunner && !jumperPresent)
            _drop.Finish(now);
        if (_drop.Gunner)
            std::erase_if(infantry, [this](Player* member) { return member->GetGUID() == _drop.Gunner; });
        _flight.Select(island, team, infantry, true);
        _drop.Select(island, team, infantry, false);
        _defense.Update(island, team, infantry, attackers, defender);
        if (convoy.empty() && !carriers)
            _choice = {};

        for (Unit* vehicle : convoy)
            for (size_t i = 0; i < gates.size(); ++i)
                if (gates[i] && vehicle->IsWithinDistInMap(gates[i], 100.0f))
                    survey[i].InRange = true;

        auto const selected = _choice.Select(survey, now);
        if (selected && survey[*selected].Health > 20.0f && !IsKeepOpen(island, team))
            _battery.Select(convoy, guns, now);
        else
            _battery = {};
        if (!selected)
        {
            _route.reset();
            return;
        }

        if (!_route || _route->Slot != routes[*selected].Slot)
        {
            _route = routes[*selected];
            Position& park = _route->Park;
            float const z = island->GetBgMap()->GetHeight(park.GetPositionX(), park.GetPositionY(), 60.0f);
            if (z > INVALID_HEIGHT)
                park.m_positionZ = z;
        }

        AssignBombs(island, team, infantry, carriers);
        // A landed saboteur can be close to a ram through a closed wall. Keep them available
        // for the next inside pickup, but never direct them back through the gate to escort it.
        std::erase_if(infantry,
                      [&gates](Player* foot) { return InEnemyCourtyard(foot, gates[0], gates[1], gates[2]); });
        AssignEscorts(infantry, convoy, previousEscorts);
        StageConvoy(island, team, infantry, convoy);
        if (!attackers.empty() && !IsKeepOpen(island, team) &&
            !IsKeepOpen(island, team == TEAM_ALLIANCE ? TEAM_HORDE : TEAM_ALLIANCE))
            AssignInterceptors(infantry, attackers);
    }

    // Use the existing team survey. Engage the occupied vehicle itself, never its passenger.
    // Count ongoing fights toward the limit so a passing convoy cannot pull the whole team.
    void AssignInterceptors(std::vector<Player*> const& infantry, std::vector<Unit*> const& attackers)
    {
        constexpr size_t limit = 2;
        struct Candidate
        {
            float cost;
            ObjectGuid player;
            ObjectGuid vehicle;
        };
        std::vector<Candidate> candidates;
        for (Player* foot : infantry)
        {
            ObjectGuid const guid = foot->GetGUID();
            if (_escorts.contains(guid) || _rally.contains(guid) || MeetsConvoy(guid) || _supplies.contains(guid) ||
                foot->GetTransport() || PlayerHasFlag::IsCapturingFlag(foot))
                continue;

            Unit* victim = foot->GetVictim();
            if (victim || foot->IsInCombat())
            {
                if (victim && std::ranges::find(attackers, victim) != attackers.end())
                {
                    _intercepts.emplace(guid, victim->GetGUID());
                    if (_intercepts.size() == limit)
                        return;
                }
                continue;
            }

            if (foot->IsNonMeleeSpellCast(false))
                continue;
            for (Unit* vehicle : attackers)
            {
                float const distance = foot->GetExactDist(vehicle);
                if (distance > InterceptRange || std::abs(foot->GetPositionZ() - vehicle->GetPositionZ()) > 12.0f ||
                    !foot->IsValidAttackTarget(vehicle) || !foot->CanSeeOrDetect(vehicle) ||
                    !foot->IsWithinLOSInMap(vehicle))
                    continue;

                bool const glaive =
                    vehicle->GetEntry() == NPC_GLAIVE_THROWER_A || vehicle->GetEntry() == NPC_GLAIVE_THROWER_H;
                candidates.push_back({distance - (glaive ? 12.0f : 0.0f), guid, vehicle->GetGUID()});
            }
        }
        std::ranges::sort(candidates, {}, &Candidate::cost);
        for (Candidate const& candidate : candidates)
        {
            _intercepts.emplace(candidate.player, candidate.vehicle);
            if (_intercepts.size() == limit)
                break;
        }
    }

    void AssignBombs(BattlegroundIC* island, TeamId team, std::vector<Player*> const& infantry, size_t carriers)
    {
        constexpr size_t maxCarriers = 2;
        uint32 const keepPile =
            team == TEAM_ALLIANCE ? BG_IC_GO_HUGE_SEAFORIUM_BOMBS_H_1 : BG_IC_GO_HUGE_SEAFORIUM_BOMBS_A_1;
        bool const workshop = island->GetNodeState(NODE_TYPE_WORKSHOP) ==
                              (team == TEAM_ALLIANCE ? NODE_STATE_CONTROLLED_A : NODE_STATE_CONTROLLED_H);
        for (uint32 i = 0; i < (workshop ? 6u : 4u) && carriers + _supplies.size() < maxCarriers; ++i)
        {
            uint32 const slot = i < 4 ? keepPile + i : BG_IC_GO_SEAFORIUM_BOMBS_1 + i - 4;
            GameObject* pile = island->GetBGObject(slot);
            if (!pile || !pile->isSpawned() || pile->getLootState() != GO_READY)
                continue;

            float nearest = 45.0f;
            Player* best = nullptr;
            for (Player* member : infantry)
            {
                if (member->IsInCombat() || _retry.contains(member->GetGUID()) || _supplies.contains(member->GetGUID()))
                    continue;

                float const distance = member->GetExactDist(pile);
                if (distance < nearest)
                {
                    best = member;
                    nearest = distance;
                }
            }

            if (best)
                _supplies.emplace(best->GetGUID(), pile->GetGUID());
        }
    }

    // Drivers depart as soon as vehicles spawn. Bring a small reserve while the banner is still contested.
    void StageConvoy(BattlegroundIC* island, TeamId team, std::vector<Player*> const& infantry,
                     std::vector<Unit*> const& convoy)
    {
        // Use the bend in the docks road until the glaives pass it. The firing position is too late
        // to meet attacks on the road. Other vehicles keep the normal gate approach.
        bool docksWave = std::ranges::any_of(
            convoy,
            [](Unit* base)
            {
                return (base->GetEntry() == NPC_GLAIVE_THROWER_A || base->GetEntry() == NPC_GLAIVE_THROWER_H) &&
                       base->GetPositionY() > -550.0f;
            });
        // Cover the first exposed stretch of the workshop road before the vehicles reach the keep.
        // Use the existing gate approach for side gates and for vehicles already past the bend.
        bool const front = _route->Slot == EnemyGates(team)[0].Slot;
        bool workshopWave = std::ranges::any_of(convoy,
                                                [this](Unit* base)
                                                {
                                                    return (base->GetEntry() == NPC_DEMOLISHER ||
                                                            base->GetEntry() == NPC_SIEGE_ENGINE_A ||
                                                            base->GetEntry() == NPC_SIEGE_ENGINE_H) &&
                                                           base->GetExactDist(Park()) > 155.0f;
                                                });
        bool arriving =
            std::ranges::any_of(convoy, [this](Unit* base) { return base->GetExactDist(Park()) > EscortSupportRange; });
        auto available = [this](Player* foot)
        {
            ObjectGuid const guid = foot->GetGUID();
            return !foot->IsInCombat() && !foot->GetVictim() && !foot->GetTransport() &&
                   !foot->IsNonMeleeSpellCast(false) && !_escorts.contains(guid) && !_supplies.contains(guid) &&
                   !_rally.contains(guid) && guid != _defense.Gunner && guid != _flight.Gunner &&
                   guid != _drop.Gunner && !IsleKeepAssaultAction::IsHomeGuard(foot) &&
                   !PlayerHasFlag::IsCapturingFlag(foot);
        };
        for (auto node : {NODE_TYPE_WORKSHOP, NODE_TYPE_DOCKS})
        {
            ICNodePoint const& point = island->GetICNodePoint(node);
            uint32 const now = island->GetStartTime();
            if (point.faction != team)
            {
                _departure[node] = 0;
                continue;
            }
            // Keep a short boarding window after capture. Drivers and moving escorts take priority.
            if (point.needChange)
            {
                if (point.timer > 40 * IN_MILLISECONDS)
                    continue;
                _departure[node] = now + point.timer + 8 * IN_MILLISECONDS;
            }
            else if (now >= _departure[node])
                continue;
            bool const docks = node == NODE_TYPE_DOCKS;
            GameObject* banner = island->GetBGObject(docks ? BG_IC_GO_DOCKS_BANNER : BG_IC_GO_WORKSHOP_BANNER);
            if (!banner)
                continue;

            arriving = true;
            docksWave |= docks;
            workshopWave |= !docks;
            std::vector<std::pair<float, ObjectGuid>> ready;
            for (Player* foot : infantry)
            {
                ObjectGuid const guid = foot->GetGUID();
                if (!available(foot))
                    continue;
                float const distance = foot->GetExactDist(banner);
                if (distance > 150.0f && foot->GetExactDist(Park()) < distance)
                    continue;
                // A mounted reserve can reach the depot while the capture timer runs.
                if (distance < (point.needChange ? 500.0f : 100.0f))
                    ready.emplace_back(distance, guid);
            }
            std::sort(ready.begin(), ready.end());
            // Include prospective drivers. Their regular boarding orders always take precedence.
            size_t const limit = std::min<size_t>(ready.size(), docks ? 6 : 7);
            for (size_t i = 0; i < limit; ++i)
                _rally.emplace(ready[i].second, node);
        }
        // Replenish the escort at the firing line even after the last engine has arrived.
        // Send only free infantry, leaving drivers, healers and assigned defenders in place.
        bool const exposed = std::ranges::any_of(convoy, [](Unit* base) { return !base->getAttackers().empty(); });
        if (!arriving && !exposed)
            return;

        _meetingPoint = Park();
        if (front && workshopWave && !docksWave)
        {
            float const x = team == TEAM_ALLIANCE ? 930.0f : 620.0f;
            float const z = island->GetBgMap()->GetHeight(x, -805.0f, 60.0f);
            if (z > INVALID_HEIGHT)
                _meetingPoint = Position{x, -805.0f, z};
        }
        else if (docksWave)
            _meetingPoint = team == TEAM_ALLIANCE ? Position{984.0f, -544.0f, 24.0f} : Position{530.0f, -535.0f, 26.0f};

        std::vector<std::pair<float, ObjectGuid>> ahead;
        for (Player* foot : infantry)
        {
            float const distance = foot->GetExactDist(_meetingPoint);
            if (distance < 540.0f && available(foot))
                ahead.emplace_back(distance, foot->GetGUID());
        }
        std::sort(ahead.begin(), ahead.end());
        for (size_t i = 0; i < std::min<size_t>(exposed ? 4 : 3, ahead.size()); ++i)
            _advance.push_back(ahead[i].second);
    }

    void AssignEscorts(std::vector<Player*> const& infantry, std::vector<Unit*> const& convoy,
                       std::map<ObjectGuid, ObjectGuid> const& previous)
    {
        if (convoy.empty())
            return;

        struct Candidate
        {
            float cost;
            ObjectGuid player;
            ObjectGuid vehicle;
            bool threatened;
            bool nearby;
        };
        std::vector<Candidate> candidates;
        for (Player* foot : infantry)
        {
            if (IsleKeepAssaultAction::IsHomeGuard(foot) || foot->GetGUID() == _defense.Gunner ||
                foot->GetGUID() == _flight.Gunner || foot->GetGUID() == _drop.Gunner)
                continue;
            if (_supplies.contains(foot->GetGUID()) || foot->GetTransport() || PlayerHasFlag::IsCapturingFlag(foot))
                continue;

            auto const last = previous.find(foot->GetGUID());
            for (Unit* base : convoy)
            {
                float const range = foot->GetExactDist(base);
                if (range > EscortRange ||
                    (range > EscortSupportRange && (foot->GetVictim() || foot->IsNonMeleeSpellCast(false) ||
                                                    std::abs(foot->GetPositionZ() - base->GetPositionZ()) > 35.0f)))
                    continue;

                // Idle escorts can follow. An occupied fighter must be able to counterattack now.
                bool const threat = ConvoyThreat(foot, base) != nullptr;
                if (!threat && foot->IsInCombat() && range > EscortLeash && !CanCloseConvoyGap(foot, base))
                    continue;

                bool const glaive =
                    base->GetEntry() == NPC_GLAIVE_THROWER_A || base->GetEntry() == NPC_GLAIVE_THROWER_H;
                bool const continuing = last != previous.end() && last->second == base->GetGUID();
                float const cost = range - (glaive ? 15.0f : 0.0f) - (threat ? 45.0f : 0.0f) -
                                   (continuing ? 25.0f : 0.0f) - (range <= 15.0f ? 30.0f : 0.0f);
                candidates.push_back({cost, foot->GetGUID(), base->GetGUID(), !base->getAttackers().empty(),
                                      range <= EscortSupportRange});
            }
        }

        std::ranges::sort(candidates, {}, &Candidate::cost);
        // Give each occupied engine a chance to leave with a guard. Keep extra support local.
        size_t const limit = std::clamp<size_t>(convoy.size(), EscortCount, 5);
        std::vector<ObjectGuid> covered;
        // Cover nearby drivers before calling a guard away to a remote battle.
        for (bool local : {true, false})
            for (bool urgent : {true, false})
            {
                for (Candidate const& candidate : candidates)
                {
                    if (candidate.nearby != local || candidate.threatened != urgent ||
                        std::ranges::find(covered, candidate.vehicle) != covered.end() ||
                        !_escorts.emplace(candidate.player, candidate.vehicle).second)
                        continue;

                    covered.push_back(candidate.vehicle);
                    if (_escorts.size() == limit)
                        return;
                }
            }

        for (Candidate const& candidate : candidates)
        {
            if (candidate.nearby)
                _escorts.emplace(candidate.player, candidate.vehicle);
            if (_escorts.size() == limit)
                break;
        }
    }

    IsleGateChoice _choice;
    GunshipFlight _flight;
    GunshipFlight _drop;
    KeepDefense _defense;
    CounterFire _battery;
    std::optional<GateRoute> _route;
    uint32 _next = 0;
    std::map<ObjectGuid, ObjectGuid> _escorts;
    std::map<ObjectGuid, uint8> _rally;
    Position _meetingPoint;
    std::vector<ObjectGuid> _advance;
    std::array<uint32, MAX_NODE_TYPES> _departure{};
    std::map<ObjectGuid, ObjectGuid> _intercepts;
    std::map<ObjectGuid, ObjectGuid> _supplies;
    std::map<ObjectGuid, std::pair<ObjectGuid, uint32>> _landings;
    std::map<ObjectGuid, uint32> _retry;
    std::map<ObjectGuid, Withdrawal> _retreat;
};

bool CanDrive(Player* player)
{
    if (!player || !player->IsInWorld() || !player->IsAlive() || player->IsBeingTeleported() || player->GetVehicle() ||
        player->IsInCombat() || player->IsNonMeleeSpellCast(false) || player->HasAura(CarrySeaforium) ||
        player->HasAura(CarryHugeSeaforium))
        return false;

    PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
    return ai && !ai->HasGameClientMaster();
}

bool IsAvailable(Creature* vehicle)
{
    if (!vehicle || !vehicle->IsAlive() || vehicle->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE))
        return false;

    Vehicle* kit = vehicle->GetVehicleKit();
    return kit && kit->HasEmptySeat(0) && kit->GetAvailableSeatCount() && kit->IsControllableVehicle() &&
           !kit->IsVehicleInUse();
}

// Each map owns its assignments. Only the first bot per interval searches the two depots.
class IsleVehicleAssignments final : public DataMap::Base
{
    struct Assignment
    {
        ObjectGuid vehicle;
        float distance;
        uint32 progress;
    };

    using Drivers = std::map<ObjectGuid, Assignment>;
    using Candidates = std::map<ObjectGuid, Player*>;

public:
    ObjectGuid Find(ObjectGuid driver) const
    {
        auto it = _drivers.find(driver);
        return it != _drivers.end() ? it->second.vehicle : ObjectGuid::Empty;
    }

    void Release(ObjectGuid driver, uint32 now)
    {
        _drivers.erase(driver);
        _retryAfter[driver] = now + StalledInterval;
    }

    void ReserveCatapult(Player* driver, uint32 now)
    {
        _nextCatapult[driver->GetBgTeamId()] = now + CatapultTrip;
        _tripEnds[driver->GetGUID()] = now + CatapultTrip;
    }

    bool TripExpired(ObjectGuid driver, uint32 now) const
    {
        auto const it = _tripEnds.find(driver);
        return it != _tripEnds.end() && now >= it->second;
    }

    void Refresh(BattlegroundIC* island)
    {
        uint32 const now = island->GetStartTime();
        if (now < _nextUpdate)
            return;

        _nextUpdate = now + RefreshInterval;
        std::erase_if(_retryAfter, [now](auto const& entry) { return entry.second <= now; });
        Drivers previous;
        previous.swap(_drivers);

        for (auto node : {NODE_TYPE_WORKSHOP, NODE_TYPE_DOCKS})
        {
            uint32 const state = island->GetNodeState(node);
            if (state != NODE_STATE_CONTROLLED_A && state != NODE_STATE_CONTROLLED_H)
                continue;

            TeamId const team = state == NODE_STATE_CONTROLLED_A ? TEAM_ALLIANCE : TEAM_HORDE;
            if (IsKeepOpen(island, team))
                continue;

            bool const workshop = node == NODE_TYPE_WORKSHOP;
            GameObject* banner = island->GetBGObject(workshop ? BG_IC_GO_WORKSHOP_BANNER : BG_IC_GO_DOCKS_BANNER);
            if (!banner)
                continue;

            static std::vector<uint32> const engines = {NPC_DEMOLISHER, NPC_SIEGE_ENGINE_A, NPC_SIEGE_ENGINE_H};
            static std::vector<uint32> const docks = {NPC_GLAIVE_THROWER_A, NPC_GLAIVE_THROWER_H, NPC_CATAPULT};
            std::list<Creature*> vehicles;
            banner->GetCreatureListWithEntryInGrid(vehicles, workshop ? engines : docks, 100.0f);
            vehicles.remove_if([](Creature* vehicle) { return !IsAvailable(vehicle); });
            if (!workshop)
            {
                // Reserve the glaives first. Send just one driver per launch wave.
                vehicles.sort(
                    [](Creature* left, Creature* right)
                    {
                        if ((left->GetEntry() == NPC_CATAPULT) != (right->GetEntry() == NPC_CATAPULT))
                            return right->GetEntry() == NPC_CATAPULT;
                        return left->GetGUID() < right->GetGUID();
                    });
                bool reserved = now < _nextCatapult[team];
                vehicles.remove_if(
                    [&reserved](Creature* vehicle)
                    {
                        if (vehicle->GetEntry() != NPC_CATAPULT)
                            return false;
                        if (reserved || !vehicle->HasSpell(LaunchSpell))
                            return true;
                        reserved = true;
                        return false;
                    });
            }
            if (vehicles.empty())
                continue;

            Candidates candidates;
            for (auto const& ref : island->GetBgMap()->GetPlayers())
            {
                Player* player = ref.GetSource();
                if (player && player->GetBgTeamId() == team &&
                    banner->IsWithinDistInMap(player, PickupRange + 100.0f) && !_drivers.contains(player->GetGUID()) &&
                    !_retryAfter.contains(player->GetGUID()) && CanDrive(player))
                    candidates.emplace(player->GetGUID(), player);
            }

            RetainDrivers(previous, candidates, vehicles, now);
            AssignDrivers(candidates, vehicles, now);
        }
    }

private:
    // Reserve progressing approaches first so a closer passer-by cannot steal a vehicle mid-route.
    void RetainDrivers(Drivers const& previous, Candidates& candidates, std::list<Creature*>& vehicles, uint32 now)
    {
        for (auto const& [guid, assignment] : previous)
        {
            auto driver = candidates.find(guid);
            if (driver == candidates.end())
                continue;

            auto vehicle = std::ranges::find(vehicles, assignment.vehicle, [](Creature* v) { return v->GetGUID(); });
            if (vehicle == vehicles.end() || !CanReachDepot(driver->second, *vehicle))
                continue;

            float const distance = driver->second->GetExactDist(*vehicle);
            if (distance + 2.0f < assignment.distance)
                _drivers[guid] = {assignment.vehicle, distance, now};
            else if (now - assignment.progress < StalledInterval)
                _drivers[guid] = assignment;
            else
                _retryAfter[guid] = now + StalledInterval;

            if (_drivers.contains(guid))
                vehicles.erase(vehicle);
            candidates.erase(driver);
        }
    }

    static bool CanReachDepot(Player* driver, Creature* vehicle)
    {
        return std::abs(driver->GetPositionZ() - vehicle->GetPositionZ()) <= MaxPickupHeightDifference &&
               vehicle->InSamePhase(driver) && vehicle->IsFriendlyTo(driver);
    }

    void AssignDrivers(Candidates& candidates, std::list<Creature*> const& vehicles, uint32 now)
    {
        for (Creature* vehicle : vehicles)
        {
            auto best = candidates.end();
            float bestScore = 0.0f;
            for (auto it = candidates.begin(); it != candidates.end(); ++it)
            {
                Player* driver = it->second;
                float const distance = driver->GetExactDist(vehicle);
                if (distance > PickupRange || !CanReachDepot(driver, vehicle))
                    continue;

                float const score = distance + (PlayerbotAI::IsHeal(driver) ? 40.0f : 0.0f);
                if (best == candidates.end() || score < bestScore)
                {
                    best = it;
                    bestScore = score;
                }
            }

            if (best == candidates.end())
                continue;

            _drivers[best->first] = {vehicle->GetGUID(), best->second->GetExactDist(vehicle), now};
            candidates.erase(best);
        }
    }

    uint32 _nextUpdate = 0;
    Drivers _drivers;
    std::map<ObjectGuid, uint32> _retryAfter;
    std::map<TeamId, uint32> _nextCatapult;
    std::map<ObjectGuid, uint32> _tripEnds;
};
}  // namespace

// The vehicle's attacker list can retain enemies well behind a moving convoy. Use the same
// checks when spending a combatant's escort slot and when acting on the order.
Unit* IsleSiege::EscortThreat(Player* guard, Unit* vehicle)
{
    Unit* nearest = nullptr;
    for (Unit* attacker : vehicle->getAttackers())
    {
        if (!attacker || !attacker->IsAlive() || !vehicle->IsWithinDistInMap(attacker, 40.0f) ||
            !guard->IsWithinDistInMap(attacker, 45.0f) || !guard->IsValidAttackTarget(attacker) ||
            !guard->CanSeeOrDetect(attacker) || !guard->IsWithinLOSInMap(attacker))
            continue;

        if (guard->GetVictim() == attacker)
            return attacker;
        if (!nearest || guard->GetExactDist(attacker) < guard->GetExactDist(nearest))
            nearest = attacker;
    }
    return nearest;
}

Unit* IsleSiege::PrepareGroundAttack(Player* player, Unit* target)
{
    if (player->GetVehicle() || player->GetTransport() || player->IsInFlight())
        return nullptr;

    if (!player->IsMounted())
        return target;

    // Unit::Attack rejects mounted players. Removing a mount can run scripts, so resolve the
    // original unit again before giving it to the combat engine.
    ObjectGuid const guid = target->GetGUID();
    uint32 const instance = player->GetInstanceId();
    WorldPacket cancel;
    player->GetSession()->HandleCancelMountAuraOpcode(cancel);
    if (!player->IsInWorld() || player->IsMounted() || player->GetVehicle() || player->GetTransport() ||
        player->IsBeingTeleported() || player->GetInstanceId() != instance || !player->IsAlive())
        return nullptr;

    return ObjectAccessor::GetUnit(*player, guid);
}

bool IsleSiege::NeedsBombClearance(Player* player)
{
    Battleground* bg = player->GetBattleground();
    if (!bg || bg->GetStatus() != STATUS_IN_PROGRESS || !bg->ToBattlegroundIC() || !player->IsInWorld())
        return false;

    auto const* plan = player->GetMap()->CustomData.Get<IsleSiegePlan>(IsleSiegePlan::Key(player->GetBgTeamId()));
    if (!plan || !plan->WaitForPickup(player->GetGUID(), bg->GetStartTime()))
        return false;

    auto const* retreat = plan->Retreat(player->GetGUID());
    return retreat && player->GetExactDist2d(retreat->origin) < BombClearance;
}

IsleSiege::GroundStatus IsleSiege::GetGroundStatus(Player* player)
{
    // Replay sampling must never create a plan, advance the survey or assign a bot.
    GroundStatus status;
    auto const* plan = player->GetMap()->CustomData.Get<IsleSiegePlan>(IsleSiegePlan::Key(player->GetBgTeamId()));
    if (plan)
    {
        status.escort = plan->Escort(player->GetGUID());
        status.intercept = plan->Intercept(player->GetGUID());
        if (auto const* retreat = plan->Retreat(player->GetGUID()))
        {
            status.retreat = true;
            status.displacement = player->GetExactDist2d(retreat->origin);
        }
    }
    if (player->HasAura(CarryHugeSeaforium))
        status.bomb = HugeSeaforium;
    else if (player->HasAura(CarrySeaforium))
        status.bomb = Seaforium;
    return status;
}

void IsleSiege::HandleBuildingDamage(Player* player, WorldPacket const& packet)
{
    Unit* gun = player->GetVehicleBase();
    bool const ground = IsSiegeVehicle(gun);
    if (!gun ||
        (!ground && gun->GetEntry() != NPC_ALLIANCE_GUNSHIP_CANNON && gun->GetEntry() != NPC_HORDE_GUNSHIP_CANNON))
        return;

    Battleground* bg = player->GetBattleground();
    if (!bg || !bg->ToBattlegroundIC() || bg->GetBgMap() != player->GetMap())
        return;

    // ModifyHealth delivers this packet directly to the player controlling the weapon. Other
    // attackers can lower the same gate's health while our projectile is still in flight.
    WorldPacket data(packet);
    data.rpos(0);
    ObjectGuid gate, source, owner;
    uint32 damage, spell;
    data >> gate.ReadAsPacked() >> source.ReadAsPacked() >> owner.ReadAsPacked() >> damage >> spell;
    if (owner != player->GetGUID() || source != gun->GetGUID() || !damage || damage > INT32_MAX)
        return;

    if (ground)
    {
        LOG_DEBUG("playerbots", "Isle {}: {} siege damage receipt {} vehicle {} at {} spell {} amount {}",
                  bg->GetInstanceID(), player->GetName(), gun->GetEntry(), source.GetCounter(), gate.GetEntry(), spell,
                  damage);
        return;
    }
    if (spell != 66655 && spell != 67436)
        return;

    // Do not refresh the team's plan inside a spell callback.
    auto* plan = player->GetMap()->CustomData.Get<IsleSiegePlan>(IsleSiegePlan::Key(player->GetBgTeamId()));
    if (!plan)
        return;

    auto& flight = plan->Flight(owner);
    if (flight.Gunner != owner || flight.Phase != FlightPhase::Cannon)
        return;

    for (auto& shot : flight.Pending)
        if (!shot.Confirmed && shot.Cannon == source && shot.Gate == gate && bg->GetStartTime() <= shot.CheckAt)
        {
            shot.Confirmed = true;
            LOG_DEBUG("playerbots", "Isle {}: {} gunship damage receipt {} at {} spell {} amount {}",
                      bg->GetInstanceID(), player->GetName(), gun->GetEntry(), gate.GetEntry(), spell, damage);
            break;
        }
}

bool IsleSiege::SetObjective(BattlegroundIC* island, PlayerbotAI* ai, bool driver)
{
    Player* bot = ai->GetBot();
    PositionMap& positions = ai->GetAiObjectContext()->GetValue<PositionMap&>("position")->Get();
    TeamId const team = bot->GetBgTeamId();
    if (IsKeepOpen(island, team))
    {
        positions["bg siege"].Reset();
        return false;
    }

    auto& plan = IsleSiegePlan::Get(island, team);
    GameObject* gate = plan.Target(island);
    if (!gate)
    {
        positions["bg siege"].Reset();
        return false;
    }

    Position goal = plan.Park();
    Unit* base = bot->GetVehicleBase();
    if (driver && base && base->GetEntry() == NPC_CATAPULT)
    {
        positions["bg siege"].Reset();
        goal = CatapultRoute(team).Start;
    }
    else if (driver && IsSiegeVehicle(base))
    {
        positions["bg siege"].Set(gate->GetPositionX(), gate->GetPositionY(), gate->GetPositionZ(), bot->GetMapId());
        if (base->GetEntry() == NPC_SIEGE_ENGINE_H || base->GetEntry() == NPC_SIEGE_ENGINE_A)
            goal = gate->GetPosition();
        else
            goal.m_positionY += float(bot->GetGUID().GetCounter() % 9) - 4.0f;
    }
    else
        positions["bg siege"].Reset();

    positions["bg objective"].Set(goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(), bot->GetMapId());
    return true;
}

namespace
{
BattlegroundIC* GetSiegeMap(Player* bot, PlayerbotAI* ai, bool skipAutoRepeat = false)
{
    Battleground* bg = bot->GetBattleground();
    BattlegroundIC* island = bg ? bg->ToBattlegroundIC() : nullptr;
    if (!island || island->GetStatus() != STATUS_IN_PROGRESS || island->GetBgMap() != bot->GetMap() ||
        !bot->IsAlive() || bot->GetVehicle() || bot->IsBeingTeleported() ||
        bot->IsNonMeleeSpellCast(false, false, skipAutoRepeat) || ai->HasGameClientMaster() ||
        IsKeepOpen(island, bot->GetBgTeamId()))
        return nullptr;

    return island;
}
}  // namespace

namespace
{
constexpr float GunshipShotSpeed = 42.0f;

// On both IoC routes the last waypoint teleports passengers to the start of the loop.
// Allow enough time to leave the seat and cross the deck before that relocation.
bool GunshipReturning(MotionTransport const* ship)
{
    uint32 const period = ship->GetPeriod();
    constexpr uint32 walkTime = 15 * IN_MILLISECONDS;
    return period > walkTime && period - ship->GetPathProgress() % period <= walkTime;
}

void UseIslePortal(Player* player, GameObject* portal)
{
    player->StopMoving();
    WorldPacket use(CMSG_GAMEOBJ_USE);
    use << portal->GetGUID();
    player->GetSession()->HandleGameObjectUseOpcode(use);
}

MotionTransport* FriendlyGunship(Player* player)
{
    Transport* transport = player->GetTransport();
    if (Unit* base = player->GetVehicleBase())
        transport = base->GetTransport();

    uint32 const entry = player->GetBgTeamId() == TEAM_ALLIANCE ? GO_ALLIANCE_GUNSHIP : GO_HORDE_GUNSHIP;
    if (!transport || transport->GetEntry() != entry || transport->GetMap() != player->GetMap())
        return nullptr;

    return transport->ToMotionTransport();
}

GameObject* ReturnPortal(MotionTransport* ship)
{
    for (WorldObject* object : ship->GetStaticPassengers())
        if (GameObject* portal = object->ToGameObject())
            if ((portal->GetEntry() == GO_GUNSHIP_PORTAL_1 || portal->GetEntry() == GO_GUNSHIP_PORTAL_2) &&
                portal->isSpawned() && portal->IsInWorld())
                return portal;

    return nullptr;
}

Creature* FindDeckCannon(MotionTransport* ship, Player* player, uint32 entry)
{
    Creature* best = nullptr;
    float bestCost = 0.0f;
    for (WorldObject* object : ship->GetStaticPassengers())
    {
        Creature* cannon = object->ToCreature();
        if (!cannon || cannon->GetEntry() != entry || !cannon->IsInWorld() || !IsAvailable(cannon) ||
            !cannon->IsFriendlyTo(player) || !cannon->InSamePhase(player))
            continue;

        // The hull advances along local -X. Prefer a gun near or behind midships, so the deck
        // moves away from the firing line while the shell is airborne. Still account for walking time.
        float const cost =
            player->GetExactDist(cannon) - std::min(0.0f, cannon->GetTransportHomePosition().GetPositionX());
        if (!best || cost < bestCost)
        {
            best = cannon;
            bestCost = cost;
        }
    }

    return best;
}

void CrossDeck(Player* player, Creature* cannon)
{
    MotionTransport* ship = FriendlyGunship(player);
    if (!ship || cannon->GetTransport() != ship || player->GetVehicle() ||
        player->m_movementInfo.transport.guid != ship->GetGUID() ||
        !player->HasUnitMovementFlag(MOVEMENTFLAG_ONTRANSPORT) || player->HasUnitState(UNIT_STATE_NOT_MOVE) ||
        player->IsNonMeleeSpellCast(false) ||
        player->GetMotionMaster()->GetCurrentMovementGeneratorType() == EFFECT_MOTION_TYPE)
        return;

    // A point generator can reissue an old world position after a speed change. Stay in the deck frame.
    Position goal = cannon->m_movementInfo.transport.pos;
    float const radius = std::hypot(goal.GetPositionX(), goal.GetPositionY());
    if (radius > 2.0f)
    {
        goal.m_positionX -= 2.0f * goal.GetPositionX() / radius;
        goal.m_positionY -= 2.0f * goal.GetPositionY() / radius;
    }

    if (!player->movespline->Finalized() && player->movespline->onTransport)
    {
        auto const end = player->movespline->FinalDestination();
        if (goal.GetExactDist(end.x, end.y, end.z) < 1.0f)
            return;
    }

    player->GetMotionMaster()->Clear();
    player->StopMoving();
    Movement::MoveSplineInit walk(player);
    walk.DisableTransportPathTransformations();
    walk.MoveTo(goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ());
    walk.SetWalk(false);
    int32 const duration = walk.Launch();
    auto const end = player->movespline->FinalDestination();
    LOG_DEBUG("playerbots",
              "Isle {}: {} deck cannon {} goal {:.1f} {:.1f} {:.1f} spline {:.1f} {:.1f} {:.1f} duration {}",
              player->GetInstanceId(), player->GetName(), cannon->GetEntry(), goal.GetPositionX(), goal.GetPositionY(),
              goal.GetPositionZ(), end.x, end.y, end.z, duration);
}

constexpr uint32 ParachuteTrigger = 66656;
constexpr float ParachuteSpeed = 7.0f;
constexpr float JumpDuration = 3.0f;
constexpr float JumpSpeed = 7.95555f;

void TryIsleJump(BattlegroundIC* island, Player* player, MotionTransport* ship, GunshipFlight& flight, uint32 entry)
{
    uint32 const now = island->GetStartTime();
    if (now >= flight.NextAimLog)
    {
        auto const goal = player->movespline->FinalDestination();
        LOG_DEBUG(
            "playerbots",
            "Isle {}: {} jump check deck {:.1f} {:.1f} {:.1f}, mounted {} stopped {} combat {} rooted {} casting {} "
            "motion {} local {} goal {:.1f} {:.1f} {:.1f}",
            island->GetInstanceID(), player->GetName(), player->GetTransOffsetX(), player->GetTransOffsetY(),
            player->GetTransOffsetZ(), player->IsMounted(), player->IsStopped(), player->IsInCombat(),
            player->HasUnitState(UNIT_STATE_NOT_MOVE), player->IsNonMeleeSpellCast(false),
            uint32(player->GetMotionMaster()->GetCurrentMovementGeneratorType()), player->movespline->onTransport,
            goal.x, goal.y, goal.z);
        flight.NextAimLog = now + 10 * IN_MILLISECONDS;
    }

    if (player->IsMounted() && !player->IsInCombat())
    {
        WorldPacket cancel;
        player->GetSession()->HandleCancelMountAuraOpcode(cancel);
    }

    if (player->IsInCombat() || player->HasUnitState(UNIT_STATE_NOT_MOVE) || player->IsNonMeleeSpellCast(false) ||
        !player->IsStopped() || player->IsMounted())
        return;

    bool const returning = flight.Phase == FlightPhase::Return;
    Position landing =
        player->GetBgTeamId() == TEAM_ALLIANCE ? Position{1250.0f, -710.0f, 48.92f} : Position{325.0f, -799.0f, 48.92f};
    if (returning)
    {
        auto const nearest = std::ranges::min_element(
            BG_IC_HangarTeleporters, {}, [player](Position const& pad) { return player->GetExactDist2d(pad); });
        landing = *nearest;
    }

    // Walk to the rail on the keep side. A gunner may already be using the nearest gun.
    Creature* rail = nullptr;
    for (WorldObject* object : ship->GetStaticPassengers())
        if (object->GetEntry() == entry && object->IsCreature() && object->IsInWorld() &&
            (!rail || player->GetExactDist(object) < player->GetExactDist(rail)))
            rail = object->ToCreature();
    if (!rail)
        return;
    if (player->GetExactDist(rail) > INTERACTION_DISTANCE)
    {
        CrossDeck(player, rail);
        return;
    }

    float const distance = player->GetExactDist2d(landing);
    float const speed = std::min(player->GetSpeed(MOVE_RUN), ParachuteSpeed);
    float const fall = Movement::computeFallElevation(JumpDuration, false, -JumpSpeed);
    float const height = player->GetPositionZ() - landing.GetPositionZ();
    // Budget a full three seconds for the periodic parachute check, allowing one late tick.
    if (height <= fall || distance <= speed * JumpDuration ||
        distance > speed * (JumpDuration + (height - fall) / ParachuteSpeed))
        return;

    if (!player->HasAura(ParachuteTrigger))
    {
        if (!returning && island->GetStartTime() >= flight.Retry)
        {
            LOG_DEBUG("playerbots", "Isle {}: {} waits for gunship parachute trigger", island->GetInstanceID(),
                      player->GetName());
            flight.Retry = island->GetStartTime() + 10 * IN_MILLISECONDS;
        }
        return;
    }

    Map* map = player->GetMap();
    float const ground =
        map->GetHeight(landing.GetPositionX(), landing.GetPositionY(), player->GetPositionZ(), true, MAX_FALL_DISTANCE);
    if (std::abs(ground - landing.GetPositionZ()) > 1.0f)
        return;
    landing.m_positionZ = ground;
    float const fraction = speed * JumpDuration / distance;
    Position const edge{std::lerp(player->GetPositionX(), landing.GetPositionX(), fraction),
                        std::lerp(player->GetPositionY(), landing.GetPositionY(), fraction),
                        player->GetPositionZ() - fall};
    if (!map->isInLineOfSight(edge.GetPositionX(), edge.GetPositionY(), edge.GetPositionZ(), landing.GetPositionX(),
                              landing.GetPositionY(), ground + 1.0f, player->GetPhaseMask(), LINEOFSIGHT_ALL_CHECKS,
                              VMAP::ModelIgnoreFlags::Nothing))
        return;

    player->GetMotionMaster()->Clear();
    player->StopMoving();
    ship->RemovePassenger(player, true);
    if (player->GetTransport())
        return;

    flight.JumpStart = GameTime::GetGameTimeMS();
    flight.SupplyOnLanding = !returning;
    flight.Landing = landing;
    flight.Phase = FlightPhase::Falling;
    player->AddUnitMovementFlag(MOVEMENTFLAG_FALLING);
    player->m_movementInfo.SetFallTime(0);
    Movement::MoveSplineInit jump(player);
    jump.MoveTo(edge.GetPositionX(), edge.GetPositionY(), edge.GetPositionZ());
    jump.SetVelocity(player->GetExactDist(edge) / JumpDuration);
    jump.SetParabolic(float(Movement::gravity) * JumpDuration * JumpDuration / 8.0f, 0.0f);
    jump.Launch();
    LOG_DEBUG("playerbots", "Isle {}: {} jumps from gunship, height {:.1f}, distance {:.1f}, destination {}",
              island->GetInstanceID(), player->GetName(), height, distance, returning ? "hangar" : "keep");
}

SpellCastResult FireIsleCannon(Creature* cannon, Position const* target, SpellInfo const* spell, float speed,
                               float elevation)
{
    SpellCastTargets targets;
    targets.SetSrc(cannon->GetPositionX(), cannon->GetPositionY(), cannon->GetPositionZ());
    float const distance = cannon->GetExactDist2d(target);
    float const range = spell->GetMaxRange();
    float const scale = range > 0.0f && distance > range ? range / distance : 1.0f;
    float const x = std::lerp(cannon->GetPositionX(), target->GetPositionX(), scale);
    float const y = std::lerp(cannon->GetPositionY(), target->GetPositionY(), scale);
    targets.SetDst(x, y, target->GetPositionZ(), 0.0f, cannon->GetMapId());
    targets.SetSpeed(speed);
    targets.SetElevation(elevation);
    return cannon->CastSpell(targets, spell, nullptr, TRIGGERED_NONE);
}

void FireGunshipCannon(BattlegroundIC* island, Player* player, Creature* cannon, IsleSiegePlan& plan)
{
    GunshipFlight& flight = plan.Flight(player->GetGUID());
    uint32 const now = island->GetStartTime();
    if (now < flight.Retry || cannon->IsNonMeleeSpellCast(false) || flight.Misses + flight.Pending.size() >= 3)
        return;

    flight.Retry = now + 500;
    TeamId const team = player->GetBgTeamId();
    // The level 80 Horde cannon has a different spell in the same slot.
    uint32 const shot = cannon->m_spells[0];
    SpellInfo const* spell = sSpellMgr->GetSpellInfo(shot);
    VehicleEntry const* mount = player->GetVehicle()->GetVehicleInfo();
    if (!mount || !spell || spell->GetEffect(EFFECT_0).Effect != SPELL_EFFECT_TRIGGER_MISSILE ||
        cannon->GetSpellHistory()->HasCooldown(spell) || cannon->GetSpellHistory()->HasGlobalCooldown(spell))
        return;

    SpellInfo const* missile = sSpellMgr->GetSpellInfo(spell->GetEffect(EFFECT_0).TriggerSpell);
    if (!missile || !missile->HasEffect(SPELL_EFFECT_GAMEOBJECT_DAMAGE))
        return;

    IsleArtillery::Limits const limits{mount->m_facingLimitRight, mount->m_facingLimitLeft, mount->m_pitchMin,
                                       mount->m_pitchMax,         missile->GetMaxRange(),   GunshipShotSpeed};
    GameObject* preferred = plan.Target(island);
    GameObject* target = nullptr;
    Position impact;
    float elevation = 0.0f;
    for (GateRoute const& route : EnemyGates(team))
    {
        GameObject* gate = island->GetBGObject(route.Slot);
        if (!gate || !gate->isSpawned() || gate->GetDestructibleState() == GO_DESTRUCTIBLE_DESTROYED)
            continue;

        if (target && gate != preferred && cannon->GetExactDist2d(gate) >= cannon->GetExactDist2d(target))
            continue;

        // The door's pivot can be inside the wall. Aim at a visible face within the building damage radius.
        float const radius = missile->GetEffect(EFFECT_1).CalcRadius(cannon);
        float const normal = gate->GetOrientation();
        float const side = std::cos(gate->GetAngle(cannon) - normal) >= 0.0f ? 1.0f : -1.0f;
        // If a parapet hides the base, also try higher on the door, still inside the same blast radius.
        for (auto const& [lateral, vertical] : {std::pair{0.0f, 0.2f}, std::pair{0.8f, 0.2f}, std::pair{-0.8f, 0.2f},
                                                std::pair{0.0f, 0.8f}, std::pair{0.6f, 0.6f}, std::pair{-0.6f, 0.6f}})
        {
            float const offset = side * lateral * radius;
            Position const point{gate->GetPositionX() + offset * std::cos(normal),
                                 gate->GetPositionY() + offset * std::sin(normal),
                                 gate->GetPositionZ() + vertical * radius};
            float const yaw = cannon->GetAngle(&point) - cannon->GetHomePosition().GetOrientation();
            auto const pitch =
                IsleArtillery::Aim(limits, yaw, cannon->GetExactDist2d(point),
                                   point.GetPositionZ() - cannon->GetPositionZ(), float(Movement::gravity));
            if (!pitch || !cannon->IsWithinLOS(point.GetPositionX(), point.GetPositionY(), point.GetPositionZ(),
                                               VMAP::ModelIgnoreFlags::M2))
                continue;

            target = gate;
            impact = point;
            elevation = *pitch;
            break;
        }
        if (target == preferred)
            break;
    }

    if (!target || cannon->HasUnitState(UNIT_STATE_CANNOT_TURN))
    {
        if (now >= flight.NextAimLog)
        {
            flight.NextAimLog = now + 5 * IN_MILLISECONDS;
            LOG_DEBUG("playerbots", "Isle {}: {} gunship waiting at {:.1f} {:.1f} {:.1f}, heading {:.2f}, turn {}",
                      island->GetInstanceID(), player->GetName(), cannon->GetPositionX(), cannon->GetPositionY(),
                      cannon->GetPositionZ(), cannon->GetHomePosition().GetOrientation(),
                      !cannon->HasUnitState(UNIT_STATE_CANNOT_TURN));
        }
        return;
    }

    cannon->SetOrientation(cannon->GetAngle(&impact));
    SpellCastResult const result = FireIsleCannon(cannon, &impact, spell, limits.Speed, elevation);
    flight.Retry = now + 2 * IN_MILLISECONDS;
    if (result == SPELL_CAST_OK)
    {
        ++flight.Shots;
        float const travel = cannon->GetExactDist2d(impact) / (limits.Speed * std::cos(elevation));
        flight.Pending.push_back(
            {target->GetGUID(), cannon->GetGUID(), now + uint32((travel + 1.0f) * IN_MILLISECONDS)});
    }

    LOG_DEBUG("playerbots",
              "Isle {}: {} gunship shot {} at {} from {:.1f} yards, result {}, count {}, aim {:.1f} {:.1f} {:.1f}",
              island->GetInstanceID(), player->GetName(), shot, target->GetEntry(), cannon->GetExactDist2d(impact),
              uint32(result), flight.Shots, impact.GetPositionX(), impact.GetPositionY(), impact.GetPositionZ());
}
}  // namespace

bool IsleSiege::TryCounterFire(PlayerbotAI* ai, uint32 spellId)
{
    Player* bot = ai->GetBot();
    Battleground* bg = bot->GetBattleground();
    BattlegroundIC* island = bg ? bg->ToBattlegroundIC() : nullptr;
    Unit* base = bot->GetVehicleBase();
    if (!island || island->GetStatus() != STATUS_IN_PROGRESS || island->GetBgMap() != bot->GetMap() || !base ||
        !base->IsCreature() || base->isMoving() || ai->HasGameClientMaster() || !ai->IsInVehicle(true) ||
        !ai->IsInVehicle(false, true) || bot->GetVehicle()->GetPassenger(0) != bot ||
        base->ToCreature()->m_spells[0] != spellId || base->HasUnitState(UNIT_STATE_CANNOT_TURN))
        return false;

    CounterFire const& order = IsleSiegePlan::Get(island, bot->GetBgTeamId()).Battery();
    if (order.DriverBase != base->GetGUID())
        return false;

    Creature* gun = bot->GetMap()->GetCreature(order.Turret);
    if (!gun || gun->GetEntry() != NPC_KEEP_CANNON || !gun->IsAlive() || !gun->GetVehicleKit() ||
        !gun->GetVehicleKit()->GetPassenger(0))
        return false;

    SpellInfo const* spell = sSpellMgr->GetSpellInfo(spellId);
    if (!spell || base->GetSpellHistory()->HasCooldown(spell) || base->GetSpellHistory()->HasGlobalCooldown(spell))
        return false;

    auto const shot = AimAtTurret(base, gun);
    if (!shot)
        return false;

    base->SetInFront(gun);
    auto const result = FireIsleCannon(base->ToCreature(), &shot->Aim, spell, CounterFireSpeed, shot->Elevation);
    LOG_DEBUG("playerbots", "Isle {}: {} counter-fire {} on keep cannon {} health {} result {}",
              island->GetInstanceID(), bot->GetName(), spellId, gun->GetGUID().GetCounter(), gun->GetHealth(),
              uint32(result));
    return result == SPELL_CAST_OK;
}

bool IsleKeepCannonAction::isUseful()
{
    Battleground* bg = bot->GetBattleground();
    BattlegroundIC* island = bg ? bg->ToBattlegroundIC() : nullptr;
    return island && island->GetStatus() == STATUS_IN_PROGRESS && island->GetBgMap() == bot->GetMap() &&
           bot->IsAlive() && !bot->IsBeingTeleported() && !botAI->HasGameClientMaster() &&
           IsleSiegePlan::Get(island, bot->GetBgTeamId()).Defense().Gunner == bot->GetGUID();
}

bool IsleKeepCannonAction::Execute(Event /*event*/)
{
    if (!isUseful())
        return false;

    BattlegroundIC* island = bot->GetBattleground()->ToBattlegroundIC();
    auto& defense = IsleSiegePlan::Get(island, bot->GetBgTeamId()).Defense();
    uint32 const now = island->GetStartTime();
    Creature* gun = bot->GetMap()->GetCreature(defense.Cannon);
    bool const seated = gun && bot->IsOnVehicle(gun);
    bool const broken = gun && IsBrokenCannon(gun);
    if (gun && now < defense.Deadline && gun->InSamePhase(bot) && !seated)
    {
        if (broken && gun->HasAura(SPELL_REPAIR_TURRET_CHANNEL, bot->GetGUID()))
        {
            if (!defense.Repairing)
            {
                defense.Repairing = true;
                defense.Seated = false;
                LOG_DEBUG("playerbots", "Isle {}: {} starts keep cannon repair {}", island->GetInstanceID(),
                          bot->GetName(), gun->GetGUID().GetCounter());
            }
            return true;
        }

        // The gunner may still have the PvP combat flag after ejection. Keep the reservation briefly
        // unless someone is attacking the player or another player has already started repairing.
        if (broken && bot->IsInCombat() && bot->getAttackers().empty() && !bot->GetVehicle() &&
            !gun->HasAura(SPELL_REPAIR_TURRET_CHANNEL) && bot->GetExactDist(gun) <= INTERACTION_DISTANCE &&
            (!defense.BrokenSince || now - defense.BrokenSince < 8 * IN_MILLISECONDS))
            return true;

        // The script restores the vehicle first and makes it clickable four seconds later.
        if (defense.Repairing && gun->GetEntry() == NPC_KEEP_CANNON)
        {
            if (!gun->HasNpcFlag(UNIT_NPC_FLAG_SPELLCLICK))
                return true;
            defense.Repairing = false;
            defense.Retry = now;
            LOG_DEBUG("playerbots", "Isle {}: {} keep cannon restored {}", island->GetInstanceID(), bot->GetName(),
                      gun->GetGUID().GetCounter());
        }
    }

    if (!gun || !gun->IsAlive() || now >= defense.Deadline || !gun->InSamePhase(bot) ||
        (broken ? gun->HasAura(SPELL_REPAIR_TURRET_CHANNEL)
                : (gun->GetEntry() != NPC_KEEP_CANNON || !gun->IsFriendlyTo(bot) ||
                   gun->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE) || (!seated && (defense.Seated || !IsAvailable(gun))))) ||
        (!seated && (!CanDrive(bot) || EnterVehicleAction::GetIsleAssignment(bot))))
    {
        if (seated)
        {
            WorldPacket exit;
            bot->GetSession()->HandleRequestVehicleExit(exit);
            if (bot->GetVehicle())
                return true;
        }

        LOG_DEBUG("playerbots", "Isle {}: {} leaves keep cannon duty after {} shots", island->GetInstanceID(),
                  bot->GetName(), defense.Shots);
        defense.Finish(now);
        context->GetValue<PositionMap&>("position")->Get()["bg objective"].Reset();
        return false;
    }

    if (!seated)
    {
        if (bot->GetExactDist(gun) > INTERACTION_DISTANCE)
            return MoveTo(bot->GetMapId(), gun->GetPositionX(), gun->GetPositionY(), gun->GetPositionZ(), false, false,
                          false, true, MovementPriority::MOVEMENT_FORCED) ||
                   bot->isMoving();

        if (bot->IsMounted())
        {
            WorldPacket cancel;
            bot->GetSession()->HandleCancelMountAuraOpcode(cancel);
            return true;
        }

        if (now >= defense.Retry)
        {
            defense.Retry = now + 2 * IN_MILLISECONDS;
            bot->StopMoving();
            bool const clicked = gun->HandleSpellClick(bot);
            if (broken)
            {
                // HandleSpellClick acknowledges the interaction even if the spell fails.
                defense.Repairing = false;
                defense.Seated = false;
                defense.Retry = now + 4 * IN_MILLISECONDS;
                LOG_DEBUG("playerbots", "Isle {}: {} keep cannon repair request {} accepted {}",
                          island->GetInstanceID(), bot->GetName(), gun->GetGUID().GetCounter(), clicked);
            }
        }
        return true;
    }

    if (!defense.Seated)
    {
        defense.Seated = true;
        defense.ClosestApproach = 160.0f;
        defense.Deadline = now + 120 * IN_MILLISECONDS;
        defense.LastTarget = now;
        defense.Retry = now;
        context->GetValue<PositionMap&>("position")->Get()["bg siege"].Reset();
        LOG_DEBUG("playerbots", "Isle {}: {} mans keep cannon with spell {} turret {}", island->GetInstanceID(),
                  bot->GetName(), gun->m_spells[0], gun->GetGUID().GetCounter());
    }

    if (!defense.Target || now < defense.Retry || !botAI->IsInVehicle(false, true) ||
        bot->GetVehicle()->GetPassenger(0) != bot || gun->IsNonMeleeSpellCast(false))
        return true;

    Creature* target = bot->GetMap()->GetCreature(defense.Target);
    if (!IsSiegeVehicle(target) || !target->IsAlive() || !target->GetVehicleKit() ||
        !target->GetVehicleKit()->GetPassenger(0))
        return true;

    // Reserve the smaller persistent fire patch for parked siege vehicles. Both ranks trigger 66542.
    for (uint32 slot : {1u, 0u})
    {
        SpellInfo const* spell = sSpellMgr->GetSpellInfo(gun->m_spells[slot]);
        if (!spell || gun->GetSpellHistory()->HasCooldown(spell) || gun->GetSpellHistory()->HasGlobalCooldown(spell))
            continue;
        if (slot && (target->isMoving() || spell->GetEffect(EFFECT_0).TriggerSpell != 66542))
            continue;

        auto const pitch = KeepElevation(gun, target, spell);
        if (!pitch)
            continue;

        gun->SetInFront(target);
        SpellCastResult const result = FireIsleCannon(gun, target, spell, KeepShotSpeed, *pitch);
        defense.Retry = now + 2 * IN_MILLISECONDS;
        if (result == SPELL_CAST_OK)
            ++defense.Shots;

        if (slot || defense.Shots <= 1 || defense.Shots % 10 == 0)
            LOG_DEBUG("playerbots", "Isle {}: {} keep cannon {} shot {} at {} from {:.1f} yards, result {}, count {}",
                      island->GetInstanceID(), bot->GetName(), slot ? "incendiary" : "normal", spell->Id,
                      target->GetEntry(), gun->GetExactDist2d(target), uint32(result), defense.Shots);
        if (!slot || result == SPELL_CAST_OK)
            break;
    }
    return true;
}

bool IsleGunshipAction::UpdateDrop(Player* player)
{
    Battleground* bg = player->GetBattleground();
    BattlegroundIC* island = bg ? bg->ToBattlegroundIC() : nullptr;
    if (!island || island->GetBgMap() != player->GetMap() || player->GetTransport() || player->GetVehicle())
        return false;

    auto& plan = IsleSiegePlan::Get(island, player->GetBgTeamId());
    GunshipFlight& flight = plan.Flight(player->GetGUID());
    if (!flight.JumpStart || flight.Gunner != player->GetGUID())
        return false;

    // Bots do not send movement heartbeats. Let the battleground's periodic aura decide when to open the chute.
    uint32 const now = island->GetStartTime();
    // The battleground clock advances in one-second steps. The trigger checks fallTime
    // every 250 ms, so use the world tick clock for both planned and accidental falls.
    uint32 const elapsed = uint32((GameTime::GetGameTimeMS() - *flight.JumpStart).count());
    player->m_movementInfo.SetFallTime(elapsed);
    bool const open = player->HasAura(SPELL_PARACHUTE_IC);
    Position const& goal = flight.Landing;
    float const height = player->GetPositionZ() - goal.GetPositionZ();
    if (flight.Phase == FlightPhase::Falling && open && height > 1.0f)
    {
        float const duration = height / ParachuteSpeed;
        if (player->GetExactDist2d(goal) <= duration * ParachuteSpeed)
        {
            Movement::MoveSplineInit glide(player);
            glide.MoveTo(goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ());
            glide.SetVelocity(player->GetExactDist(goal) / duration);
            if (glide.Launch())
            {
                flight.Phase = FlightPhase::Gliding;
                LOG_DEBUG("playerbots", "Isle {}: {} parachute open after {} ms", island->GetInstanceID(),
                          player->GetName(), elapsed);
            }
        }
    }

    bool const arrived = player->GetExactDist(goal) < 1.0f;
    if (!arrived && flight.Phase != FlightPhase::EmergencyFall &&
        (player->movespline->Finalized() || (flight.Phase == FlightPhase::Gliding && !open)))
    {
        // A failed deployment or dispel must still incur a normal fall.
        LOG_DEBUG("playerbots", "Isle {}: {} parachute fallback after {} ms, trigger {} open {} height {:.1f}",
                  island->GetInstanceID(), player->GetName(), elapsed, player->HasAura(ParachuteTrigger), open, height);
        flight.Phase = FlightPhase::EmergencyFall;
        player->GetMotionMaster()->MoveFall();
    }
    if (!player->movespline->Finalized())
        return true;

    LOG_DEBUG("playerbots", "Isle {}: {} ends descent after {} ms, trigger {} open {}", island->GetInstanceID(),
              player->GetName(), elapsed, player->HasAura(ParachuteTrigger), open);
    MovementInfo movement = player->m_movementInfo;
    movement.pos.Relocate(player->GetPosition());
    player->HandleFall(movement);
    player->RemoveAurasWithInterruptFlags(AURA_INTERRUPT_FLAG_LANDING);
    player->RemoveUnitMovementFlag(MOVEMENTFLAG_FALLING | MOVEMENTFLAG_FALLING_FAR);
    player->m_movementInfo.SetFallTime(0);
    player->SetFallInformation(0, player->GetPositionZ());
    if (arrived && flight.SupplyOnLanding && player->IsAlive() && island->GetStatus() == STATUS_IN_PROGRESS &&
        !IsKeepOpen(island, player->GetBgTeamId()))
        plan.PrepareLanding(island, player, goal);
    LOG_DEBUG("playerbots", "Isle {}: {} parachute landing, arrived {}, alive {}, supply {}", island->GetInstanceID(),
              player->GetName(), arrived, player->IsAlive(), bool(plan.Supply(player->GetGUID())));
    flight.Finish(now);
    return true;
}

bool IsleGunshipAction::isUseful()
{
    Battleground* bg = bot->GetBattleground();
    BattlegroundIC* island = bg ? bg->ToBattlegroundIC() : nullptr;
    if (!island || island->GetStatus() != STATUS_IN_PROGRESS || island->GetBgMap() != bot->GetMap() ||
        !bot->IsAlive() || bot->IsBeingTeleported() || botAI->HasGameClientMaster())
        return false;

    auto& flight = IsleSiegePlan::Get(island, bot->GetBgTeamId()).Flight(bot->GetGUID());
    return flight.Gunner == bot->GetGUID() && (flight.Phase != FlightPhase::Approach || !bot->IsInCombat());
}

bool IsleGunshipAction::Execute(Event /*event*/)
{
    if (!isUseful())
        return false;

    BattlegroundIC* island = bot->GetBattleground()->ToBattlegroundIC();
    TeamId const team = bot->GetBgTeamId();
    auto& plan = IsleSiegePlan::Get(island, team);
    auto& flight = plan.Flight(bot->GetGUID());
    uint32 const now = island->GetStartTime();
    bool const active = ControlsHangar(island, team) && !IsKeepOpen(island, team);
    if (flight.Phase == FlightPhase::Approach)
    {
        if (flight.StagingPad)
        {
            if (now >= flight.Deadline || IsKeepOpen(island, team) || bot->GetTransport() || bot->GetVehicle() ||
                EnterVehicleAction::GetIsleAssignment(bot) || (!active && !CapturingHangar(island, team)))
            {
                flight.Finish(now);
                return false;
            }
            if (!active)
            {
                Position const& pad = BG_IC_HangarTeleporters[*flight.StagingPad];
                if (bot->GetExactDist(pad) <= INTERACTION_DISTANCE)
                {
                    if (bot->isMoving())
                        bot->StopMoving();
                    return true;
                }
                return MoveTo(bot->GetMapId(), pad.GetPositionX(), pad.GetPositionY(), pad.GetPositionZ(), false, false,
                              false, true, MovementPriority::MOVEMENT_FORCED) ||
                       bot->isMoving();
            }
            GameObject* spawned = island->GetBGObject(BG_IC_GO_HANGAR_TELEPORTER_1 + *flight.StagingPad);
            if (!spawned || !spawned->isSpawned())
                return false;
            flight.Portal = spawned->GetGUID();
            flight.StagingPad.reset();
        }
        if (bot->IsNonMeleeSpellCast(false) && now < flight.Deadline)
            return false;

        GameObject* portal = bot->GetMap()->GetGameObject(flight.Portal);
        if (!active || !portal || !portal->isSpawned() || !portal->InSamePhase(bot) || !CanDrive(bot) ||
            EnterVehicleAction::GetIsleAssignment(bot) || bot->GetTransport() || now >= flight.Deadline)
        {
            LOG_DEBUG("playerbots",
                      "Isle {}: {} cancels gunship approach, active {} portal {} ready {} deadline {} now {}",
                      island->GetInstanceID(), bot->GetName(), active, portal && portal->isSpawned(), CanDrive(bot),
                      flight.Deadline, now);
            flight.Finish(now);
            return false;
        }

        if (!bot->IsWithinDistInMap(portal, portal->GetInteractionDistance()) ||
            (flight.BoardAttempts && bot->GetExactDist(portal) > 2.0f))
            return MoveTo(bot->GetMapId(), portal->GetPositionX(), portal->GetPositionY(), portal->GetPositionZ(),
                          false, false, false, true, MovementPriority::MOVEMENT_FORCED) ||
                   bot->isMoving();

        uint32 const shipEntry = team == TEAM_ALLIANCE ? GO_ALLIANCE_GUNSHIP : GO_HORDE_GUNSHIP;
        auto const& transports = bot->GetMap()->GetAllTransports();
        auto const vessel = std::ranges::find_if(transports,
                                                 [shipEntry](Transport* transport)
                                                 {
                                                     return transport && transport->GetEntry() == shipEntry &&
                                                            transport->ToMotionTransport() &&
                                                            ReturnPortal(transport->ToMotionTransport());
                                                 });
        // Static deck passengers (including the exit) can load after the ground pad appears.
        // Wait within the original approach deadline and never board without a way back.
        if (vessel == transports.end() || GunshipReturning((*vessel)->ToMotionTransport()))
        {
            if (now >= flight.NextAimLog)
            {
                LOG_DEBUG("playerbots", "Isle {}: {} waits at gunship portal {}, deck ready {}",
                          island->GetInstanceID(), bot->GetName(), portal->GetEntry(), vessel != transports.end());
                flight.NextAimLog = now + 5 * IN_MILLISECONDS;
            }
            return true;
        }

        if (bot->IsMounted())
        {
            WorldPacket cancel;
            bot->GetSession()->HandleCancelMountAuraOpcode(cancel);
            if (bot->IsMounted())
                return true;
        }

        flight.Phase = FlightPhase::Board;
        ++flight.BoardAttempts;
        flight.Ship = (*vessel)->GetGUID();
        flight.Deadline = now + 6 * IN_MILLISECONDS;
        PositionMap& positions = context->GetValue<PositionMap&>("position")->Get();
        positions["bg siege"].Reset();
        positions["bg objective"].Reset();
        LOG_DEBUG("playerbots", "Isle {}: {} uses gunship portal {} attempt {}", island->GetInstanceID(),
                  bot->GetName(), portal->GetEntry(), flight.BoardAttempts);
        UseIslePortal(bot, portal);
        return true;
    }

    MotionTransport* ship = FriendlyGunship(bot);
    if (!ship)
    {
        if (flight.Phase == FlightPhase::Board)
        {
            // The portal can put the player on the deck before the transport model becomes active.
            if (Transport* expected = bot->GetMap()->GetTransport(flight.Ship))
            {
                Position entry = BG_IC_HangarTrigger[team];
                expected->CalculatePassengerPosition(entry.m_positionX, entry.m_positionY, entry.m_positionZ);
                if (bot->GetExactDist(entry) < 16.0f && now < flight.Deadline + 12 * IN_MILLISECONDS)
                    return true;
            }
            if (now < flight.Deadline)
                return true;

            // A use packet can be accepted without a teleport. Retry once from closer to the same
            // pad, only if still on foot beside the original portal and the team still controls it.
            if (active && flight.BoardAttempts == 1 && !bot->GetTransport() && CanDrive(bot))
                if (GameObject* portal = bot->GetMap()->GetGameObject(flight.Portal);
                    portal && portal->isSpawned() && portal->InSamePhase(bot) && bot->GetExactDist(portal) < 10.0f)
                {
                    flight.Phase = FlightPhase::Approach;
                    flight.Deadline = now + 20 * IN_MILLISECONDS;
                    return true;
                }
        }

        // Losing the hangar ejects occupied cannons. Give the usual transport check one tick
        // to find the deck, then fall normally if the ship really moved out from under us.
        // Ground pathfinding from this altitude would let the bot walk through the air.
        if (!bot->GetTransport() && !bot->GetVehicle() && bot->GetPositionZ() > 160.0f)
        {
            if (!flight.LostDeckAt)
                flight.LostDeckAt = now;
            if (now - flight.LostDeckAt < 1500)
                return true;

            Position ground = bot->GetPosition();
            ground.m_positionZ = bot->GetMapHeight(ground.GetPositionX(), ground.GetPositionY(), ground.GetPositionZ(),
                                                   true, MAX_FALL_DISTANCE);
            if (ground.GetPositionZ() > INVALID_HEIGHT && bot->GetPositionZ() - ground.GetPositionZ() > 5.0f)
            {
                bot->GetMotionMaster()->Clear();
                bot->StopMoving();
                bot->GetMotionMaster()->MoveFall();
                if (bot->HasUnitMovementFlag(MOVEMENTFLAG_FALLING))
                {
                    flight.JumpStart = GameTime::GetGameTimeMS();
                    flight.SupplyOnLanding = false;
                    flight.Landing = ground;
                    flight.Phase = FlightPhase::Falling;
                    LOG_DEBUG("playerbots",
                              "Isle {}: {} falls after losing gunship deck at {:.1f}, ground {:.1f}, "
                              "off deck {} ms, trigger {} open {}",
                              island->GetInstanceID(), bot->GetName(), bot->GetPositionZ(), ground.GetPositionZ(),
                              now - flight.LostDeckAt, bot->HasAura(ParachuteTrigger),
                              bot->HasAura(SPELL_PARACHUTE_IC));
                    return true;
                }
            }
        }

        LOG_DEBUG("playerbots", "Isle {}: {} off gunship at {:.1f} {:.1f} {:.1f}, phase {}, shots {}",
                  island->GetInstanceID(), bot->GetName(), bot->GetPositionX(), bot->GetPositionY(),
                  bot->GetPositionZ(), uint32(flight.Phase), flight.Shots);
        flight.Finish(now);
        return false;
    }

    flight.LostDeckAt = 0;
    if (flight.Phase == FlightPhase::Board)
    {
        // Discard the approach to the ground portal before a speed change can resume it.
        if (!bot->GetVehicle() && bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
        {
            bot->GetMotionMaster()->Clear();
            bot->StopMoving();
        }

        bool const jumper = &flight == &plan.Drop();
        flight.Phase = jumper ? FlightPhase::Jump : FlightPhase::Deck;
        flight.Deadline = now + (jumper ? 120 : 16) * IN_MILLISECONDS;
        LOG_DEBUG("playerbots", "Isle {}: {} on gunship {}, deck objects {}, role {}", island->GetInstanceID(),
                  bot->GetName(), ship->GetEntry(), ship->GetStaticPassengers().size(),
                  jumper ? "parachute" : "cannon");
    }

    if (flight.Phase == FlightPhase::Disembark && now < flight.Retry)
        return true;

    if (flight.Phase == FlightPhase::Cannon && !flight.Pending.empty())
    {
        flight.CheckImpacts(island);
        if (flight.Phase == FlightPhase::Return)
            LOG_DEBUG("playerbots", "Isle {}: {} ends gunship duty after three shots without gate damage",
                      island->GetInstanceID(), bot->GetName());
    }

    if ((flight.Phase == FlightPhase::Cannon || flight.Phase == FlightPhase::Deck ||
         flight.Phase == FlightPhase::Jump) &&
        flight.Pending.empty() && GunshipReturning(ship))
    {
        LOG_DEBUG("playerbots", "Isle {}: {} returns before gunship route reset after {} shots",
                  island->GetInstanceID(), bot->GetName(), flight.Shots);
        flight.Phase = FlightPhase::Return;
    }

    if (!active || now >= flight.Deadline || flight.Phase == FlightPhase::Disembark)
        flight.Phase = FlightPhase::Return;

    uint32 const entry = team == TEAM_ALLIANCE ? NPC_ALLIANCE_GUNSHIP_CANNON : NPC_HORDE_GUNSHIP_CANNON;
    if (Unit* base = bot->GetVehicleBase())
    {
        if (base->GetEntry() != entry || !base->IsCreature() || base->GetTransport() != ship)
        {
            flight.Finish(now);
            return false;
        }

        if (flight.Phase == FlightPhase::Return || !base->IsAlive() || base->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE))
        {
            flight.Phase = FlightPhase::Return;
            WorldPacket exit;
            bot->GetSession()->HandleRequestVehicleExit(exit);
            return true;
        }

        if (flight.Phase != FlightPhase::Cannon)
        {
            flight.Phase = FlightPhase::Cannon;
            flight.Deadline = now + 120 * IN_MILLISECONDS;
            LOG_DEBUG("playerbots", "Isle {}: {} mans gunship cannon {} with spell {}, deck x {:.1f}",
                      island->GetInstanceID(), bot->GetName(), entry, base->ToCreature()->m_spells[0],
                      base->ToCreature()->GetTransportHomePosition().GetPositionX());
        }
        if (botAI->IsInVehicle(false, true) && bot->GetVehicle()->GetPassenger(0) == bot)
            FireGunshipCannon(island, bot, base->ToCreature(), plan);
        return true;
    }

    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == EFFECT_MOTION_TYPE)
        return true;

    GameObject* exit = ReturnPortal(ship);
    if (flight.Phase == FlightPhase::Jump && exit)
    {
        TryIsleJump(island, bot, ship, flight, entry);
        return true;
    }

    if (flight.Phase == FlightPhase::Deck && exit)
    {
        Creature* cannon = FindDeckCannon(ship, bot, entry);
        if (cannon && bot->GetExactDist(cannon) > INTERACTION_DISTANCE)
            CrossDeck(bot, cannon);
        else if (cannon && now >= flight.Retry)
        {
            flight.Retry = now + 2 * IN_MILLISECONDS;
            bot->StopMoving();
            cannon->HandleSpellClick(bot);
        }
        return true;
    }

    flight.Phase = FlightPhase::Return;
    // If the return portal repeatedly fails, use the same parachute and clearance checks above the hangar.
    if (!exit || (flight.ReturnAttempts >= 3 && now < flight.Retry + 30 * IN_MILLISECONDS))
    {
        TryIsleJump(island, bot, ship, flight, entry);
        return true;
    }

    if (!bot->IsWithinDistInMap(exit, exit->GetInteractionDistance()) ||
        (flight.ReturnAttempts && bot->GetExactDist(exit) > 1.5f))
    {
        // A ground movement order can resume as soon as the seat is released. Its old
        // world destination moves away from the ship, so never follow it across the deck.
        // Both the return pad and this spline use the ship's own coordinates.
        if (bot->HasUnitState(UNIT_STATE_NOT_MOVE) || bot->IsNonMeleeSpellCast(false) ||
            !bot->HasUnitMovementFlag(MOVEMENTFLAG_ONTRANSPORT) ||
            bot->m_movementInfo.transport.guid != ship->GetGUID() || exit->GetTransport() != ship)
            return true;

        Position const& goal = exit->m_movementInfo.transport.pos;
        if (!bot->movespline->Finalized() && bot->movespline->onTransport)
        {
            auto const end = bot->movespline->FinalDestination();
            if (goal.GetExactDist(end.x, end.y, end.z) < 1.0f)
                return true;
        }

        bot->GetMotionMaster()->Clear();
        bot->StopMoving();
        Movement::MoveSplineInit walk(bot);
        walk.DisableTransportPathTransformations();
        walk.MoveTo(goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ());
        walk.SetWalk(false);
        int32 const duration = walk.Launch();
        if (now >= flight.NextAimLog)
        {
            LOG_DEBUG("playerbots",
                      "Isle {}: {} crosses deck to portal from {:.1f} {:.1f} to {:.1f} {:.1f}, duration {}",
                      island->GetInstanceID(), bot->GetName(), bot->GetTransOffsetX(), bot->GetTransOffsetY(),
                      goal.GetPositionX(), goal.GetPositionY(), duration);
            flight.NextAimLog = now + 5 * IN_MILLISECONDS;
        }
        return true;
    }

    flight.Phase = FlightPhase::Disembark;
    ++flight.ReturnAttempts;
    flight.Retry = now + 4 * IN_MILLISECONDS;
    LOG_DEBUG("playerbots", "Isle {}: {} uses return portal {} after {} shots", island->GetInstanceID(), bot->GetName(),
              exit->GetEntry(), flight.Shots);
    UseIslePortal(bot, exit);
    return true;
}

bool IsleLaunchAction::isUseful()
{
    Battleground* bg = bot->GetBattleground();
    BattlegroundIC* island = bg ? bg->ToBattlegroundIC() : nullptr;
    Unit* base = bot->GetVehicleBase();
    return island && island->GetStatus() == STATUS_IN_PROGRESS && island->GetBgMap() == bot->GetMap() && base &&
           base->GetEntry() == NPC_CATAPULT && bot->IsAlive() && !botAI->HasGameClientMaster() &&
           !bot->IsBeingTeleported() && botAI->IsInVehicle(true) && botAI->IsInVehicle(false, true) &&
           bot->GetVehicle()->GetPassenger(0) == bot && !IsKeepOpen(island, bot->GetBgTeamId()) &&
           base->GetExactDist(CatapultRoute(bot->GetBgTeamId()).Start) <= 12.0f;
}

bool IsleLaunchAction::Execute(Event /*event*/)
{
    if (!isUseful())
        return false;

    Unit* base = bot->GetVehicleBase();
    SpellInfo const* launch = sSpellMgr->GetSpellInfo(LaunchSpell);
    if (!base || !launch || !base->HasSpell(LaunchSpell) || base->GetSpellHistory()->HasCooldown(LaunchSpell) ||
        base->IsNonMeleeSpellCast(false))
        return false;

    if (base->isMoving())
    {
        base->StopMoving();
        return true;
    }

    Position const& landing = CatapultRoute(bot->GetBgTeamId()).Landing;
    float const floor =
        bot->GetMap()->GetHeight(landing.GetPositionX(), landing.GetPositionY(), landing.GetPositionZ() + 3.0f);
    if (!std::isfinite(floor) || std::abs(floor - landing.GetPositionZ()) > 2.0f)
        return false;

    // Launch targets seat zero. The normal spell script handles the exit and fall protection.
    base->SetFacingTo(base->GetAngle(landing.GetPositionX(), landing.GetPositionY()));
    SpellCastTargets targets;
    targets.SetSrc(base->GetPositionX(), base->GetPositionY(), base->GetPositionZ());
    targets.SetDst(landing.GetPositionX(), landing.GetPositionY(), floor, 0.0f, bot->GetMapId());
    targets.SetSpeed(50.0f);
    targets.SetElevation(1.18f);
    BattlegroundIC* island = bot->GetBattleground()->ToBattlegroundIC();
    if (base->CastSpell(targets, launch, nullptr, TRIGGERED_NONE) != SPELL_CAST_OK)
        return false;

    IsleSiegePlan::Get(island, bot->GetBgTeamId()).PrepareLanding(island, bot, landing);
    context->GetValue<PositionMap&>("position")->Get()["bg objective"].Reset();
    return true;
}

bool IsleEscortAction::isUseful()
{
    BattlegroundIC* island = GetSiegeMap(bot, botAI, true);
    if (!island || EnterVehicleAction::GetIsleAssignment(bot))
        return false;
    auto const& plan = IsleSiegePlan::Get(island, bot->GetBgTeamId());
    return plan.Escort(bot->GetGUID()) || plan.Depot(island, bot) || plan.MeetsConvoy(bot->GetGUID());
}

bool IsleEscortAction::Execute(Event /*event*/)
{
    BattlegroundIC* island = GetSiegeMap(bot, botAI, true);
    if (!island || bot->GetTransport() || EnterVehicleAction::GetIsleAssignment(bot) ||
        PlayerHasFlag::IsCapturingFlag(bot) || bot->HasAura(CarrySeaforium) || bot->HasAura(CarryHugeSeaforium))
        return false;

    auto const& plan = IsleSiegePlan::Get(island, bot->GetBgTeamId());
    auto meetConvoy = [&]()
    {
        if (bot->IsInCombat() || bot->GetVictim() || botAI->GetState() == BOT_STATE_COMBAT)
            return false;
        Position const goal = plan.MeetingPoint();
        float const distance = bot->GetExactDist(goal);
        if (distance < 10.0f)
            return true;
        if (!bot->IsMounted() && distance > 40.0f && botAI->DoSpecificAction("check mount state", Event(), true))
            return true;
        return MoveTo(bot->GetMapId(), goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(), false, false,
                      false, true, MovementPriority::MOVEMENT_COMBAT) ||
               bot->isMoving();
    };
    if (plan.MeetsConvoy(bot->GetGUID()) && plan.Target(island))
        return meetConvoy();
    if (GameObject* banner = plan.Depot(island, bot))
    {
        if (bot->IsInCombat() || bot->GetVictim() || botAI->GetState() == BOT_STATE_COMBAT)
            return false;
        if (bot->GetExactDist(banner) < 12.0f)
        {
            if (bot->isMoving() && bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
                bot->StopMoving();
            return true;
        }
        if (!bot->IsMounted() && bot->GetExactDist(banner) > 45.0f &&
            botAI->DoSpecificAction("check mount state", Event(), true))
            return true;
        return MoveNear(banner, 6.0f, MovementPriority::MOVEMENT_COMBAT) || bot->isMoving();
    }
    ObjectGuid const guid = plan.Escort(bot->GetGUID());
    Creature* vehicle = guid ? bot->GetMap()->GetCreature(guid) : nullptr;
    if (!IsSiegeVehicle(vehicle) || !vehicle->IsAlive() || !vehicle->IsFriendlyTo(bot) || !vehicle->GetVehicleKit() ||
        !vehicle->GetVehicleKit()->GetPassenger(0) || !bot->IsWithinDistInMap(vehicle, EscortRange))
        return false;

    // Close the last mounted stretch before taking a fight on the edge of the escort leash.
    if (bot->IsMounted() && !bot->IsInCombat() && !bot->GetVictim() && !vehicle->getAttackers().empty() &&
        bot->GetExactDist(vehicle) > 12.0f && bot->GetExactDist(vehicle) <= EscortLeash)
        return MoveNear(vehicle, 3.0f, MovementPriority::MOVEMENT_COMBAT) || bot->isMoving();

    // Meet close attackers at the vehicle. Do not chase a ranged attacker away from the convoy.
    if (Unit* nearest = ConvoyThreat(bot, vehicle))
    {
        if (bot->GetVictim() == nearest || AI_VALUE(Unit*, "current target") == nearest)
            return false;

        bool const mounted = bot->IsMounted();
        nearest = IsleSiege::PrepareGroundAttack(bot, nearest);
        if (!nearest)
            return false;

        std::string const name = nearest->GetName();
        float const distance = bot->GetExactDist(nearest);
        if (!Attack(nearest))
            return false;

        LOG_DEBUG("playerbots", "Isle {}: {} protects vehicle {} against {} at {:.1f} yards, dismounted {}",
                  bot->GetInstanceId(), bot->GetName(), guid.GetCounter(), name, distance, mounted);
        return true;
    }

    if (bot->IsInCombat() || botAI->GetState() == BOT_STATE_COMBAT)
        return CanCloseConvoyGap(bot, vehicle) && !AI_VALUE(Unit*, "current target") &&
               bot->GetExactDist(vehicle) > 8.0f &&
               (MoveNear(vehicle, 3.0f, MovementPriority::MOVEMENT_COMBAT) || bot->isMoving());

    // A guard already ahead on the docks route should not double back to a distant driver.
    if (plan.Target(island) && vehicle->GetPositionY() > -550.0f && bot->GetExactDist(vehicle) > EscortSupportRange &&
        (vehicle->GetEntry() == NPC_GLAIVE_THROWER_A || vehicle->GetEntry() == NPC_GLAIVE_THROWER_H) &&
        bot->GetExactDist(plan.MeetingPoint()) < vehicle->GetExactDist(plan.MeetingPoint()))
        return meetConvoy();
    // A stop at each sampled position lets the vehicle pull away before the next decision.
    // Follow the current ground segment, without crossing a turn or retaining a follow generator.
    auto const* path = vehicle->movespline;
    if (!path->Finalized() && !path->onTransport && path->Initialized() &&
        bot->GetExactDist(vehicle) <= EscortSupportRange)
    {
        auto const next = path->CurrentDestination();
        Position const destination{next.x, next.y, next.z};
        Position lead = vehicle->GetPosition();
        float const gap = lead.GetExactDist2d(destination);
        if (gap > 3.0f && std::abs(destination.GetPositionZ() - lead.GetPositionZ()) < 12.0f)
        {
            if (!bot->IsMounted() && !bot->GetVictim() && bot->GetExactDist(vehicle) > 15.0f &&
                botAI->DoSpecificAction("check mount state", Event(), true))
                return true;
            vehicle->MovePositionToFirstCollision(lead, std::min(gap, 9.0f),
                                                  lead.GetAngle(&destination) - vehicle->GetOrientation());
            if (bot->GetExactDist(lead) <= 3.0f ||
                MoveTo(bot->GetMapId(), lead.GetPositionX(), lead.GetPositionY(), lead.GetPositionZ(), false, false,
                       false, true, MovementPriority::MOVEMENT_COMBAT))
                return true;
        }
    }
    if (bot->GetExactDist(vehicle) <= 8.0f)
    {
        if (bot->isMoving() && bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
            bot->StopMoving();
        return true;
    }

    if (!bot->IsMounted() && !bot->GetVictim() && bot->GetExactDist(vehicle) > 23.0f &&
        botAI->DoSpecificAction("check mount state", Event(), true))
        return true;

    return MoveNear(vehicle, 3.0f, MovementPriority::MOVEMENT_COMBAT) || bot->isMoving();
}

bool IsleInterceptAction::isUseful()
{
    BattlegroundIC* island = GetSiegeMap(bot, botAI);
    return island && !bot->IsInCombat() && !bot->GetVictim() && !bot->GetTransport() &&
           IsleSiegePlan::Get(island, bot->GetBgTeamId()).Intercept(bot->GetGUID());
}

bool IsleInterceptAction::Execute(Event /*event*/)
{
    BattlegroundIC* island = GetSiegeMap(bot, botAI);
    if (!island || bot->IsInCombat() || bot->GetVictim() || bot->GetTransport() ||
        EnterVehicleAction::GetIsleAssignment(bot) || bot->HasAura(CarrySeaforium) ||
        bot->HasAura(CarryHugeSeaforium) || PlayerHasFlag::IsCapturingFlag(bot))
        return false;

    TeamId const enemy = bot->GetBgTeamId() == TEAM_ALLIANCE ? TEAM_HORDE : TEAM_ALLIANCE;
    if (IsKeepOpen(island, enemy))
        return false;

    ObjectGuid const guid = IsleSiegePlan::Get(island, bot->GetBgTeamId()).Intercept(bot->GetGUID());
    Creature* vehicle = guid ? bot->GetMap()->GetCreature(guid) : nullptr;
    if (!IsSiegeVehicle(vehicle) || !vehicle->GetVehicleKit() || !vehicle->IsAlive() ||
        bot->GetExactDist(vehicle) > InterceptRange || !bot->CanSeeOrDetect(vehicle) ||
        !bot->IsValidAttackTarget(vehicle))
        return false;
    Unit* driver = vehicle->GetVehicleKit()->GetPassenger(0);
    if (!driver || !driver->IsPlayer() || driver->ToPlayer()->GetBgTeamId() != enemy || !bot->IsWithinLOSInMap(vehicle))
        return false;

    Unit* target = IsleSiege::PrepareGroundAttack(bot, vehicle);
    if (!target || !target->GetVehicleKit() || !target->GetVehicleKit()->GetPassenger(0))
        return false;

    uint32 const entry = target->GetEntry();
    float const distance = bot->GetExactDist(target);
    if (!Attack(target))
        return false;

    LOG_DEBUG("playerbots", "Isle {}: {} intercepts vehicle {} entry {} at {:.1f} yards", bot->GetInstanceId(),
              bot->GetName(), guid.GetCounter(), entry, distance);
    return true;
}

bool IsleBombAction::isUseful()
{
    BattlegroundIC* island = GetSiegeMap(bot, botAI, true);
    if (!island || EnterVehicleAction::GetIsleAssignment(bot))
        return false;

    auto& plan = IsleSiegePlan::Get(island, bot->GetBgTeamId());
    if (auto const* retreat = plan.Retreat(bot->GetGUID()))
        return !bot->IsInCombat() || bot->GetExactDist2d(retreat->origin) < BombClearance;
    return !bot->IsInCombat() && !bot->IsNonMeleeSpellCast(false) &&
           (bot->HasAura(CarrySeaforium) || bot->HasAura(CarryHugeSeaforium) || plan.Supply(bot->GetGUID()));
}

bool IsleBombAction::Execute(Event /*event*/)
{
    BattlegroundIC* island = GetSiegeMap(bot, botAI, true);
    if (!island || EnterVehicleAction::GetIsleAssignment(bot))
        return false;

    auto& plan = IsleSiegePlan::Get(island, bot->GetBgTeamId());
    GameObject* gate = plan.Target(island);
    if (!gate)
        return false;

    uint32 const now = island->GetStartTime();
    ObjectGuid const guid = bot->GetGUID();
    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == EFFECT_MOTION_TYPE)
        return true;

    // A failed item use can leave the carry aura up. Still leave the gate before trying again.
    if (auto const* retreat = plan.Retreat(guid))
    {
        bool const fighting = bot->IsInCombat();
        if (fighting)
        {
            float const displacement = bot->GetExactDist2d(retreat->origin);
            if (displacement >= BombClearance || displacement + 2.0f >= retreat->origin.GetExactDist2d(retreat->cover))
                return false;
        }

        Position const& goal = fighting ? retreat->cover : retreat->destination;
        if (bot->GetExactDist(goal) <= (fighting ? 2.0f : 5.0f))
            return false;
        bool const moved =
            MoveTo(bot->GetMapId(), goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(), false, false, false,
                   true, fighting ? MovementPriority::MOVEMENT_FORCED : MovementPriority::MOVEMENT_COMBAT);
        if (moved && fighting)
            LOG_DEBUG("playerbots", "Isle {}: {} retreats in combat from seaforium at {:.1f} yards",
                      island->GetInstanceID(), bot->GetName(), bot->GetExactDist2d(retreat->origin));
        return moved || bot->isMoving();
    }

    if (bot->IsInCombat() || bot->IsNonMeleeSpellCast(false))
        return false;

    bool const huge = bot->HasAura(CarryHugeSeaforium);
    if (!huge && !bot->HasAura(CarrySeaforium))
    {
        ObjectGuid const pileGuid = plan.Supply(guid);
        GameObject* pile = pileGuid ? bot->GetMap()->GetGameObject(pileGuid) : nullptr;
        if (!pile || !pile->isSpawned() || pile->getLootState() != GO_READY || plan.WaitForPickup(guid, now) ||
            !pile->InSamePhase(bot))
            return false;

        if (bot->GetExactDist(pile) > 85.0f)
            return false;

        if (!bot->IsWithinDistInMap(pile, pile->GetInteractionDistance()))
            return MoveTo(bot->GetMapId(), pile->GetPositionX(), pile->GetPositionY(), pile->GetPositionZ(), false,
                          false, false, true, MovementPriority::MOVEMENT_FORCED) ||
                   bot->isMoving();

        if (bot->IsMounted())
        {
            WorldPacket cancel;
            bot->GetSession()->HandleCancelMountAuraOpcode(cancel);
            return true;
        }

        plan.DelayPickup(guid, now);
        bot->StopMoving();
        LOG_DEBUG("playerbots", "Isle {}: {} attempts to collect seaforium from {}", island->GetInstanceID(),
                  bot->GetName(), pile->GetEntry());
        WorldPacket use(CMSG_GAMEOBJ_USE);
        use << pileGuid;
        bot->GetSession()->HandleGameObjectUseOpcode(use);
        return true;
    }

    GameObject* inside = huge ? plan.InsideGate(island, bot) : nullptr;
    if (inside)
        gate = inside;

    if (bot->GetExactDist(gate) > 8.0f)
    {
        Position approach = gate->GetPosition();
        if (huge)
        {
            Position const& side = inside ? CatapultRoute(bot->GetBgTeamId()).Landing : plan.Park();
            float const angle = gate->GetAngle(&side);
            approach.m_positionX += 4.0f * std::cos(angle);
            approach.m_positionY += 4.0f * std::sin(angle);
        }
        return MoveTo(bot->GetMapId(), approach.GetPositionX(), approach.GetPositionY(), approach.GetPositionZ(), false,
                      false, false, true, MovementPriority::MOVEMENT_COMBAT) ||
               bot->isMoving();
    }

    Position escape = plan.Park();
    if (inside)
    {
        escape = CatapultRoute(bot->GetBgTeamId()).Landing;
        uint32 const pile =
            bot->GetBgTeamId() == TEAM_ALLIANCE ? BG_IC_GO_HUGE_SEAFORIUM_BOMBS_H_1 : BG_IC_GO_HUGE_SEAFORIUM_BOMBS_A_1;
        if (GameObject* supply = island->GetBGObject(pile))
            escape = supply->GetPosition();
    }
    // Mounted couriers can get here before the pickup debounce expires. Item and spell checks govern placement.
    bot->StopMoving();
    if (bot->IsMounted())
    {
        WorldPacket cancel;
        bot->GetSession()->HandleCancelMountAuraOpcode(cancel);
    }

    Item* bomb = bot->GetItemByEntry(huge ? HugeSeaforium : Seaforium);
    uint32 const spell = bomb ? bomb->GetTemplate()->Spells[0].SpellId : 0;
    bool const usable = bomb && bot->CanUseItem(bomb) == EQUIP_ERR_OK;
    bool const cooldown = spell && bot->GetSpellHistory()->HasCooldown(spell);
    plan.Evacuate(bot, escape, now);
    if (bot->IsMounted() || !usable || !spell || cooldown)
    {
        LOG_DEBUG("playerbots",
                  "Isle {}: {} leaves gate without placing seaforium, spell {}, usable {}, mounted {}, cooldown {}",
                  island->GetInstanceID(), bot->GetName(), spell, usable, bot->IsMounted(), cooldown);
        return true;
    }

    // The core places seaforium at the caster. The carry aura is a separate item spell.
    bot->SetFacingToObject(gate);
    LOG_DEBUG("playerbots", "Isle {}: {} requests seaforium spell {} at gate {} (distance {:.1f}, inside {})",
              island->GetInstanceID(), bot->GetName(), spell, gate->GetEntry(), bot->GetExactDist(gate), bool(inside));
    WorldPacket use(CMSG_USE_ITEM);
    use << bomb->GetBagSlot() << bomb->GetSlot() << uint8(1) << spell << bomb->GetGUID() << uint32(0) << uint8(0)
        << uint32(TARGET_FLAG_NONE);
    bot->GetSession()->HandleUseItemOpcode(use);
    return true;
}

ObjectGuid EnterVehicleAction::GetIsleAssignment(Player* player)
{
    auto const* assignments = player->GetMap()->CustomData.Get<IsleVehicleAssignments>(IsleAssignmentsKey);
    return assignments ? assignments->Find(player->GetGUID()) : ObjectGuid::Empty;
}

bool EnterVehicleAction::Execute(Event event)
{
    // do not switch vehicles yet
    if (bot->GetVehicle())
        return false;

    Player* master = botAI->GetMaster();
    // Triggered by a chat command
    if (event.getOwner() && master && master->GetTarget())
    {
        Unit* vehicleBase = botAI->GetUnit(master->GetTarget());
        if (!vehicleBase)
            return false;
        Vehicle* veh = vehicleBase->GetVehicleKit();
        if (vehicleBase->IsVehicle() && veh && veh->GetAvailableSeatCount())
        {
            return EnterVehicle(vehicleBase, false);
        }
        return false;
    }

    Battleground* bg = bot->GetBattleground();
    if (BattlegroundIC* island = bg ? bg->ToBattlegroundIC() : nullptr)
    {
        if (island->GetStatus() != STATUS_IN_PROGRESS || island->GetBgMap() != bot->GetMap())
            return false;

        auto* assignments = bot->GetMap()->CustomData.GetDefault<IsleVehicleAssignments>(IsleAssignmentsKey);
        assignments->Refresh(island);
        ObjectGuid const guid = assignments->Find(bot->GetGUID());
        if (!guid || !CanDrive(bot))
            return false;

        Creature* vehicle = bot->GetMap()->GetCreature(guid);
        if (!IsAvailable(vehicle) || !vehicle->IsFriendlyTo(bot) || !vehicle->InSamePhase(bot))
            return false;

        uint32 const entry = vehicle->GetEntry();
        bool const docks = entry == NPC_GLAIVE_THROWER_H || entry == NPC_GLAIVE_THROWER_A || entry == NPC_CATAPULT;
        TeamId const team = bot->GetBgTeamId();
        if (island->GetNodeState(docks ? NODE_TYPE_DOCKS : NODE_TYPE_WORKSHOP) !=
                (team == TEAM_ALLIANCE ? NODE_STATE_CONTROLLED_A : NODE_STATE_CONTROLLED_H) ||
            IsKeepOpen(island, team))
            return false;

        if (!bot->IsWithinDistInMap(vehicle, INTERACTION_DISTANCE))
            return MoveTo(bot->GetMapId(), vehicle->GetPositionX(), vehicle->GetPositionY(), vehicle->GetPositionZ(),
                          false, false, false, true, MovementPriority::MOVEMENT_COMBAT) ||
                   bot->isMoving();

        if (entry == NPC_CATAPULT)
            assignments->ReserveCatapult(bot, island->GetStartTime());

        if (!EnterVehicle(vehicle, false))
            return false;

        context->GetValue<PositionMap&>("position")->Get()["bg objective"].Reset();
        return true;
    }

    GuidVector npcs = AI_VALUE(GuidVector, "nearest vehicles");
    for (GuidVector::iterator i = npcs.begin(); i != npcs.end(); i++)
    {
        Unit* vehicleBase = botAI->GetUnit(*i);
        if (!vehicleBase)
            continue;

        if (vehicleBase->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE))
            continue;

        // dont let them get in the cannons as they'll stay forever and do nothing useful
        // dont let them in catapult they cant use them at all
        if (NPC_KEEP_CANNON == vehicleBase->GetEntry() || NPC_CATAPULT == vehicleBase->GetEntry())
            continue;

        if (!vehicleBase->IsFriendlyTo(bot))
            continue;

        if (!vehicleBase->GetVehicleKit()->GetAvailableSeatCount())
            continue;

        // this will avoid adding passengers (which dont really do much for the IOC vehicles which is the only place
        // this code is used)
        if (vehicleBase->GetVehicleKit()->IsVehicleInUse())
            continue;

        if (EnterVehicle(vehicleBase, true))
            return true;
    }

    return false;
}

bool EnterVehicleAction::EnterVehicle(Unit* vehicleBase, bool moveIfFar)
{
    float dist = ServerFacade::instance().GetDistance2d(bot, vehicleBase);
    if (dist > 40.0f)
        return false;

    if (dist > INTERACTION_DISTANCE && !moveIfFar)
        return false;

    if (dist > INTERACTION_DISTANCE)
        return MoveTo(vehicleBase);
    // Use HandleSpellClick instead of Unit::EnterVehicle to handle special vehicle script (ulduar)
    vehicleBase->HandleSpellClick(bot);

    if (!bot->IsOnVehicle(vehicleBase))
        return false;

    // a siege position is only for the vehicle it was set for: the tactics set one for this vehicle
    PositionMap& posMap = context->GetValue<PositionMap&>("position")->Get();
    posMap["bg siege"].Reset();

    // dismount because bots can enter vehicle on mount
    WorldPacket emptyPacket;
    bot->GetSession()->HandleCancelMountAuraOpcode(emptyPacket);
    return true;
}

namespace
{
bool CanSaveDepot(BattlegroundIC* island, Player* bot)
{
    Unit* base = bot->GetVehicleBase();
    if (!IsSiegeVehicle(base) || !base->HealthBelowPct(20) || !base->getAttackers().empty() || !bot->GetVehicle() ||
        bot->GetVehicle()->GetPassenger(0) != bot)
        return false;

    TeamId const enemy = bot->GetBgTeamId() == TEAM_ALLIANCE ? TEAM_HORDE : TEAM_ALLIANCE;
    for (auto node : {NODE_TYPE_WORKSHOP, NODE_TYPE_DOCKS})
    {
        // The contested icon can still show the previous team after a neutral flag changes hands.
        ICNodePoint const& point = island->GetICNodePoint(node);
        if (!point.needChange || point.faction != enemy)
            continue;

        GameObject* flag =
            island->GetBGObject(node == NODE_TYPE_WORKSHOP ? BG_IC_GO_WORKSHOP_BANNER : BG_IC_GO_DOCKS_BANNER);
        if (flag && bot->IsWithinDistInMap(flag, INTERACTION_DISTANCE))
            return true;
    }

    return false;
}
}  // namespace

bool LeaveVehicleAction::Execute(Event event)
{
    Vehicle* myVehicle = bot->GetVehicle();
    if (!myVehicle)
        return false;

    Battleground* bg = bot->GetBattleground();
    BattlegroundIC* island = bg ? bg->ToBattlegroundIC() : nullptr;
    if (!event.getOwner() && island)
    {
        if (island->GetStatus() != STATUS_IN_PROGRESS || botAI->HasGameClientMaster())
            return false;

        if (myVehicle->GetBase() && myVehicle->GetBase()->GetEntry() == NPC_KEEP_CANNON)
        {
            auto const& defense = IsleSiegePlan::Get(island, bot->GetBgTeamId()).Defense();
            if (defense.Gunner == bot->GetGUID() && defense.Cannon == myVehicle->GetBase()->GetGUID() &&
                island->GetStartTime() < defense.Deadline)
                return false;
        }

        auto const* assignments = bot->GetMap()->CustomData.Get<IsleVehicleAssignments>(IsleAssignmentsKey);
        bool const expired = myVehicle->GetBase() && myVehicle->GetBase()->GetEntry() == NPC_CATAPULT && assignments &&
                             assignments->TripExpired(bot->GetGUID(), island->GetStartTime());
        if (!expired && !IsKeepOpen(island, bot->GetBgTeamId()) && !CanSaveDepot(island, bot))
            return false;
    }

    VehicleSeatEntry const* seat = myVehicle->GetSeatForPassenger(bot);
    if (!seat || !seat->CanEnterOrExit())
        return false;

    WorldPacket p;
    bot->GetSession()->HandleRequestVehicleExit(p);
    if (island && !bot->GetVehicle())
    {
        auto* assignments = bot->GetMap()->CustomData.GetDefault<IsleVehicleAssignments>(IsleAssignmentsKey);
        assignments->Release(bot->GetGUID(), island->GetStartTime());
        PositionMap& positions = context->GetValue<PositionMap&>("position")->Get();
        positions["bg siege"].Reset();
        positions["bg objective"].Reset();
    }

    return true;
}
