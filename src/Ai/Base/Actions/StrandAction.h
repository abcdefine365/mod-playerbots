/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef MOD_PLAYERBOTS_STRANDACTION_H
#define MOD_PLAYERBOTS_STRANDACTION_H

#include <optional>

#include "AttackAction.h"
#include "Position.h"

class Creature;
class GameObject;

class StrandAction final : public AttackAction
{
public:
    explicit StrandAction(PlayerbotAI* botAI) : AttackAction(botAI, "strand objective") {}

    bool isUseful() override;
    bool Execute(Event event) override;
    static void UpdatePassage(PlayerbotAI* ai);
    static bool KeepPassage(Player* player);
    static bool CanRideThrough(Player* player);
    static bool IsReinforcing(Player* player);
    static ObjectGuid GetEscort(Player* player);

private:
    bool Approach(Position const& destination, float stop);
    bool Interact(GameObject* object);
    bool Board(Creature* vehicle);
    bool Escort(Creature* engine);
    std::optional<Position> _lastPickup;
    uint32 _nextCharge = 0;
    uint32 _nextOpen = 0;
    uint32 _lastInstance = 0;
};

#endif
