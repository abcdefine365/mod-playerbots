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
// One prompt per encounter, followed by at most two reminders. Never catch up in a burst.
struct BossPrompt
{
    std::uint32_t Last = 0;
    unsigned Reminders = 0;

    constexpr bool Repeat(std::uint32_t now)
    {
        if (Reminders >= 2 || now - Last < (Reminders ? 30000u : 15000u))
            return false;

        Last = now;
        ++Reminders;
        return true;
    }
};

struct GroundPoint
{
    float X = 0, Y = 0, Z = 0;

    constexpr bool Near(GroundPoint other, float radius) const
    {
        float const dx = X - other.X, dy = Y - other.Y, dz = Z - other.Z;
        return dx * dx + dy * dy + dz * dz <= radius * radius;
    }
};

// A visible tank can stand on the edge above the follower's projected floor.
constexpr bool AtFormationStop(GroundPoint here, GroundPoint tank)
{
    float const dx = here.X - tank.X, dy = here.Y - tank.Y, dz = here.Z - tank.Z;
    return dx * dx + dy * dy <= 16.0f && dz * dz <= 36.0f;
}

// A fight can end between route stops. Stay in the same corridor and on the same floor.
constexpr bool OnForwardSegment(GroundPoint here, GroundPoint from, GroundPoint to, float radius)
{
    float const dx = to.X - from.X, dy = to.Y - from.Y;
    float const length2 = dx * dx + dy * dy;
    if (length2 <= radius * radius)
        return false;
    float const t = ((here.X - from.X) * dx + (here.Y - from.Y) * dy) / length2;
    if (t <= 0.0f || t >= 1.0f || t * t * length2 <= radius * radius)
        return false;
    float const x = here.X - (from.X + t * dx), y = here.Y - (from.Y + t * dy);
    float const z = here.Z - (from.Z + t * (to.Z - from.Z));
    return x * x + y * y <= radius * radius && z * z <= 9.0f;
}

// Short uphill combat moves can project onto a ledge without a route back to the party.
constexpr bool NeedsReturnProbe(float dx, float dy, float rise)
{
    float const horizontal = dx * dx + dy * dy;
    return rise > 1.8f && horizontal <= 12.0f * 12.0f && horizontal < 4.0f * rise * rise;
}

constexpr bool SteepDrop(GroundPoint from, GroundPoint to)
{
    float const drop = from.Z - to.Z;
    return drop > 3.0f && NeedsReturnProbe(to.X - from.X, to.Y - from.Y, drop);
}

// A short vertical launch can be replaced by a stun in midair. Only resume
// descent over the original landing, on the same floor and in the same instance.
struct VerticalLanding
{
    GroundPoint End;
    std::uint32_t Started = 0;
    bool Pending = false;

    constexpr bool Suspended(std::uint32_t now, GroundPoint here) const
    {
        float const height = here.Z - End.Z;
        return Pending && now - Started <= 300000 && height >= 3.0f && height <= 18.0f &&
               End.Near({here.X, here.Y, End.Z}, 1.0f);
    }
};

// A moving caster can carry a launch outside the normal room bounds. The last observed
// source can authorize a local landing check, never a move to a remembered destination.
struct LaunchArea
{
    GroundPoint Source;
    std::uint32_t Instance = 0;
    std::uint32_t Time = 0;

    constexpr bool Contains(std::uint32_t now, std::uint32_t instance, GroundPoint actor) const
    {
        return instance && Instance == instance && now - Time <= 90000 && Source.Near(actor, 28.0f);
    }
};

// Match both the short probe below the actor and the floor that MoveFall will use.
constexpr bool AbovePlatform(float z, float platform, float support, float landing, float maxGap = 4.0f)
{
    float const gap = z - support;
    return gap >= 1.75f && gap <= maxGap && support >= platform - 0.5f && support <= platform + 0.5f &&
           landing >= support - 0.1f && landing <= support + 0.1f;
}

// A headless player can retain a fall flag or hang above a platform after a spline is replaced.
// Require repeated observations at the same position on the same finished spline.
struct LandingCheck
{
    GroundPoint Point;
    std::uint32_t Instance = 0, Spline = 0, Since = 0, Last = 0;
    bool Tracking = false;

    constexpr bool Observe(std::uint32_t now, std::uint32_t instance, std::uint32_t spline, GroundPoint point,
                           bool supported)
    {
        if (!supported)
        {
            Tracking = false;
            return false;
        }
        if (!Tracking || Instance != instance || Spline != spline || now - Last > 2000 || !point.Near(Point, 0.1f))
        {
            *this = {point, instance, spline, now, now, true};
            return false;
        }
        Last = now;
        if (now - Since < 3000)
            return false;
        Tracking = false;
        return true;
    }
};

// A failed crossing belongs to one actor, instance and objective. Recheck a newly
// opened lane immediately, but do not hammer an unchanged obstruction every tick.
struct CrossingRetry
{
    GroundPoint Origin, Target;
    std::uint32_t Instance = 0, Stage = 0, Last = 0;
    unsigned Failures = 0;

    constexpr bool Wait(std::uint32_t now, std::uint32_t instance, std::uint32_t stage, GroundPoint here,
                        GroundPoint target)
    {
        if (!Failures || Instance != instance || Stage != stage || !Origin.Near(here, 1.0f) ||
            !Target.Near(target, 0.5f))
        {
            *this = {here, target, instance, stage};
            return false;
        }
        return now - Last < (Failures > 2 ? 4000u : 1000u);
    }

    constexpr void Reject(std::uint32_t now)
    {
        Last = now;
        if (Failures < 3)
            ++Failures;
    }
};

constexpr bool SupportedLeg(GroundPoint here, GroundPoint end, GroundPoint goal, float floor, bool partial)
{
    if (!(end.Z >= floor - 1.5f && end.Z <= floor + 1.5f) || SteepDrop(here, end))
        return false;
    if (!partial)
        return true;

    float const dx = end.X - here.X, dy = end.Y - here.Y, dz = end.Z - here.Z;
    return 2.0f * (dx * (goal.X - here.X) + dy * (goal.Y - here.Y) + dz * (goal.Z - here.Z)) >
           dx * dx + dy * dy + dz * dz;
}

// A nominally level approach can project a short step below a loaded platform.
constexpr bool BelowPlatform(float start, float projected, float goal, float floor)
{
    return goal >= start - 0.5f && projected < start - 1.5f && floor > projected + 1.5f && floor >= start - 1.5f &&
           floor <= start + 1.5f;
}

struct GroundTrail
{
    struct Sample
    {
        GroundPoint Point;
        std::uint32_t Time = 0;

        constexpr bool Local(GroundPoint here, std::uint32_t now) const
        {
            return now - Time <= 90000 && !Point.Near(here, 2.0f) && Point.Near(here, 8.0f) &&
                   Point.Z >= here.Z - 3.0f && Point.Z <= here.Z + 3.0f;
        }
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

enum class MoveOwner : std::uint8_t
{
    None,
    Travel,
    Assist,
    Combat
};

enum class Handoff
{
    Keep,
    Forget,
    Stop
};

// Only the author of an uninterrupted voluntary order can revoke it.
struct GroundOrder
{
    MoveOwner Owner = MoveOwner::None;
    std::uint32_t Instance = 0;
    std::uint32_t Spline = 0;

    constexpr Handoff Review(std::uint32_t instance, std::uint32_t spline, bool live, bool allowed, bool engaged,
                             bool fighting) const
    {
        if (Owner == MoveOwner::None || !live || instance != Instance || spline != Spline)
            return Handoff::Forget;
        if (Owner == MoveOwner::Combat)
            return fighting ? Handoff::Keep : (allowed ? Handoff::Stop : Handoff::Forget);
        if (!allowed || engaged || fighting != (Owner == MoveOwner::Assist))
            return Handoff::Stop;
        return Handoff::Keep;
    }
};

enum class WalkOrder
{
    Continue,
    Hold,
    Recover,
    Block
};

// Route cursors and rally targets can alternate even though the same two stops keep recurring.
// Only a reached pair or an unchanged origin counts. A single reversal is a legal retreat.
struct ProjectedSteps
{
    GroundPoint Origin, Latest, Prior, Older, Goal;
    std::uint32_t Last = 0, Retry = 0;
    unsigned Count = 0, Attempts = 0;

    constexpr bool Rejected(GroundPoint end) const
    {
        return Attempts && (end.Near(Latest, 0.8f) || end.Near(Prior, 0.8f));
    }

    constexpr bool Waiting(std::uint32_t now, GroundPoint here, GroundPoint goal) const
    {
        return Attempts && now - Last < (Attempts > 3 ? 8000u : 4000u) && here.Near(Origin, 1.0f) &&
               goal.Near(Goal, 0.6f);
    }

    constexpr WalkOrder Observe(std::uint32_t now, GroundPoint here, GroundPoint end)
    {
        if (now - Last > 12000 || (Attempts && (!Rejected(end) || !here.Near(Origin, 1.0f))))
            *this = {};
        Last = now;
        if (!Attempts)
        {
            bool const still = Count >= 2 && end.Near(Latest, 0.6f) && end.Near(Prior, 0.6f) && here.Near(Origin, 0.6f);
            bool const reversing = Count >= 3 && end.Near(Prior, 0.8f) && Latest.Near(Older, 0.8f) &&
                                   here.Near(Latest, 0.8f) && Origin.Near(Prior, 0.8f);
            Origin = here;
            if (!still && !reversing)
            {
                Older = Prior;
                Prior = Latest;
                Latest = end;
                if (Count < 3)
                    ++Count;
                return WalkOrder::Continue;
            }
        }
        else if (now - Retry < 4000 || Attempts > 3)
            return WalkOrder::Hold;

        Retry = now;
        return ++Attempts > 3 ? WalkOrder::Block : WalkOrder::Recover;
    }
};

// Only observed movement can clear a stall. Path acceptance and spline IDs are deliberately absent.
struct WalkProgress
{
    using Time = std::uint32_t;
    GroundPoint Goal, Last, Previous, Low, High;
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

    // A ramp can carry a player away from the goal before turning back on a different floor.
    // Only previously unvisited extents count. Crossing the same two ends again buys no time.
    constexpr bool Extend(GroundPoint here)
    {
        auto extend = [](float value, float& low, float& high)
        {
            constexpr float stride = 3.0f;
            if (value < low - stride)
                low = value;
            else if (value > high + stride)
                high = value;
            else
                return false;
            return true;
        };
        bool const x = extend(here.X, Low.X, High.X);
        bool const y = extend(here.Y, Low.Y, High.Y);
        bool const z = extend(here.Z, Low.Z, High.Z);
        return x || y || z;
    }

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
        if (!Tracking)
            Low = High = here;
        bool const newGround = distance > 24.0f && Extend(here);
        bool const closer = !Tracking || distance + 1.0f < Best;
        if (closer || newGround)
        {
            Tracking = true;
            if (closer)
            {
                Goal = goal;
                Best = distance;
            }
            Step = step;
            Improved = now;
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
