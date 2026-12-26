/*
 * This file is part of the mod-playerbots Project. See AUTHORS file for Copyright information
 */

#ifndef MOD_PLAYERBOTS_STRANDSTATE_H
#define MOD_PLAYERBOTS_STRANDSTATE_H

#include <array>

#include "BattlegroundSA.h"
#include "WorldStatePackets.h"

// Use the same round and graveyard information that a newly joined client receives.
struct StrandState
{
    TeamId attackers = TEAM_NEUTRAL;
    bool active = false;
    std::array<TeamId, 3> graveyards = {TEAM_NEUTRAL, TEAM_NEUTRAL, TEAM_NEUTRAL};

    void Read(BattlegroundSA& bg)
    {
        WorldPackets::WorldState::InitWorldStates states;
        bg.FillInitialWorldStates(states);
        for (auto const& state : states.Worldstates)
        {
            TeamId const team = state.Value ? TEAM_ALLIANCE : TEAM_HORDE;
            switch (state.VariableID)
            {
                case WORLD_STATE_BATTLEGROUND_SA_ALLIANCE_ATTACKS:
                    attackers = team;
                    break;
                case WORLD_STATE_BATTLEGROUND_SA_ENABLE_TIMER:
                    active = state.Value && bg.GetStatus() == STATUS_IN_PROGRESS;
                    break;
                case WORLD_STATE_BATTLEGROUND_SA_RIGHT_GY_ALLIANCE:
                    graveyards[0] = team;
                    break;
                case WORLD_STATE_BATTLEGROUND_SA_LEFT_GY_ALLIANCE:
                    graveyards[1] = team;
                    break;
                case WORLD_STATE_BATTLEGROUND_SA_CENTER_GY_ALLIANCE:
                    graveyards[2] = team;
                    break;
            }
        }
    }
};

#endif
