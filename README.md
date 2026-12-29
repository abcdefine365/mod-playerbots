# DragonCore Playerbots

The **DragonCore** fork of mod-playerbots coordinates attacks and defenses in Wintergrasp and six
battlegrounds for Wrath of the Lich King 3.3.5a.

[Get the matching server][dc-tag-core] · [Build DragonCore 0.2.0](#build-dragoncore) ·
[Try a bot match](#try-strand-of-the-ancients)

## Five-player dungeon guide on dragon-dev

This experimental feature is outside the 0.2.0 release. The guide covers the 16 Wrath
dungeons. Some routes, scripted events and heroic encounters remain under test.

Enter with one tank, one healer and three damage dealers. A human tank leads by default.
An all-bot party uses its tank to lead. With a human companion, a bot tank waits for
instructions. The controlling player must be in the party and be the tank bot's master.
The guide does not change the party leader or move a human character.

| Whisper to the tank | Effect |
| --- | --- |
| `guide lead` | Start the route. The tank checks the group before each pull. |
| `guide pause` | Stop new pulls. The party still defends itself in combat. |
| `guide resume` | Retry a blocked route or resume after a pause. |
| `guide follow` | Take the lead and return the bot to normal follow behavior. |
| `guide pull` | Select a hostile target first. Request that single pull when the party is ready. |
| `guide ready` | Confirm a pending encounter or scripted event. |
| `guide status` | Ask why the tank is waiting. This never starts the route or confirms an encounter. |

When confirmation is required, the tank asks once and sends up to two reminders.
Only the controlling player can confirm. During guided combat the tank can warn
that player about observed hazards such as Pursuit and Lightning Nova. If a pull
is refused, check the target, healer mana, line of sight, and any stay order.
Use `guide follow` to navigate a section yourself. The group still
needs the usual quests and equipment for entry. Testing has found incomplete encounter
credit in the Violet Hold and the Alliance version of the heroic Nexus.

## Wintergrasp

**New in 0.2.0** · Eligible random bots volunteer through the Dalaran recruiters after the opening
invitations. They compete for workshops, earn ranks, build vehicles and fill crew seats. Infantry
protect the southern towers and accompany siege engines to the bridge. Defenders use cannons, attack
the towers and return to the keep. Once both doors fall, attackers dismount and go for the relic.

Recruitment is **on by default**. Enable Wintergrasp in `worldserver.conf` and keep the module and
random bot autologin enabled. These are the defaults in the server's `modules/playerbots.conf`.

```ini
Playerbots.Enabled = 1
Playerbots.RandomBotAutologin = 1
Playerbots.WintergraspBotsPerTeam = 40
Playerbots.WintergraspReserve = 20
```

- The target accepts 0 to 120 per faction. Set it to **0** to disable recruitment. An older config
  without these entries uses 40 and 20. Edit existing entries only once and restart `worldserver`.
- The reserve accepts 1 to 120. With a cap of 120 and a reserve of 20, at most 100 places per
  faction can go to volunteers. Players and pending invitations count toward occupancy. Bots can
  leave to restore the reserve as players arrive. A reserve at or above the cap stops recruitment.
- The target depends on available bots. Bots in a party, in a dungeon queue or under a player's
  control are ineligible. Recruitment stops in the last two minutes. Seat releases continue.

See [the recruitment and siege logic](src/Bot/BotWintergrasp.cpp), [seat rules](src/Bot/WintergraspSeats.h)
and [configuration template](conf/playerbots.conf.dist). The Alliance won six of six final accelerated
trials. The trials used different starting conditions and do not establish a balanced win rate.

## Battleground changes in 0.2.0

Eligible mages and warlocks can organize refreshment tables and soulwells during preparation.
Nearby teammates help finish the rituals. After the match, bots on both sides delay leaving while
a connected player reviews the scoreboard. The matching server also fixes boarding a moving Isle
of Conquest gunship and removes the extra Dungeon Finder penalty for a declined or expired proposal.

## What the bots do

### Siege and transport

- **Strand of the Ancients** — Bots can queue without a player, stay on moving boats and switch sides for
  round two. Drivers advance through open gates while escorts intercept threats and sappers carry seaforium.
  Defenders can send reserves to the final gate before the attackers arrive.
- **Isle of Conquest** — The team compares the three gates by health, defenders and travel cost, then
  concentrates fire on one. A stalled siege can trigger a switch. Infantry cover glaive throwers, plant
  charges and move clear of the blast. Bots can fire from a moving gunship, parachute into the keep,
  repair a broken keep cannon and take its seat. A breach opens the route to the enemy commander.

### Objectives and reinforcements

- **Alterac Valley** — Teams assign guards to tower and bunker flags and send groups to the mines.
  Before attacking a general, bots check how many marshals or warmasters remain and whether tanks and
  healers are ready. Another tank can take over if the lead tank dies.
- **Warsong Gulch** — Two escorts can meet the friendly carrier at the ramp or tunnel exit. Teammates
  replace fallen escorts and divide the remaining work between home defense and recovering the stolen flag.
- **Arathi Basin** — When two bases come under attack, reinforcements split between them. A local guard
  stays until relieved. Capturing bots close the last few yards to the banner before trying to use it.
- **Eye of the Storm** — Teams weigh a flag turn-in against points from holding towers. If they lose
  their last tower, escorts can protect the carrier while the group retakes one. Relief assignments
  account for local strength and travel time.

Explore the [team tactics](src/Ai/Base/Actions/BattleGroundTactics.cpp),
[Strand rounds](src/Ai/Base/Actions/StrandAction.cpp), [gate selection](src/Ai/Base/Actions/IsleGateChoice.h)
and [vehicle actions](src/Ai/Base/Actions/VehicleActions.cpp).

## Large bot populations

During [server shutdown](src/Script/Playerbots.cpp), the module gives queued character saves time to finish
before the server clears online flags. It stops waiting after 10 seconds without progress or 60 seconds in total.
With multiple character database workers, some writes can still be in progress when the queue empties.

## Try Strand of the Ancients

On a server with random bots enabled, edit the existing entries in `modules/playerbots.conf` under the
server's configuration directory. This example targets one level 80 Strand match and turns off automatic
starts for the other five battlegrounds.

```ini
Playerbots.RandomBotJoinBG = 1
Playerbots.RandomBotAutoJoinBG = 1
Playerbots.RandomBotAutoJoinSABrackets = 1
Playerbots.RandomBotAutoJoinBGSACount = 1
Playerbots.RandomBotAutoJoinBGWSCount = 0
Playerbots.RandomBotAutoJoinBGABCount = 0
Playerbots.RandomBotAutoJoinBGAVCount = 0
Playerbots.RandomBotAutoJoinBGEYCount = 0
Playerbots.RandomBotAutoJoinBGICCount = 0
```

Restart `worldserver` and let the random bot population reach its target. A full bot match needs 15 eligible
level 80 bots per faction. Watch for the landing, the first gate breach and the change of sides in round two.

Each `Count` sets the target number of matches per bracket. Strand uses bracket `1` for level 80.
See [playerbots.conf.dist](conf/playerbots.conf.dist) for each map's bracket IDs and default counts.

## Build DragonCore

Use both `v0.2.0` tags to reproduce **DragonCore 0.2.0**. To follow ongoing updates, choose the two
branches from the same row. Keep stable and development builds in separate directories.

| Version | Server | Bot module |
| --- | --- | --- |
| 0.2.0 | [v0.2.0][dc-tag-core] | [v0.2.0][dc-tag-bots] |
| Stable | [Playerbot][dc-release-core] | [master][dc-release-bots] |
| Development | [dragon-dev][dc-core] | [dragon-dev][dc-bots] |

```sh
git clone -b v0.2.0 https://github.com/abcdefine365/dragoncore.git
cd dragoncore
git clone -b v0.2.0 https://github.com/abcdefine365/mod-playerbots.git modules/mod-playerbots
```

Install the [platform prerequisites][dc-install] and configure CMake with both repositories in place.
The [paired build][ci] records the exact revisions it compiles.

## Upstream projects

DragonCore takes updates from the Playerbots team's [stable core][dc-base-core] and [stable module][dc-base-bots].
Our former `test-staging` branches are frozen. Use the DragonCore commands above for this fork.
The build badges and installation instructions in the original README refer to upstream.

[dc-tag-core]: https://github.com/abcdefine365/dragoncore/tree/v0.2.0
[dc-tag-bots]: https://github.com/abcdefine365/mod-playerbots/tree/v0.2.0
[dc-core]: https://github.com/abcdefine365/dragoncore/tree/dragon-dev
[dc-bots]: https://github.com/abcdefine365/mod-playerbots/tree/dragon-dev
[dc-release-core]: https://github.com/abcdefine365/dragoncore/tree/Playerbot
[dc-release-bots]: https://github.com/abcdefine365/mod-playerbots/tree/master
[dc-base-core]: https://github.com/mod-playerbots/azerothcore-wotlk/tree/Playerbot
[dc-base-bots]: https://github.com/mod-playerbots/mod-playerbots/tree/master
[dc-install]: https://github.com/mod-playerbots/mod-playerbots/wiki/Installation-Guide
[ci]: https://github.com/abcdefine365/mod-playerbots/actions/workflows/core_build.yml

<details>
<summary>Original Playerbots README, credits and upstream links</summary>

---

<p align="center">
    <a href="https://github.com/mod-playerbots/mod-playerbots/blob/master/README.md">English</a>
    |
    <a href="https://github.com/mod-playerbots/mod-playerbots/blob/master/README_CN.md">中文</a>
    |
    <a href="https://github.com/mod-playerbots/mod-playerbots/blob/master/README_ES.md">Español</a>
</p>


<div align="center">
  <img src="banner.png" alt="Playerbots Banner" width="700px">
</div>

<div align="center">
    <img src="https://github.com/mod-playerbots/mod-playerbots/actions/workflows/macos_build.yml/badge.svg">
    <img src="https://github.com/mod-playerbots/mod-playerbots/actions/workflows/core_build.yml/badge.svg">
    <img src="https://github.com/mod-playerbots/mod-playerbots/actions/workflows/windows_build.yml/badge.svg">
</div>

# Playerbots Module
`mod-playerbots` is an [AzerothCore](https://www.azerothcore.org/) module that adds player-like bots to a server. The project is based off [IKE3's Playerbots](https://github.com/ike3/mangosbot).

Features include:

- The ability to log in alt characters as bots, allowing players to interact with their other characters, form parties, level up, and more
- Random bots that wander through the world, complete quests, and otherwise behave like players, simulating the MMO experience
- Bots capable of running most raids and battlegrounds
- Highly configurable settings to define how bots behave
- Excellent performance, even when running thousands of bots

We also have a **[Discord server](https://discord.gg/NQm5QShwf9)** where you can discuss the project, ask questions, and get involved in the community!

## Installation

Supported platforms are Ubuntu, Windows, and macOS. Other Linux distributions may work, but may not receive support.

> **Important:** All `mod-playerbots` installations require a custom fork of AzerothCore: [mod-playerbots/azerothcore-wotlk (Playerbot branch)](https://github.com/mod-playerbots/azerothcore-wotlk/tree/Playerbot). The standard AzerothCore repository will **not** work.

### Quick Start

```bash
git clone https://github.com/mod-playerbots/azerothcore-wotlk.git --branch=Playerbot
cd azerothcore-wotlk/modules
git clone https://github.com/mod-playerbots/mod-playerbots.git --branch=master
```

Then build the server following the platform-specific instructions in our **[Installation Guide](https://github.com/mod-playerbots/mod-playerbots/wiki/Installation-Guide)**.

> **Testing branch:** A `test-staging` branch is available with the latest features and fixes before they are merged into `master`. To use it, clone with `--branch=test-staging` instead. Note that this branch may contain unstable or breaking changes — use it at your own risk and only if you are comfortable troubleshooting issues.

### Detailed Guides

| Guide | Description |
|---|---|
| **[Installation Guide](https://github.com/mod-playerbots/mod-playerbots/wiki/Installation-Guide)** | Full step-by-step instructions for clean installs, migrating from existing AzerothCore, Docker setup, adding modules, and updating |
| **[Troubleshooting](https://github.com/mod-playerbots/mod-playerbots/wiki/Troubleshooting)** | Solutions to the most common build errors, database issues, configuration mistakes, crashes, and platform-specific problems |

For additional references, see the [AzerothCore Installation Guide](https://www.azerothcore.org/wiki/installation) and [Installing a Module](https://www.azerothcore.org/wiki/installing-a-module) pages.

## Documentation

The [Playerbots Wiki](https://github.com/mod-playerbots/mod-playerbots/wiki) contains an extensive overview of AddOns, commands, raids with programmed bot strategies, and recommended performance configurations. Please note that documentation may be incomplete or out-of-date in some sections, and contributions are welcome.

Bots are controlled via chat commands. For larger bot groups, this can be cumbersome. Because of this, community members have developed client AddOns to allow controlling bots through the in-game UI. We recommend you check out their projects listed in the [AddOns and Submodules](https://github.com/mod-playerbots/mod-playerbots/wiki/Playerbot-Addons-and-Sub%E2%80%90Modules) page.

## Contributing

This project is still under development. We encourage anyone to make contributions, anything from pull requests to reporting issues. If you encounter any errors or experience crashes, we encourage you [report them as GitHub issues](https://github.com/mod-playerbots/mod-playerbots/issues/new?template=bug_report.md). Your valuable feedback will help us improve this project collaboratively.

If you make coding contributions, `mod-playerbots` complies with the [C++ Code Standards](https://www.azerothcore.org/wiki/cpp-code-standards) established by AzerothCore. Each Pull Request must include all test scenarios the author performed, along with their results, to demonstrate that the changes were properly verified.

We recommend joining the [Discord server](https://discord.gg/NQm5QShwf9) to make your contributions to the project easier, as a lot of active support is carried out through this server.

Please click on the "⭐" button to stay up to date and help us gain more visibility on GitHub!

## Acknowledgements

`mod-playerbots` is based on [ZhengPeiRu21/mod-playerbots](https://github.com/ZhengPeiRu21/mod-playerbots) and [celguar/mangosbot-bots](https://github.com/celguar/mangosbot-bots). We extend our gratitude to [@ZhengPeiRu21](https://github.com/ZhengPeiRu21) and [@celguar](https://github.com/celguar) for their continued efforts in maintaining the module.

Also, a thank you to the many contributors who've helped build this project:

<a href="https://github.com/mod-playerbots/mod-playerbots/graphs/contributors">
  <img src="https://contrib.rocks/image?repo=mod-playerbots/mod-playerbots" />
</a>

</details>
