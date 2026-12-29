/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_REGIONS_H
#define PLAYERBOTS_DUNGEON_REGIONS_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>

#include "DungeonProgress.h"

namespace DungeonGuide::Regions
{
enum class Travel
{
    Hold,
    Deck,
    Local,
    Regional
};

constexpr Travel SelectTravel(bool carried, bool forced, bool deck, bool scripted, bool regional)
{
    if (carried || forced)
        return Travel::Hold;
    if (deck)
        return Travel::Deck;
    if (scripted || !regional)
        return Travel::Local;
    return Travel::Regional;
}

struct Crossing
{
    GroundPoint Point;
    unsigned Stage;
};

struct Link
{
    unsigned From;
    unsigned To;
};

// Assign lanes by roster order, never by an actor's distance from a moving leader.
// The center remains the fallback for narrow crossings and for the leader.
constexpr float Lane(unsigned slot, unsigned leader, unsigned size)
{
    if (slot >= size || leader >= size || slot == leader)
        return 0.0f;

    unsigned const index = slot < leader ? slot : slot - 1;
    float const offset = 1.25f + 0.75f * ((index / 2) % 2);
    return index % 2 ? -offset : offset;
}

inline GroundPoint Approach(GroundPoint here, GroundPoint center, float offset)
{
    float const dx = center.X - here.X, dy = center.Y - here.Y;
    float const length = std::hypot(dx, dy);
    if (length < 8.0f)
        return center;
    return {center.X - offset * dy / length, center.Y + offset * dx / length, center.Z};
}

enum class Action
{
    Outside,
    Direct,
    Via,
    Closed
};

struct Plan
{
    Action Order = Action::Outside;
    GroundPoint Goal;
    unsigned From = 0;
    unsigned Next = 0;
    unsigned To = 0;
};

// Consecutive crossings form a directed path. Extra links are explicitly surveyed alternatives.
// Stages belong to the instance, never to the actor. No link may bypass an unopened stage.
template <std::size_t N>
struct Corridor
{
    static_assert(N > 1 && N <= 32);

    std::array<Crossing, N> Nodes;
    std::span<Link const> Links;

    constexpr bool Valid() const
    {
        for (unsigned i = 1; i < N; ++i)
        {
            GroundPoint const a = Nodes[i - 1].Point, b = Nodes[i].Point;
            if (Nodes[i].Stage < Nodes[i - 1].Stage || GroundPoint{a.X, a.Y, b.Z}.Near(b, 0.1f))
                return false;
        }
        for (Link const& link : Links)
            if (link.To >= N || link.From >= link.To || Nodes[link.From].Stage != Nodes[link.To].Stage)
                return false;
        return true;
    }

    Plan Route(GroundPoint here, GroundPoint goal, unsigned stage, bool clear) const
    {
        auto const start = Locate(here);
        auto const finish = Locate(goal);
        if (start.Left == N || finish.Left == N)
            return {};

        unsigned const from = here.Near(Nodes[start.Right].Point, 5.0f) ? start.Right : start.Left;
        unsigned const to = goal.Near(Nodes[finish.Left].Point, 4.0f) ? finish.Left : finish.Right;
        if (from >= to)
            return {};

        if (stage < Nodes[to].Stage)
            return {Action::Closed, here, from, from, to};

        // Relax the forward graph in topological order. A blocked view rules out a
        // shortcut on this leg. Subsequent legs are re-evaluated at the next stop.
        std::array<float, N> cost{};
        std::array<unsigned, N> first{};
        auto point = [&](unsigned i) { return i == from ? here : i == to ? goal : Nodes[i].Point; };
        for (unsigned i = from + 1; i <= to; ++i)
        {
            auto visit = [&](unsigned previous)
            {
                GroundPoint const a = point(previous), b = point(i);
                float const distance = std::sqrt(Squared(a, b));
                float const candidate = cost[previous] + distance;
                if (previous == i - 1 || candidate <= cost[i])
                {
                    cost[i] = candidate;
                    first[i] = previous == from ? i : first[previous];
                }
            };
            visit(i - 1);
            for (Link const& link : Links)
                if (link.To == i && link.From >= from && link.From < i && (link.From != from || clear))
                    visit(link.From);
        }

        unsigned const next = first[to];
        if (next == to || goal.Near(Nodes[next].Point, 5.0f))
            return {Action::Direct, goal, from, to, to};

        return {Action::Via, Nodes[next].Point, from, next, to};
    }

private:
    struct Segment
    {
        unsigned Left = N;
        unsigned Right = N;
    };

    static float Squared(GroundPoint a, GroundPoint b)
    {
        float const dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
        return dx * dx + dy * dy + dz * dz;
    }

    // Attach to a corridor, not the closest room in plan view. Interpolate the floor along ramps.
    Segment Locate(GroundPoint p) const
    {
        Segment best;
        float limit = 14.0f * 14.0f;
        for (unsigned i = 1; i < N; ++i)
        {
            GroundPoint const a = Nodes[i - 1].Point, b = Nodes[i].Point;
            float const dx = b.X - a.X, dy = b.Y - a.Y, dz = b.Z - a.Z;
            float const length = dx * dx + dy * dy;
            if (length < 0.01f)
                continue;

            float const t = std::clamp(((p.X - a.X) * dx + (p.Y - a.Y) * dy) / length, 0.0f, 1.0f);
            GroundPoint const projected{a.X + t * dx, a.Y + t * dy, a.Z + t * dz};
            float const error = Squared(p, projected);
            if (std::abs(p.Z - projected.Z) <= 4.0f && error < limit)
            {
                best = {i - 1, i};
                limit = error;
            }
        }
        return best;
    }
};
}  // namespace DungeonGuide::Regions

#endif
