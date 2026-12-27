/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_POSDEFENSE_H
#define PLAYERBOTS_POSDEFENSE_H

#include "AttackAction.h"
#include "MovementActions.h"
#include "Multiplier.h"
#include "Trigger.h"

class PoSAmbushTrigger : public Trigger
{
public:
    explicit PoSAmbushTrigger(PlayerbotAI* botAI) : Trigger(botAI, "pos ambush") {}
    bool IsActive() override;
};

class PoSAmbushAction : public AttackAction
{
public:
    explicit PoSAmbushAction(PlayerbotAI* botAI) : AttackAction(botAI, "pos ambush") {}
    bool Execute(Event event) override;
};

class PoSAmbushMultiplier : public Multiplier
{
public:
    explicit PoSAmbushMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "pos ambush") {}
    float GetValue(Action* action) override;
};

class PoSBrandTrigger : public Trigger
{
public:
    explicit PoSBrandTrigger(PlayerbotAI* botAI) : Trigger(botAI, "pos brand") {}
    bool IsActive() override;
};

class PoSBrandAction : public Action
{
public:
    explicit PoSBrandAction(PlayerbotAI* botAI) : Action(botAI, "pos brand") {}
    bool Execute(Event event) override;
};

class PoSCoverTrigger : public Trigger
{
public:
    explicit PoSCoverTrigger(PlayerbotAI* botAI) : Trigger(botAI, "pos cover") {}
    bool IsActive() override;
};

class PoSCoverAction : public MovementAction
{
public:
    explicit PoSCoverAction(PlayerbotAI* botAI) : MovementAction(botAI, "pos cover") {}
    bool isUseful() override;
    bool Execute(Event event) override;
};

class PoSBrandMultiplier : public Multiplier
{
public:
    explicit PoSBrandMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "pos brand") {}
    float GetValue(Action* action) override;
};

#endif
