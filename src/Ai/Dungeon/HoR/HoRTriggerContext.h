/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_HORTRIGGERCONTEXT_H
#define PLAYERBOTS_HORTRIGGERCONTEXT_H

#include "NamedObjectContext.h"
#include "Trigger.h"

class HoRDefendTrigger : public Trigger
{
public:
    explicit HoRDefendTrigger(PlayerbotAI* botAI) : Trigger(botAI, "hor defend") {}
    bool IsActive() override;
};

class WotlkDungeonHoRTriggerContext : public NamedObjectContext<Trigger>
{
public:
    WotlkDungeonHoRTriggerContext() { creators["hor defend"] = &WotlkDungeonHoRTriggerContext::defend; }

private:
    static Trigger* defend(PlayerbotAI* botAI) { return new HoRDefendTrigger(botAI); }
};

#endif
