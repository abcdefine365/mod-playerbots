/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_PROGRESS_H
#define PLAYERBOTS_DUNGEON_PROGRESS_H

#include <array>
#include <cstdint>

namespace DungeonGuide
{
struct GroundPoint
{
    float X = 0, Y = 0, Z = 0;

    constexpr bool Near(GroundPoint other, float radius) const
    {
        float const dx = X - other.X, dy = Y - other.Y, dz = Z - other.Z;
        return dx * dx + dy * dy + dz * dz <= radius * radius;
    }
};

struct GroundTrail
{
    struct Sample
    {
        GroundPoint Point;
        std::uint32_t Time = 0;
    };
    std::array<Sample, 8> Steps{};
    unsigned Next = 0;
    unsigned Count = 0;

    constexpr Sample const& Recent(unsigned index) const
    {
        return Steps[(Next + Steps.size() - 1 - index) % Steps.size()];
    }

    constexpr bool NeedsSample(GroundPoint point, std::uint32_t now) const
    {
        return !Count || (now - Recent(0).Time >= 1000 && !Recent(0).Point.Near(point, 2.0f));
    }

    constexpr void Add(GroundPoint point, std::uint32_t now)
    {
        Steps[Next] = {point, now};
        Next = (Next + 1) % Steps.size();
        if (Count < Steps.size())
            ++Count;
    }
};

constexpr bool MayRecover(bool active, bool pending, bool bot, bool mixed, bool driverControlled, bool sameOwner)
{
    return active && !pending && bot && sameOwner && (!mixed || driverControlled);
}

enum class WalkOrder
{
    Continue,
    Hold,
    Recover,
    Block
};

// Only observed movement can clear a stall. Path acceptance and spline IDs are deliberately absent.
struct WalkProgress
{
    using Time = std::uint32_t;
    GroundPoint Goal, Last, Previous;
    Time Improved = 0;
    Time Observed = 0;
    Time Retry = 0;
    Time Joined = 0;
    float Best = 0;
    unsigned Step = 0;
    unsigned Reversals = 0;
    unsigned Attempts = 0;
    bool Tracking = false;
    bool Stopped = false;
    bool Pair = false;
    bool Together = false;
    bool Obstructed = false;

    constexpr WalkOrder Observe(Time now, unsigned step, GroundPoint here, GroundPoint goal, float distance,
                                bool moving, bool joined)
    {
        constexpr Time gap = 10000;
        constexpr Time stable = 2000;
        constexpr Time stuck = 12000;
        constexpr Time loop = 6000;
        constexpr Time retry = 4000;
        constexpr unsigned limit = 8;
        if (Tracking && (step != Step || now - Observed > gap || !goal.Near(Goal, 4.0f)))
            *this = {};
        Observed = now;
        if (joined)
        {
            if (!Together)
                Joined = now;
            Together = true;
            if (now - Joined >= stable)
                *this = {};
            return WalkOrder::Continue;
        }

        Together = false;
        if (!Tracking || distance + 1.0f < Best)
        {
            Tracking = true;
            Goal = goal;
            Step = step;
            Improved = now;
            Best = distance;
            Reversals = Attempts = 0;
            Stopped = Pair = Obstructed = false;
        }
        if (!moving && (!Stopped || !here.Near(Last, 0.6f)))
        {
            Reversals = Pair && here.Near(Previous, 0.8f) ? Reversals + 1 : 0;
            Previous = Last;
            Last = here;
            Pair = Stopped;
            Stopped = true;
        }
        if (!Attempts && now - Improved < (Reversals >= 2 ? loop : stuck))
            return WalkOrder::Continue;
        if (moving || (Attempts && now - Retry < retry))
            return WalkOrder::Hold;
        if (Attempts >= limit)
            return WalkOrder::Block;

        ++Attempts;
        Retry = now;
        return WalkOrder::Recover;
    }
};
}  // namespace DungeonGuide

#endif
