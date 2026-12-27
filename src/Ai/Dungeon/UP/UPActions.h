/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_UPACTIONS_H
#define PLAYERBOTS_UPACTIONS_H

#include "MovementActions.h"
#include "ObjectGuid.h"

class AdvanceSkadiGauntletAction : public MovementAction
{
public:
    explicit AdvanceSkadiGauntletAction(PlayerbotAI* botAI) : MovementAction(botAI, "advance skadi gauntlet") {}
    bool isUseful() override;
    bool Execute(Event event) override;
};

class UseSkadiHarpoonAction : public MovementAction
{
public:
    explicit UseSkadiHarpoonAction(PlayerbotAI* botAI) : MovementAction(botAI, "use skadi harpoon") {}
    bool isUseful() override;
    bool Execute(Event event) override;

private:
    ObjectGuid _object;
};

class AvoidFreezingCloudAction : public MovementAction
{
public:
    AvoidFreezingCloudAction(PlayerbotAI* botAI) : MovementAction(botAI, "avoid freezing cloud") {}
    bool Execute(Event event) override;
};

class AvoidSkadiWhirlwindAction : public MovementAction
{
public:
    AvoidSkadiWhirlwindAction(PlayerbotAI* botAI) : MovementAction(botAI, "avoid skadi whirlwind") {}
    bool Execute(Event event) override;
};

#endif
