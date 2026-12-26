/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "PvpValues.h"

#include <algorithm>
#include <tuple>

#include "BattleGroundTactics.h"
#include "BattlegroundEY.h"
#include "BattlegroundMgr.h"
#include "BattlegroundWS.h"
#include "DataMap.h"
#include "GameObject.h"
#include "ObjectAccessor.h"
#include "PathGenerator.h"
#include "Playerbots.h"
#include "PositionValue.h"
#include "ServerFacade.h"

bool IsUnavailableCombatTarget(Player const* player, Unit const* target)
{
    return !player || !target || !target->IsInWorld() || target->GetMap() != player->GetMap() || !target->IsAlive() ||
           target->HasSpiritOfRedemptionAura() ||
           (target->IsPlayer() && target->ToPlayer()->HasPlayerFlag(PLAYER_FLAGS_GHOST));
}

bool IsValidWsgCarrier(Player const* player, Unit const* carrier, bool friendly)
{
    Battleground const* bg = player ? player->GetBattleground() : nullptr;
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS || bg->GetStatus() != STATUS_IN_PROGRESS || !carrier ||
        !carrier->IsPlayer() || IsUnavailableCombatTarget(player, carrier))
        return false;
    TeamId flagTeam = friendly ? bg->GetOtherTeamId(player->GetTeamId()) : player->GetTeamId();
    BattlegroundWS const* warsong = static_cast<BattlegroundWS const*>(bg);
    return (carrier->ToPlayer()->GetTeamId() == player->GetTeamId()) == friendly &&
           warsong->GetFlagState(flagTeam) == BG_WS_FLAG_STATE_ON_PLAYER &&
           warsong->GetFlagPickerGUID(flagTeam) == carrier->GetGUID();
}

bool CanRespondToWsgCarrier(PlayerbotAI* botAI, Unit* carrier)
{
    Player* bot = botAI->GetBot();
    if (!IsValidWsgCarrier(bot, carrier, false) || !bot->CanSeeOrDetect(carrier) ||
        !ServerFacade::instance().IsDistanceLessOrEqualThan(ServerFacade::instance().GetDistance2d(bot, carrier),
                                                            VISIBILITY_DISTANCE_NORMAL) ||
        BGTactics::ShouldYieldWsgTactics(botAI))
        return false;
    WsgTeamAssignment assignment =
        botAI->GetAiObjectContext()->GetValue<WsgTeamAssignment>("wsg team assignment")->Get();
    Battleground* bg = bot->GetBattleground();
    return assignment.Valid && assignment.Returner &&
           static_cast<BattlegroundWS*>(bg)->GetFlagPickerGUID(bg->GetOtherTeamId(bot->GetTeamId())) != bot->GetGUID();
}

namespace
{
constexpr float WsgRegroupDistance = 18.0f;
}

bool IsWsgEscortTargetAllowed(PlayerbotAI* botAI, Unit const* target)
{
    Player* bot = botAI->GetBot();
    Battleground* bg = bot->GetBattleground();
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS)
        return true;
    WsgTeamAssignment assignment =
        botAI->GetAiObjectContext()->GetValue<WsgTeamAssignment>("wsg team assignment")->Get();
    Unit* carrier = botAI->GetAiObjectContext()->GetValue<Unit*>("team flag carrier")->Get();
    if (!assignment.Valid || !assignment.Escort || carrier == bot || !IsValidWsgCarrier(bot, carrier, true))
        return true;
    if (IsUnavailableCombatTarget(bot, target))
        return false;
    // When falling behind, break off midfield fights unless the carrier or the escort is in immediate danger.
    if (!bot->IsWithinDistInMap(carrier, WsgRegroupDistance))
        return target->GetVictim() == carrier || target->IsWithinDistInMap(carrier, 15.0f) ||
               (bot->GetHealthPct() < sPlayerbotAIConfig.CriticalHealth && target->GetVictim() == bot &&
                bot->IsWithinMeleeRange(target));

    constexpr float carrierThreatRadius = 30.0f;
    constexpr float selfDefenseRadius = 15.0f;
    return target->IsWithinDistInMap(carrier, carrierThreatRadius) || target->GetVictim() == carrier ||
           bot->IsWithinMeleeRange(target) ||
           (target->GetVictim() == bot && bot->IsWithinDistInMap(target, selfDefenseRadius));
}

bool ShouldRegroupWsgEscort(PlayerbotAI* botAI)
{
    Player* bot = botAI->GetBot();
    Battleground* bg = bot->GetBattleground();
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS || bg->GetStatus() != STATUS_IN_PROGRESS || !bot->IsAlive() ||
        !bot->IsInCombat() || BGTactics::ShouldYieldWsgTactics(botAI))
        return false;
    AiObjectContext* context = botAI->GetAiObjectContext();
    WsgTeamAssignment assignment = context->GetValue<WsgTeamAssignment>("wsg team assignment")->Get();
    Unit* carrier = context->GetValue<Unit*>("team flag carrier")->Get();
    Unit* enemy = context->GetValue<Unit*>("current target")->Get();
    return assignment.Valid && assignment.Escort && carrier != bot && IsValidWsgCarrier(bot, carrier, true) && enemy &&
           !IsUnavailableCombatTarget(bot, enemy) && !bot->IsWithinDistInMap(carrier, WsgRegroupDistance) &&
           !IsWsgEscortTargetAllowed(botAI, enemy);
}

bool IsWsgSupportTarget(PlayerbotAI* botAI, Unit const* target)
{
    Player* bot = botAI->GetBot();
    Battleground* bg = bot->GetBattleground();
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS || bg->GetStatus() != STATUS_IN_PROGRESS || !target ||
        !target->IsPlayer() || IsUnavailableCombatTarget(bot, target))
        return false;
    WsgTeamAssignment assignment =
        botAI->GetAiObjectContext()->GetValue<WsgTeamAssignment>("wsg team assignment")->Get();
    if (!assignment.Valid)
        return false;
    Unit* carrier = botAI->GetAiObjectContext()->GetValue<Unit*>("team flag carrier")->Get();
    constexpr float carrierThreatRadius = 30.0f;
    constexpr float baseThreatRadius = 45.0f;
    bool nearObjective = false;
    if (assignment.Escort && carrier != bot && IsValidWsgCarrier(bot, carrier, true))
        nearObjective = target->GetVictim() == carrier || target->IsWithinDistInMap(carrier, carrierThreatRadius);
    else if (assignment.Defender && !assignment.Escort)
    {
        GameObject* base =
            bg->GetBGObject(bot->GetTeamId() == TEAM_ALLIANCE ? BG_WS_OBJECT_A_FLAG : BG_WS_OBJECT_H_FLAG);
        nearObjective = base && target->IsWithinDistInMap(base, baseThreatRadius);
    }
    return nearObjective && bot->CanSeeOrDetect(target) && bot->IsValidAttackTarget(target) &&
           bot->IsWithinLOSInMap(target);
}

namespace
{
// All bots on a team must agree on the lead guard and the relief runner.
struct WarsongGuardPair final : DataMap::Base
{
    uint32 Next = 0;
    ObjectGuid Carrier;
    uint8 HomeState = BG_WS_FLAG_STATE_ON_BASE;
    std::vector<ObjectGuid> Guards;

    void Update(BattlegroundWS* bg, Player* carrier, ObjectGuid baseGuard, std::vector<ObjectGuid> const& roster)
    {
        if (!carrier)
        {
            Carrier.Clear();
            Guards.clear();
            return;
        }

        uint32 const now = bg->GetStartTime();
        bool const same = Carrier == carrier->GetGUID();
        uint8 const home = bg->GetFlagState(carrier->GetTeamId());
        if (same && HomeState == home && now < Next &&
            std::ranges::all_of(
                Guards, [&](ObjectGuid guid) { return std::ranges::find(roster, guid) != roster.end(); }))
            return;

        Next = now + 2 * IN_MILLISECONDS;
        Carrier = carrier->GetGUID();
        HomeState = home;
        // Leave at least one survivor free to retrieve the home flag.
        size_t limit = home == BG_WS_FLAG_STATE_ON_PLAYER && roster.size() < 3 ? 1 : 2;
        size_t nearbyGuards = 0;
        std::vector<std::pair<float, ObjectGuid>> ranked;
        for (ObjectGuid guid : roster)
        {
            if (guid == baseGuard || (home == BG_WS_FLAG_STATE_ON_PLAYER && roster.size() == 1))
                continue;

            Player* member = ObjectAccessor::GetPlayer(bg->GetBgMap(), guid);
            PlayerbotAI* ai = member ? GET_PLAYERBOT_AI(member) : nullptr;
            if (!member || !ai || ai->HasGameClientMaster() || member->IsBeingTeleported() ||
                member->IsImmobilizedState())
                continue;

            float const distance = member->GetExactDist(carrier);
            bool const onDuty = same && std::ranges::find(Guards, guid) != Guards.end();
            bool const nearby = distance <= 25.0f && member->IsWithinLOSInMap(carrier);
            if (nearby)
                ++nearbyGuards;
            // Prefer actual contact. A runner ahead of the carrier can meet it sooner than one trailing it.
            float const direction = carrier->GetTeamId() == TEAM_ALLIANCE ? 1.0f : -1.0f;
            float const lead = direction * (member->GetPositionX() - carrier->GetPositionX());
            float cost = distance + (member->IsInCombat() && !nearby ? 55.0f : 0.0f);
            if (nearby)
                cost -= 45.0f;
            else if (distance < 70.0f && !member->IsWithinLOSInMap(carrier))
                cost += 35.0f;
            else if (lead > 25.0f && !member->IsInCombat())
                cost -= std::min(35.0f, lead * 0.4f);
            if (PlayerbotAI::IsHeal(member))
                cost -= 10.0f;
            ranked.emplace_back(cost - (onDuty ? 18.0f : 0.0f), guid);
        }
        // Do not recall relief as soon as one fighter reaches an exposed midfield crossing.
        bool const midfield = carrier->GetPositionX() >= 1100.0f && carrier->GetPositionX() <= 1350.0f;
        if (roster.size() >= 6 && (!nearbyGuards || (midfield && nearbyGuards < 2)))
            limit = 3;
        std::sort(ranked.begin(), ranked.end());

        std::vector<ObjectGuid> chosen;
        for (auto const& [cost, guid] : ranked)
        {
            Player* member = ObjectAccessor::GetPlayer(bg->GetBgMap(), guid);
            if (!member)
                continue;

            // A nearby player may be on a different floor. Long trips use the existing battleground routes.
            if (member->GetExactDist(carrier) < 80.0f && !member->IsWithinLOSInMap(carrier))
            {
                PathGenerator path(member);
                if (!path.CalculatePath(carrier->GetPositionX(), carrier->GetPositionY(), carrier->GetPositionZ()) ||
                    (path.GetPathType() & (PATHFIND_NOPATH | PATHFIND_INCOMPLETE | PATHFIND_NOT_USING_PATH)))
                    continue;
            }
            chosen.push_back(guid);
            if (chosen.size() == limit)
                break;
        }

        // Rank determines membership. Preserve the follow angle of every retained escort when
        // possible, since changing its index cancels the active follow movement.
        if (same)
        {
            for (size_t i = 0; i < std::min(Guards.size(), chosen.size()); ++i)
            {
                auto const retained = std::ranges::find(chosen, Guards[i]);
                if (retained != chosen.end())
                    std::swap(chosen[i], *retained);
            }
        }

        if (same && Guards != chosen)
        {
            for (ObjectGuid guid : Guards)
            {
                Player* guard = ObjectAccessor::GetPlayer(bg->GetBgMap(), guid);
                if (!guard || guard->IsAlive())
                    continue;
                bool const replaced = std::ranges::any_of(
                    chosen, [&](ObjectGuid next) { return std::ranges::find(Guards, next) == Guards.end(); });
                LOG_DEBUG("playerbots", "Warsong {}: team {} guard death replaced {} remaining {}", bg->GetInstanceID(),
                          uint32(carrier->GetTeamId()), replaced, chosen.size());
                break;
            }
        }
        if (!same || Guards != chosen)
            LOG_DEBUG("playerbots", "Warsong {}: team {} carrier {} guard {} relief {}", bg->GetInstanceID(),
                      uint32(carrier->GetTeamId()), Carrier.GetCounter(), chosen.empty() ? 0 : chosen[0].GetCounter(),
                      chosen.size() < 2 ? 0 : chosen[1].GetCounter());
        Guards = std::move(chosen);
    }
};
}  // namespace

WsgTeamAssignment WsgTeamAssignmentValue::Calculate()
{
    WsgTeamAssignment assignment;
    Battleground* bg = bot->GetBattleground();
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS || !bot->IsAlive() || !bot->IsInWorld())
        return assignment;

    if (bg->GetStatus() == STATUS_WAIT_JOIN)
    {
        // Only populate the waiting-position rank, not live roles or human-defense observations.
        for (auto const& [guid, player] : bg->GetPlayers())
        {
            if (!player || !player->IsInWorld() || !player->IsAlive() || player->GetMap() != bot->GetMap() ||
                player->GetTeamId() != bot->GetTeamId() || !player->GetSession() || !player->GetSession()->IsHeadless())
                continue;
            if (guid < bot->GetGUID())
                ++assignment.Role;
        }
        return assignment;
    }
    if (bg->GetStatus() != STATUS_IN_PROGRESS || bg->GetBgMap() != bot->GetMap())
        return assignment;

    BattlegroundWS* warsong = static_cast<BattlegroundWS*>(bg);
    ObjectGuid carrierGuid = warsong->GetFlagPickerGUID(bg->GetOtherTeamId(bot->GetTeamId()));
    ObjectGuid friendlyCarrierGuid = carrierGuid;
    Player* friendlyCarrier =
        friendlyCarrierGuid.IsEmpty() ? nullptr : ObjectAccessor::GetPlayer(bg->GetBgMap(), friendlyCarrierGuid);
    if (!IsValidWsgCarrier(bot, friendlyCarrier, true))
        friendlyCarrier = nullptr;
    std::vector<ObjectGuid> bots;
    std::vector<ObjectGuid> allBots;
    std::map<ObjectGuid, std::pair<uint8, float>> strength;
    bool foundSelf = false;
    for (auto const& [guid, player] : bg->GetPlayers())
    {
        if (!player || !player->IsInWorld() || player->GetMap() != bot->GetMap() ||
            player->GetTeamId() != bot->GetTeamId())
            continue;
        if (!player->GetSession() || !player->GetSession()->IsHeadless())
            continue;
        allBots.push_back(guid);
        if (guid == bot->GetGUID())
            foundSelf = true;
        if (player->IsAlive() && guid != carrierGuid)
        {
            bots.push_back(guid);
            strength.emplace(guid, std::make_pair(player->GetLevel(), player->GetAverageItemLevel()));
        }
    }
    if (!foundSelf)
        return assignment;

    std::sort(allBots.begin(), allBots.end());
    std::sort(bots.begin(), bots.end(),
              [&](ObjectGuid const& left, ObjectGuid const& right)
              {
                  if (strength.at(left) != strength.at(right))
                      return strength.at(left) > strength.at(right);
                  return left < right;
              });
    uint32 teamSize = bots.size();
    WSBotStrategy strategy = static_cast<WSBotStrategy>(BGTactics::GetBotStrategyForTeam(bg, bot->GetTeamId()));
    uint32 targetDefenders = BGTactics::GetWsgDefenderCount(bg, bot->GetTeamId());
    uint32 targetAttackers = strategy == WS_STRATEGY_OFFENSIVE   ? WSG_ATTACKER_ROLES_OFFENSIVE
                             : strategy == WS_STRATEGY_DEFENSIVE ? WSG_ATTACKER_ROLES_DEFENSIVE
                                                                 : WSG_ATTACKER_ROLES_BALANCED;
    uint32 defenderQuota = std::min<uint32>(targetDefenders, teamSize);
    uint32 attackerQuota = std::min<uint32>(targetAttackers, teamSize - defenderQuota);
    std::vector<ObjectGuid> defenders;
    std::vector<ObjectGuid> attackers;
    bool strongestDefenders = strategy == WS_STRATEGY_OFFENSIVE;
    if (strongestDefenders)
        defenders.assign(bots.begin(), bots.begin() + defenderQuota);
    else
        attackers.assign(bots.begin(), bots.begin() + attackerQuota);
    for (ObjectGuid const& guid : bots)
    {
        if (strongestDefenders && attackers.size() < attackerQuota &&
            std::find(defenders.begin(), defenders.end(), guid) == defenders.end())
            attackers.push_back(guid);
        else if (!strongestDefenders && defenders.size() < defenderQuota &&
                 std::find(attackers.begin(), attackers.end(), guid) == attackers.end())
            defenders.push_back(guid);
    }
    ObjectGuid baseGuard = defenders.empty() ? ObjectGuid::Empty : defenders.front();
    auto* pair = bot->GetMap()->CustomData.GetDefault<WarsongGuardPair>(
        bot->GetTeamId() == TEAM_ALLIANCE ? "playerbots.wsg.alliance" : "playerbots.wsg.horde");
    pair->Update(warsong, friendlyCarrier, baseGuard, bots);
    auto const& escorts = pair->Guards;
    assignment.Role = static_cast<uint32>(std::find(allBots.begin(), allBots.end(), bot->GetGUID()) - allBots.begin());
    assignment.Defenders = static_cast<uint8>(defenderQuota);
    assignment.Escorts = static_cast<uint8>(escorts.size());
    auto escort = std::find(escorts.begin(), escorts.end(), bot->GetGUID());
    assignment.Escort = escort != escorts.end();
    if (assignment.Escort)
        assignment.EscortIndex = static_cast<uint8>(escort - escorts.begin());
    assignment.BaseDefender = bot->GetGUID() == baseGuard;
    assignment.Defender = std::find(defenders.begin(), defenders.end(), bot->GetGUID()) != defenders.end();
    assignment.Attacker = std::find(attackers.begin(), attackers.end(), bot->GetGUID()) != attackers.end();
    GameObject* enemyBase =
        bg->GetBGObject(bot->GetTeamId() == TEAM_ALLIANCE ? BG_WS_OBJECT_H_FLAG : BG_WS_OBJECT_A_FLAG);
    bool enemyBaseReady = enemyBase && enemyBase->isSpawned() && enemyBase->GetGoState() == GO_STATE_READY &&
                          warsong->GetFlagState(bg->GetOtherTeamId(bot->GetTeamId())) == BG_WS_FLAG_STATE_ON_BASE;
    constexpr float flagRoomCommitRadius = 100.0f;
    constexpr float flagObjectiveTolerance = 25.0f;
    PositionInfo objective = context->GetValue<PositionMap&>("position")->Get()["bg objective"];
    assignment.CommittedAttack = !assignment.Defender && !assignment.Escort && enemyBaseReady && objective.isSet() &&
                                 objective.mapId == bot->GetMapId() &&
                                 bot->IsWithinDistInMap(enemyBase, flagRoomCommitRadius) &&
                                 enemyBase->GetDistance(objective.x, objective.y, objective.z) < flagObjectiveTolerance;

    // Flexible bots respond by proximity to the public EFC marker, not by GUID
    // rank. Escorts and near-complete flag-room pushes remain committed.
    constexpr uint32 maxReturners = 3;
    ObjectGuid enemyCarrierGuid = warsong->GetFlagPickerGUID(bot->GetTeamId());
    Player* enemyCarrier =
        enemyCarrierGuid.IsEmpty() ? nullptr : ObjectAccessor::GetPlayer(bot->GetMap(), enemyCarrierGuid);
    if (warsong->GetFlagState(bot->GetTeamId()) == BG_WS_FLAG_STATE_ON_PLAYER && enemyCarrier &&
        enemyCarrier->IsAlive() && enemyCarrier->IsInWorld() && enemyCarrier->GetMap() == bot->GetMap())
    {
        std::vector<std::pair<uint32, ObjectGuid>> responders;
        constexpr float returnDistanceBand = 25.0f;
        for (ObjectGuid const& guid : bots)
        {
            if (std::find(escorts.begin(), escorts.end(), guid) != escorts.end())
                continue;
            Player* player = ObjectAccessor::GetPlayer(bot->GetMap(), guid);
            if (!player)
                continue;
            if (enemyBaseReady && player->IsWithinDistInMap(enemyBase, flagRoomCommitRadius))
                continue;
            // Coarse distance bands plus GUID ties avoid tiny-distance switches
            // without keeping incompatible per-bot responder histories.
            uint32 band = static_cast<uint32>(player->GetDistance2d(enemyCarrier) / returnDistanceBand);
            responders.emplace_back(band, guid);
        }
        // If everyone eligible is at the enemy room, still keep one responder
        // rather than silently losing all return coverage on a zero-defense team.
        if (responders.empty())
            for (ObjectGuid const& guid : bots)
            {
                if (std::find(escorts.begin(), escorts.end(), guid) != escorts.end())
                    continue;
                Player* player = ObjectAccessor::GetPlayer(bot->GetMap(), guid);
                if (player)
                    responders.emplace_back(
                        static_cast<uint32>(player->GetDistance2d(enemyCarrier) / returnDistanceBand), guid);
            }
        std::sort(responders.begin(), responders.end());
        bool bothFlagsHeld = warsong->GetFlagState(bg->GetOtherTeamId(bot->GetTeamId())) == BG_WS_FLAG_STATE_ON_PLAYER;
        // Keep a home screen while the nearest group pursues the public flag marker.
        uint32 const count = static_cast<uint32>(responders.size());
        uint32 const screen = bothFlagsHeld && count >= 4 ? (count >= 6 ? 2u : 1u) : 0u;
        uint32 const returnQuota = bothFlagsHeld ? count - screen : std::min(maxReturners, std::max(1u, defenderQuota));
        for (uint32 i = 0; i < count; ++i)
        {
            if (responders[i].second != bot->GetGUID())
                continue;

            assignment.Returner = i < returnQuota;
            if (bothFlagsHeld && !assignment.Returner)
            {
                assignment.BaseDefender = true;
                assignment.Defender = true;
                assignment.Attacker = false;
            }
            break;
        }
    }
    if (assignment.Returner)
        assignment.CommittedAttack = false;
    if (assignment.CommittedAttack)
        assignment.Returner = false;

    if (assignment.Attacker && assignment.CommittedAttack && bot->GetDistance(enemyBase) > 35.0f &&
        warsong->GetFlagState(bot->GetTeamId()) == BG_WS_FLAG_STATE_ON_BASE)
    {
        for (ObjectGuid const& guid : bots)
        {
            if (guid == bot->GetGUID())
                continue;

            Player* member = ObjectAccessor::GetPlayer(bot->GetMap(), guid);
            if (!member || member->IsBeingTeleported())
                continue;

            float const distance = member->GetExactDist(bot);
            if (distance < 25.0f)
            {
                assignment.WaitForSupport = false;
                break;
            }
            if (distance < 70.0f && !member->IsInCombat() && member->isMoving() &&
                member->GetDistance(enemyBase) > bot->GetDistance(enemyBase) + 10.0f)
                assignment.WaitForSupport = true;
        }
    }

    assignment.Valid = true;
    return assignment;
}

ObjectGuid WsgSupportTargetValue::Calculate()
{
    Battleground* bg = bot->GetBattleground();
    if (!bg || bg->GetBgTypeID(true) != BATTLEGROUND_WS || bg->GetStatus() != STATUS_IN_PROGRESS || !bot->IsAlive())
        return ObjectGuid::Empty;
    if (static_cast<BattlegroundWS*>(bg)->GetFlagPickerGUID(bg->GetOtherTeamId(bot->GetTeamId())) == bot->GetGUID())
        return ObjectGuid::Empty;
    WsgTeamAssignment assignment = context->GetValue<WsgTeamAssignment>("wsg team assignment")->Get();
    if (!assignment.Valid || (!assignment.Defender && !assignment.Escort))
        return ObjectGuid::Empty;
    ObjectGuid result;
    float bestDistance = sPlayerbotAIConfig.SightDistance;
    for (ObjectGuid const& guid : AI_VALUE(GuidVector, "nearest enemy players"))
    {
        Player* enemy = ObjectAccessor::GetPlayer(bot->GetMap(), guid);
        if (!IsWsgSupportTarget(botAI, enemy))
            continue;
        float distance = bot->GetDistance(enemy);
        if (distance < bestDistance)
        {
            bestDistance = distance;
            result = guid;
        }
    }
    return result;
}

namespace
{
// a game from the random queue records BATTLEGROUND_RB as the player's type: use the rolled map
BattlegroundTypeId RealBgType(Player* bot)
{
    BattlegroundTypeId bgType = bot->GetBattlegroundTypeId();
    if (bgType == BATTLEGROUND_RB && bot->GetBattleground())
        bgType = bot->GetBattleground()->GetBgTypeID(true);
    return bgType;
}
}  // namespace

Unit* FlagCarrierValue::Calculate()
{
    Unit* carrier = nullptr;

    if (botAI->GetBot()->InBattleground())
    {
        Battleground* battleground = bot->GetBattleground();
        if (battleground && battleground->GetBgTypeID(true) == BATTLEGROUND_WS)
        {
            BattlegroundWS* warsong = static_cast<BattlegroundWS*>(battleground);
            TeamId flagTeam = sameTeam ? battleground->GetOtherTeamId(bot->GetTeamId()) : bot->GetTeamId();
            ObjectGuid guid = warsong->GetFlagPickerGUID(flagTeam);
            carrier = guid.IsEmpty() ? nullptr : ObjectAccessor::GetPlayer(bot->GetMap(), guid);
            return IsValidWsgCarrier(bot, carrier, sameTeam) &&
                           (ignoreRange || bot->IsWithinDistInMap(carrier, sPlayerbotAIConfig.SightDistance))
                       ? carrier
                       : nullptr;
        }

        if (RealBgType(botAI->GetBot()) == BATTLEGROUND_EY)
        {
            BattlegroundEY* bg = (BattlegroundEY*)botAI->GetBot()->GetBattleground();

            if (!bg)
                return nullptr;

            if (bg->GetFlagPickerGUID().IsEmpty())
                return nullptr;

            Player* fc = ObjectAccessor::GetPlayer(bg->GetBgMap(), bg->GetFlagPickerGUID());
            if (!fc)
                return nullptr;

            if (!sameTeam && (fc->GetTeamId() != bot->GetTeamId()))
                carrier = fc;

            if (sameTeam && (fc->GetTeamId() == bot->GetTeamId()))
                carrier = fc;

            if (carrier)
            {
                if (ignoreRange || bot->IsWithinDistInMap(carrier, sPlayerbotAIConfig.SightDistance))
                {
                    return carrier;
                }
                else
                    return nullptr;
            }
        }
    }

    return carrier;
}

std::vector<CreatureData const*> BgMastersValue::Calculate()
{
    BattlegroundTypeId bgTypeId = (BattlegroundTypeId)stoi(qualifier);

    std::vector<uint32> entries;
    std::map<TeamId, std::map<BattlegroundTypeId, std::vector<uint32>>> battleMastersCache =
        sRandomPlayerbotMgr.getBattleMastersCache();
    entries.insert(entries.end(), battleMastersCache[TEAM_NEUTRAL][bgTypeId].begin(),
                   battleMastersCache[TEAM_NEUTRAL][bgTypeId].end());
    entries.insert(entries.end(), battleMastersCache[TEAM_ALLIANCE][bgTypeId].begin(),
                   battleMastersCache[TEAM_ALLIANCE][bgTypeId].end());
    entries.insert(entries.end(), battleMastersCache[TEAM_HORDE][bgTypeId].begin(),
                   battleMastersCache[TEAM_HORDE][bgTypeId].end());

    std::vector<CreatureData const*> bmGuids;

    for (auto entry : entries)
    {
        for (auto creaturePair : WorldPosition().getCreaturesNear(0, entry))
        {
            bmGuids.push_back(creaturePair);
        }
    }

    return bmGuids;
}

CreatureData const* BgMasterValue::Calculate()
{
    CreatureData const* bmPair = NearestBm(false);
    if (!bmPair)
        bmPair = NearestBm(true);

    return bmPair;
}

CreatureData const* BgMasterValue::NearestBm(bool allowDead)
{
    WorldPosition botPos(bot);

    std::vector<CreatureData const*> bmPairs = AI_VALUE2(std::vector<CreatureData const*>, "bg masters", qualifier);

    float rDist = 0.0f;
    CreatureData const* rbmPair = nullptr;

    for (auto& bmPair : bmPairs)
    {
        if (!bmPair)
            continue;

        WorldPosition bmPos(bmPair->mapid, bmPair->posX, bmPair->posY, bmPair->posZ, bmPair->orientation);

        float dist = botPos.distance(bmPos);  // This is the aproximate travel distance.

        // Did we already find a closer unit that is not dead?
        if (rbmPair && rDist <= dist)
            continue;

        CreatureTemplate const* bmTemplate = sObjectMgr->GetCreatureTemplate(bmPair->id);
        if (!bmTemplate)
            continue;

        FactionTemplateEntry const* bmFactionEntry = sFactionTemplateStore.LookupEntry(bmTemplate->faction);

        // Is the unit hostile?
        if (Unit::GetFactionReactionTo(bot->GetFactionTemplateEntry(), bmFactionEntry) < REP_NEUTRAL)
            continue;

        AreaTableEntry const* area = bmPos.getArea();

        if (!area)
            continue;

        // Is the area hostile?
        if (area->team == 4 && bot->GetTeamId() == TEAM_ALLIANCE)
            continue;
        if (area->team == 2 && bot->GetTeamId() == TEAM_HORDE)
            continue;

        if (!allowDead)
        {
            Unit* unit = botAI->GetUnit(bmPair);

            if (!unit)
                continue;

            // Is the unit dead?
            if (unit->getDeathState() == DeathState::Dead)
                continue;
        }

        rbmPair = bmPair;
        rDist = dist;
    }

    return rbmPair;
}

BattlegroundTypeId RpgBgTypeValue::Calculate()
{
    GuidPosition guidPosition = AI_VALUE(GuidPosition, "rpg target");

    if (guidPosition)
        for (uint32 i = 1; i < MAX_BATTLEGROUND_QUEUE_TYPES; i++)
        {
            BattlegroundQueueTypeId queueTypeId = (BattlegroundQueueTypeId)i;

            BattlegroundTypeId bgTypeId = sBattlegroundMgr->BGTemplateId(queueTypeId);

            Battleground* bg = sBattlegroundMgr->GetBattlegroundTemplate(bgTypeId);
            if (!bg)
                continue;

            if (bot->GetLevel() < bg->GetMinLevel())
                continue;

            // check if already in queue
            if (bot->InBattlegroundQueueForBattlegroundQueueType(queueTypeId))
                continue;

            std::map<TeamId, std::map<BattlegroundTypeId, std::vector<uint32>>> battleMastersCache =
                sRandomPlayerbotMgr.getBattleMastersCache();

            for (auto& entry : battleMastersCache[TEAM_NEUTRAL][bgTypeId])
                if (entry == guidPosition.GetEntry())
                    return bgTypeId;

            for (auto& entry : battleMastersCache[bot->GetTeamId()][bgTypeId])
                if (entry == guidPosition.GetEntry())
                    return bgTypeId;
        }

    return BATTLEGROUND_TYPE_NONE;
}
