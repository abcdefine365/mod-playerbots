/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_VEHICLEACTIONS_H
#define PLAYERBOTS_VEHICLEACTIONS_H

#include "AttackAction.h"
#include "Event.h"
#include "MovementActions.h"
#include "ObjectGuid.h"

class Player;
class PlayerbotAI;
class BattlegroundIC;
class Unit;
class WorldPacket;

namespace IsleSiege
{
constexpr float EscortThreatRange = 40.0f;

struct GroundStatus
{
    ObjectGuid escort;
    ObjectGuid intercept;
    uint32 bomb = 0;
    bool retreat = false;
    float displacement = 0.0f;
};

GroundStatus GetGroundStatus(Player* player);
bool NeedsBombClearance(Player* player);
Unit* EscortThreat(Player* guard, Unit* vehicle);
Unit* PrepareGroundAttack(Player* player, Unit* target);
bool SetObjective(BattlegroundIC* island, PlayerbotAI* ai, bool driver);
bool TryCounterFire(PlayerbotAI* ai, uint32 spellId);
void HandleBuildingDamage(Player* player, WorldPacket const& packet);
}  // namespace IsleSiege

class IsleKeepCannonAction : public MovementAction
{
public:
    IsleKeepCannonAction(PlayerbotAI* botAI) : MovementAction(botAI, "isle keep cannon") {}

    bool isUseful() override;
    bool Execute(Event event) override;
};

class IsleGunshipAction : public MovementAction
{
public:
    IsleGunshipAction(PlayerbotAI* botAI) : MovementAction(botAI, "isle gunship") {}

    static bool UpdateDrop(Player* player);
    bool isUseful() override;
    bool Execute(Event event) override;
};

class IsleLaunchAction : public Action
{
public:
    IsleLaunchAction(PlayerbotAI* botAI) : Action(botAI, "isle launch") {}

    bool isUseful() override;
    bool Execute(Event event) override;
};

class IsleEscortAction : public AttackAction
{
public:
    IsleEscortAction(PlayerbotAI* botAI) : AttackAction(botAI, "isle escort vehicle") {}

    bool isUseful() override;
    bool Execute(Event event) override;
};

class IsleInterceptAction : public AttackAction
{
public:
    IsleInterceptAction(PlayerbotAI* botAI) : AttackAction(botAI, "isle intercept vehicle") {}

    bool isUseful() override;
    bool Execute(Event event) override;
};

class IsleBombAction : public MovementAction
{
public:
    IsleBombAction(PlayerbotAI* botAI) : MovementAction(botAI, "isle use bomb") {}

    bool isUseful() override;
    bool Execute(Event event) override;
};

class EnterVehicleAction : public MovementAction
{
public:
    EnterVehicleAction(PlayerbotAI* botAI, std::string const& name = "enter vehicle") : MovementAction(botAI, name) {}

    bool Execute(Event event) override;
    static ObjectGuid GetIsleAssignment(Player* player);

protected:
    bool EnterVehicle(Unit* vehicleBase, bool moveIfFar);
};

class LeaveVehicleAction : public MovementAction
{
public:
    LeaveVehicleAction(PlayerbotAI* botAI, std::string const& name = "leave vehicle") : MovementAction(botAI, name) {}

    bool Execute(Event event) override;
};

#endif
