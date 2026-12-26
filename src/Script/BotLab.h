/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_BOT_LAB_H
#define PLAYERBOTS_BOT_LAB_H

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <set>
#include <sstream>

#include "AllBattlegroundScript.h"
#include "AllGameObjectScript.h"
#include "BattleGroundTactics.h"
#include "BattlegroundAB.h"
#include "BattlegroundAV.h"
#include "BattlegroundEY.h"
#include "BattlegroundIC.h"
#include "BattlegroundQueue.h"
#include "BattlegroundWS.h"
#include "BotLabControl.h"
#include "BotLabParty.h"
#include "GameObject.h"
#include "GameTime.h"
#include "InstanceScript.h"
#include "JsonUtils.h"
#include "MapMgr.h"
#include "PlayerScript.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "RandomPlayerbotMgr.h"
#include "SpellInfo.h"
#include "StrandAction.h"
#include "StrandState.h"
#include "Timer.h"
#include "Transport.h"
#include "UnitScript.h"
#include "VehicleActions.h"
#include "World.h"
#include "WorldScript.h"
#include "WorldStatePackets.h"

// Health deltas between periodic frames can include several simultaneous hits. Log the actual spell
// reaching the building damage handler, without changing its requested amount or the target's health.
class BotLabBuildings final : public AllGameObjectScript
{
public:
    explicit BotLabBuildings(uint32 mapId) : AllGameObjectScript("BotLabBuildings"), _mapId(mapId) {}

    void OnGameObjectModifyHealth(GameObject* target, Unit* attacker, int32& change, SpellInfo const* spell) override
    {
        if (target->GetMapId() != _mapId || !spell || change >= 0)
            return;

        LOG_DEBUG("playerbots", "BotLab building instance {} target {} attacker {} spell {} health {} delta {}",
                  target->GetInstanceId(), target->GetEntry(), attacker ? attacker->GetEntry() : 0, spell->Id,
                  target->GetGOValue()->Building.Health, change);
    }

private:
    uint32 const _mapId;
};

// Admission, relocation and death can all occur before the first replay sample.
class BotLabStrandEntry final : public PlayerScript
{
public:
    BotLabStrandEntry()
        : PlayerScript("BotLabStrandEntry",
                       {PLAYERHOOK_CAN_BATTLEFIELD_PORT, PLAYERHOOK_ON_BEFORE_TELEPORT, PLAYERHOOK_ON_MAP_CHANGED})
    {
    }

    static void Record(Player* player, char const* event, uint32 damage = 0)
    {
        LOG_DEBUG("playerbots",
                  "Strand entry {} {} {} instance {} map {} at {:.1f} {:.1f} {:.1f} hp {}/{} state {} fall {} "
                  "combat {} damage {}",
                  GameTime::GetGameTimeMS().count(), player->GetName(), event, player->GetBattlegroundId(),
                  player->GetMapId(), player->GetPositionX(), player->GetPositionY(), player->GetPositionZ(),
                  player->GetHealth(), player->GetMaxHealth(), uint32(player->getDeathState()), player->IsFalling(),
                  player->IsInCombat(), damage);
    }

    bool OnPlayerCanBattleFieldPort(Player* player, uint8, BattlegroundTypeId, uint8 action) override
    {
        if (action)
            Record(player, player->IsInFlight() ? "accept-taxi" : "accept");

        return true;
    }

    bool OnPlayerBeforeTeleport(Player* player, uint32 mapId, float, float, float, float, uint32, Unit*) override
    {
        if (mapId == MAP_STRAND_OF_THE_ANCIENTS)
            Record(player, player->GetMapId() == mapId ? "relocate" : "port");

        return true;
    }

    void OnPlayerMapChanged(Player* player) override
    {
        if (player->GetMapId() == MAP_STRAND_OF_THE_ANCIENTS)
            Record(player, "attach");
    }
};

class BotLabStrandDeath final : public UnitScript
{
public:
    BotLabStrandDeath() : UnitScript("BotLabStrandDeath", true, {UNITHOOK_ON_DAMAGE, UNITHOOK_ON_UNIT_DEATH}) {}

    void OnDamage(Unit* attacker, Unit* victim, uint32& damage) override
    {
        if (victim && damage >= victim->GetHealth() && victim->IsPlayer())
            BotLabStrandEntry::Record(victim->ToPlayer(), attacker == victim ? "self" : "lethal", damage);
    }

    void OnUnitDeath(Unit* unit, Unit* killer) override
    {
        if (unit && unit->IsPlayer())
            BotLabStrandEntry::Record(unit->ToPlayer(), unit == killer ? "self-death" : "death");
    }
};

// The first queue admission is map-wide. A queue has no instance ID until matchmaking succeeds.
class BotLabQueue final : public AllBattlegroundScript
{
public:
    explicit BotLabQueue(uint32 mapId)
        : AllBattlegroundScript("BotLabQueue",
                                {ALLBATTLEGROUNDHOOK_ON_ADD_GROUP, ALLBATTLEGROUNDHOOK_ON_BATTLEGROUND_END}),
          _mapId(mapId)
    {
    }

    void OnAddGroup(BattlegroundQueue*, GroupQueueInfo* group, uint32&, Player*, Group*, BattlegroundTypeId,
                    PvPDifficultyEntry const* bracket, uint8, bool, bool, uint32, uint32, uint32, uint32) override
    {
        if (group && bracket && bracket->mapId == _mapId)
        {
            uint32 empty = 0;
            _firstJoin.compare_exchange_strong(empty, group->JoinTime);
        }
    }

    static uint32 FirstJoin() { return _firstJoin.load(); }

    void OnBattlegroundEnd(Battleground* bg, TeamId winner) override;

    using Results = std::map<uint32, std::string>;

    static Results TakeResults()
    {
        Results snapshots;
        std::lock_guard lock(_resultLock);
        snapshots.swap(_results);
        return snapshots;
    }

private:
    uint32 const _mapId;
    static inline std::atomic<uint32> _firstJoin{0};
    static inline std::mutex _resultLock;
    static inline Results _results;
};

// Only the lab launcher registers this observer. OnUpdate runs after the map workers have finished.
class BotLab final : public WorldScript
{
public:
    BotLab(uint32 mapId, uint32 partySize, uint32 level)
        : WorldScript("BotLab", {WORLDHOOK_ON_STARTUP, WORLDHOOK_ON_UPDATE, WORLDHOOK_ON_SHUTDOWN}),
          _mapId(mapId),
          _party(partySize, level)
    {
    }

    void OnStartup() override
    {
        _output.open(LogsJsonPath("frames.jsonl"), std::ios::out | std::ios::trunc);
        _threads = sWorld->getIntConfig(CONFIG_NUMTHREADS);
        _commands = LogsJsonPath("command.txt");
        _warmQueue = std::getenv("PLAYERBOTS_LAB_QUICK_START") != nullptr;
        LOG_INFO("playerbots", "BotLab map {} with {} map workers", _mapId, _threads);
    }

    void OnShutdown() override { _party.Release(); }

    void OnUpdate(uint32 diff) override
    {
        _elapsed += diff;
        ++_histogram[diff];
        if (!_output)
            return;

        auto results = BotLabQueue::TakeResults();
        if (_elapsed < _next && results.empty())
            return;

        // An end event flushes immediately, without advancing the scenario or changing its cadence.
        if (_elapsed >= _next)
        {
            _next = _elapsed + SampleInterval;
            _party.TryEnter(_mapId);
            if (_warmQueue && sRandomPlayerbotMgr.GetPlayerbotsCount() &&
                sRandomPlayerbotMgr.GetPlayerbotsCount() >= sRandomPlayerbotMgr.GetMaxAllowedBotCount())
            {
                _warmQueue = false;
                sRandomPlayerbotMgr.CheckBgQueue();
            }

            _control.Poll(_commands, _mapId);
            _control.Update(_mapId, _party);
        }

        std::ostringstream out;
        out << std::fixed << std::setprecision(1);
        out << "{\"version\":1,\"ms\":" << _elapsed << ",\"threads\":" << _threads << ",\"map\":" << _mapId
            << ",\"online\":" << sRandomPlayerbotMgr.GetPlayerbotsCount() << ",\"ticks\":{";
        bool first = true;
        for (auto const& [duration, count] : _histogram)
        {
            out << (first ? "" : ",") << '"' << duration << "\":" << count;
            first = false;
        }
        _histogram.clear();
        out << '}';
        if (uint32 joined = BotLabQueue::FirstJoin())
            out << ",\"queueAgeMs\":" << getMSTimeDiff(joined, GameTime::GetGameTimeMS().count());
        out << ",\"instances\":[";
        first = true;
        sMapMgr->DoForAllMapsWithMapId(_mapId,
                                       [&](Map* map)
                                       {
                                           if (!map || !map->GetInstanceId())
                                               return;

                                           uint32 const id = map->GetInstanceId();
                                           auto result = results.extract(id);
                                           if (_finished.contains(id))
                                           {
                                               BattlegroundMap* bgMap = map->ToBattlegroundMap();
                                               Battleground* bg = bgMap ? bgMap->GetBG() : nullptr;
                                               if (!bg || bg->GetStatus() == STATUS_WAIT_LEAVE)
                                                   return;
                                               _finished.erase(id);
                                           }

                                           if (!first)
                                               out << ',';

                                           first = false;
                                           if (result)
                                           {
                                               _finished.insert(id);
                                               WriteInstance(out, map, &result.mapped());
                                           }
                                           else
                                               WriteInstance(out, map);
                                       });
        // The last player can leave and unload the map before this world update.
        for (auto const& [id, snapshot] : results)
        {
            if (!_finished.insert(id).second)
                continue;
            if (!first)
                out << ',';
            first = false;
            out << "{\"id\":" << id;
            _control.Write(out, id);
            out << snapshot << ",\"players\":[]}";
        }
        out << "]}";
        _output << out.str() << '\n' << std::flush;
    }

private:
    friend class BotLabQueue;
    static constexpr uint32 SampleInterval = 2 * IN_MILLISECONDS;
    uint32 _mapId;
    BotLabParty _party;
    BotLabControl _control;
    std::string _commands;
    bool _warmQueue = false;
    uint32 _threads = 0;
    uint64 _elapsed = 0;
    uint64 _next = 0;
    std::map<uint32, uint32> _histogram;
    std::set<uint32> _finished;
    std::ofstream _output;

    static void WriteIsland(std::ostream& out, BattlegroundIC* bg)
    {
        out << ",\"nodes\":[";
        for (uint8 i = 0; i < MAX_NODE_TYPES; ++i)
            out << (i ? "," : "") << bg->GetNodeState(i);

        out << "],\"captureTimers\":[";
        for (uint8 i = 0; i < MAX_NODE_TYPES; ++i)
        {
            ICNodePoint const& point = bg->GetICNodePoint(i);
            if (i)
                out << ',';
            if (point.needChange)
                out << '[' << uint32(point.faction) << ',' << point.timer << ',' << point.gameobject_entry << ']';
            else
                out << "null";
        }

        out << "],\"gates\":[";
        std::map<uint32, uint32> finalHealth;
        for (uint32 i = 0; i < MAX_FORTRESS_GATES_SPAWNS; ++i)
        {
            GameObject* gate = bg->GetBGObject(BG_IC_ObjSpawnlocs[i].type);
            if (i)
                out << ',';

            if (gate && gate->GetGOValue()->Building.MaxHealth)
            {
                out << (100.0 * gate->GetGOValue()->Building.Health / gate->GetGOValue()->Building.MaxHealth);
                if (bg->GetStatus() == STATUS_WAIT_LEAVE)
                    finalHealth.emplace(gate->GetEntry(), gate->GetGOValue()->Building.Health);
            }
            else
                out << "null";
        }
        // A side gate's last damage event has no following hit to verify its exact health.
        if (!finalHealth.empty())
        {
            out << "],\"finalGateHealth\":[";
            bool comma = false;
            for (auto const& [entry, hp] : finalHealth)
            {
                out << (comma ? "," : "") << '[' << entry << ',' << hp << ']';
                comma = true;
            }
        }

        // Keep the slot even when the turret has lost its vehicle kit. A destroyed cannon respawns
        // as a different entry at full health, so vehicle occupancy alone misses repair opportunities.
        out << "],\"keepCannons\":[";
        for (uint32 i = BG_IC_NPC_KEEP_CANNON_1; i <= BG_IC_NPC_KEEP_CANNON_25; ++i)
        {
            if (i != BG_IC_NPC_KEEP_CANNON_1)
                out << ',';
            if (Creature* gun = bg->GetBGCreature(i))
                out << '[' << gun->GetHealth() << ',' << gun->GetMaxHealth() << ','
                    << (gun->GetEntry() == NPC_BROKEN_KEEP_CANNON) << ',' << gun->HasAura(SPELL_REPAIR_TURRET_CHANNEL)
                    << ',' << gun->HasNpcFlag(UNIT_NPC_FLAG_SPELLCLICK) << ',' << gun->GetGUID().GetCounter() << ']';
            else
                out << "null";
        }
        out << "],\"bossHp\":[";
        bool first = true;
        for (uint32 index : {BG_IC_NPC_HIGH_COMMANDER_HALFORD_WYRMBANE, BG_IC_NPC_OVERLORD_AGMAR})
        {
            if (!first)
                out << ',';

            first = false;
            if (Creature* boss = bg->GetBGCreature(index))
                out << boss->GetHealthPct();
            else
                out << "null";
        }
        out << ']';
        WorldPackets::WorldState::InitWorldStates states;
        bg->FillInitialWorldStates(states);
        for (auto const& state : states.Worldstates)
        {
            if (state.VariableID == WORLD_STATE_BATTLEGROUND_IC_ALLIANCE_REINFORCEMENT)
                out << ",\"reinforcementA\":" << state.Value;
            if (state.VariableID == WORLD_STATE_BATTLEGROUND_IC_HORDE_REINFORCEMENT)
                out << ",\"reinforcementH\":" << state.Value;
        }
    }

    static void WriteStrand(std::ostream& out, BattlegroundSA* bg)
    {
        StrandState state;
        state.Read(*bg);
        out << ",\"attackers\":\"" << (state.attackers == TEAM_ALLIANCE ? 'A' : 'H')
            << "\",\"roundActive\":" << (state.active ? "true" : "false") << ",\"graveyards\":[";
        for (size_t i = 0; i < state.graveyards.size(); ++i)
            out << (i ? "," : "") << (state.graveyards[i] == TEAM_ALLIANCE ? "\"A\"" : "\"H\"");
        out << ']';
        if (bg->GetStatus() == STATUS_WAIT_JOIN)
            return;

        out << ",\"gates\":[";
        for (uint32 i = BG_SA_GREEN_GATE; i <= BG_SA_ANCIENT_GATE; ++i)
        {
            if (i)
                out << ',';
            if (GameObject* gate = bg->GetBGObject(i); gate && gate->GetGOValue()->Building.MaxHealth)
                out << 100.0 * gate->GetGOValue()->Building.Health / gate->GetGOValue()->Building.MaxHealth;
            else
                out << "null";
        }
        out << ']';
    }

    static void WriteObjectives(std::ostream& out, Battleground* bg)
    {
        if (BattlegroundAV* valley = bg->ToBattlegroundAV())
        {
            // AV stores reinforcements separately. Its initial-state packet also broadcasts mine updates,
            // so sample the public node and mine values without requesting that packet.
            auto const health = [&](uint32 slot, bool alive)
            {
                if (!alive)
                    out << '0';
                else if (Creature* unit = valley->GetBGCreature(slot))
                    // Telemetry rounds to tenths. Reserve zero for a confirmed death.
                    out << (unit->GetHealth() ? std::max(0.1f, unit->GetHealthPct()) : 0.0f);
                else
                    out << "null";
            };
            out << ",\"valleyHp\":[";
            health(AV_CPLACE_A_CAPTAIN, valley->IsCaptainAlive(TEAM_ALLIANCE));
            out << ',';
            health(AV_CPLACE_H_CAPTAIN, valley->IsCaptainAlive(TEAM_HORDE));
            out << ',';
            health(AV_CPLACE_A_BOSS, true);
            out << ',';
            health(AV_CPLACE_H_BOSS, true);
            out << "],\"valleyGenerals\":[";
            for (auto const slot : {AV_CPLACE_A_BOSS, AV_CPLACE_H_BOSS})
            {
                if (slot == AV_CPLACE_H_BOSS)
                    out << ',';

                if (Creature* general = valley->GetBGCreature(slot))
                {
                    // Use the same horizontal distance as the five-second evade checks in both boss scripts.
                    Position const& home = general->GetHomePosition();
                    Unit* victim = general->GetVictim();
                    char const* kind = !victim              ? "none"
                                       : victim->IsPlayer() ? "player"
                                       : victim->IsPet()    ? "pet"
                                                            : "other";
                    out << "{\"combat\":" << int(general->IsInCombat())
                        << ",\"evade\":" << int(general->IsInEvadeMode())
                        << ",\"distance\":" << general->GetDistance2d(home.GetPositionX(), home.GetPositionY())
                        << ",\"victimType\":\"" << kind << '\"' << ",\"victim\":\""
                        << (victim ? JsonEscape(victim->GetName()) : "") << '\"';
                    if (victim)
                        out << ",\"victimDistance\":" << victim->GetExactDist(home);

                    auto const pull =
                        ValleyGeneralAction::InspectPull(valley, slot == AV_CPLACE_A_BOSS ? TEAM_HORDE : TEAM_ALLIANCE);
                    out << ",\"order\":\"" << pull.Order << "\",\"marshals\":" << pull.Marshals
                        << ",\"readyPlayers\":" << pull.Players << ",\"readyTanks\":" << pull.Tanks
                        << ",\"readyHealers\":" << pull.Healers;
                    out << '}';
                }
                else
                    out << "null";
            }
            out << "],\"mines\":[" << uint32(valley->GetMineOwner(0)) << ',' << uint32(valley->GetMineOwner(1))
                << "],\"controlPoints\":[";
            for (uint32 i = 0; i < BG_AV_NODES_MAX; ++i)
            {
                auto const& node = valley->GetAVNodeInfo(i);
                out << (i ? "," : "") << '[' << uint32(node.OwnerId) << ',' << uint32(node.State) << ',' << node.Timer
                    << ']';
            }
            out << ']';
            return;
        }
        if (BattlegroundEY* eye = bg->ToBattlegroundEY())
        {
            out << ",\"flags\":[" << uint32(eye->GetFlagState()) << "],\"controlPoints\":[";
            for (uint32 i = 0; i < EY_POINTS_MAX; ++i)
            {
                auto const& point = eye->GetCapturePointInfo(i);
                out << (i ? "," : "") << '[' << uint32(point._ownerTeamId) << ',' << int32(point._barStatus) << ']';
            }
            out << ']';
        }
        else if (BattlegroundAB* basin = bg->ToBattlegroundAB())
        {
            out << ",\"controlPoints\":[";
            for (uint32 i = 0; i < BG_AB_DYNAMIC_NODES_COUNT; ++i)
            {
                auto const& point = basin->GetCapturePointInfo(i);
                out << (i ? "," : "") << '[' << uint32(point._ownerTeamId) << ',' << uint32(point._state) << ']';
            }
            out << ']';
        }
        else if (BattlegroundWS* warsong = bg->ToBattlegroundWS())
            out << ",\"flags\":[" << uint32(warsong->GetFlagState(TEAM_ALLIANCE)) << ','
                << uint32(warsong->GetFlagState(TEAM_HORDE)) << ']';
        else
            return;

        out << ",\"scores\":[" << bg->GetTeamScore(TEAM_ALLIANCE) << ',' << bg->GetTeamScore(TEAM_HORDE) << ']';
    }

    static void WriteBattleground(std::ostream& out, Battleground* bg)
    {
        out << ",\"status\":" << uint32(bg->GetStatus());
        if (bg->GetStatus() == STATUS_WAIT_LEAVE)
        {
            char const* winner = bg->GetWinner() == PVP_TEAM_ALLIANCE ? "A"
                                 : bg->GetWinner() == PVP_TEAM_HORDE  ? "H"
                                                                      : "draw";
            out << ",\"winner\":\"" << winner << '"';
        }
        if (bg->GetStatus() >= STATUS_WAIT_JOIN && bg->GetStatus() <= STATUS_WAIT_LEAVE)
            if (BattlegroundSA* strand = bg->ToBattlegroundSA())
                WriteStrand(out, strand);
        if (bg->GetStatus() == STATUS_IN_PROGRESS || bg->GetStatus() == STATUS_WAIT_LEAVE)
        {
            if (BattlegroundIC* island = bg->ToBattlegroundIC())
                WriteIsland(out, island);
            else
                WriteObjectives(out, bg);
        }
    }

    void WriteInstance(std::ostream& out, Map* map, std::string const* result = nullptr) const
    {
        out << "{\"id\":" << map->GetInstanceId();
        _control.Write(out, map->GetInstanceId());
        if (result)
            out << *result;
        else if (BattlegroundMap* bgMap = map->ToBattlegroundMap())
        {
            if (Battleground* bg = bgMap->GetBG())
                WriteBattleground(out, bg);
        }
        else if (InstanceMap* instance = map->ToInstanceMap())
        {
            if (InstanceScript* script = instance->GetInstanceScript())
            {
                out << ",\"encounters\":[";
                for (uint32 i = 0; i < script->GetEncounterCount(); ++i)
                    out << (i ? "," : "") << uint32(script->GetBossState(i));

                out << ']';
            }
        }
        BattlegroundMap* bgMap = map->ToBattlegroundMap();
        bool const island = bgMap && bgMap->GetBG() && bgMap->GetBG()->ToBattlegroundIC();
        bool const strand = bgMap && bgMap->GetBG() && bgMap->GetBG()->ToBattlegroundSA();
        Battleground* const match = bgMap ? bgMap->GetBG() : nullptr;
        bool const hasFlag = match && (match->ToBattlegroundWS() || match->ToBattlegroundEY());
        bool const basin = match && match->ToBattlegroundAB();
        bool const valley = match && match->ToBattlegroundAV();
        ObjectGuid const firstCarrier = hasFlag ? match->GetFlagPickerGUID(TEAM_ALLIANCE) : ObjectGuid::Empty;
        ObjectGuid const secondCarrier = hasFlag ? match->GetFlagPickerGUID(TEAM_HORDE) : ObjectGuid::Empty;
        out << ",\"players\":[";
        bool first = true;
        for (auto const& ref : map->GetPlayers())
        {
            Player* player = ref.GetSource();
            if (!player || !player->IsInWorld() || !_party.Includes(player))
                continue;

            PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
            Unit* vehicle = player->GetVehicleBase();
            ObjectGuid const assigned = !vehicle && ai && player->InBattleground()
                                            ? EnterVehicleAction::GetIsleAssignment(player)
                                            : ObjectGuid::Empty;
            Unit* target = player->GetVictim();
            out << (first ? "" : ",") << "{\"name\":\"" << JsonEscape(player->GetName()) << "\",\"team\":\""
                << (player->GetBgTeamId() == TEAM_ALLIANCE ? "A" : "H") << "\",\"bot\":" << (ai ? "true" : "false")
                << ",\"class\":" << uint32(player->getClass()) << ",\"level\":" << uint32(player->GetLevel())
                << ",\"x\":" << player->GetPositionX() << ",\"y\":" << player->GetPositionY()
                << ",\"z\":" << player->GetPositionZ() << ",\"hp\":" << player->GetHealthPct()
                << ",\"alive\":" << (player->IsAlive() ? "true" : "false")
                << ",\"combat\":" << (player->IsInCombat() ? "true" : "false")
                << ",\"subject\":" << (_control.IsSubject(player->GetGUID()) ? "true" : "false")
                << ",\"injected\":" << (_control.IsInjected(vehicle) ? "true" : "false")
                << ",\"assignedVehicle\":" << assigned.GetCounter()
                << ",\"vehicleId\":" << (vehicle ? vehicle->GetGUID().GetCounter() : 0)
                << ",\"driver\":" << (ai && vehicle && ai->IsInVehicle(true) ? "true" : "false") << ",\"role\":"
                << (ai && player->InBattleground() ? int(ai->GetAiObjectContext()->GetValue<uint32>("bg role")->Get())
                                                   : -1)
                << ",\"ranges\":[" << (ai ? ai->GetRange("heal") : 0.0f) << ',' << (ai ? ai->GetRange("spell") : 0.0f)
                << ',' << (ai ? ai->GetRange("flee") : 0.0f) << ',' << (ai ? ai->GetRange("shoot") : 0.0f) << ']'
                << ",\"vehicle\":" << (vehicle ? vehicle->GetEntry() : 0) << ",\"target\":\""
                << (target ? JsonEscape(target->GetName()) : "") << "\"";
            if (valley)
            {
                auto const duty = ValleyGeneralAction::InspectDuty(match->ToBattlegroundAV(), player);
                out << ",\"guardNode\":" << duty.GuardNode << ",\"tankRole\":\"" << duty.TankRole << '\"'
                    << ",\"healer\":" << int(ai && PlayerbotAI::IsHeal(player))
                    << ",\"tank\":" << int(ai && PlayerbotAI::IsTank(player))
                    << ",\"targetEntry\":" << (target && target->IsCreature() ? target->GetEntry() : 0);
            }
            if (hasFlag)
                out << ",\"carryingFlag\":"
                    << (player->GetGUID() == firstCarrier || player->GetGUID() == secondCarrier ? "true" : "false");
            if (hasFlag || basin || valley)
            {
                auto const* scores = match->GetPlayerScores();
                if (auto const itr = scores->find(player->GetGUID().GetCounter()); itr != scores->end() && itr->second)
                {
                    if (basin)
                    {
                        auto const* score = static_cast<BattlegroundABScore const*>(itr->second);
                        out << ",\"basesAssaulted\":" << score->GetBasesAssaulted()
                            << ",\"basesDefended\":" << score->GetBasesDefended();
                    }
                    else if (valley)
                    {
                        auto const* score = static_cast<BattlegroundAVScore const*>(itr->second);
                        out << ",\"graveyardsAssaulted\":" << score->GetGraveyardsAssaulted()
                            << ",\"graveyardsDefended\":" << score->GetGraveyardsDefended()
                            << ",\"towersAssaulted\":" << score->GetTowersAssaulted()
                            << ",\"towersDefended\":" << score->GetTowersDefended()
                            << ",\"minesCaptured\":" << score->GetMinesCaptured();
                    }
                    else if (match->ToBattlegroundEY())
                        out << ",\"flagCaptures\":"
                            << static_cast<BattlegroundEYScore const*>(itr->second)->GetFlagCaptures();
                    else
                    {
                        auto const* warsong = static_cast<BattlegroundWGScore const*>(itr->second);
                        out << ",\"flagCaptures\":" << warsong->GetFlagCaptures()
                            << ",\"flagReturns\":" << warsong->GetFlagReturns();
                    }
                }
            }
            if (strand)
                out << ",\"ship\":" << (player->GetTransport() ? player->GetTransport()->GetEntry() : 0)
                    << ",\"bomb\":" << (player->HasAura(52418) ? 39213 : 0)
                    << ",\"moving\":" << ((vehicle ? vehicle->isMoving() : player->isMoving()) ? "true" : "false")
                    << ",\"escortVehicle\":" << StrandAction::GetEscort(player).GetCounter()
                    << ",\"mounted\":" << (player->IsMounted() ? "true" : "false");
            if (island)
            {
                auto const status = IsleSiege::GetGroundStatus(player);
                out << ",\"homeGuard\":" << (IsleKeepAssaultAction::IsHomeGuard(player) ? "true" : "false")
                    << ",\"escortVehicle\":" << status.escort.GetCounter()
                    << ",\"interceptVehicle\":" << status.intercept.GetCounter()
                    << ",\"targetVehicle\":" << (target && target->GetVehicleKit() ? target->GetGUID().GetCounter() : 0)
                    << ",\"bomb\":" << status.bomb << ",\"retreat\":" << (status.retreat ? "true" : "false");
                if (status.retreat)
                    out << ",\"retreatDistance\":" << status.displacement
                        << ",\"moving\":" << (player->isMoving() ? "true" : "false")
                        << ",\"standState\":" << uint32(player->getStandState())
                        << ",\"casting\":" << (player->IsNonMeleeSpellCast(false) ? "true" : "false")
                        << ",\"rooted\":" << (player->HasUnitState(UNIT_STATE_NOT_MOVE) ? "true" : "false");
            }
            if ((strand || island) && vehicle)
            {
                out << ",\"vehicleHp\":" << vehicle->GetHealthPct() << ",\"vehicleAttackers\":[";
                bool comma = false;
                for (Unit* attacker : vehicle->getAttackers())
                {
                    if (!attacker || !attacker->IsAlive())
                        continue;
                    out << (comma ? "," : "") << '"' << JsonEscape(attacker->GetName()) << '"';
                    comma = true;
                }
                out << ']';
            }
            else if (strand)
                out << ",\"vehicleHp\":0";
            out << '}';
            first = false;
        }
        out << "]}";
    }
};

inline void BotLabQueue::OnBattlegroundEnd(Battleground* bg, TeamId /*winner*/)
{
    if (!bg || bg->GetMapId() != _mapId || !bg->GetInstanceID() || bg->GetStatus() != STATUS_WAIT_LEAVE)
        return;

    // This can run on a map worker. Keep only immutable result data, never a map or battleground pointer.
    std::ostringstream snapshot;
    snapshot << std::fixed << std::setprecision(1) << ",\"endEvent\":true";
    // Delayed projectiles can still reach a gate after the result snapshot.
    if (bg->ToBattlegroundIC())
        LOG_DEBUG("playerbots", "BotLab Isle settlement instance {}", bg->GetInstanceID());
    BotLab::WriteBattleground(snapshot, bg);
    std::lock_guard lock(_resultLock);
    _results.try_emplace(bg->GetInstanceID(), snapshot.str());
}

#endif
