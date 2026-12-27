/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_POSACTIONCONTEXT_H
#define PLAYERBOTS_POSACTIONCONTEXT_H

#include "NamedObjectContext.h"
#include "PoSActions.h"
#include "PoSDefense.h"

class WotlkDungeonPoSActionContext : public NamedObjectContext<Action>
{
public:
    WotlkDungeonPoSActionContext()
    {
        creators["ick and krick"] = &WotlkDungeonPoSActionContext::ick_and_krick;
        creators["tyrannus"] = &WotlkDungeonPoSActionContext::tyrannus;
        creators["pos ambush"] = &WotlkDungeonPoSActionContext::ambush;
        creators["pos brand"] = &WotlkDungeonPoSActionContext::brand;
        creators["pos cover"] = &WotlkDungeonPoSActionContext::cover;
    }

private:
    static Action* ick_and_krick(PlayerbotAI* botAI) { return new IckAndKrickAction(botAI); }
    static Action* tyrannus(PlayerbotAI* botAI) { return new TyrannusAction(botAI); }
    static Action* ambush(PlayerbotAI* botAI) { return new PoSAmbushAction(botAI); }
    static Action* brand(PlayerbotAI* botAI) { return new PoSBrandAction(botAI); }
    static Action* cover(PlayerbotAI* botAI) { return new PoSCoverAction(botAI); }
};

#endif
