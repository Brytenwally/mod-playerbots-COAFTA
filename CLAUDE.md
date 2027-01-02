# SquidBots on From The Ashes (FTA)

SquidBots (the Conquest of Azeroth playerbots, version 3.7.0) adapted to the FTA core. Built in `modules/mod-playerbots`
of [AzerothCore_FTA](https://github.com/Brytenwally/AzerothCore_FTA), next to
[COA-classes-FTA](https://github.com/Brytenwally/COA-classes-FTA) in `modules/mod-coa-classes`, which it needs (the
CoA talents, specs and class data headers). It replaces mod-playerbots-FTA, the first port, in the builds.

The project notes (rules, class ids, data pipeline, CI, the user's PC) are in COA-classes-FTA's
[CLAUDE.md](https://github.com/Brytenwally/COA-classes-FTA/blob/main/CLAUDE.md).

## Rules

- Branch `coa` is the main branch: commit and push there directly, no feature branches, no pull requests.
- Never write secrets or personal data into files, commits or output. No client files or game data here.
- After starting a CI build, keep checking it until it finishes, for up to 4 hours. If it fails, fix the errors, push
  and start a new build without asking, unless the user says otherwise. Then report what happened.
- Keep this file up to date as a toolbox after each successful step, without being asked.
- SquidBots' own rule: a published SQL file never changes; a change is a new file.

## What differs from upstream

Every changed place has a comment starting with `FTA`: `grep -rn "FTA" src conf` lists them. Keep changes that small, so
that a new SquidBots version merges.

- **Playerbots database**: owned by the module (`src/Db/PlayerbotsDatabase*`, `ModuleDBUpdater`); the CoA core has it
  built in. The statement list is the CoA core's: on an update, compare it with `PlayerbotsDatabase.{h,cpp}` there.
  A file that uses `PlayerbotsDatabase` includes `PlayerbotsDatabase.h`.
- **`mod-playerbots.cmake`** links `mysql` to the modules target before the MSVC split; without it the Windows build fails
  with `mysql.h` not found (Linux finds the headers anyway). To try the split without Windows, configure a scratch build
  folder with the `MSVC AND` condition taken out.
- **Script hooks** (`src/Script/Playerbots.cpp`): the CoA core has a `PlayerbotScript`; here they are FTA's player,
  server, session, map, global and world hooks.
- **Bot login**: query holders run from `PlayerbotHolder::UpdatePendingLogins` (world thread). A bot session is a session
  without a socket (`WorldSession::IsBot`).
- **CoA realm modes FTA does not have**: `CoaWildcard.cpp` and `CoaReborn.cpp` are upstream's behind `__has_include`,
  and `CoaBotItemRecovery.cpp`, with neutral answers at their end; `src/Ai/Coa/CoaCoreGaps.h` holds the small ones (Bloodforged items, item scaling,
  release stages, 1v1 arena). No rulesets (High Risk), Manastorm, rated solo arena, seasonal battlegrounds.
- **Bot looks**: FTA's `CharSections` fields; facial hair comes from `CharacterFacialHairStyles.dbc`.
- **Moved spells**: FTA's ids win over CoA's, so 2,659 CoA spells have a new id (COA-classes-FTA,
  `docs/spell-id-remap.tsv`). Rotations name spells, not ids, so only a few C++ constants changed. On an update check
  every new number against that list. **Creature entries were not moved**: `coa summon missing::500941` is a creature
  and stays, although spell 500941 moved. Talent entry ids (`CoaLevelBuildData.h`) and item ids did not move either.
- **Races**: random bots use FTA's added races (`CoACustomRaces.BotsEnable = 1`), both genders. A race can be tuned
  with `AiPlayerbot.BotRace.<id>` lines.
- **Defaults**: auction house bot off (FTA runs mod-auctionator; only one may run), zone channel 1, world channel
  `World`. Top level 70 (FTA's; CoA's is 60): random bots, gear limit 125, battleground and
  arena brackets of level 70. Unchanged: 500 bots, CoA classes only, AI chat (CoaMind) off.
- **Invited bots always join** (the owner's rule: any bot of the player's faction accepts). Upstream lets a bot that keeps
  its gear for a real guild (`CoaRecruit.KeepRealGuildBots`) decline when its level doesn't suit the Dungeon Finder; here
  it joins as it is (`CoaPrepareInvitedBot`).
- **Evening raids** (`CoaWorld.RaidSim`) off: they send level 60 bots to Molten Core, FTA's go to 70.
- Not ported: item origin notes for master loot and mail, fall damage before absorbs.
- Dungeon Clear (`mod-dungeon-clear`) is a separate optional module; without it the log says so at startup.

## Merging upstream

Last merged: `Zyth45/mod-playerbots`, branch `coa`, at 462adbc (3.7.0), 2026-12-28. The history is shared, so it is a plain merge:
`git fetch https://github.com/Zyth45/mod-playerbots coa:refs/remotes/up/coa && git merge --no-commit up/coa`. Then:

1. Conflicts: ours is in the places marked `FTA` and wherever `CoaBotPool` is asked. Upstream's own systems for the same job
   must stand down while the pool is on (3.7.0: `CoaArenaPairing::Update`, `TeamMayQueue`, `KeepArenaTeamsOnline`,
   `CoaSwapBot`): look for new ones that log bots in or out, or change level, gear or arena teams.
2. New numbers in added lines against `docs/spell-id-remap.tsv` of COA-classes-FTA (stat weights, comments).
3. What a new file usually misses here: `#include "PlayerbotsDatabase.h"`, `CLASS_HERO`, `IsHeadlessBot` (`IsHeadless`), the
   last argument of `WorldSession`'s constructor, headers of CoA's core (`Ascension*.h`: `__has_include` or a stand-in).
   A merged file without a conflict can still fail: compile all of `src`, not only the conflicts.
4. New tables: the code must create or look them up itself (servers here run without automatic SQL updates).
5. New SQL: on an empty database and on one of the last version, both twice, with `--default-character-set=utf8mb4`
   (without it the rotation files 1.8 to 2.0 stop with "wrong checksum"); both must end with the same sum of
   `CRC32(CONCAT(name,idx,action_line))` in `playerbots_custom_strategy`.
6. All `tests/*.cpp` (compiled by absolute path: some read the sources), `wincheck.py`, new defaults for level 60.

## The bot pool (in use since 2026-12-26: bots get built, battleground queues pop in under a minute)

`src/Bot/CoaBotPool.{h,cpp}`, rules in `CoaBotPoolRules.h` (test: `tests/coa_bot_pool_rules.cpp`), options
`AiPlayerbot.BotPool.*`, off by default. Ours, not upstream's.

- The pool is at most `Size` characters of the random bot accounts (those with a place first, then by guid); the rest never
  log in. `Size` also sets the number of accounts (one character per class each). `RandomPlayerbotFactory::CoaPoolAccounts` and `AssignAccountTypes` must agree on it.
- Each bot's level and role is a row of `playerbots_random_bots` (event `pool`: level + role * 256 + built * 65536;
  `poolPlan` on bot 0: the settings they were given under, a change gives every bot a new place).
- Built once, at login (`OnBotLoginInternal`), by `RandomizeFirst` with the level of its place; the role goes through
  `EnsureCoaSpecialization`. Afterwards `Randomize` only renews it. Unbuilt bots log in a few at a time to be built.
- `Update` runs on the world thread before `RandomPlayerbotMgr::UpdateAI`. Every 5 s with a real player in a queue: seats
  missing, less the bots queued or called, then idle bots online, then logins, each after an idle bot logs out.
- Gear limits: `CoaBotPool::GearLimitOf` (the autogear limits for pool bots, `RandomGear*` for others), read by the
  `PlayerbotFactory` constructor and `CoaUpdateGear`. `poolGear` on bot 0: the limits they were built under; on a change
  `Rules::GearKey` tells which bots are built again. Arena members' PvP set follows the rating instead.
- `MaxLevelPercent` is the share at the top level; the others are spread evenly below it.
- With the pool on, `RandomBotLevelMgr` (level brackets and resets) does nothing.
- With `MaxRandomBots = 0` the pool is built, but nobody can make room: queues need `OnDemand.ExtraBots`.
- `.playerbots rndbot pool` prints its state. Log lines start with "Bot pool:".

### Its arena teams (2026-12-26, not yet tried in game)

`src/Bot/CoaArenaTeams.{h,cpp}`, rules in `CoaArenaTeamRules.h` (test: `tests/coa_arena_team_rules.cpp`), options
`BotPool.ArenaTeams` (1 or 0).

- A bot is in one team of each type at most, members within `Reach()` (10 %, at least 100) of each other. `Rate` spreads
  healers and damage dealers evenly over the range, `Form` founds all it can; tanks and bots nobody fits with stay out. A
  bot plays for one team at a time (`busy` in `Pass`, `pendingCalls` in `CanCall`). A rating of 0 means "start rating" to the core.
- The names of the database run out at about 300 teams: `NewName` makes more.
- `poolArena` on bot 0: `Signature()` of the rating range, a change founds all teams anew.
- `Sync` runs after each reading of the pool: keeps valid teams, disbands the other bot teams, founds the missing ones.
  `ArenaTeam::Create` needs its captain online, so new teams are written to the database and loaded from it.
- `Pass` (every 5 s, from the pool's): a real team in a rated queue at the bots' bracket gets one `Match`: gather (calls
  held as `Call::arena`), queue (`JoinQueue` does what `HandleBattlemasterJoinArena` does, no battlemaster needed), play,
  release. The core pairs by matchmaker rating, +-`Arena.MaxRatingDifference`, any rating after `RatingDiscardTimer`.
- With the pool on, the older ways are off: captains kept online, teams made at login, rated joins of `BGJoinAction`.
- Gear: `CoaUpdateGear` swaps the worn set with the one in the bank for members (`SwapGearSets`); rows `coaGearPvp`,
  `coaGearScore` (worn), `coaGearAway` (bank). The bags are no place for it: refreshes empty them, bots sell from them.

## Talents of CoA classes

- `ApplyCoaTalents` is for random bots only (returns 0 for others); alts and selfbots go through `SpendCoaTalentPoints`
  ("talents autopick"). `IsAltBot()` is false for a selfbot.
- The builds (`CoaLevelBuildData.h`, in the code, not the database) end at level 60: `CoaTalentBuildRules.h` spends the
  points above (test: `tests/coa_talent_build_rules.cpp`). The builds of specializations 97, 22 and 100 break the core's
  "points spent in the tree" rule; `RefusalFor` checks it, random bots do not.
- `CommitAscensionTalents` (mod-coa-classes) stores the build and refreshes the talent window.

## Tables FTA does not have

A query on a missing table or column (MySQL errors 1146, 1054) stops the server. CoA core tables (`character_appearance`,
`account_appearance_collection`, ...) must be looked up in `information_schema` first, as `CoaCompanionLootCompat.cpp`
does. FTA's wardrobe is mod-transmog (`custom_transmogrification*`, `account_transmog*`).

## Speed of a bot build (measured on a 0.2 s world freeze per bot)

- `BatchAscensionTalents` (mod-coa-classes): many talents, one progression check. Without it each talent costs about 2 ms.
- `InitAvailableSpells` walks each trainer list once a round and reads other professions' rows once (it walked all 517
  tradeskill trainer creatures, 24,000 rows, twice a build).
- The "still to build" log line (every 5 minutes) gives the average ms of each step (`CoaBuildClock`): look there first.

## From The Ashes' ground markers (`src/Ai/Fta`, not yet tried in game)
- FTA's own encounters (Well of Eternity 939, Dark Portal 901/902) announce hits with a helper creature 972800: the display gives shape and purpose, the scale the size (core: `scripts/Custom/encounter_telegraph.cpp`). `FtaMarkerRules.h` mirrors that table: compare it after each core update.
- `fta markers` (strategy, both engines, group only, instances only, `AiPlayerbot.FtaMarkers.Enable`): leaves the markers by the cheapest safe spot, breaks a cast to do so, and `MoveTo`, `ChaseTo` and `Follow` do not walk into one from safe ground.
- "Soak" circles are no danger to it. NPCbots' own tactics (core `AI/NpcBots/bot_ai.cpp`, boss scripts testing `IsNPCBot()`) never apply to playerbots: they are Players to those scripts.

### Well of Eternity, map 939 (`FtaWellRules.h`, `FtaWell.{h,cpp}`, strategy `fta-well`, not yet tried in game)
- Ids and radii mirror the core's `scripts/Custom/WellOfEternity`, the target order its `AI/NpcBots/bot_well_of_eternity.h`: compare after each core update.
- Targets: `CoaDpsTargetValue` asks `FtaWell::DpsTarget` (hand, Varo'then, magi, demons and bat riders, boss; a player's mark wins; tanks keep the usual choice). Bosses nothing can hurt (Azshara always, Perotharn and Mannoroth by phase) are excluded for everybody and dropped as a target; they stay in "attackers", or the bots would leave their combat engine between waves.
- Marching demons, guardians (without the cloak), hunting eyes and arcane bombs are added to the "fta markers" value as moving circles, so the marker code walks away from them. The demons' rows are a wall 2.3 yd apart: bots cross only while Illidan holds them.
- `fta well rejoin`: the scripts kill a player on touch and set only NPCbots back on their owner. A cloaked bot out of combat that is about to be touched, or is cut off by the rows for 2 s, is set beside its player.
- `fta well soak`: two damage dealers stand in Mannoroth's green circle unless a player does. The Dark Portal's soak circles need a real player by design.
- The magical blade (Mannoroth's armor) is left to the players: using it forfeits their achievement.
- Test: add `'-DFTA_GEOMETRY="<core>/src/server/scripts/Custom/TelegraphGeometry.h"'` to compile `tests/fta_marker_rules.cpp`.

## Dungeon Clear

mod-dungeon-clear (3.7.1) is built in `modules/mod-dungeon-clear` and plugs into this module by itself. Its test runs include two
headers of the CoA core: `src/Ai/Coa/Compat/Ascension{AverageItemLevel,ItemPower}.h` stand in for them. Notes: COA-classes-FTA's CLAUDE.md.

## Checks

- Compile every file of `src` after a merge (`-fsyntax-only`, about 950 files). `Script/Playerbots.cpp` and
  `Db/PlayerbotsDatabase*.cpp` need the folder of `mysql.h` as an extra include path; a failure without it means nothing.
- Build 48 (2026-12-28) is the first with SquidBots 3.7.0. It compiles and links on Windows; not yet tried in game.

- Windows' headers define `near`, `far`, `small`, `hyper`, `interface`, `IN`, `OUT`, `ERROR`, `DELETE`, `NO_PRIORITY`... as macros: never use them as names (`near` broke build 40, `NO_PRIORITY` build 44, each after two hours). Linux syntax checks miss it: before every build run `tools/wincheck.py` of FTA-Build on each repository; it compares new names with every macro of the real headers.
- Rule tests, without a server: compile each `tests/*.cpp` alone with every folder of `src` as include path, C++20.
  `coa_economy_conf_defaults` needs `ulimit -s unlimited` on Linux; `coa_mind_net` needs a fake chat server.
- After changing a `AiPlayerbot.CoaEconomy.*` or `AuctionHouseBot.*` default: `python3 apps/coa_economy/gen_conf_defaults.py`.
- SQL: `data/sql/playerbots/{base,updates,custom}` was applied on an empty database and on one made by
  mod-playerbots-FTA (MariaDB): both give the same 2,257 rotation rules in 72 rotations.
- The server applies the playerbots SQL itself when `SourceDirectory` has the module's sources; else run FTA-Build's
  `tools/apply-playerbots-sql.bat`. World and characters SQL come from that `.bat`.

## Individual Progression stage of random bots

`src/Bot/CoaProgressionSync.cpp`: every 5 s, in the world thread, a random bot in a player's group gets the stage of its
**master** (up or down, 0 too); never an alt (only accounts of the random bots). Log: `coa progression: <bot> from stage`.
`CoaProgression.cpp` alone includes `IndividualProgression.h`: its enums clash with those of the bots (`GENERAL`).
Bot accounts are never refused at a dungeon by that module, alts are: the stage changes what bots see and how hard they hit.
