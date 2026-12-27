/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_HORACTIONCONTEXT_H
#define PLAYERBOTS_HORACTIONCONTEXT_H

#include "AttackAction.h"
#include "NamedObjectContext.h"

class HoRDefendAction : public AttackAction
{
public:
    explicit HoRDefendAction(PlayerbotAI* botAI) : AttackAction(botAI, "hor defend") {}
    bool isUseful() override;
    bool Execute(Event event) override;
};

class WotlkDungeonHoRActionContext : public NamedObjectContext<Action>
{
public:
    WotlkDungeonHoRActionContext() { creators["hor defend"] = &WotlkDungeonHoRActionContext::defend; }

private:
    static Action* defend(PlayerbotAI* botAI) { return new HoRDefendAction(botAI); }
};

#endif
