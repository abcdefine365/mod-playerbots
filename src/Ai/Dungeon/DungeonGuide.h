/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_GUIDE_H
#define PLAYERBOTS_DUNGEON_GUIDE_H

#include <array>
#include <string>

#include "DungeonFormation.h"
#include "DungeonProgress.h"
#include "DungeonSignals.h"
#include "ObjectGuid.h"
#include "Value.h"

class Player;
class PlayerbotAI;
struct Position;

namespace DungeonGuide
{
enum class Mode
{
    Waiting,
    Active,
    Paused,
    Follow,
    Blocked
};

struct ReturnRoute
{
    ObjectGuid Group;
    std::array<ObjectGuid, 5> Roster{};
    uint32 Map = 0;
    uint32 Instance = 0;
    uint32 Started = 0;
    uint32 Portal = 0;
    uint32 Approach = 0;
    uint32 Attempts = 0;
    uint32 Death = 0;
    uint32 Entries = 0;
    uint32 LastProbe = 0;
    uint32 ProbeDelay = 0;
    bool WaitingAtGate = false;
};

struct State
{
    DungeonFormation::State Formation;
    LandingCheck Landing;
    LaunchArea GravityWell;
    VerticalLanding Launch;
    GroundOrder Order;
    ProjectedSteps Projections;
    CrossingRetry Crossing;
    std::array<WalkProgress, 5> Walks{};
    std::array<GroundTrail, 5> Trails{};
    uint32 LastRetreat = 0;
    ReturnRoute Return;
    ObjectGuid Group;
    ObjectGuid GroupLeader;
    ObjectGuid Controller;
    ObjectGuid Healer;
    ObjectGuid Request;
    ObjectGuid FailedRevive;
    std::array<ObjectGuid, 5> Roster{};
    uint32 HumanSlots = 0;
    uint32 Instance = 0;
    uint32 Map = 0;
    uint32 Step = 0;
    uint32 RouteInstance = 0;
    uint32 RouteVariant = 0;
    uint32 RejoinStep = 0;
    uint32 NextCheck = 0;
    uint32 ReviveFailureTime = 0;
    uint32 HealGraceStart = 0;
    uint32 LastRallyDetour = 0;
    uint32 KnockbackSpline = 0;
    uint32 KnockbackInstance = 0;
    bool KnockbackActive = false;
    uint32 Attempts = 0;
    uint32 ReadyStep = 0;
    BossPrompt Prompt;
    Feedback Reply;
    Feedback Warning;
    uint32 PatrolWait = 0;
    uint32 WaitingForBoss = 0;
    uint32 BossSeen = 0;
    uint32 QuietSince = 0;
    uint32 RegroupSince = 0;
    uint32 LastPull = 0;
    Mode Control = Mode::Waiting;
    bool Human = false;
    bool Offered = false;
    bool BossWait = false;
    bool CrusherEvent = false;
};

class StateValue : public ManualSetValue<State>
{
public:
    explicit StateValue(PlayerbotAI* ai) : ManualSetValue<State>(ai, {}, "dungeon guide") {}
};

Player* Tank(Player* member);
bool PartyRebirth(Player* bot);
Player* RebirthTarget(PlayerbotAI* ai);
bool HasActiveParty(PlayerbotAI* ai);
bool KeepGuideMove(PlayerbotAI* ai);
bool WalkEncounterStep(PlayerbotAI* ai, Position const& goal);
void TrackCombatPoint(PlayerbotAI* ai, uint32 previous);
float KnockbackSpeed(Player* bot, float dirX, float dirY, float speed, float vertical);
void TrackKnockback(PlayerbotAI* ai);
bool MovingFromKnockback(PlayerbotAI* ai);
bool Update(PlayerbotAI* ai);
bool ReturnToDungeon(PlayerbotAI* ai);
bool Command(PlayerbotAI* ai, Player* owner, std::string const& text);
}  // namespace DungeonGuide

#endif
