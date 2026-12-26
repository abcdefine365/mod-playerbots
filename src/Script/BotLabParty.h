/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_BOT_LAB_PARTY_H
#define PLAYERBOTS_BOT_LAB_PARTY_H

#include <array>
#include <set>
#include <vector>

#include "DBCStores.h"
#include "Group.h"
#include "GroupMgr.h"
#include "ObjectMgr.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "RandomPlayerbotMgr.h"

// Run once on the world thread, exclusively for an opt-in dungeon or raid entrance test.
class BotLabParty
{
public:
    BotLabParty(uint32 size, uint32 level) : _size(size), _level(level) {}

    bool Includes(Player* player) const
    {
        return !_size || (_members.contains(player->GetGUID()) && player->GetGroup() &&
                          player->GetGroup()->GetGUID() == _groupGuid);
    }

    void Release()
    {
        if (_members.empty())
            return;

        if (Group* group = sGroupMgr->GetGroupByGUID(_groupGuid.GetCounter()))
        {
            for (auto const& slot : group->GetMemberSlots())
                if (!_members.contains(slot.guid))
                    return;

            group->Disband();
        }
    }

    void TryEnter(uint32 mapId)
    {
        if (!_size || _done)
            return;

        MapEntry const* map = sMapStore.LookupEntry(mapId);
        AreaTriggerTeleport const* entrance = sObjectMgr->GetMapEntranceTrigger(mapId);
        if (!map || !entrance || entrance->target_mapId != mapId ||
            (!(map->IsNonRaidDungeon() && _size == 5) && !(map->IsRaid() && (_size == 10 || _size == 25))))
        {
            _done = true;
            LOG_ERROR("playerbots", "BotLab invalid party size or no entrance trigger on map {}", mapId);
            return;
        }

        std::array<std::vector<Player*>, 2> teams;
        auto& mgr = sRandomPlayerbotMgr;
        for (auto it = mgr.GetPlayerBotsBegin(); it != mgr.GetPlayerBotsEnd(); ++it)
        {
            Player* bot = it->second;
            if (!bot || !bot->IsInWorld() || bot->IsBeingTeleported() || bot->GetLevel() != _level || bot->GetGroup() ||
                !bot->IsAlive() || bot->IsInCombat() || bot->HasUnitState(UNIT_STATE_IN_FLIGHT) ||
                bot->GetMap()->Instanceable() || bot->InBattlegroundQueue() || !mgr.IsRandomBot(bot) ||
                !GET_PLAYERBOT_AI(bot) || GET_PLAYERBOT_AI(bot)->GetMaster())
                continue;

            if (bot->GetTeamId() != TEAM_ALLIANCE && bot->GetTeamId() != TEAM_HORDE)
                continue;

            auto& party = teams[bot->GetTeamId()];
            party.push_back(bot);
            if (party.size() == _size)
            {
                _done = true;
                Enter(party, *entrance);
                return;
            }
        }
    }

private:
    uint32 _size;
    uint32 _level;
    bool _done = false;
    ObjectGuid _groupGuid;
    std::set<ObjectGuid> _members;

    void Enter(std::vector<Player*> const& party, AreaTriggerTeleport const& entrance)
    {
        Group* group = new Group;
        if (!group->Create(party.front()))
        {
            delete group;
            LOG_ERROR("playerbots", "BotLab failed to create party");
            return;
        }

        sGroupMgr->AddGroup(group);
        if (party.size() > 5)
        {
            group->ConvertToRaid();
            group->SetRaidDifficulty(party.size() == 25 ? RAID_DIFFICULTY_25MAN_NORMAL : RAID_DIFFICULTY_10MAN_NORMAL);
        }
        else
            group->SetDungeonDifficulty(DUNGEON_DIFFICULTY_NORMAL);

        for (Player* member : party)
        {
            if (member != party.front() && !group->AddMember(member))
            {
                LOG_ERROR("playerbots", "BotLab failed to add party member");
                group->Disband();
                return;
            }
        }

        LOG_INFO("playerbots", "BotLab sending {} random bots to map {}", party.size(), entrance.target_mapId);
        _groupGuid = group->GetGUID();
        for (Player* member : party)
        {
            _members.insert(member->GetGUID());
            if (!member->TeleportTo(entrance.target_mapId, entrance.target_X, entrance.target_Y, entrance.target_Z,
                                    entrance.target_Orientation))
                LOG_ERROR("playerbots", "BotLab teleport failed for {}", member->GetName());
        }
    }
};

#endif
