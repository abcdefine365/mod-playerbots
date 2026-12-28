/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "TOCActions.h"

#include <algorithm>
#include <cmath>
#include <list>

#include "AttackersValue.h"
#include "CellImpl.h"
#include "DungeonMount.h"
#include "EquipAction.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Group.h"
#include "InstanceScript.h"
#include "Map.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "Opcodes.h"
#include "Playerbots.h"
#include "Position.h"
#include "SpellMgr.h"
#include "TOCTriggers.h"
#include "ThreatHelpers.h"
#include "Timer.h"
#include "Vehicle.h"

namespace
{
constexpr uint32 JOUST_IDLE_SCAN_MS = 500;
constexpr float JOUST_SCAN_RANGE = 60.0f;
constexpr float JOUST_THRUST_RANGE = 6.0f;
constexpr float JOUST_CHARGE_MIN = 8.0f;
constexpr float JOUST_CHARGE_MAX = 25.0f;
constexpr float JOUST_CHARGE_IDEAL = 14.0f;
constexpr float JOUST_FLEE_DISTANCE = 20.0f;
constexpr float JOUST_FLEE_LANE = static_cast<float>(M_PI) / 5.0f;
constexpr float JOUST_FLEE_CONE = static_cast<float>(M_PI) / 6.0f;
constexpr float JOUST_FLEE_ARRIVAL = 2.0f;
constexpr uint32 JOUST_FLEE_TIMEOUT_MS = 3000;
constexpr float JOUST_TRAMPLE_RANGE = 3.0f;
constexpr uint32 JOUST_DEFEND_CHECK_MS = 1000;
constexpr float JOUST_KITE_RADIUS = 12.0f;
constexpr float JOUST_KITE_RING_GAP = 3.0f;
constexpr uint8 JOUST_KITE_RINGS = 3;
constexpr float JOUST_KITE_ARC = 12.0f;
constexpr float JOUST_MOVE_REFRESH_DIST = 5.0f;
constexpr uint32 JOUST_MOVE_REFRESH_MS = 750;
constexpr float ARENA_RADIUS = 42.0f;
constexpr float ARENA_MARGIN = 3.0f;
constexpr uint8 DEFEND_MAX_STACKS = 3;

Position const ARENA_CENTER = {748.309f, 619.448f, 411.3f};

bool OnArenaFloor(float x, float y)
{
    // After a wipe, the entrance puts the party just inside the east gate.
    return ARENA_CENTER.GetExactDist2d(x, y) <= ARENA_RADIUS + ARENA_MARGIN ||
           (x >= 790.0f && x <= 806.0f && y >= 613.0f && y <= 626.0f);
}

// DisableMgr excludes map 650 from pathfinding. Keep on-foot movement on the visible arena floor.
bool ArenaStep(PlayerbotAI* ai, Position const& goal)
{
    Player* player = ai->GetBot();
    // The champion chest can leave the tank two yards above the arena floor.
    InstanceScript* instance = player->GetInstanceScript();
    uint32 const stage = instance ? instance->GetData(Trial::Progress) : 0;
    bool const onChest = player->GetMapId() == Trial::MapId &&
                         (stage == Trial::ChampionsDead || stage == Trial::ArgentChallengeDone) &&
                         player->GetExactDist2d(ARENA_CENTER) < 7.0f &&
                         player->GetPositionZ() > ARENA_CENTER.GetPositionZ();
    float const floorTolerance = onChest ? 3.0f : 1.5f;
    if (player->GetMapId() != Trial::MapId || !player->IsAlive() || player->IsInCombat() || player->GetVehicle() ||
        player->GetTransport() || player->IsFlying() || player->IsFalling() || !player->IsStandState() ||
        player->IsNonMeleeSpellCast(false) || !ai->CanMove() ||
        // A knockback can leave a player just beyond the rail. Only allow a step back inside.
        (!OnArenaFloor(player->GetPositionX(), player->GetPositionY()) &&
         (player->GetExactDist2d(ARENA_CENTER) > ARENA_RADIUS + ARENA_MARGIN + 8.0f ||
          goal.GetExactDist2d(ARENA_CENTER) > 1.0f)) ||
        goal.GetExactDist2d(ARENA_CENTER) > ARENA_RADIUS + ARENA_MARGIN ||
        std::abs(player->GetPositionZ() - ARENA_CENTER.GetPositionZ()) > floorTolerance ||
        std::abs(goal.GetPositionZ() - ARENA_CENTER.GetPositionZ()) > 1.5f)
        return false;

    if (player->isMoving() || !player->movespline->Finalized())
        return true;

    float const distance = player->GetExactDist2d(goal);
    if (distance < 0.5f)
        return false;

    float const bearing = player->GetAngle(&goal);
    for (float offset : {0.0f, 0.55f, -0.55f, 1.05f, -1.05f})
    {
        // The champions' chest spawns in the center. Take a short side step around its collision.
        float const step = offset == 0.0f ? std::min(distance, 8.0f) : std::min(distance * 0.5f, 4.0f);
        float const dx = step * std::cos(bearing + offset);
        float const dy = step * std::sin(bearing + offset);
        float const z = player->GetPositionZ();
        // These are explicit world-height probes. GetMapHeight would add player height
        // again and exhaust the five-yard search when the player is on the chest.
        float const mid = player->GetMap()->GetHeight(player->GetPhaseMask(),
            player->GetPositionX() + 0.5f * dx, player->GetPositionY() + 0.5f * dy, z + 2.0f, true, 5.0f);
        float const x = player->GetPositionX() + dx;
        float const y = player->GetPositionY() + dy;
        float const floor = player->GetMap()->GetHeight(player->GetPhaseMask(), x, y, z + 2.0f, true, 5.0f);
        if (!std::isfinite(mid) || !std::isfinite(floor) || std::abs(mid - z) > floorTolerance ||
            std::abs(mid - ARENA_CENTER.GetPositionZ()) > 1.5f || std::abs(floor - mid) > 1.5f ||
            std::abs(floor - ARENA_CENTER.GetPositionZ()) > 1.5f || !OnArenaFloor(x, y) ||
            !player->IsWithinLOS(x, y, floor + 1.0f))
            continue;

        player->GetMotionMaster()->MovePoint(0, Position(x, y, floor), FORCED_MOVEMENT_RUN, 0.0f, false, false);
        return true;
    }
    return false;
}

uint32 FactionMountEntry(Player* bot)
{
    return bot->GetTeamId() == TEAM_HORDE ? NPC_ARGENT_BATTLEWORG : NPC_ARGENT_WARHORSE;
}

bool IsEntryIn(std::vector<uint32> const& entries, uint32 entry)
{
    return std::find(entries.begin(), entries.end(), entry) != entries.end();
}

enum JoustSpellSlot : uint8
{
    JOUST_SPELL_DEFEND,
    JOUST_SPELL_CHARGE,
    JOUST_SPELL_THRUST,
    JOUST_SPELL_SHIELD_BREAKER
};

char const* const JOUST_SPELL_NAMES[] = {"Defend", "Charge", "Thrust", "Shield-Breaker"};

uint32 CooldownLeft(Unit* vehicleBase, uint32 spellId)
{
    Creature* creature = vehicleBase->ToCreature();
    return creature ? creature->GetSpellHistory()->GetRemainingCooldown(spellId) : 0;
}

void ExtendCooldown(Unit* vehicleBase, uint32 spellId, uint32 duration)
{
    if (spellId && duration > CooldownLeft(vehicleBase, spellId))
        vehicleBase->GetSpellHistory()->AddCooldown(spellId, 0, Milliseconds(duration));
}

bool IsShielded(Unit* unit) { return unit->HasAura(SPELL_BOSS_DEFEND) || unit->HasAura(SPELL_MINIONS_DEFEND); }

uint8 DefendStacks(Unit* unit)
{
    Aura* aura = unit->GetAura(SPELL_DEFEND);
    return aura ? aura->GetStackAmount() : 0;
}

class JoustCreatureCheck
{
public:
    bool operator()(Creature* creature) const
    {
        return IsEntryIn(availableTargets, creature->GetEntry()) && creature->IsAlive() &&
               creature->GetExactDist2d(ARENA_CENTER) <= JOUST_SCAN_RANGE;
    }
};
}  // namespace

bool ToCLanceAction::Execute(Event /*event*/)
{
    if (bot->GetVehicle() || !Trial::IsJoust(bot) || Trial::HasLanceEquipped(bot))
        return false;

    if (Item* lance = Trial::CarriedLance(bot))
    {
        Item* main = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND);
        Item* off = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);
        mainHand = main ? main->GetGUID() : ObjectGuid::Empty;
        offHand = off ? off->GetGUID() : ObjectGuid::Empty;
        bot->SwapItem(lance->GetPos(), (INVENTORY_SLOT_BAG_0 << 8) | EQUIPMENT_SLOT_MAINHAND);
        remembered = Trial::HasLanceEquipped(bot);
        return remembered;
    }

    GameObject* rack = bot->FindNearestGameObject(OBJECT_LANCE_RACK, 100.0f);
    if (!rack || !rack->isSpawned() || bot->IsNonMeleeSpellCast(false))
        return false;

    ItemPosCountVec space;
    if (bot->CanStoreNewItem(NULL_BAG, NULL_SLOT, space, ITEM_LANCE, 1) != EQUIP_ERR_OK)
        return false;

    // The rack's solid model can hide its own origin. The normal use handler checks interaction range.
    if (!rack->IsWithinDistInMap(bot, rack->GetInteractionDistance()))
        return MoveTo(rack, 1.5f);

    botAI->RemoveShapeshift();
    bot->GetMotionMaster()->Clear();
    bot->StopMoving();
    WorldPacket use(CMSG_GAMEOBJ_USE);
    use << rack->GetGUID();
    bot->GetSession()->HandleGameObjectUseOpcode(use);
    botAI->SetNextCheckDelay(1000);
    return true;
}

bool ToCLanceAction::RestoreWeapons(Event event)
{
    Item* main = remembered && mainHand ? bot->GetItemByGuid(mainHand) : nullptr;
    if (main && Player::IsInventoryPos(main->GetPos()))
        bot->SwapItem(main->GetPos(), (INVENTORY_SLOT_BAG_0 << 8) | EQUIPMENT_SLOT_MAINHAND);
    else if (remembered && !mainHand)
    {
        Item* lance = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND);
        ItemPosCountVec space;
        if (lance && bot->CanStoreItem(NULL_BAG, NULL_SLOT, space, lance) == EQUIP_ERR_OK && !space.empty())
            bot->SwapItem(lance->GetPos(), space.front().pos);
    }
    else
    {
        // A reconnect can discard the action context that recorded the original weapon.
        EquipUpgradeAction(botAI).Execute(event);
    }

    if (Trial::HasLanceEquipped(bot))
        return false;

    if (remembered && offHand && !bot->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND))
        if (Item* off = bot->GetItemByGuid(offHand); off && Player::IsInventoryPos(off->GetPos()))
            bot->SwapItem(off->GetPos(), (INVENTORY_SLOT_BAG_0 << 8) | EQUIPMENT_SLOT_OFFHAND);

    remembered = false;
    return true;
}

bool ToCUELanceAction::Execute(Event event)
{
    InstanceScript* instance = bot->GetMapId() == Trial::MapId ? bot->GetInstanceScript() : nullptr;
    if (!instance || instance->GetData(Trial::Progress) < Trial::Dismounted || bot->GetVehicle() ||
        !Trial::HasLanceEquipped(bot))
        return false;

    auto* lance = dynamic_cast<ToCLanceAction*>(botAI->GetAiObjectContext()->GetAction("toc lance"));
    return lance && lance->RestoreWeapons(event);
}

void ToCMountedAction::ScanArena(std::vector<Unit*>& hostiles, std::vector<Unit*>& walking)
{
    std::vector<Creature*> creatures;
    JoustCreatureCheck check;
    Acore::CreatureListSearcher<JoustCreatureCheck> searcher(bot, creatures, check);
    Cell::VisitObjects(ARENA_CENTER.GetPositionX(), ARENA_CENTER.GetPositionY(), bot->GetMap(), searcher,
                       JOUST_SCAN_RANGE);

    for (Creature* creature : creatures)
    {
        if (IsEntryIn(availableChampions, creature->GetEntry()) &&
            !creature->GetUInt32Value(UNIT_FIELD_MOUNTDISPLAYID) && creature->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE))
            walking.push_back(creature);
        else if (!creature->HasFlag(UNIT_FIELD_FLAGS, UNIT_FLAG_NON_ATTACKABLE | UNIT_FLAG_NON_ATTACKABLE_2 |
                                                          UNIT_FLAG_IMMUNE_TO_PC | UNIT_FLAG_NOT_SELECTABLE))
            hostiles.push_back(creature);
    }
}

Unit* ToCMountedAction::FindJoustTarget(std::vector<Unit*>& hostiles)
{
    std::sort(hostiles.begin(), hostiles.end(),
              [](Unit* a, Unit* b)
              {
                  if (a->GetHealth() != b->GetHealth())
                      return a->GetHealth() < b->GetHealth();

                  return a->GetGUID() < b->GetGUID();
              });

    for (Unit* unit : hostiles)
    {
        if (AttackersValue::IsPossibleTarget(unit, bot))
            return unit;
    }

    return nullptr;
}

std::vector<ObjectGuid> ToCMountedAction::MountedRiders(bool tramplersOnly)
{
    std::vector<ObjectGuid> riders;
    uint32 mountEntry = FactionMountEntry(bot);
    if (Group* group = bot->GetGroup())
    {
        for (GroupReference* ref = group->GetFirstMember(); ref; ref = ref->next())
        {
            Player* member = ref->GetSource();
            if (!member || !member->IsAlive() || member->GetMapId() != bot->GetMapId())
                continue;

            if (tramplersOnly && !GET_PLAYERBOT_AI(member))
                continue;

            Unit* base = member->GetVehicleBase();
            if (!base)
                continue;

            uint32 entry = base->GetEntry();
            if (tramplersOnly ? entry != mountEntry : (entry != NPC_ARGENT_BATTLEWORG && entry != NPC_ARGENT_WARHORSE))
                continue;

            riders.push_back(member->GetGUID());
        }
    }
    else
        riders.push_back(bot->GetGUID());

    std::sort(riders.begin(), riders.end());
    return riders;
}

Unit* ToCMountedAction::FindTrampleTarget(std::vector<Unit*>& walking)
{
    if (walking.empty())
        return nullptr;

    std::sort(walking.begin(), walking.end(), [](Unit* a, Unit* b) { return a->GetGUID() < b->GetGUID(); });

    std::vector<ObjectGuid> riders = MountedRiders(true);
    for (size_t i = 0; i < riders.size() && i < walking.size(); ++i)
    {
        if (riders[i] == bot->GetGUID())
            return walking[i];
    }

    return nullptr;
}

size_t ToCMountedAction::RiderLane(std::vector<ObjectGuid> const& riders)
{
    size_t lane = std::find(riders.begin(), riders.end(), bot->GetGUID()) - riders.begin();
    return lane < riders.size() ? lane : 0;
}

uint32 ToCMountedAction::JoustSpellId(Unit* vehicleBase, uint8 slot)
{
    if (spellIdsBase != vehicleBase->GetGUID())
    {
        spellIdsBase = vehicleBase->GetGUID();
        for (uint8 i = 0; i < 4; ++i)
            spellIds[i] = AI_VALUE2(uint32, "vehicle spell id", JOUST_SPELL_NAMES[i]);
    }

    return spellIds[slot];
}

bool ToCMountedAction::CastJoustSpell(uint32 spellId, Unit* target)
{
    if (!botAI->CanCastVehicleSpell(spellId, target) || !botAI->CastVehicleSpell(spellId, target))
        return false;

    Unit* vehicleBase = bot->GetVehicleBase();
    SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId);
    if (!vehicleBase || !spellInfo)
        return true;

    if (uint32 category = spellInfo->GetCategory())
    {
        for (uint8 slot = 0; slot < 4; ++slot)
        {
            SpellInfo const* other = sSpellMgr->GetSpellInfo(JoustSpellId(vehicleBase, slot));
            if (other && other->GetCategory() == category)
                ExtendCooldown(vehicleBase, other->Id, spellInfo->CategoryRecoveryTime);
        }
    }

    ExtendCooldown(vehicleBase, spellId, spellInfo->RecoveryTime);
    return true;
}

bool ToCMountedAction::AimAndCast(Unit* vehicleBase, uint32 spellId, Unit* target)
{
    if (!spellId || vehicleBase->GetSpellHistory()->HasCooldown(spellId))
        return false;

    if (vehicleBase->HasInArc(CAST_ANGLE_IN_FRONT, target))
        return CastJoustSpell(spellId, target);

    if (!botAI->CanCastVehicleSpell(spellId, target))
        return false;

    vehicleBase->GetMotionMaster()->Clear();
    vehicleBase->StopMoving();
    vehicleBase->SetFacingToObject(target);
    moveMode = JOUST_MOVE_NONE;
    return true;
}

bool ToCMountedAction::DelaysCharge(Unit* vehicleBase, uint32 spellId, uint32 chargeWait)
{
    SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId);
    SpellInfo const* chargeInfo = sSpellMgr->GetSpellInfo(JoustSpellId(vehicleBase, JOUST_SPELL_CHARGE));
    if (!spellInfo || !chargeInfo || !spellInfo->GetCategory() || spellInfo->GetCategory() != chargeInfo->GetCategory())
        return false;

    return spellInfo->CategoryRecoveryTime > chargeWait;
}

bool ToCMountedAction::CastDefend(Unit* vehicleBase, uint8 belowStacks, uint32 chargeWait)
{
    uint32 defendId = JoustSpellId(vehicleBase, JOUST_SPELL_DEFEND);
    return std::max(DefendStacks(bot), DefendStacks(vehicleBase)) < belowStacks &&
           !vehicleBase->GetSpellHistory()->HasCooldown(defendId) && !DelaysCharge(vehicleBase, defendId, chargeWait) &&
           CastJoustSpell(defendId, vehicleBase);
}

bool ToCMountedAction::RefreshDefend(Unit* vehicleBase, uint32 now)
{
    if (now < defendCheckAt)
        return false;

    defendCheckAt = now + JOUST_DEFEND_CHECK_MS;
    return CastDefend(vehicleBase, DEFEND_MAX_STACKS, UINT32_MAX);
}

bool ToCMountedAction::UseFillers(Unit* vehicleBase, Unit* target, float dist, uint32 chargeWait)
{
    if (CastDefend(vehicleBase, 1, chargeWait))
        return true;

    if (dist > JOUST_THRUST_RANGE && dist <= JOUST_CHARGE_MAX && IsShielded(target))
    {
        uint32 breakerId = JoustSpellId(vehicleBase, JOUST_SPELL_SHIELD_BREAKER);
        if (!DelaysCharge(vehicleBase, breakerId, chargeWait) && AimAndCast(vehicleBase, breakerId, target))
            return true;
    }

    return CastDefend(vehicleBase, DEFEND_MAX_STACKS, chargeWait);
}

void ToCMountedAction::FleeDestination(Unit* target, std::vector<Unit*> const& hostiles, float& x, float& y)
{
    std::vector<Unit*> nearby;
    float cx = 0.0f;
    float cy = 0.0f;
    for (Unit* unit : hostiles)
    {
        if (bot->GetDistance2d(unit) > JOUST_CHARGE_MAX)
            continue;

        nearby.push_back(unit);
        cx += unit->GetPositionX();
        cy += unit->GetPositionY();
    }

    if (nearby.empty())
    {
        nearby.push_back(target);
        cx = target->GetPositionX();
        cy = target->GetPositionY();
    }
    else
    {
        cx /= nearby.size();
        cy /= nearby.size();
    }

    Position const centroid(cx, cy);
    float bx = bot->GetPositionX();
    float by = bot->GetPositionY();
    float away;
    if (bot->GetExactDist2d(centroid) > 1.0f)
        away = centroid.GetAngle(bot);
    else if (bot->GetDistance2d(target) > 1.0f)
        away = target->GetAngle(bot);
    else
        away = bot->GetOrientation() + static_cast<float>(M_PI);

    std::vector<ObjectGuid> riders = MountedRiders(false);
    if (riders.empty())
        riders.push_back(bot->GetGUID());

    size_t lane = RiderLane(riders);
    away += (static_cast<float>(lane) - static_cast<float>(riders.size() - 1) * 0.5f) * JOUST_FLEE_LANE;

    bool found = false;
    bool insideOnly = false;
    for (int step = 0; step <= 6 && !found; ++step)
    {
        for (int sign = 1; sign >= -1 && !found; sign -= 2)
        {
            if (step == 0 && sign < 0)
                continue;

            float bearing = away + sign * step * JOUST_FLEE_CONE;
            float px = bx + std::cos(bearing) * JOUST_FLEE_DISTANCE;
            float py = by + std::sin(bearing) * JOUST_FLEE_DISTANCE;
            if (ARENA_CENTER.GetExactDist2d(px, py) > ARENA_RADIUS)
                continue;

            if (!insideOnly)
            {
                x = px;
                y = py;
                insideOnly = true;
            }

            bool blocked = false;
            for (Unit* unit : nearby)
            {
                float delta = Position::NormalizeOrientation(bot->GetAngle(unit) - bearing);
                if (delta > static_cast<float>(M_PI))
                    delta = 2.0f * static_cast<float>(M_PI) - delta;

                if (delta < JOUST_FLEE_CONE && bot->GetDistance2d(unit) < JOUST_FLEE_DISTANCE)
                {
                    blocked = true;
                    break;
                }
            }

            if (blocked)
                continue;

            x = px;
            y = py;
            found = true;
        }
    }

    if (!found && !insideOnly)
    {
        float bearing = bot->GetAngle(&ARENA_CENTER);
        x = bx + std::cos(bearing) * JOUST_FLEE_DISTANCE;
        y = by + std::sin(bearing) * JOUST_FLEE_DISTANCE;
    }
}

bool ToCMountedAction::StartFlee(Unit* target, std::vector<Unit*> const& hostiles, uint32 now)
{
    float x, y;
    FleeDestination(target, hostiles, x, y);
    if (!MoveJoust(JOUST_MOVE_FLEE, x, y, now))
        return false;

    if (!fleeUntil)
        fleeUntil = now + JOUST_FLEE_TIMEOUT_MS;

    return true;
}

void ToCMountedAction::KiteDestination(Unit* target, float& x, float& y)
{
    size_t lane = RiderLane(MountedRiders(false));
    if (!kiteDir)
        kiteDir = lane % 2 ? -1 : 1;

    float radius = JOUST_KITE_RADIUS + static_cast<float>(lane % JOUST_KITE_RINGS) * JOUST_KITE_RING_GAP;
    float bearing =
        target->GetExactDist2d(bot) > 0.5f ? target->GetAngle(bot) : bot->GetOrientation() + static_cast<float>(M_PI);
    float limit = ARENA_RADIUS - ARENA_MARGIN;

    for (uint8 attempt = 0; attempt < 2; ++attempt)
    {
        float angle = bearing + kiteDir * JOUST_KITE_ARC / radius;
        x = target->GetPositionX() + std::cos(angle) * radius;
        y = target->GetPositionY() + std::sin(angle) * radius;
        if (ARENA_CENTER.GetExactDist2d(x, y) <= limit)
            return;

        kiteDir = -kiteDir;
    }

    float angle = ARENA_CENTER.GetAngle(x, y);
    x = ARENA_CENTER.GetPositionX() + std::cos(angle) * limit;
    y = ARENA_CENTER.GetPositionY() + std::sin(angle) * limit;
}

bool ToCMountedAction::Kite(Unit* vehicleBase, Unit* target, uint32 now)
{
    if (KeepMoving(vehicleBase, JOUST_MOVE_KITE, now))
        return true;

    float x, y;
    KiteDestination(target, x, y);
    return MoveJoust(JOUST_MOVE_KITE, x, y, now);
}

bool ToCMountedAction::Approach(Unit* vehicleBase, Unit* target, uint32 now)
{
    if (KeepMoving(vehicleBase, JOUST_MOVE_APPROACH, now))
        return true;

    float angle = target->GetAngle(bot);
    return MoveJoust(JOUST_MOVE_APPROACH, target->GetPositionX() + std::cos(angle) * JOUST_CHARGE_IDEAL,
                     target->GetPositionY() + std::sin(angle) * JOUST_CHARGE_IDEAL, now);
}

bool ToCMountedAction::KeepMoving(Unit* vehicleBase, JoustMove mode, uint32 now)
{
    return moveMode == mode && now < moveRefreshAt && vehicleBase->isMoving() &&
           vehicleBase->GetExactDist2d(&moveDest) > JOUST_MOVE_REFRESH_DIST;
}

bool ToCMountedAction::MoveJoust(JoustMove mode, float x, float y, uint32 now)
{
    float z = bot->GetPositionZ();
    bot->UpdateAllowedPositionZ(x, y, z);
    AI_VALUE(LastMovement&, "last movement").Set(nullptr);
    if (!MoveTo(bot->GetMapId(), x, y, z, false, false, false, false, MovementPriority::MOVEMENT_COMBAT))
        return false;

    moveMode = mode;
    moveDest.Relocate(x, y, z);
    moveRefreshAt = now + JOUST_MOVE_REFRESH_MS;
    return true;
}

bool ToCMountedAction::ChargeCycle(Unit* vehicleBase, Unit* target, std::vector<Unit*> const& hostiles, float dist,
                                   uint32 now)
{
    if (fleeUntil)
    {
        bool done = dist >= JOUST_CHARGE_IDEAL || now > fleeUntil ||
                    vehicleBase->GetExactDist2d(&moveDest) < JOUST_FLEE_ARRIVAL;
        if (!done && ((moveMode == JOUST_MOVE_FLEE && vehicleBase->isMoving()) || StartFlee(target, hostiles, now)))
            return true;

        if (dist < JOUST_CHARGE_MIN)
            fleeBlockedUntil = now + JOUST_FLEE_TIMEOUT_MS;

        fleeUntil = 0;
    }

    if (dist > JOUST_CHARGE_MAX)
        return Approach(vehicleBase, target, now);

    if (dist >= JOUST_CHARGE_MIN)
        return AimAndCast(vehicleBase, JoustSpellId(vehicleBase, JOUST_SPELL_CHARGE), target);

    return now > fleeBlockedUntil && StartFlee(target, hostiles, now);
}

bool ToCMountedAction::Execute(Event /*event*/)
{
    Unit* vehicleBase = bot->GetVehicleBase();
    Vehicle* vehicle = bot->GetVehicle();
    if (!vehicleBase || !vehicle)
        return false;

    if (vehicleBase->HasUnitState(UNIT_STATE_CHARGING))
        return true;

    uint32 now = getMSTime();
    if (now < idleUntil)
        return RefreshDefend(vehicleBase, now);

    std::vector<Unit*> hostiles;
    std::vector<Unit*> walking;
    ScanArena(hostiles, walking);

    if (Unit* champion = FindTrampleTarget(walking))
    {
        fleeUntil = 0;
        if (moveMode != JOUST_MOVE_NONE)
        {
            AI_VALUE(LastMovement&, "last movement").Set(nullptr);
            moveMode = JOUST_MOVE_NONE;
        }

        if (bot->GetDistance2d(champion) > JOUST_TRAMPLE_RANGE &&
            !IsWaitingForLastMove(MovementPriority::MOVEMENT_COMBAT))
            MoveTo(champion, 1.0f, MovementPriority::MOVEMENT_COMBAT);

        RefreshDefend(vehicleBase, now);
        return true;
    }

    Unit* target = FindJoustTarget(hostiles);
    if (!target)
    {
        fleeUntil = 0;
        kiteDir = 0;
        idleUntil = now + JOUST_IDLE_SCAN_MS;
        return RefreshDefend(vehicleBase, now);
    }

    uint32 chargeId = JoustSpellId(vehicleBase, JOUST_SPELL_CHARGE);
    uint32 chargeWait = chargeId ? CooldownLeft(vehicleBase, chargeId) : UINT32_MAX;
    float dist = bot->GetDistance2d(target);

    if (dist <= JOUST_THRUST_RANGE && vehicleBase->HasInArc(CAST_ANGLE_IN_FRONT, target) &&
        CastJoustSpell(JoustSpellId(vehicleBase, JOUST_SPELL_THRUST), target))
        return true;

    if (chargeWait)
        fleeUntil = 0;
    else if (ChargeCycle(vehicleBase, target, hostiles, dist, now))
        return true;

    if (UseFillers(vehicleBase, target, dist, chargeWait))
        return true;

    return Kite(vehicleBase, target, now);
}

bool ToCMountAction::Execute(Event /*event*/)
{
    if (bot->GetVehicle() || !Trial::IsJoust(bot) || !bot->HasAura(Trial::LanceEquipped))
        return false;

    Unit* vehicleToEnter = FindMount(botAI);
    if (!vehicleToEnter)
        return false;

    return EnterVehicle(vehicleToEnter, true);
}

Unit* ToCMountAction::FindMount(PlayerbotAI* botAI)
{
    Player* player = botAI->GetBot();
    if (!Trial::IsJoust(player) || !player->HasAura(Trial::LanceEquipped))
        return nullptr;

    Unit* preferredMount = nullptr;
    Unit* otherMount = nullptr;
    uint32 preferredEntry = FactionMountEntry(player);
    GuidVector npcs = botAI->GetAiObjectContext()->GetValue<GuidVector>("nearest vehicles")->Get();
    for (GuidVector::iterator i = npcs.begin(); i != npcs.end(); i++)
    {
        Unit* vehicleBase = botAI->GetUnit(*i);
        if (!vehicleBase || !vehicleBase->IsAlive() || !vehicleBase->IsInMap(player))
            continue;

        if (vehicleBase->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE) || !vehicleBase->HasNpcFlag(UNIT_NPC_FLAG_SPELLCLICK))
            continue;

        if (!vehicleBase->IsFriendlyTo(player))
            continue;

        if (!vehicleBase->GetVehicleKit() || !vehicleBase->GetVehicleKit()->GetAvailableSeatCount())
            continue;

        uint32 entry = vehicleBase->GetEntry();
        if (entry != NPC_ARGENT_BATTLEWORG && entry != NPC_ARGENT_WARHORSE)
            continue;

        Unit*& slot = entry == preferredEntry ? preferredMount : otherMount;
        if (!slot || player->GetExactDist(slot) > player->GetExactDist(vehicleBase))
            slot = vehicleBase;
    }

    return preferredMount ? preferredMount : otherMount;
}

bool ToCMountAction::EnterVehicle(Unit* vehicleBase, bool moveIfFar)
{
    if (!vehicleBase->IsWithinDistInMap(bot, INTERACTION_DISTANCE) || !bot->IsWithinLOSInMap(vehicleBase))
        return moveIfFar && MoveTo(vehicleBase, 1.5f);

    botAI->RemoveShapeshift();
    if (bot->IsMounted())
    {
        WorldPacket emptyPacket;
        bot->GetSession()->HandleCancelMountAuraOpcode(emptyPacket);
    }

    bot->StopMoving();
    return vehicleBase->HandleSpellClick(bot);
}

bool ToCMountAction::StartRound(Player* tank)
{
    InstanceScript* instance = bot->GetInstanceScript();
    if (!instance || bot->GetMapId() != Trial::MapId || !tank || !tank->IsInMap(bot))
        return false;

    uint32 stage = instance->GetData(Trial::Progress);
    if (stage != 0 && stage != Trial::Dismounted && stage != Trial::ChampionsDead &&
        stage != Trial::ArgentChallengeDone)
        return false;

    if (stage == 0 && !bot->GetVehicle())
    {
        // The non-combat engine can still be choosing outdoor activities immediately after entry.
        // Use the cached action so that it remembers both weapons for the dismount.
        if (!Trial::HasLanceEquipped(bot))
        {
            auto* lance = dynamic_cast<ToCLanceAction*>(botAI->GetAiObjectContext()->GetAction("toc lance"));
            return lance && lance->Execute(Event());
        }

        return Execute(Event());
    }

    if (stage == Trial::Dismounted && !bot->GetVehicle() && Trial::HasLanceEquipped(bot))
        return ToCUELanceAction(botAI).Execute(Event());

    constexpr uint32 announcerData = 5;
    constexpr uint32 stageMenu = 10614;
    Creature* announcer = instance->GetCreature(announcerData);
    bool ready = true;
    for (Player* member : botAI->GetAllPlayersInGroup())
    {
        if (!member || !member->IsInWorld() || !member->IsInMap(bot) || !member->IsAlive() || member->IsInCombat())
            return false;

        Unit* vehicle = member->GetVehicleBase();
        if (stage == 0)
        {
            if (!vehicle || !vehicle->EntryEquals(NPC_ARGENT_WARHORSE, NPC_ARGENT_BATTLEWORG))
                return false;
        }
        else if (vehicle || Trial::HasLanceEquipped(member))
            return false;
        else if (member->GetHealthPct() < 75.0f || !member->IsStandState() ||
                 (PlayerbotAI::IsHeal(member) && member->GetPowerPct(POWER_MANA) < 45.0f) ||
                 member->GetExactDist(tank) > 12.0f)
            ready = false;
    }

    if (stage && bot->GetExactDist2d(ARENA_CENTER) > ARENA_RADIUS + ARENA_MARGIN && bot->GetHealthPct() >= 65.0f)
        return ArenaStep(botAI, ARENA_CENTER);

    if (stage == Trial::Dismounted)
    {
        // The champions attack their nearest opponents fifteen seconds after dismounting.
        // Put the tank between the three starting positions and the rest of the party.
        if (!bot->IsStandState() || bot->GetHealthPct() < 65.0f)
            return false;

        Position rally(746.5f, 639.0f, 411.7f);
        if (bot != tank)
        {
            rally.m_positionX += 4.0f * (botAI->GetGroupSlotIndex(bot) - 2);
            rally.m_positionY = PlayerbotAI::IsMelee(bot) ? 628.0f : 619.0f;
        }
        if (bot->GetExactDist(rally) > 3.0f)
            return ArenaStep(botAI, rally);

        return false;
    }

    if (bot != tank)
    {
        // Regroup after the joust. Riders left at the rail can activate all three packs at once.
        if (stage && bot->GetExactDist(tank) > 5.0f && bot->IsStandState() && bot->GetHealthPct() >= 65.0f)
            return ArenaStep(botAI, tank->GetPosition());
        return false;
    }

    // Assemble by the announcer, away from the next three soldier spawns. Keep the readiness check
    // for starting the round even if the tank reaches the announcer before the last follower.
    if (stage && announcer && announcer->IsGossip() && bot->GetHealthPct() >= 75.0f)
    {
        Position rally = announcer->GetPosition();
        rally.m_positionY -= 3.5f;
        if (bot->GetExactDist2d(rally) > 1.0f)
            return ArenaStep(botAI, rally);
    }

    if (!ready)
        return false;

    if (!announcer || !announcer->IsGossip())
    {
        if (stage != Trial::ChampionsDead)
            return false;

        // The announcer activates the soldiers without forcing zone combat. Pull one lane at a time.
        Creature* nearest = nullptr;
        for (uint32 entry : {NPC_PRIESTESS, NPC_ARGENT_MONK, NPC_ARGENT_LIGHTWIELDER})
        {
            Creature* soldier = bot->FindNearestCreature(entry, 90.0f);
            if (soldier && bot->IsValidAttackTarget(soldier) &&
                (!nearest || bot->GetExactDistSq(soldier) < bot->GetExactDistSq(nearest)))
                nearest = soldier;
        }

        return nearest && ArenaStep(botAI, nearest->GetPosition());
    }

    if (!announcer->IsWithinDistInMap(bot, INTERACTION_DISTANCE) || !bot->IsWithinLOSInMap(announcer))
        return stage == 0 ? MoveTo(announcer, 1.5f) : ArenaStep(botAI, announcer->GetPosition());

    if (Unit* vehicle = bot->GetVehicleBase())
        vehicle->StopMoving();
    else
        bot->StopMoving();

    uint32 option = stage == 0 ? 0 : (stage == Trial::ChampionsDead ? 1 : 2);
    return DungeonMount::ChooseStage(bot, announcer, stageMenu, option);
}

bool ToCChampionsAction::Execute(Event /*event*/)
{
    // Focus the shaman before Healing Wave, then the mage before the next Polymorph.
    static std::vector<uint32> const priority = {NPC_RUNOK, NPC_COLOSOS, NPC_ERESSEA, NPC_AMBROSE, NPC_VISCERI,
                                                 NPC_LANA,  NPC_ZULTORE, NPC_JAELYNE, NPC_MOKRA,   NPC_JACOB};
    std::list<Creature*> champions;
    bot->GetCreatureListWithEntryInGrid(champions, priority, 85.0f);
    Creature* focus = nullptr;
    auto best = priority.end();
    for (Creature* champion : champions)
    {
        if (!champion->IsAlive() || !champion->IsInCombat() || !bot->IsValidAttackTarget(champion) ||
            champion->HasBreakableByDamageCrowdControlAura() || !bot->IsWithinLOSInMap(champion))
            continue;

        auto rank = std::find(priority.begin(), priority.end(), champion->GetEntry());
        if (rank < best)
        {
            focus = champion;
            best = rank;
        }
    }

    return focus && AI_VALUE(Unit*, "current target") != focus && Attack(focus);
}

bool ToCEadricAction::Execute(Event /*event*/)
{
    Unit* boss = FindThreatTarget(bot, "eadric the pure");
    if (!boss)
        return false;

    // If Eadric is casting Radiance, face the opposite direction
    if (boss->HasUnitState(UNIT_STATE_CASTING) && boss->FindCurrentSpellBySpellId(SPELL_RADIANCE))
    {
        // Calculate the opposite direction
        float angle = bot->GetAngle(boss);
        float newAngle = Position::NormalizeOrientation(angle + M_PI);  // Add 180 degrees (PI radians)

        // Set the bot's orientation to face away from Eadric
        bot->SetFacingTo(newAngle);
        return true;
    }

    return false;
}
