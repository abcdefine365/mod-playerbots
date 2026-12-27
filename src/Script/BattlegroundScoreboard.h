/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_BATTLEGROUNDSCOREBOARD_H
#define PLAYERBOTS_BATTLEGROUNDSCOREBOARD_H

#include <cstdint>
#include <vector>

namespace BattlegroundScoreboard
{
// Review the whole match once a second. A client refresh reads both sides from the current score map.
// Take a snapshot because each departure invalidates an entry in the live roster.
template <class Roster>
auto Departures(Roster const& roster, std::uint32_t remaining, std::uint32_t diff, std::uint32_t duration)
{
    constexpr std::uint32_t second = 1000;
    std::vector<typename Roster::key_type> bots;
    if (!remaining || remaining >= duration || duration - remaining < second ||
        (remaining - 1) / second == (remaining + diff - 1) / second)
        return bots;

    for (auto const& [guid, member] : roster)
    {
        if (!member || !member->GetSession())
            continue;

        // A connected player using self-bot mode also has a socket. Reserve the last second for the
        // normal strategy and queue cleanup before the core removes everyone.
        if (!member->GetSession()->IsHeadless())
        {
            if (remaining > second)
                return std::vector<typename Roster::key_type>{};
            continue;
        }
        bots.push_back(guid);
    }
    return bots;
}
}  // namespace BattlegroundScoreboard

#endif
