/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_HORACTIONCONTEXT_H
#define PLAYERBOTS_HORACTIONCONTEXT_H

#include "AttackAction.h"
#include "NamedObjectContext.h"

class InstanceScript;

class HoRDefendAction : public AttackAction
{
public:
    explicit HoRDefendAction(PlayerbotAI* botAI) : AttackAction(botAI, "hor defend") {}
    bool isUseful() override;
    bool Execute(Event event) override;

private:
    bool PrepareForHorror(InstanceScript* instance);
    uint32 falricStart = 0;
    uint32 lastObservation = 0;
    uint32 defendedCycle = 0;
    uint32 supportCycle = 0;
    uint32 falricInstance = 0;
};

class WotlkDungeonHoRActionContext : public NamedObjectContext<Action>
{
public:
    WotlkDungeonHoRActionContext() { creators["hor defend"] = &WotlkDungeonHoRActionContext::defend; }

private:
    static Action* defend(PlayerbotAI* botAI) { return new HoRDefendAction(botAI); }
};

#endif
