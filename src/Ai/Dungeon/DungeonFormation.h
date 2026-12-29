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
    Anchor,
    Rear,
    Lane,
    Rejoin,
    Boulder
};

struct State
{
    std::uint32_t Checked = 0;
    std::uint32_t Moved = 0;
    std::uint32_t Spline = 0;
    std::uint32_t Instance = 0;
    std::uint64_t Focus = 0;
    std::uint32_t Settled = 0;
    float Facing = 0.0f;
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

constexpr bool LeaveShelter(unsigned stacks, bool visible, float distance, bool hasVictim)
{
    return !stacks && distance <= 80.0f && (!visible || (!hasVictim && distance > 32.0f));
}

static_assert(LeaveShelter(0, false, 20.0f, false));
static_assert(LeaveShelter(0, true, 65.0f, false));
static_assert(!LeaveShelter(1, false, 20.0f, false));
static_assert(LeaveShelter(0, false, 20.0f, true));
static_assert(!LeaveShelter(0, true, 20.0f, false));

constexpr bool ClearLanding(float before, float after)
{
    return after >= 7.0f || (before < 7.0f && after >= before + 3.0f);
}

static_assert(!ClearLanding(9.0f, 5.0f));
static_assert(!ClearLanding(3.0f, 3.5f));
static_assert(ClearLanding(1.0f, 6.0f));

constexpr bool KeepAnchor(unsigned threats, unsigned facing, bool stable)
{
    return !stable || threats == 0 || threats != facing;
}

constexpr bool RearNeeded(float cosine, bool targeted, bool stable, bool tail)
{
    return !targeted && stable && (cosine > 0.0f || (tail && cosine < -0.65f));
}

constexpr bool LeaveLane(bool targeted, bool stable, float nearest, float distance, float minimum)
{
    return !targeted && stable && (nearest < 3.0f || distance <= minimum);
}

constexpr float ShotFloor(float minimum, bool ranged, float melee, float reach)
{
    return ranged ? minimum + melee : minimum > 0.0f ? minimum + reach : 0.0f;
}

float HunterFloor(Player* bot, Unit* target);

enum class Shape
{
    Pack,
    Front,
    Flank,
    Shelter,
    Script
};

constexpr Shape FormationFor(unsigned entry, bool boss, bool casting)
{
    if (casting && boss)
        return Shape::Script;
    switch (entry)
    {
        case 23954:  // Ingvar
        case 23980:
            return Shape::Front;
        case 26723:  // Keristrasza
            return Shape::Flank;
        case 36494:  // Garfrost
            return Shape::Shelter;
        case 27977:  // Krystallus
        case 28923:  // Loken
        case 36476:  // Ick
            return Shape::Script;
        default:
            return boss ? Shape::Script : Shape::Pack;
    }
}

bool Adjust(PlayerbotAI* ai, State& state, Player* tank, Player* healer, std::span<Player* const> party);
void Finish(Player* bot, State& state);
}  // namespace DungeonFormation

#endif
