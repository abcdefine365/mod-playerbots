/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_SIGNALS_H
#define PLAYERBOTS_DUNGEON_SIGNALS_H

#include <cstdint>

namespace DungeonGuide
{
enum class Signal : std::uint8_t
{
    None,
    Offer,
    Ready,
    Confirm,
    Paused,
    Follow,
    Blocked,
    Roster,
    Combat,
    Revive,
    Recover,
    Mana,
    Sight,
    Range,
    Target,
    Hold,
    Pending,
    Smash,
    Cold,
    Spread,
    Nova,
    Rock,
    Chase,
    Poison
};

struct Feedback
{
    Signal Last = Signal::None;
    std::uint32_t Time = 0;

    constexpr bool Send(Signal next, std::uint32_t now, bool requested)
    {
        if (next == Signal::None)
            return false;
        if (Last != Signal::None && now - Time < (requested ? 1500u : next == Last ? 18000u : 3500u))
            return false;
        Last = next;
        Time = now;
        return true;
    }
};

constexpr Signal Hazard(unsigned cast, bool pursued, bool knocked, unsigned cold, unsigned frost)
{
    switch (cast)
    {
        case 52960:
        case 59835:
            return Signal::Nova;
        case 68989:
        case 70434:
            return Signal::Poison;
        case 50810:
        case 61546:
            return Signal::Spread;
        case 42669:
        case 42723:
        case 59706:
        case 59709:
            return Signal::Smash;
    }
    if (pursued)
        return Signal::Chase;
    if (knocked)
        return Signal::Spread;
    if (cold >= 3)
        return Signal::Cold;
    if (frost >= 6)
        return Signal::Rock;
    return Signal::None;
}

struct Message
{
    char const* Key;
    char const* Text;
};

constexpr Message Describe(Signal signal)
{
    switch (signal)
    {
        case Signal::Offer:
            return {"dungeon_call_offer",
                    "I am waiting for instructions. Use guide lead to start or guide follow to take over."};
        case Signal::Ready:
            return {"dungeon_call_ready", "I am ready to continue. I will ask before the next boss or event."};
        case Signal::Confirm:
            return {"dungeon_call_confirm",
                    "I am waiting for guide ready before the next boss or event. Use guide pause to wait."};
        case Signal::Paused:
            return {"dungeon_call_paused", "I paused the route. Use guide resume when ready."};
        case Signal::Follow:
            return {"dungeon_call_follow", "You are leading. I will follow and help in combat."};
        case Signal::Blocked:
            return {"dungeon_call_blocked",
                    "The route is blocked. Use guide follow to take over or guide resume to retry."};
        case Signal::Roster:
            return {"dungeon_call_roster", "I need a full party here with one tank and one healer before I can lead."};
        case Signal::Combat:
            return {"dungeon_call_combat", "We are in combat. I will check the group again after the fight."};
        case Signal::Revive:
            return {"dungeon_call_revive", "I am waiting for a fallen party member to return."};
        case Signal::Recover:
            return {"dungeon_call_recover", "I am waiting for the party to finish resting or recover health."};
        case Signal::Mana:
            return {"dungeon_call_mana", "I am waiting for the healer to recover mana."};
        case Signal::Sight:
            return {"dungeon_call_sight", "I cannot see everyone. Please regroup on the same side of the corner."};
        case Signal::Range:
            return {"dungeon_call_range", "We are too far apart for the next pull. Please regroup."};
        case Signal::Target:
            return {"dungeon_call_target",
                    "I cannot pull that target. Select a nearby hostile in sight and try guide pull again."};
        case Signal::Hold:
            return {"dungeon_call_hold", "I am holding position. End the stay order before asking me to lead."};
        case Signal::Pending:
            return {"dungeon_call_pending", "I am checking the selected pull. Use guide pause to cancel."};
        case Signal::Smash:
            return {"dungeon_call_smash", "Smash! Step out of the frontal arc."};
        case Signal::Cold:
            return {"dungeon_call_cold", "Intense Cold is stacking. Move or jump when free."};
        case Signal::Spread:
            return {"dungeon_call_spread", "Shatter! Spread out after the knockback."};
        case Signal::Nova:
            return {"dungeon_call_nova", "Lightning Nova! Move away, then return close to Loken."};
        case Signal::Rock:
            return {"dungeon_call_rock", "Permafrost is stacking. Use a rock for cover and keep the healer in sight."};
        case Signal::Chase:
            return {"dungeon_call_chase", "Ick is chasing you. Run away from the group."};
        case Signal::Poison:
            return {"dungeon_call_poison", "Poison Nova! Move away from Ick."};
        case Signal::None:
            break;
    }
    return {"", ""};
}
}  // namespace DungeonGuide
#endif
