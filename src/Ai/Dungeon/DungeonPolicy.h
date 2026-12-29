/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_POLICY_H
#define PLAYERBOTS_DUNGEON_POLICY_H

namespace DungeonGuide
{
constexpr bool StagingRider(unsigned entry, unsigned vehicle, bool attackable)
{
    return entry == 36658 && vehicle == 36661 && !attackable;
}

static_assert(StagingRider(36658, 36661, false));
static_assert(!StagingRider(36658, 0, false));
static_assert(!StagingRider(36658, 36661, true));
static_assert(!StagingRider(36841, 0, true));

constexpr bool LeaveDoorWave(unsigned entry, bool attackingPlayer)
{
    return !attackingPlayer && ((entry >= 29062 && entry <= 29064) || (entry >= 29096 && entry <= 29098));
}

constexpr bool RevisitCrusher(bool observed, bool reset, bool human, unsigned step)
{
    return observed && reset && !human && step > 0;
}

constexpr bool WaitForClimb(unsigned entry, bool passive, bool attackingPlayer)
{
    return entry == 28921 && passive && !attackingPlayer;
}

constexpr bool CloseDrakeGap(float gap, float altitude, float platform, bool autonomous, bool waiting)
{
    return gap > 8.0f && altitude > 471.0f && altitude < 475.0f && platform < 450.0f &&
           (gap < 40.0f || (autonomous && waiting));
}

constexpr bool SupportLanding(unsigned cleared, unsigned pad, float distance, bool autonomous, bool grounded)
{
    return autonomous && grounded && cleared > 6 && cleared <= 10 && pad < cleared - 6 && distance <= 8.0f;
}

// Drakos' eastern lip extends beyond X=1000. Only include supported ground
// near the portal landing, never the void or the entrance ring.
constexpr bool DrakosLip(float x, float y, float z, float floor)
{
    float const dx = x - 978.0f;
    float const dy = y - 1053.0f;
    return dx * dx + dy * dy < 32.0f * 32.0f && floor > 357.0f && floor < 363.0f && z - floor < 2.0f &&
           z - floor > -2.0f;
}

struct Duties
{
    bool Tank;
    bool Healer;
};

constexpr Duties ResolveDuties(bool queued, Duties assigned, Duties inferred) { return queued ? assigned : inferred; }

enum class RevivalRole
{
    None,
    Tank,
    Healer,
    Damage
};

struct BattleRecovery
{
    bool TankDown = false;
    bool TankEligible = false;
    bool HealerDown = false;
    bool HealerEligible = false;
    bool Opponent = false;
    bool LastEnemyDying = false;
    unsigned DamageDown = 0;
    float BossHealth = 0;

    constexpr RevivalRole Choose() const
    {
        if (!Opponent || LastEnemyDying)
            return RevivalRole::None;
        if (HealerDown && HealerEligible)
            return RevivalRole::Healer;
        if (TankDown && TankEligible)
            return RevivalRole::Tank;
        if (!TankDown && !HealerDown && DamageDown >= 2 && BossHealth >= 30.0f)
            return RevivalRole::Damage;
        return RevivalRole::None;
    }
};

constexpr bool SafeRebirth(Duties caster, float health, float mana, float lowest, bool threatened)
{
    return !caster.Tank && !threatened && health >= 50.0f && (!caster.Healer || (lowest >= 65.0f && mana >= 35.0f));
}

constexpr bool IdleRevivalTarget(bool creature, bool fullHealth, bool inCombat, bool attacking)
{
    return creature && fullHealth && !inCombat && !attacking;
}

inline constexpr unsigned PullRetryMs = 5000;

constexpr bool FinishedPull(unsigned issued, unsigned now, bool confirming, bool engaged, bool targetAlive)
{
    return issued && now - issued >= PullRetryMs && !confirming && !engaged && !targetAlive;
}

struct Composition
{
    unsigned Members = 0;
    unsigned Clients = 0;
    unsigned Tanks = 0;
    unsigned Healers = 0;
    bool Ambiguous = false;

    constexpr void Add(Duties duties, bool client)
    {
        ++Members;
        Clients += client;
        Tanks += duties.Tank;
        Healers += duties.Healer;
        Ambiguous |= duties.Tank && duties.Healer;
    }

    constexpr bool Valid() const { return Members == 5 && Tanks == 1 && Healers == 1 && !Ambiguous; }
    constexpr bool NeedsConsent(bool controlled) const { return Clients || controlled; }
};

constexpr bool MayCommand(bool owner, bool controlled, bool sameGroup, bool supported, bool selfBot)
{
    return owner && controlled && sameGroup && supported && !selfBot;
}
// The return cursor is one-based. Step names the next zero-based objective.
constexpr unsigned ResumeStep(unsigned step, unsigned cursor)
{
    return cursor && cursor - 1 > step ? cursor - 1 : step;
}

// A momentary sight line on a bend does not undo a completed waypoint.
enum class ReturnOrder
{
    Reset,
    Advance,
    Direct,
    Walk
};

constexpr ReturnOrder ChooseReturn(unsigned cursor, unsigned limit, bool gathered, bool visible, bool arrived)
{
    if (gathered || !limit || cursor > limit + 1)
        return ReturnOrder::Reset;
    if (cursor && cursor <= limit && arrived)
        return ReturnOrder::Advance;
    return visible || cursor > limit ? ReturnOrder::Direct : ReturnOrder::Walk;
}

enum class RallyOrder
{
    Yield,
    Hold,
    Search
};

constexpr RallyOrder ChooseRally(bool authorized, bool safe, bool visible, bool moving, bool due)
{
    if (!authorized || !safe || visible)
        return RallyOrder::Yield;
    return moving || !due ? RallyOrder::Hold : RallyOrder::Search;
}
}  // namespace DungeonGuide

#endif
