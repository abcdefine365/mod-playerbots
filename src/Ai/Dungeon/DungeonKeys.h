/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DUNGEON_KEYS_H
#define PLAYERBOTS_DUNGEON_KEYS_H

#include <span>

#include "DungeonRoute.h"

class GameObject;
class Player;
struct Position;
class PlayerbotAI;

namespace DungeonGuide
{
struct LandingCheck;
struct LaunchArea;
struct ProjectedSteps;
}

namespace DungeonKeys
{
std::span<Landmark const> Route(Player* player);
bool Done(Player* player, uint32 bossEntry);

// The guide calls Update for its ready tank and the rejoin helpers for its followers.
bool Update(PlayerbotAI* ai);
bool RecoverLanding(Player* player, DungeonGuide::LandingCheck& check, DungeonGuide::LaunchArea const& gravity);
bool UnsafePoint(PlayerbotAI* ai, uint32 map, float x, float y, float z);
bool RejoinPinnacle(PlayerbotAI* ai, Player* tank);
bool OnGundrakBridge(Player* player);
bool NearGundrakDeck(Player const* player);
bool OnGundrakStairs(Player* player);
bool WalkBridgeDeck(Player* player, float targetX);
bool LeaveBridgeDeck(Player* player, Player* tank);
bool WalkGundrakBank(Player* player, Position const& goal);
bool WalkPitBend(Player* player, Position const& goal);
bool WalkRallyDetour(Player* player, Position const& goal);
bool WalkIntoSight(Player* player, Player* anchor);
bool WalkSharedStep(Player* player, Position const& goal);
bool WalkRecoveryStep(Player* player, Position const& goal, Player const* anchor,
                      DungeonGuide::ProjectedSteps const* avoid = nullptr);
bool GroundedRendezvousStep(Player* player, Position const& goal);
bool DescendGarfrostBank(Player* player, Position const& goal);
bool FollowBridge(PlayerbotAI* ai, Player* tank);
bool DescendClearedStairs(Player* bot);
bool UseObject(Player* player, GameObject* object);
}  // namespace DungeonKeys

#endif
