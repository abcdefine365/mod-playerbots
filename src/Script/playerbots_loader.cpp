/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include <charconv>
#include <cstdlib>
#include <cstring>

#include "BotLab.h"

void AddPlayerbotsScripts();

namespace
{
uint32 ReadLabNumber(char const* name)
{
    if (char const* value = std::getenv(name))
    {
        uint32 number = 0;
        auto const end = value + std::strlen(value);
        auto const parsed = std::from_chars(value, end, number);
        if (parsed.ec == std::errc{} && parsed.ptr == end)
            return number;
    }
    return 0;
}
}  // namespace

void Addmod_playerbotsScripts()
{
    AddPlayerbotsScripts();
    if (uint32 mapId = ReadLabNumber("PLAYERBOTS_LAB_MAP"))
    {
        uint32 const partySize = ReadLabNumber("PLAYERBOTS_LAB_PARTY");
        if (!partySize)
        {
            new BotLabQueue(mapId);
            if (mapId == MAP_STRAND_OF_THE_ANCIENTS)
            {
                new BotLabStrandEntry();
                new BotLabStrandDeath();
            }

            new BotLabBuildings(mapId);
        }
        new BotLab(mapId, partySize, ReadLabNumber("PLAYERBOTS_LAB_LEVEL"));
    }
}
