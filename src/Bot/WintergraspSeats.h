/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_WINTERGRASPSEATS_H
#define PLAYERBOTS_WINTERGRASPSEATS_H

#include <algorithm>
#include <cstdint>

namespace BotWintergrasp
{
// Occupied includes both confirmed players and live entry offers, exactly as in Battlefield.
struct Seats
{
    std::uint32_t limit;
    std::uint32_t reserve;
    std::uint32_t occupied;
    std::uint32_t volunteers;
    std::uint32_t leaving;

    [[nodiscard]] constexpr std::uint32_t Capacity() const { return limit > reserve ? limit - reserve : 0; }

    [[nodiscard]] constexpr std::uint32_t Releases() const
    {
        if (occupied <= Capacity())
            return 0;

        auto const needed = std::min(volunteers, occupied - Capacity());
        return needed > leaving ? needed - leaving : 0;
    }

    // A reply to an existing invitation needs no new seat. Only recruit again after the quiet period.
    [[nodiscard]] constexpr bool CanEnter(bool quiet, std::uint32_t remainingMs, bool hasOffer) const
    {
        if (!quiet || remainingMs <= 120000 || leaving || !Capacity())
            return false;

        return hasOffer ? occupied <= Capacity() : occupied < Capacity();
    }
};
}  // namespace BotWintergrasp

#endif
