/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_POSACTIONS_H
#define PLAYERBOTS_POSACTIONS_H

#include "AttackAction.h"
#include "Position.h"

class Aura;

Position const ICKANDKRICK_TANK_POSITION = Position(816.8508f, 102.331505f, 509.1586f);

class PitPoolAction : public AttackAction
{
protected:
    using AttackAction::AttackAction;
    bool LeavePool(Unit* boss, Aura* aura);
};

class IckAndKrickAction : public PitPoolAction
{
public:
    IckAndKrickAction(PlayerbotAI* botAI) : PitPoolAction(botAI, "ick and krick") {}
    bool Execute(Event event) override;

    bool TankPosition(Unit* boss);
    bool Pursuit(bool pursuit, Unit* boss);
    bool PoisonNova(bool poisonNova, Unit* boss);
    bool ExplosiveBarrage(Unit* boss);
};

class TyrannusAction : public PitPoolAction
{
public:
    TyrannusAction(PlayerbotAI* botAI) : PitPoolAction(botAI, "tyrannus") {}
    bool Execute(Event event) override;

    bool RangedSpread(bool rangedSpread);
};
#endif
