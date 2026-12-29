/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "ReleaseSpiritAction.h"

#include "Corpse.h"
#include "Creature.h"
#include "DungeonGuide.h"
#include "Event.h"
#include "GameGraveyard.h"
#include "Group.h"
#include "InstanceScript.h"
#include "Log.h"
#include "Map.h"
#include "NearestNpcsValue.h"
#include "ObjectDefines.h"
#include "ObjectGuid.h"
#include "PlayerbotTextMgr.h"
#include "Playerbots.h"
#include "ServerFacade.h"

namespace
{
bool CanReviveParty(Player* player)
{
    return player->HasSpell(2006) || player->HasSpell(7328) || player->HasSpell(2008) || player->HasSpell(50769);
}

bool WaitForParty(Player* player, uint32* lastEncounter = nullptr)
{
    if (!player->IsInWorld() || !player->GetGroup() || !player->GetMap()->IsNonRaidDungeon())
        return false;

    InstanceScript* instance = player->GetInstanceScript();
    if (!instance)
        return false;

    // The Oculus stores its four encounters in GetData instead of the common boss list.
    bool active = instance->IsEncounterInProgress();
    if (!active && player->GetMapId() == MAP_THE_OCULUS)
        for (uint32 encounter = 0; encounter < 4 && !active; ++encounter)
            active = instance->GetData(encounter) == IN_PROGRESS;

    // Tyrannus starts zone combat on dismount without setting the encounter to IN_PROGRESS.
    if (!active && player->GetMapId() == MAP_PIT_OF_SARON)
    {
        constexpr uint32 TyrannusGuid = 15;
        if (Creature* boss = player->GetMap()->GetCreature(instance->GetGuidData(TyrannusGuid)))
            active = boss->GetEntry() == 36658 && boss->IsAlive() && boss->IsInCombat();
    }

    // Insanity can put living party members in a different phase of the same encounter.
    // Outside combat, keep a bot's body available while a party member can resurrect it.
    // A drake rider needs to land first and still gets the usual vehicle recovery window.
    bool const partyBot = player->GetSession() && player->GetSession()->IsHeadless() && !IsSelfBot(player) &&
                          !player->GetGroup()->isRaidGroup();
    for (GroupReference* ref = player->GetGroup()->GetFirstMember(); ref; ref = ref->next())
    {
        Player* member = ref->GetSource();
        if (!member || member == player || !member->IsInWorld() || !member->IsInMap(player) || !member->IsAlive())
            continue;
        // A kill can clear combat before the next group update. Keep the body through credit if someone survived.
        if (partyBot && lastEncounter)
        {
            uint32 const now = getMSTime();
            if (active)
                *lastEncounter = now;
            else if (*lastEncounter && getMSTimeDiff(*lastEncounter, now) < 10 * IN_MILLISECONDS)
                return true;
        }
        if (active || (partyBot && !member->GetVehicle() && CanReviveParty(member)))
            return true;
    }
    return false;
}
}  // namespace

// ReleaseSpiritAction implementation
bool ReleaseSpiritAction::Execute(Event event)
{
    if (bot->IsAlive())
    {
        if (!bot->InBattleground())
        {
            botAI->TellMasterNoFacing(PlayerbotTextMgr::instance().GetBotTextOrDefault(
                "release_spirit_not_dead_wait", "I am not dead, will wait here", {}));
            // -follow in bg is overwriten each tick with +follow
            // +stay in bg causes stuttering effect as bot is cycled between +stay and +follow each tick
            botAI->ChangeStrategy("-follow,+stay", BOT_STATE_NON_COMBAT);
        }

        return false;
    }

    if (bot->GetCorpse() && bot->HasPlayerFlag(PLAYER_FLAGS_GHOST))
    {
        botAI->TellMasterNoFacing(PlayerbotTextMgr::instance().GetBotTextOrDefault(
            "release_spirit_already_spirit", "I am already a spirit", {}));
        return false;
    }

    WorldPacket const& packet = event.getPacket();
    if (!packet.empty() && packet.GetOpcode() == CMSG_REPOP_REQUEST && WaitForParty(bot))
        return false;

    const std::string message = !packet.empty() && packet.GetOpcode() == CMSG_REPOP_REQUEST
        ? PlayerbotTextMgr::instance().GetBotTextOrDefault("release_spirit_releasing", "Releasing...", {})
        : PlayerbotTextMgr::instance().GetBotTextOrDefault("release_spirit_meet_graveyard", "Meet me at the graveyard", {});
    botAI->TellMasterNoFacing(message);

    IncrementDeathCount();
    bot->DurabilityRepairAll(false, 1.0f, false);
    LogRelease("released");

    WorldPacket releasePacket(CMSG_REPOP_REQUEST);
    releasePacket << uint8(0);
    bot->GetSession()->HandleRepopRequestOpcode(releasePacket);

    return true;
}

void ReleaseSpiritAction::IncrementDeathCount() const
{
    // BG deaths don't count, matching PlayerbotAI::DoNextAction.
    if (bot->InBattleground())
        return;

    // Death Count to prevent skeleton piles
    Player* master = botAI->GetMaster();
    if (!master || GET_PLAYERBOT_AI(master))
    {
        uint32 deathCount = AI_VALUE(uint32, "death count");
        context->GetValue<uint32>("death count")->Set(deathCount + 1);
    }
}

void ReleaseSpiritAction::LogRelease(std::string const& releaseMsg) const
{
    const std::string teamPrefix = bot->GetTeamId() == TEAM_ALLIANCE ? "A" : "H";

    LOG_DEBUG("playerbots", "Bot {} {}:{} <{}> {}",
        bot->GetGUID().ToString().c_str(),
        teamPrefix,
        bot->GetLevel(),
        bot->GetName().c_str(),
        releaseMsg.c_str());
}

namespace
{
bool FrozenHallsRecovery(PlayerbotAI* ai)
{
    uint32 const map = ai->GetBot()->GetMapId();
    return (map == MAP_THE_FORGE_OF_SOULS || map == MAP_PIT_OF_SARON || map == MAP_HALLS_OF_REFLECTION) &&
           DungeonGuide::HasActiveParty(ai);
}
}  // namespace

// AutoReleaseSpiritAction implementation
bool AutoReleaseSpiritAction::Execute(Event /*event*/)
{
    if (WaitForParty(bot, &_lastEncounter))
        return false;

    _lastEncounter = 0;
    IncrementDeathCount();
    bot->DurabilityRepairAll(false, 1.0f, false);
    LogRelease("auto released");

    WorldPacket packet(CMSG_REPOP_REQUEST);
    packet << uint8(0);
    bot->GetSession()->HandleRepopRequestOpcode(packet);

    LogRelease("releases spirit");

    if (bot->InBattleground())
    {
        return HandleBattlegroundSpiritHealer();
    }

    botAI->SetNextCheckDelay(1000);
    return true;
}

bool AutoReleaseSpiritAction::isUseful()
{
    if (!bot->isDead() || bot->InArena())
        return false;

    if (bot->InBattleground())
        return ShouldDelayBattlegroundRelease();

    if (bot->HasPlayerFlag(PLAYER_FLAGS_GHOST))
        return false;

    if (WaitForParty(bot, &_lastEncounter))
    {
        // Start the fallback grace only if the encounter ends without a living reviver.
        _waitStart = 0;
        return false;
    }

    if (bot->GetMap()->IsNonRaidDungeon() && !botAI->HasGameClientMaster() && !IsSelfBot(bot) && WaitForResurrection())
        return false;

    return ShouldAutoRelease();
}

// Resurrection actions select a corpse. A ghost outside the instance cannot be their target.
bool AutoReleaseSpiritAction::WaitForResurrection()
{
    Player* tank = DungeonGuide::Tank(bot);
    PlayerbotAI* driver = tank ? GET_PLAYERBOT_AI(tank) : nullptr;
    if (!driver || !bot->GetGroup())
        return false;

    auto const& state = driver->GetAiObjectContext()->GetValue<DungeonGuide::State>("dungeon guide")->RefGet();
    if (state.Human || state.Control != DungeonGuide::Mode::Active || state.Group != bot->GetGroup()->GetGUID() ||
        state.Instance != bot->GetInstanceId() || state.Map != bot->GetMapId())
        return false;

    uint32 const death = AI_VALUE(uint32, "death count");
    uint32 const now = getMSTime();
    if (!_waitStart || death != _instanceDeath)
    {
        _instanceDeath = death;
        _waitStart = now;
    }

    // Eregos can die while the only healer is dead and the others are still on drakes.
    // Let the party finish the transition to the cache before releasing.
    if (bot->GetMapId() == MAP_THE_OCULUS && bot->GetInstanceScript() &&
        bot->GetInstanceScript()->GetData(3) == DONE && getMSTimeDiff(_waitStart, now) < 15 * IN_MILLISECONDS)
        for (GroupReference* ref = bot->GetGroup()->GetFirstMember(); ref; ref = ref->next())
            if (Player* member = ref->GetSource(); member && member->IsInMap(bot) && member->IsAlive())
                return true;

    // Running back cannot catch the moving escape. Keep the corpse in the instance
    // while anyone is still fleeing; a full wipe can release immediately.
    InstanceScript* halls = bot->GetMapId() == MAP_HALLS_OF_REFLECTION ? bot->GetInstanceScript() : nullptr;
    if (halls && halls->GetBossState(2) == IN_PROGRESS)
    {
        for (GroupReference* ref = bot->GetGroup()->GetFirstMember(); ref; ref = ref->next())
            if (Player* ally = ref->GetSource(); ally && ally->IsInMap(bot) && ally->IsAlive())
            {
                // The outro and rescue credit follow the encounter-state transition.
                // Start the ordinary resurrection grace after the pursuit, not at death.
                _waitStart = now;
                return true;
            }
        return false;
    }

    // Fall back to a bounded grace for mounted allies and self-resurrection.
    bool const recovery = FrozenHallsRecovery(botAI);
    uint32 const waitForResurrection = (recovery ? 240 : 120) * IN_MILLISECONDS;
    if (getMSTimeDiff(_waitStart, now) >= waitForResurrection)
        return false;

    // The Pit outro moves the living party back across the temporary fire barrier.
    // Keep the usual deadline while a reviver is still on the other side of the arena.
    InstanceScript* pit = bot->GetMapId() == MAP_PIT_OF_SARON ? bot->GetInstanceScript() : nullptr;
    bool const outro = pit && pit->GetData(2) == DONE && bot->GetExactDist(1006.86f, 178.96f, 628.16f) < 55.0f;
    for (GroupReference* ref = bot->GetGroup()->GetFirstMember(); ref; ref = ref->next())
    {
        Player* ally = ref->GetSource();
        if (!ally || !ally->IsInMap(bot) || !CanReviveParty(ally))
            continue;
        if (halls && halls->GetBossState(2) == DONE && ally->IsAlive())
            return true;
        if (!ally->IsWithinDistInMap(bot, outro ? 145.0f : 60.0f))
            continue;
        // Keep bodies available to a shaman or soulstoned healer until the pack resets.
        if (ally->IsAlive() || (recovery && ally->GetUInt32Value(PLAYER_SELF_RES_SPELL)))
            return true;
    }

    return false;
}

bool AutoReleaseSpiritAction::HandleBattlegroundSpiritHealer()
{
    constexpr uint32_t RESURRECT_DELAY = 15;
    const time_t now = time(nullptr);

    if ((now - m_bgGossipTime < RESURRECT_DELAY) &&
        bot->HasAura(SPELL_WAITING_FOR_RESURRECT))
    {
        return false;
    }

    float bgRange = 2000.0f;
    GuidVector npcs = NearestNpcsValue(botAI, bgRange);
    Unit* spiritHealer = nullptr;

    for (auto const& guid : npcs)
    {
        Unit* unit = botAI->GetUnit(guid);
        if (unit && unit->IsFriendlyTo(bot) && unit->IsSpiritService() &&
            (!spiritHealer || bot->GetDistance(unit) < bot->GetDistance(spiritHealer)))
            spiritHealer = unit;  // nearest: the list is not sorted
    }

    if (!spiritHealer)
        return false;

    if (bot->GetDistance(spiritHealer) >= INTERACTION_DISTANCE)
    {
        // Bot needs to actually click spirit-healer in BG to get res timer going
        // and in IOC it's not within clicking range when they res in own base

        // Teleport to nearest friendly Spirit Healer when not currently in range of one.
        bot->RemoveAurasWithInterruptFlags(AURA_INTERRUPT_FLAG_TELEPORTED | AURA_INTERRUPT_FLAG_CHANGE_MAP);
        bot->TeleportTo(bot->GetMapId(), spiritHealer->GetPositionX(), spiritHealer->GetPositionY(), spiritHealer->GetPositionZ(), 0.f);
        RESET_AI_VALUE(bool, "combat::self target");
        RESET_AI_VALUE(WorldPosition, "current position");
    }
    else if (!IsSelfBot(bot))
    {
        m_bgGossipTime = now;
        WorldPacket packet(CMSG_GOSSIP_HELLO);
        packet << spiritHealer->GetGUID();
        bot->GetSession()->HandleGossipHelloOpcode(packet);
    }

    return true;
}

bool AutoReleaseSpiritAction::ShouldAutoRelease() const
{
    if (!bot->GetGroup())
        return true;

    Player* groupLeader = botAI->GetGroupLeader();
    if (!groupLeader || (groupLeader == bot && !IsSelfBot(bot)))
        return true;

    if (!botAI->HasGameClientMaster())
        return true;

    if (groupLeader->GetMapId() == bot->GetMapId() && bot->GetMap() &&
        (bot->GetMap()->IsRaid() || bot->GetMap()->IsDungeon()))
    {
        return false;
    }

    return ServerFacade::instance().IsDistanceGreaterThan(
        AI_VALUE2(float, "distance", "group leader"), sPlayerbotAIConfig.SightDistance);
}

bool AutoReleaseSpiritAction::ShouldDelayBattlegroundRelease() const
{
    // The below delays release to spirit with 6 seconds.
    // This prevents currently casted (ranged) spells to be re-directed to the died bot's ghost.

    // If the bot already is a spirit, reset release time and return true
    if (bot->HasPlayerFlag(PLAYER_FLAGS_GHOST))
    {
        botAI->bgReleaseAttemptTime = 0;
        return true;
    }

    // Delay release to spirit.
    const time_t now = time(nullptr);
    constexpr time_t RELEASE_DELAY = 6;

    if (botAI->bgReleaseAttemptTime == 0)
        botAI->bgReleaseAttemptTime = now;

    if (now - botAI->bgReleaseAttemptTime < RELEASE_DELAY)
        return false;

    botAI->bgReleaseAttemptTime = 0;
    return true;
}

bool RepopAction::Execute(Event /*event*/)
{
    GraveyardStruct const* graveyard = GetGrave(
        AI_VALUE(uint32, "death count") > 10 ||
        CalculateDeadTime() > 30 * MINUTE
    );

    if (!graveyard)
        return false;

    PerformGraveyardTeleport(graveyard);
    return true;
}

bool RepopAction::isUseful()
{
    return !bot->InBattleground();
}

int64 RepopAction::CalculateDeadTime() const
{
    if (Corpse* corpse = bot->GetCorpse())
        return time(nullptr) - corpse->GetGhostTime();

    return bot->isDead() ? 0 : 60 * MINUTE;
}

void RepopAction::PerformGraveyardTeleport(GraveyardStruct const* graveyard) const
{
    bot->RemoveAurasWithInterruptFlags(AURA_INTERRUPT_FLAG_TELEPORTED | AURA_INTERRUPT_FLAG_CHANGE_MAP);
    bot->TeleportTo(graveyard->Map, graveyard->x, graveyard->y, graveyard->z, 0.f);
    RESET_AI_VALUE(bool, "combat::self target");
    RESET_AI_VALUE(WorldPosition, "current position");
}

// SelfResurrectAction implementation for Warlock's Soulstone Resurrection/Shaman's Reincarnation
bool SelfResurrectAction::Execute(Event /*event*/)
{
    if (isUseful())
    {
        WorldPacket packet(CMSG_SELF_RES);
        bot->GetSession()->HandleSelfResOpcode(packet);
        return true;
    }
    return false;
}
bool SelfResurrectAction::isUseful()
{
    if (bot->IsAlive() || !bot->GetUInt32Value(PLAYER_SELF_RES_SPELL))
        return false;
    if (FrozenHallsRecovery(botAI) && CanReviveParty(bot))
    {
        if (bot->isResurrectRequested())
            return false;
        for (Player* member : botAI->GetAllPlayersInGroup())
            if (member && member->IsInMap(bot) && member->IsAlive() && member->IsInCombat())
                return false;
    }
    return true;
}
