/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_BOT_LAB_CONTROL_H
#define PLAYERBOTS_BOT_LAB_CONTROL_H

#include <array>
#include <fstream>
#include <map>
#include <set>

#include "BattlegroundIC.h"
#include "BotLabParty.h"
#include "GameObject.h"
#include "MapMgr.h"
#include "ObjectAccessor.h"
#include "Playerbots.h"
#include "PositionValue.h"
#include "TemporarySummon.h"
#include "Vehicle.h"

// The launcher publishes one complete command per revision. Only the world thread reads it.
class BotLabControl
{
public:
    void Poll(std::string const& file, uint32 mapId)
    {
        std::ifstream input(file);
        uint32 map = 0;
        Command next;
        std::string extra;
        if (!(input >> map >> next.Instance >> next.Revision) || map != mapId || !next.Instance ||
            next.Revision <= _command.Revision || (_command.Instance && next.Instance != _command.Instance))
            return;

        if (!(input >> next.Role[0] >> next.Role[1] >> next.Range[0] >> next.Range[1] >> next.Range[2] >>
              next.Range[3] >> next.Scene >> next.Team >> next.Count >> next.Point.m_positionX >>
              next.Point.m_positionY >> next.Point.m_positionZ >> next.Point.m_orientation) ||
            input >> extra)
            return;

        for (int role : next.Role)
            if (role < -1 || role > 9)
                return;

        for (float range : next.Range)
            if (!(range == 0.0f || (range >= 1.0f && range <= 60.0f)))
                return;

        if (next.Scene > Breach || next.Team > TEAM_NEUTRAL || next.Count > 40 ||
            (next.Scene && (!next.Count || !MapMgr::IsValidMapCoord(mapId, next.Point))) ||
            (next.Scene == Siege && next.Count != 1) ||
            (next.Scene >= Siege && (mapId != 628 || next.Team == TEAM_NEUTRAL)))
            return;

        if (_command.Revision && next.Scene)
            return;

        _command = next;
        if (next.Scene)
        {
            _scene = next;
            _phase = Phase::Deploy;
        }
    }

    void Update(uint32 mapId, BotLabParty const& party)
    {
        if (!_command.Revision)
            return;

        // Do not call teleport hooks under the MapMgr iteration lock.
        Map* map = sMapMgr->FindMap(mapId, _command.Instance);
        if (!map || !map->Instanceable())
            return;

        if (BattlegroundMap* bg = map->ToBattlegroundMap())
            if (!bg->GetBG() || bg->GetBG()->GetStatus() != STATUS_IN_PROGRESS)
                return;

        _applied = 0;
        for (auto const& ref : map->GetPlayers())
        {
            Player* player = ref.GetSource();
            if (!player || !player->IsInWorld() || !party.Includes(player) || player->IsBeingTeleported() ||
                !sRandomPlayerbotMgr.IsRandomBot(player))
                continue;

            PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
            if (!ai || !ai->GetAiObjectContext() || player->GetBgTeamId() > TEAM_HORDE)
                continue;

            Apply(player, ai);
        }

        // Teleports can change map membership. Resolve the selected GUIDs outside the map iterator.
        if (_phase == Phase::Deploy)
            Deploy(map, party);
        else if (_phase == Phase::Arrive || _phase == Phase::Board)
            Verify(map);
    }

    void Write(std::ostream& out, uint32 instance) const
    {
        if (_command.Instance != instance)
            return;

        out << ",\"revision\":" << _command.Revision << ",\"applied\":" << _applied << ",\"stage\":\""
            << PhaseNames[static_cast<unsigned>(_phase)] << "\",\"placed\":" << _placed.size();
    }

    bool IsSubject(ObjectGuid guid) const { return _subjects.contains(guid); }
    bool IsInjected(Unit* vehicle) const { return vehicle && vehicle->GetGUID() == _vehicle; }

private:
    static constexpr uint32 Siege = 2;
    static constexpr uint32 Breach = 3;
    static constexpr std::array<char const*, 4> Ranges = {"heal", "spell", "flee", "shoot"};
    enum class Phase
    {
        None,
        Deploy,
        Arrive,
        Board,
        Ready,
        Failed
    };
    static constexpr std::array<char const*, 6> PhaseNames = {"none", "deploy", "arrive", "board", "ready", "failed"};

    struct Command
    {
        uint32 Instance = 0;
        uint32 Revision = 0;
        int Role[2] = {-1, -1};
        float Range[4] = {};
        uint32 Scene = 0;
        uint32 Team = TEAM_NEUTRAL;
        uint32 Count = 0;
        Position Point;
    };

    struct Original
    {
        uint32 Role = 0;
        std::array<float, 4> Range = {};
        uint32 Revision = 0;
    };

    Command _command;
    Command _scene;
    Phase _phase = Phase::None;
    std::map<ObjectGuid, Original> _original;
    std::set<ObjectGuid> _subjects;
    std::set<ObjectGuid> _placed;
    ObjectGuid _vehicle;
    uint32 _applied = 0;
    uint32 _attempts = 0;

    void Apply(Player* player, PlayerbotAI* ai)
    {
        AiObjectContext* context = ai->GetAiObjectContext();
        auto& original = _original[player->GetGUID()];
        auto* role = context->GetValue<uint32>("bg role");
        if (!original.Revision)
        {
            original.Role = role->Get();
            for (size_t i = 0; i < Ranges.size(); ++i)
                original.Range[i] = context->GetValue<float>("range", Ranges[i])->Get();
        }

        int desired = _command.Role[player->GetBgTeamId()];
        if (player->InBattleground() && (desired >= 0 || original.Revision != _command.Revision))
        {
            uint32 value = desired < 0 ? original.Role : uint32(desired);
            if (role->Get() != value)
            {
                role->Set(value);
                context->GetValue<PositionMap&>("position")->Get()["bg objective"].Reset();
            }
        }

        for (size_t i = 0; i < Ranges.size(); ++i)
        {
            auto* range = context->GetValue<float>("range", Ranges[i]);
            float value = _command.Range[i] ? _command.Range[i] : original.Range[i];
            if (range->Get() != value)
                range->Set(value);
        }

        original.Revision = _command.Revision;
        ++_applied;
    }

    void Deploy(Map* map, BotLabParty const& party)
    {
        _subjects.clear();
        for (auto const& ref : map->GetPlayers())
        {
            Player* player = ref.GetSource();
            if (!player || !player->IsInWorld() || !party.Includes(player) || !player->IsAlive() ||
                player->IsBeingTeleported() || player->IsInCombat() || player->GetVehicle() ||
                !sRandomPlayerbotMgr.IsRandomBot(player) || !GET_PLAYERBOT_AI(player) ||
                (_scene.Team != TEAM_NEUTRAL && player->GetBgTeamId() != _scene.Team))
                continue;

            _subjects.insert(player->GetGUID());
            if (_subjects.size() == _scene.Count)
                break;
        }

        if (_subjects.size() != _scene.Count)
        {
            _subjects.clear();
            return;
        }

        _phase = Phase::Arrive;
        for (ObjectGuid guid : _subjects)
        {
            Player* player = ObjectAccessor::GetPlayer(map, guid);
            if (!player || !player->TeleportTo(map->GetId(), _scene.Point.GetPositionX(), _scene.Point.GetPositionY(),
                                               _scene.Point.GetPositionZ(), _scene.Point.GetOrientation()))
            {
                _phase = Phase::Failed;
                return;
            }
        }
    }

    void Verify(Map* map)
    {
        if (++_attempts > 10)
        {
            _phase = Phase::Failed;
            return;
        }

        for (ObjectGuid guid : _subjects)
        {
            Player* player = ObjectAccessor::GetPlayer(map, guid);
            if (!player || !player->IsInWorld() || player->IsBeingTeleported())
                continue;

            if (_phase == Phase::Board)
            {
                PlayerbotAI* ai = GET_PLAYERBOT_AI(player);
                if (ai && IsInjected(player->GetVehicleBase()) && ai->IsInVehicle(true))
                    _phase = Phase::Ready;

                return;
            }

            if (player->GetDistance(_scene.Point) <= 15.0f)
                _placed.insert(guid);
        }

        if (_placed.size() != _scene.Count)
            return;

        if (_scene.Scene == Breach)
        {
            BattlegroundMap* bgMap = map->ToBattlegroundMap();
            Battleground* bg = bgMap ? bgMap->GetBG() : nullptr;
            Player* attacker = ObjectAccessor::GetPlayer(map, *_subjects.begin());
            if (!attacker || !bg || !bg->ToBattlegroundIC() || attacker->GetBgTeamId() != _scene.Team)
            {
                _phase = Phase::Failed;
                return;
            }

            GameObject* gate =
                bg->GetBGObject(_scene.Team == TEAM_ALLIANCE ? BG_IC_GO_HORDE_GATE_1 : BG_IC_GO_ALLIANCE_GATE_3);
            if (!gate || gate->GetDestructibleState() == GO_DESTRUCTIBLE_DESTROYED)
            {
                _phase = Phase::Failed;
                return;
            }

            // Exercise the same gate-destruction event as a real siege without modifying the flag or commander.
            gate->SetDestructibleState(GO_DESTRUCTIBLE_DESTROYED, attacker, true);
            _phase = Phase::Ready;
            return;
        }

        if (_scene.Scene != Siege)
        {
            _phase = Phase::Ready;
            return;
        }

        // Use a temporary demolisher. Do not change node ownership or gate health.
        TempSummon* vehicle = map->SummonCreature(NPC_DEMOLISHER, _scene.Point);
        if (!vehicle || !vehicle->GetVehicleKit())
        {
            _phase = Phase::Failed;
            return;
        }

        _vehicle = vehicle->GetGUID();
        vehicle->SetFaction(BG_IC_Factions[_scene.Team]);
        _phase = Phase::Board;
        if (Player* driver = ObjectAccessor::GetPlayer(map, *_subjects.begin()))
            driver->EnterVehicle(vehicle, 0);
    }
};

#endif
