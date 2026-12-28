/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_AKACTIONS_H
#define PLAYERBOTS_AKACTIONS_H

#include "AttackAction.h"
#include "MovementActions.h"

class AttackNadoxGuardianAction : public AttackAction
{
public:
    AttackNadoxGuardianAction(PlayerbotAI* botAI) : AttackAction(botAI, "attack nadox guardian") {}
    bool Execute(Event event) override;
};

class AvoidTaldaramSphereAction : public MovementAction
{
public:
    explicit AvoidTaldaramSphereAction(PlayerbotAI* ai) : MovementAction(ai, "avoid taldaram sphere") {}
    bool isUseful() override;
    bool Execute(Event event) override;
};

class UseHealthyMushroomAction : public AttackAction
{
public:
    UseHealthyMushroomAction(PlayerbotAI* botAI) : AttackAction(botAI, "use healthy mushroom") {}
    bool Execute(Event event) override;
};

class AttackJedogaVolunteerAction : public AttackAction
{
public:
    AttackJedogaVolunteerAction(PlayerbotAI* botAI) : AttackAction(botAI, "attack jedoga volunteer") {}
    bool Execute(Event event) override;
};

class AvoidShadowCrashAction : public MovementAction
{
public:
    AvoidShadowCrashAction(PlayerbotAI* botAI) : MovementAction(botAI, "avoid shadow crash") {}
    bool Execute(Event event) override;
};

#endif
