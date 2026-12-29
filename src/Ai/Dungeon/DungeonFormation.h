/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_FORMATION_H
#define PLAYERBOTS_DUNGEON_FORMATION_H

#include <cstdint>
#include <span>

class Player;
class PlayerbotAI;
class Unit;

namespace DungeonFormation
{
enum class Step : std::uint8_t
{
    Hold,
    Cover,
    Retreat,
    Anchor
};

struct State
{
    std::uint32_t Checked = 0;
    std::uint32_t Moved = 0;
    std::uint32_t Spline = 0;
    std::uint32_t Instance = 0;
    Step Last = Step::Hold;
};

struct Link
{
    float Distance;
    bool Sight;
    bool Demand;
    bool Threat;
};

constexpr Step Support(Link link)
{
    if (link.Threat && link.Distance > 9.0f)
        return Step::Retreat;
    if (!link.Demand || (link.Distance <= 32.0f && link.Sight))
        return Step::Hold;
    return Step::Cover;
}

constexpr bool MayAdjust(bool bot, bool voluntary, bool held, bool moving, bool casting)
{
    return bot && voluntary && !held && !moving && !casting;
}

constexpr bool SafePull(float distance, bool mutualSight, bool healing, bool standing)
{
    return mutualSight && distance <= 32.0f && !healing && standing;
}

constexpr bool SafeApproach(float start, float finish, float radius)
{
    return finish >= radius + 2.0f || finish >= start;
}

constexpr bool KeepAnchor(unsigned threats, unsigned facing, bool stable)
{
    return !stable || threats == 0 || threats != facing;
}

bool Adjust(PlayerbotAI* ai, State& state, Player* tank, Player* healer, std::span<Player* const> party);
void Finish(Player* bot, State& state);
}  // namespace DungeonFormation

#endif
