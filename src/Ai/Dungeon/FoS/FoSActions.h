/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_FOSACTIONS_H
#define PLAYERBOTS_FOSACTIONS_H

#include "AttackAction.h"
#include "MovementActions.h"
#include "Position.h"

Position const BRONJAHM_TANK_POSITION = Position(5297.920f, 2506.698f, 686.068f);

class InterruptSoulguardAction : public Action
{
public:
    explicit InterruptSoulguardAction(PlayerbotAI* botAI) : Action(botAI, "interrupt soulguard") {}
    bool Execute(Event event) override;
};

class FocusSoulguardAction : public AttackAction
{
public:
    explicit FocusSoulguardAction(PlayerbotAI* botAI) : AttackAction(botAI, "focus soulguard") {}
    bool Execute(Event event) override;
};

class MoveFromBronjahmAction : public MovementAction
{
public:
    MoveFromBronjahmAction(PlayerbotAI* botAI) : MovementAction(botAI, "move from bronjahm") {}
    bool Execute(Event event) override;
};

class AttackCorruptedSoulFragmentAction : public AttackAction
{
public:
    AttackCorruptedSoulFragmentAction(PlayerbotAI* botAI) : AttackAction(botAI, "attack corrupted soul fragment") {}
    bool Execute(Event event) override;
};

class BronjahmGroupPositionAction : public AttackAction
{
public:
    BronjahmGroupPositionAction(PlayerbotAI* botAI) : AttackAction(botAI, "bronjahm group position") {}

    bool Execute(Event event) override;

    bool isUseful() override;
};

class DevourerOfSoulsAction : public MovementAction
{
public:
    explicit DevourerOfSoulsAction(PlayerbotAI* botAI) : MovementAction(botAI, "devourer of souls") {}
    bool LeaveWell();
    bool Execute(Event event) override;
};

#endif
