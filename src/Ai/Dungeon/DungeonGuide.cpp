/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DungeonGuide.h"

#include <algorithm>
#include <cmath>
#include <list>
#include <span>

#include "AiObjectContext.h"
#include "AttackAction.h"
#include "AttackersValue.h"
#include "CellImpl.h"
#include "Creature.h"
#include "DungeonDepths.h"
#include "DungeonDescent.h"
#include "DungeonEscape.h"
#include "DungeonEvent.h"
#include "DungeonKeys.h"
#include "DungeonMount.h"
#include "DungeonQuest.h"
#include "DungeonRoute.h"
#include "Event.h"
#include "GameTime.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Group.h"
#include "InstanceScript.h"
#include "LFG.h"
#include "Map.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "ObjectAccessor.h"
#include "PathGenerator.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "PlayerbotTextMgr.h"
#include "Playerbots.h"
#include "PullActions.h"
#include "PullStrategy.h"

namespace DungeonGuide
{
namespace
{
constexpr uint32 Keep = 574;
constexpr uint32 CheckInterval = 500;
constexpr uint32 MaxAttempts = 8;
constexpr float GatherRadius = 24.0f;
constexpr float MinMana = 35.0f;
constexpr float SearchRange = 23.0f;
constexpr float StepSize = 11.0f;
constexpr float Arrival = 5.0f;
constexpr Landmark KeepRoute[] = {
    {208.0f, -67.0f, 24.0f},         {262.0f, -59.0f, 24.0f},   {348.0f, -56.0f, 23.0f},
    {349.0f, -39.0f, 24.0f},         {385.0f, -16.0f, 24.0f},   {347.0f, 4.0f, 24.0f},
    {373.0f, 48.0f, 25.0f},          {362.0f, 102.0f, 30.0f},   {345.0f, 155.0f, 30.0f},
    {338.0f, 210.0f, 30.0f},         {326.0f, 251.0f, 30.0f},   {217.0f, 203.0f, 40.0f},
    {193.0f, 197.0f, 40.0f, 23953},  {150.0f, 278.0f, 42.0f},   {95.0f, 265.0f, 42.0f},
    {70.0f, 216.0f, 49.0f},          {101.0f, 189.0f, 49.0f},   {108.0f, 88.0f, 65.0f},
    {110.0f, 50.0f, 65.0f},          {90.0f, 98.0f, 87.0f},     {108.0f, 56.0f, 109.0f},
    {33.0f, 24.0f, 115.0f},          {42.0f, -34.0f, 118.0f},   {112.0f, -40.0f, 118.0f, 24201},
    {169.0f, -22.0f, 134.0f},        {239.0f, 18.0f, 135.0f},   {161.0f, -6.0f, 156.0f},
    {232.0f, -8.0f, 178.0f},         {265.0f, -102.0f, 190.0f}, {243.0f, -230.0f, 180.0f},
    {242.0f, -333.0f, 180.0f, 23954}};

std::span<Landmark const> Route(Player* player)
{
    static constexpr Landmark pit[] = {
        {712.1f, -215.7f, 527.1f, 36494}, {852.8f, 123.5f, 510.0f, 36476}, {1006.9f, 179.0f, 628.2f, 36658}};
    static constexpr Landmark halls[] = {{5236.7f, 1929.9f, 707.8f, 36954}};
    if (player->GetMapId() == 658)
        return pit;
    if (player->GetMapId() == 668)
        return halls;

    static constexpr Landmark drakes[] = {{947.8f, 1045.8f, 360.05f, 27654},
                                          {1285.6f, 1070.4f, 439.5f, 27447},
                                          {1177.5f, 937.7f, 527.4f, 27655},
                                          {1077.0f, 1086.2f, 655.5f, 27656}};
    static constexpr Landmark trial[] = {{748.3f, 619.5f, 411.2f, 35451}};
    if (player->GetMapId() == 578)
        return drakes;
    if (player->GetMapId() == 650)
        return trial;

    static constexpr Landmark stone[] = {
        {1008.6f, 759.9f, 208.7f, 27977}, {842.6f, 666.0f, 190.1f, 27975}, {1295.2f, 667.2f, 189.7f, 27978}};
    static constexpr Landmark hold[] = {{1830.95f, 799.46f, 44.42f, 31134}};
    static constexpr Landmark culling[] = {{1550.08f, 574.41f, 92.79f, 26533}};
    if (player->GetMapId() == 599)
        return stone;
    if (player->GetMapId() == 608)
        return hold;
    if (player->GetMapId() == 595)
        return culling;

    if (player->GetMapId() == Keep)
        return KeepRoute;

    if (auto keys = DungeonKeys::Route(player); !keys.empty())
        return keys;

    return DungeonDepths::Route(player->GetMapId());
}

State& Progress(PlayerbotAI* ai) { return ai->GetAiObjectContext()->GetValue<State>("dungeon guide")->RefGet(); }

struct Party
{
    Player* Leader = nullptr;
    Player* Healer = nullptr;
    std::array<Player*, 5> Members{};
    std::array<ObjectGuid, 5> Roster{};
    bool Human = false;
};

bool Inspect(Player* player, Party& party)
{
    Group* group = player->GetGroup();
    if (!group || group->isRaidGroup() || group->GetMembersCount() != party.Members.size())
        return false;

    size_t i = 0;
    for (auto const& slot : group->GetMemberSlots())
    {
        Player* member = ObjectAccessor::GetPlayer(*player, slot.guid);
        if (!member || !member->IsInWorld() || member->IsBeingTeleported() || member->GetGroup() != group ||
            member->GetMap() != player->GetMap() || i >= party.Members.size())
            return false;

        party.Roster[i] = slot.guid;
        party.Members[i++] = member;
        party.Human |= IsRealPlayer(member) || IsSelfBot(member);
        bool const tank = group->isLFGGroup() ? (slot.roles & lfg::PLAYER_ROLE_TANK) != 0 : PlayerbotAI::IsTank(member);
        bool const heal =
            group->isLFGGroup() ? (slot.roles & lfg::PLAYER_ROLE_HEALER) != 0 : PlayerbotAI::IsHeal(member);
        if ((tank && heal) || (tank && party.Leader) || (heal && party.Healer))
            return false;

        if (tank)
            party.Leader = member;
        if (heal)
            party.Healer = member;
    }

    return i == party.Members.size() && party.Leader && party.Healer;
}

void Reset(State& state, Party const& party)
{
    Player* tank = party.Leader;
    state = {};
    state.Group = tank->GetGroup()->GetGUID();
    state.Instance = tank->GetInstanceId();
    state.Map = tank->GetMapId();
    state.Roster = party.Roster;
    state.Human = party.Human;
    state.Control = party.Human ? Mode::Waiting : Mode::Active;
}

bool Current(State const& state, Party const& party)
{
    Player* tank = party.Leader;
    return state.Group == tank->GetGroup()->GetGUID() && state.Instance == tank->GetInstanceId() &&
           state.Map == tank->GetMapId() && state.Roster == party.Roster && state.Human == party.Human;
}

bool Available(Player* player)
{
    return player->IsAlive() && !player->IsInCombat() && !player->IsCrowdControlled() && !player->IsFalling() &&
           !player->IsNonMeleeSpellCast(false) && !player->HasUnitState(UNIT_STATE_IN_FLIGHT) && !player->IsRooted();
}

bool Ready(Party const& party)
{
    Player* tank = party.Leader;
    for (Player* member : party.Members)
    {
        if (!Available(member) || member->GetHealthPct() < 65.0f || !member->IsStandState() ||
            !tank->IsWithinDistInMap(member, GatherRadius) || (member != tank && !tank->IsWithinLOSInMap(member)))
            return false;
    }

    return party.Healer->GetPowerPct(POWER_MANA) >= MinMana;
}

bool Walk(Player* player, Position const& goal)
{
    if (player->isMoving())
        return true;

    PathGenerator path(player);
    if (!path.CalculatePath(goal.GetPositionX(), goal.GetPositionY(), goal.GetPositionZ(), false) ||
        (path.GetPathType() != PATHFIND_NORMAL && path.GetPathType() != PATHFIND_INCOMPLETE))
        return false;

    Movement::PointsArray points = path.GetPath();
    float length = 0.0f;
    for (size_t i = 1; i < points.size(); ++i)
    {
        auto const& a = points[i - 1];
        auto& b = points[i];
        float const segment = (b - a).length();
        if (segment > StepSize - length)
            b = a + (b - a) * ((StepSize - length) / segment);

        if (!player->GetMap()->isInLineOfSight(a.x, a.y, a.z + 1.5f, b.x, b.y, b.z + 1.5f, player->GetPhaseMask(),
                                               LINEOFSIGHT_CHECK_GOBJECT_ALL, VMAP::ModelIgnoreFlags::Nothing))
        {
            points.resize(i);
            break;
        }

        length += segment;
        if (length >= StepSize)
        {
            points.resize(i + 1);
            break;
        }
    }

    if (points.size() < 2 || (points.back() - points.front()).length() < 0.5f)
        return false;

    player->GetMotionMaster()->MoveSplinePath(&points, FORCED_MOVEMENT_RUN);
    return true;
}

bool Eligible(Player* tank, Unit* unit)
{
    // Each forge master evades if the previous forge is active.
    if (unit && tank->GetMapId() == Keep && unit->GetEntry() == 24079 && unit->IsCreature())
    {
        InstanceScript* keep = tank->GetInstanceScript();
        Position const& home = unit->ToCreature()->GetHomePosition();
        if (!keep || (home.GetPositionY() > -35.0f && !keep->GetData(100)) ||
            (home.GetPositionY() > -12.0f && !keep->GetData(101)))
            return false;
    }

    return unit && unit->IsCreature() && unit->IsHostileTo(tank) && tank->IsValidAttackTarget(unit) &&
           std::abs(unit->GetPositionZ() - tank->GetPositionZ()) < 8.0f && tank->IsWithinDistInMap(unit, SearchRange) &&
           !unit->HasBreakableByDamageCrowdControlAura() && AttackersValue::IsPossibleTarget(unit, tank) &&
           tank->IsWithinLOSInMap(unit);
}

Unit* Target(Player* tank, Position const& next)
{
    std::list<Unit*> units;
    Acore::AnyUnfriendlyUnitInObjectRangeCheck check(tank, tank, SearchRange);
    Acore::UnitListSearcher<Acore::AnyUnfriendlyUnitInObjectRangeCheck> searcher(tank, units, check);
    Cell::VisitObjects(tank, searcher, SearchRange);
    Unit* result = nullptr;
    float best = SearchRange + 1.0f;
    for (Unit* unit : units)
    {
        if (!Eligible(tank, unit))
            continue;

        float distance = tank->GetDistance(unit);
        if (unit->IsInCombat())
            distance -= SearchRange;
        else if (distance > 12.0f && unit->GetExactDist(next) > tank->GetExactDist(next) + 3.0f)
            continue;

        if (distance < best)
        {
            result = unit;
            best = distance;
        }
    }
    return result;
}

class Engage : public AttackAction
{
public:
    explicit Engage(PlayerbotAI* ai) : AttackAction(ai, "dungeon engagement") {}
    bool Start(Unit* target) { return Attack(target); }
};

bool Pull(PlayerbotAI* ai, Unit* unit)
{
    Player* tank = ai->GetBot();
    if (!Eligible(tank, unit))
        return false;

    if (tank->isMoving())
        tank->StopMoving();

    if (PullStrategy* pull = PullStrategy::Get(ai); pull && pull->CanDoPullAction(unit))
        return PullMyTargetAction(ai).Execute(Event("attack anything", unit->GetGUID()));

    return Engage(ai).Start(unit);
}

bool Done(Player* tank, Landmark const& point)
{
    InstanceScript* instance = tank->GetInstanceScript();
    if (!instance)
        return false;

    if (tank->GetMapId() == Keep)
    {
        // Dalronn can grant his bit before the other member of the pair dies.
        if (point.Boss == 23953)
            return instance->GetBossState(0) == DONE;

        return instance->GetData(point.Boss == 24201 ? 1 : 2) == DONE;
    }
    if (tank->GetMapId() == 658)
        return instance->GetData(point.Boss == 36494 ? 0 : point.Boss == 36476 ? 1 : 2) == DONE;

    if (tank->GetMapId() == 668)
        return (instance->GetCompletedEncounterMask() & 4u) != 0;

    if (tank->GetMapId() == 578)
    {
        uint32 const key = point.Boss == 27654 ? 0 : point.Boss == 27447 ? 1 : point.Boss == 27655 ? 2 : 3;
        return instance->GetData(key) == DONE;
    }

    if (tank->GetMapId() == 650)
        return (instance->GetCompletedEncounterMask() & 4u) != 0;

    if (tank->GetMapId() == 599)
    {
        if (point.Boss == 27978)
            return instance->GetBossState(3) == DONE;

        return instance->GetData(point.Boss == 27977 ? 0 : 1) == DONE;
    }
    if (tank->GetMapId() == 608 || tank->GetMapId() == 595)
        return (instance->GetCompletedEncounterMask() & (tank->GetMapId() == 608 ? 4u : 8u)) != 0;

    if (!DungeonKeys::Route(tank).empty())
        return DungeonKeys::Done(tank, point.Boss);

    // Boss keys follow the instance script and can differ from the encounter mask.
    static constexpr std::pair<uint32, uint32> bosses[] = {{28586, 0}, {28587, 3}, {28546, 1}, {28923, 2}, {36497, 0},
                                                           {36502, 1}, {28684, 0}, {28921, 1}, {29120, 2}, {26630, 0},
                                                           {26631, 1}, {27483, 3}, {26632, 4}};
    for (auto const& [entry, key] : bosses)
        if (entry == point.Boss)
            return instance->GetBossState(key) == DONE;

    return false;
}

void Notify(PlayerbotAI* ai, char const* key, char const* fallback)
{
    if (ai->HasGameClientMaster())
        ai->TellMaster(PlayerbotTextMgr::instance().GetBotTextOrDefault(key, fallback, {}));
}

void Advance(PlayerbotAI* ai, State& state, Party const& party, uint32 now)
{
    Player* tank = party.Leader;
    auto route = Route(tank);
    while (state.Step < route.size())
    {
        Landmark const& point = route[state.Step];
        bool const landed = tank->GetMapId() == 601 && point.Z > 600.0f && tank->GetPositionZ() < 350.0f;
        if (point.Boss ? !Done(tank, point) : !landed && tank->GetExactDist(point.X, point.Y, point.Z) > Arrival)
            break;

        ++state.Step;
        state.Attempts = 0;
        state.BossWait = false;
    }

    if (state.Step == route.size())
        return;

    Landmark const& point = route[state.Step];
    Position const next(point.X, point.Y, point.Z);
    Unit* target = state.Request ? ai->GetUnit(state.Request) : Target(tank, next);
    if (state.Request && !Eligible(tank, target))
    {
        state.Request.Clear();
        state.Control = Mode::Paused;
        return;
    }

    if (target)
    {
        if (state.Human && target->ToCreature()->IsDungeonBoss() && state.ReadyStep != state.Step + 1)
        {
            if (!state.BossWait)
                Notify(ai, "dungeon_guide_boss", "Ready for the boss? Use guide ready or guide pause.");

            state.BossWait = true;
            return;
        }

        if (state.LastPull && getMSTimeDiff(state.LastPull, now) < 5000)
            return;

        if (Pull(ai, target))
        {
            state.LastPull = now;
            state.Request.Clear();
            state.Attempts = 0;
            return;
        }
    }

    if (!target && tank->GetMapId() == 578 && state.Step > 0)
        return;

    if (!target && DungeonEscape::Update(ai))
        return;

    if (!target && DungeonEvent::Update(ai))
        return;

    if (!target && DungeonKeys::Update(ai))
        return;

    if (!target && tank->GetExactDist(next) > Arrival && Walk(tank, next))
    {
        state.Attempts = 0;
        return;
    }

    // The Hadronox event starts below the party. Wait for the spider to climb the tunnel.
    uint32 const limit = point.Boss == 28921 ? 240 : MaxAttempts;
    if (++state.Attempts >= limit)
    {
        state.Control = Mode::Blocked;
        Notify(ai, "dungeon_guide_blocked", "I cannot reach the next objective. Use guide follow or guide resume.");
    }
}
}  // namespace

Player* Tank(Player* member)
{
    Party party;
    return member && Inspect(member, party) ? party.Leader : nullptr;
}

bool Command(PlayerbotAI* ai, Player* owner, std::string const& text)
{
    if (!text.starts_with("guide "))
        return false;

    Player* bot = ai->GetBot();
    Party party;
    if (owner != ai->GetMaster() || !ai->HasGameClientMaster() || Route(bot).empty() || !Inspect(bot, party) ||
        party.Leader != bot || owner->GetGroup() != bot->GetGroup())
        return false;

    State& state = Progress(ai);
    if (!Current(state, party))
        Reset(state, party);

    if (text == "guide pause" || text == "guide follow")
    {
        state.Control = text == "guide pause" ? Mode::Paused : Mode::Follow;
        state.Request.Clear();
        state.ReadyStep = 0;
        if (!bot->IsInCombat())
        {
            if (PullStrategy* pull = PullStrategy::Get(ai); pull && state.LastPull && pull->HasTarget())
                pull->OnPullEnded();

            bot->StopMoving();
        }
        return true;
    }

    if (text == "guide ready")
    {
        if (state.BossWait && state.Control == Mode::Active)
            state.ReadyStep = state.Step + 1;

        return true;
    }

    if (text != "guide lead" && text != "guide resume" && text != "guide pull")
        return false;

    if (text == "guide pull" && !Eligible(bot, owner->GetSelectedUnit()))
        return true;

    state.Request = text == "guide pull" ? owner->GetSelectedUnit()->GetGUID() : ObjectGuid::Empty;
    state.Attempts = 0;
    state.BossWait = false;
    state.Control = Mode::Active;
    return true;
}

bool Update(PlayerbotAI* ai)
{
    Player* bot = ai->GetBot();
    if (!bot->GetGroup() || Route(bot).empty() || IsSelfBot(bot) || !bot->IsAlive() || bot->IsInCombat() ||
        ai->GetState() != BOT_STATE_NON_COMBAT)
        return false;

    Party party;
    if (!Inspect(bot, party))
        return false;

    Player* tank = party.Leader;
    PlayerbotAI* driver = GET_PLAYERBOT_AI(tank);
    if (!driver || IsSelfBot(tank) || !PlayerbotAI::IsTank(tank) || !PlayerbotAI::IsHeal(party.Healer))
        return false;

    State& state = Progress(driver);
    if (!Current(state, party))
        Reset(state, party);

    if (state.Control == Mode::Waiting && bot == tank && !state.Offered && ai->HasGameClientMaster())
    {
        state.Offered = true;
        Notify(ai, "dungeon_guide_offer",
               "I can lead this dungeon. Use guide lead to start or guide follow to take over.");
    }

    if (state.Control == Mode::Waiting || state.Control == Mode::Follow)
        return false;

    if (state.Control == Mode::Active && !party.Human && DungeonQuest::Update(ai))
        return true;

    if (state.Control == Mode::Active && bot->GetMapId() == 578 && DungeonMount::Update(ai))
        return true;

    if (state.Control == Mode::Active && bot->GetMapId() == 650)
    {
        InstanceScript* script = bot->GetInstanceScript();
        if (!script)
            return false;

        uint32 const stage = script->GetData(4);
        if (stage <= 4 || stage == 6 || stage == 8)
            return tank == bot && DungeonMount::Update(ai);
    }

    if (state.Control == Mode::Active && bot->GetMapId() == 601 && DungeonDescent::Update(ai))
        return true;

    if (!Available(bot) || !tank->IsAlive() || tank->IsInCombat() || !bot->IsStandState())
        return false;

    if (bot != tank)
    {
        if (state.Control == Mode::Active && bot->GetMapId() == 604 && DungeonKeys::FollowBridge(ai, tank))
            return true;

        if (bot->GetExactDist(tank) > 4.0f && !bot->GetVehicle())
            Walk(bot, tank->GetPosition());
        else if ((bot == party.Healer && bot->GetPowerPct(POWER_MANA) < MinMana) || bot->GetHealthPct() < 65.0f)
            return false;

        return true;
    }

    uint32 const now = getMSTime();
    if (state.Control == Mode::Active && getMSTimeDiff(state.NextCheck, now) >= CheckInterval)
    {
        state.NextCheck = now;
        if (Ready(party))
            Advance(ai, state, party, now);
        else if (tank->GetHealthPct() < 65.0f)
            return false;
    }
    return true;
}
}  // namespace DungeonGuide
