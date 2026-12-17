# Eternity mode: survey and design

## How single-player creates enemies today

Enemies are static level content. Nothing is generated at run time.

1. **Model preload** (`PreLoadEnemies`, enemies.c; called from `ChangeLevel` in oct2.c).
   - Reads `data/levels/<lvl>/<lvl>.NME`.
   - For every enemy *type* used there, registers the model in `ModelNames[]`:
     - `.MX` / `.MXA`: plain or morphing mesh.
     - `.COB`: component object, via `PreLoadCompObj`.
   - Stores the model index in `EnemyTypes[type].ModelNumber`.
   - Model slots are only allocated during this preload phase, so a type that was not preloaded cannot be spawned later.
2. **Instance creation** (`LoadEnemies`, at `STATUS_ChangeLevelPostInitView`).
   - Reads the `.NME` again. Each record holds: group, type, generation type, position, direction and up vectors, trigger, node-network mask, held pickup, formation link, generation delay.
   - Calls `InitOneEnemy` for each record, then does type-specific setup:
     - bounding box;
     - animation sequences;
     - turret and crawler component pointers (`UserContComps`).
3. **Activation.**
   - `ENEMY_GENTYPE_Initialised` enemies are active immediately.
   - `Time` and `Triggered` enemies stay dormant until a timer or a level trigger (`.TRG`) calls `EnableEnemy`.
   - `EnableEnemy` only accepts indices below `NumInitEnemies`, i.e. enemies from the file.
4. **Behaviour** (`ProcessEnemies`, ai*.c).
   - Flying and crawling AI navigate an authored node network, `<lvl>.NOD`, which `Nodeload` loads.
   - `AIMODE_FOLLOWPATH` dereferences `Object.NearestNode` without a NULL check (aifollow.c), so path-following enemies **require** a node network.
5. **Death.** `KillUsedEnemy`:
   - counts `NumKilledEnemies`;
   - drops the held pickup plus a random ammo pickup;
   - frees the guns and the slot (`MAXENEMIES` slots in total).
6. **Gating.** `PreLoadEnemies` and `LoadEnemies` only do anything when `ChangeLevel_MyGameStatus` is one of the single-player statuses.

## What multiplayer maps have (and lack)

| file | SP levels | MP levels (battle.dat) | use for Eternity |
|------|-----------|------------------------|------------------|
| `.NME` enemies | yes | **no** | replaced by the run-time spawner |
| `.NOD` AI nodes | yes | **no** | generated at load time |
| `.STP` start positions | yes | yes (16–32) | player spawn/respawn; node and spawn candidates |
| `.PIC` pickup positions | yes | yes | node and spawn candidates |
| portals / groups (`.MXV`) | yes | yes | areas, plus `ConnectedGroups()` adjacency; portal centroids become nodes |

All enemy models are global, not level-specific, so any type can be preloaded on any map:

- **Flying AI:** Swarm, Shade, Hunter, Supressor, MineSweeper, MineLayer, AirMoble, and the 16 AI bikers using the player bike models.
- **Crawling AI:** SnubBot, LazerBot, Mekton, Legz, GuardBot.
- **Turrets** are left out: they need wall mounts.

## Implementation

### Game flow

- **Status.** Eternity is a single-player game (`STATUS_SinglePlayer`) with the global `EternityMode` set (eternity.c). It uses the normal HUD, respawn and pause handling and needs no network code. Lives are infinite: the respawn in `ShipMode2` (ships.c) skips the lives count in Eternity, so there is no game over.
- **Level.** Any multiplayer level from `battle.dat`. `EternitySetupGame` selects the level played last (config `EternityLevel`, default `ETERNITY_LEVEL` = "storm"), and resets kills, wave, score, deaths and timers.
- **Start.**
  - Menu: start menu disc 3 "Eternity" opens `MENU_NEW_StartEternity` on the right VDU:
    - level name: left / right changes the level, return opens the level list (same handling as the single-player VDU);
    - "mode: ...": return switches the sub-mode;
    - description of the sub-mode;
    - "start", through `MENU_NEW_BetweenLevels` like a single-player game;
    - "enemies": the enemy chances page (`MENU_NEW_EternityEnemies`, see Enemies);
    - "highscores": the table of the chosen level and sub-mode (`MENU_NEW_EternityScores`).
  - Sub-mode and level are saved in the config (`EternityMode`, `EternityLevel`) when they change and when a game starts.
  - Command line: `-Eternity` (`QUICKSTART_Eternity`) starts the level directly; `-EternityMode 1|2` and `-EternityLevel <short name>` override the saved choices.
- **Leaving the mode.** Choosing Single Player, Load Game (it calls `InitSinglePlayerGame`) or Death Match clears `EternityMode`.
- **No save games.** The in-game menu hides Save Game and Load Game in Eternity.

### Sub-modes, score and highscores

- **Score.** Every enemy the player destroys gives points by its strength: 10 × shield / 8, rounded, at least 10 (`EternityEnemyPoints`). Examples: Swarm 80, Hunter and SnubBot 160, LazerBot, Shade and the bikers 320, Supressor 480, ExCop 640, MineLayer 1690. Quietly removed enemies give nothing.
- **Shield drops.** Every spawned enemy carries a shield pickup (`PICKUP_Shield`, +32 shield), dropped when it is destroyed (not when it is removed quietly). Like the dropped ammo, it disappears after 10–20 s.
- **HUD.** Instead of the lives: DEATHS, SCORE, and a third line: the time left and the round (timed); the time left and the level, LEFT n ENEMIES, or BIKER (levels).
- **Mode 1, 5 minute rounds** (`ETERNITY_MODE_TIMED`).
  - When the 5 minutes are up, the score is entered into the highscore table and the table is shown for 12 s in the middle of the screen, in the in-game menu font and colour. The game goes on meanwhile.
  - A score that enters the table is marked NEW HIGHSCORE and the player's biker says a victory phrase (`SFX_BIKER_VP`).
  - The next round starts at once with score 0. Shield and hull are restored to at least the start values; weapons, ammo and power-ups are kept.
  - The wave still rises with the kills (one wave per 8 kills) and is not reset between rounds.
  - No bikers are spawned in this mode (pool entries marked `Biker`), and the pool has no bosses.
- **Mode 2, levels** (`ETERNITY_MODE_LEVELS`). The level is the wave of the spawner; it unlocks tougher enemy types and raises the enemy limits.
  - Fight: for 5 minutes enemies are spawned as usual, bikers included.
  - Time up: no new enemies. The message "TIME UP - DESTROY THE REMAINING n ENEMIES" appears, and the HUD counts the enemies left. An enemy that stays far away from the player for 60 s is still removed, so a stuck enemy cannot block the level.
  - Biker: when no enemy is left, a biker is spawned near the player ("A BIKER IS COMING - DEFEAT HIM"). The biker gets tougher each level: the next biker type of the pool (Beard, L.A. Jay, ExCop, Foetoid, HK5, Cerbero, then Cerbero again) with 1 + 0.5 × (level − 1) times its shield. A biker far away for 60 s is removed and spawned near the player again.
  - Defeating the biker gives a bonus of 1000 × level, and the next level starts with a new 5-minute fight.
  - The score of the game is entered into the table when the game is left: "Quit to Main Menu", "Quit to desktop" or closing the window (`EternityGameLeft`).
- **Not recorded.** A timed round that is not finished does not enter the table.
- **Highscores file.** `configs\eternity_scores.txt`: one line per entry, `<mode> <score> <wave or level reached> <map> <pilot name>`, up to 10 entries per sub-mode and map. Each table is kept separately when the file is rewritten.

### Enemies

- **Preload.** `PreLoadEnemies` registers the models of the Eternity pool (`EternityPreLoadEnemies`) instead of reading a `.NME`. `LoadEnemies` creates nothing.
- **Shared code.** The per-type model registration and the per-instance setup were factored out of the `.NME` loops, so the file loader and the spawner use the same code: `PreLoadEnemyTypeModel`, `CreateEnemyOfType` (enemies.c).
- **Chances.** The "enemies" page of the Eternity screen lists all 17 pool types with their first wave and a number slider each: the chance of the type, 0 (never) to 10. Left / right change the highlighted value; "default chances" restores the defaults of the pool.
  - A type is picked with probability chance / sum of the chances of the types unlocked so far (in rounds mode without the bikers). If all of them are 0, the default chances are used.
  - The end-of-level biker of the levels mode does not depend on the chances.
  - Leaving the page saves the chances in the config (`EternityWeight_<name>`, e.g. `EternityWeight_hunter`); `EternitySetupGame` loads them for every game.
  - Rows read `name  w<first wave>`; `*` marks the bikers.
  - Left of the list, a picture shows the enemy of the highlighted row (`DrawEternityEnemyPic`, title.c). The pictures are 256x128 PNGs in `data/textures/eternity/<name>.png` and are loaded into the placeholder texture of the level pictures.
  - The pictures were rendered in the game: `-EternityShowcase` (debug builds) starts Eternity, freezes the camera, and shows the 17 pool types one after another in front of it, lit and turned by 35°. Each frame from a hidden-desktop capture run was cropped to 2:1, scaled to 256x128, and darkened a little, because the VDU glass brightens them.
  - Menu engine: the page has 17 sliders, so `MAXSLIDERSPERMENU` was raised from 8 to 24. Moving the cursor from one auto-select slider to another now activates the new slider at once; before, the first left / right press after the move was lost (in every slider menu).
- **Pool** (`EternityPool`, with the first wave each type appears in; default chances: Hunter and SnubBot 4; AirMoble, LazerBot, Swarm and Supressor 3; Shade, Legz and Mekton 2; all others 1):

  | wave | types |
  |------|-------|
  | 1 | Hunter, SnubBot, AirMoble, LazerBot |
  | 2 | Swarm, Shade |
  | 3 | Supressor, Legz |
  | 4 | MineLayer, Mekton, bikers Beard and LA Jay |
  | 5 | bikers ExCop and Foetoid |
  | 6 | GuardBot, biker HK5 |
  | 7 | biker Cerbero |

### Power pods

- **More pods.** In Eternity the level holds `ETERNITY_POWER_PODS` (5) power pods plus the pods the player carries; before, it held 2 + number of players (`ProcessPickups`, pickups.c).
  - The pods regenerate at the pickup points of the level. Levels with few points, such as accworld, cannot hold 5 that way. Every 5 s, `AddMissingPowerPods` puts a missing pod at a random node, out of sight if possible.
- **Respawn pod.** After a respawn, `EternityPlayerRespawned` (called from `ShipMode2`, ships.c) drops a power pod 3 ship radii in front of the player, or closer if a wall is in the way. The pod lasts 30 s. It is skipped when the player is already at full power.

### Node network

Multiplayer levels have no `.NOD`, so `EternityStartLevel` generates one after the level is loaded (`NodeGenerate`, node.c).

- **Candidate points**, each checked with `PointInsideSkin` and merged when closer than 2 ship radii:
  - start positions and pickup positions;
  - group centres;
  - portal centroids, pushed 3 ship radii into the group along the portal normal, so the points on both sides of an opening see each other;
  - a coarse grid inside every group (about 12 points per group, at least 8 ship radii apart), as waypoints around corners.
- **Links.**
  - Each node links to its nearest nodes in the same or a connected group when a sphere of half a ship radius fits through (`AI_ClearLOSNonZeroNonObject`), up to 8 links.
  - A node without any link falls back to a plain line of sight.
  - Then separate pieces are joined, shortest pair first (Kruskal), by a plain line of sight.
- **Distances.** The all-pairs table (`NodeArray`) is computed with Floyd-Warshall instead of the recursive `SetNetworkDistance`.
- **Result on storm.** 499 nodes and about 2200 links, built in about 0.3 s. One area behind an opening that no line of sight passes (Dribble01, 35 nodes) and a one-node alcove stay separate pieces. The log lists them.

### Spawner

`ProcessEternity` is called every frame from `MainRoutines` and works every 0.5 s. An *area* is a level group.

- **Grace time.** Nothing spawns for 3 s after the level starts or the player respawns.
- **Approached areas.** These are the player's group and the groups connected to it.
- **Spawning.** Each approached area below its enemy limit, whose cool-down has run out, gets an enemy at a node in that area. The node must be:
  - at least 16 ship radii from the player;
  - out of the player's line of sight;
  - not within 3 ship radii of another enemy.

  At most 2 enemies spawn per step. When an area reaches its limit, it gets a cool-down.
- **Open levels.** Levels with at most 3 groups (one big room such as accworld, probeworld or pyramid) often have no node out of sight, and their rooms can be smaller than the 16-radius minimum. If no node passes the normal rules there, the spawner picks a node in sight, at least 6 ship radii away and at least 60 % of the distance to the farthest usable node. The per-area limit on these levels is at least half the alive limit.
- **Limits by wave.**
  - Alive at once: 4 + 2 × wave, at most 32.
  - Per area: 1 + (wave + 1) / 2, at most 5.
  - Area cool-down: 20 s − 1.5 s × wave, at least 6 s.
- **Quiet removal.** An enemy that has been for 15 s in an area that is not the player's group, a connected group or a visible group is removed with `EternityQuietKill` set. `KillUsedEnemy` then skips the kill count and pickup drops.
- **Waves.**
  - The wave is 1 + kills / 8 (timed mode) or the level (levels mode).
  - Messages: "ETERNITY WAVE n" and "ETERNITY LEVEL n".
- **Respawn.** `InitShipStartPos` uses `EternityRespawnPos`: the start position farthest from the enemies, with some randomness.
- **Pickups.**
  - Pickups use the multiplayer rules, so collected weapons and ammo regenerate.
  - Ammo dropped by killed enemies expires after 10–20 s instead of staying forever.

### Start menu

- **Discs.** The start device has exactly six disc models, and their labels are painted textures selected by polyanim frames in the disc models.
  - Disc 3 shows ETERNITY (new frames 16/17 in `disc3.mx`; art in `m-ptext3.png`, right column rows 9–10).
  - Disc 4 shows SETUP BIKER (new frames 8/9 in `disc4.mx`; art copied into the unused magenta block of `m-tpaged.png`).
  - Load Game moved to the single-player submenu: disc 4 is LOAD GAME (existing frame 0), disc 5 is BACK (existing frame 3).
  - The data changes are in the forsaken-data checkout (`data/`).
- **Initial labels.** The labels shown before any menu change are now taken from `MENU_NEW_Start` (`SetTextures`) instead of hard-coded frames.

## Testing

All tests run on a hidden desktop (`tools/hiddenrun`), with OpenAL writing to a WAV file instead of the speakers. Nothing appears on the user's desktop.

- **hiddenrun.** `hiddenrun -t <s> -i <s> -o <prefix> -- projectx.exe -Window -log -Debug ...`. `-i` (new) captures the window every *i* seconds.
- **Scripted keys.** `-TestKeys "<ms>:<key>,..."` (debug builds, `testkeys.c`) pushes key presses into the game's own SDL event queue. Example: `-TestKeys "12000:down,1500:down,3000:return,5000:return"` selects Eternity in the start menu and starts it.
  - `<ms>:<key>*<n>` repeats a step. A key stays down for about 60 ms and is also added to the polled keyboard state (`testkeys_held`, controls.c), so "press any key" prompts (respawn, game over) see it.
- **Test drive.** `-EternityTour` (debug builds, `eternity_test.c`) starts Eternity with god mode on. It moves the player to a new area every 8 s and destroys the nearest visible enemy every 2 s through the normal damage path. Everything is logged with the prefix `EternityTour:`. `-EternityTourOnly` does the same without the quick start, for example after `-TestKeys`.
  - `-EternityTourDie <s>` turns god mode off and destroys the player every s seconds (game-over tests, with respawn keys from `-TestKeys "15000:space,2500:space*40"`).
  - `-EternityTimeScale <n>` divides the round and level times (and the 60 s removal time of the levels end phase) by n.
  - `-EternityWave <n>` starts at wave or level n.
- **Results (2026-12-10).**
  - Menu path: the start menu shows ETERNITY, the Eternity VDU screen appears, and the level starts.
  - A 2.5-minute tour reached wave 4. There were 83 spawns of 11 types, including bikers and Mekton, and 47 quiet removals. No errors.
  - A normal single-player level (vol2) still loads all 48 enemies from its `.NME`.
- **Results (2026-12-11).**
  - Timed mode (time scale 20): 3 rounds ended, scores were recorded, health was restored and round 4 started.
  - Survival (player destroyed every 6 s): the level rose, 5 lives were lost, and the game-over score was recorded and shown.
  - Menu: level and mode choice, the highscores page and the saved config keys work.
- **Results (2026-12-12).**
  - Levels mode (time scale 30): levels 1–3 went through fight, time up, clear and biker; bikers Beard, L.A. Jay and ExCop (shield 1024) were defeated, level 4 started.
  - Timed mode, player destroyed every 7 s on storm and subway: 6 deaths each, no game over, health restored every round, separate tables for both maps.
  - Timed mode from wave 7: 99 spawns, no biker. Levels mode from level 7: 15 of 98 spawns were bikers.
  - Quit to Main Menu in levels mode recorded the score in the subway table. The highscores page shows the table of the chosen map.
- **Results (2026-12-17).**
  - Enemy chances page (test keys): hunter set to 0, snubbot to 7, airmoble to 1; leaving the page saved them in the config. "default chances" restored the defaults.
  - A game with these chances: 41 spawns, no Hunter, 19 SnubBot.
  - All 38 multiplayer levels load and spawn enemies. nightship crashed in the water loader and was fixed; accworld, probeworld and pyramid spawned nothing until the open-level rule was added.
  - The monitor chosen with `-Monitor 3` was saved on quit and used at the next start.
  - Enemy pictures: moving through the chances list changes the picture to the highlighted enemy.
  - Power pods (tour, player destroyed every 12 s):
    - accworld had 2 pods before the missing-pod fallback and 6 after it (5, plus the respawn pod). storm and subway already have more than 5 pods from their level files.
    - Every respawn placed a pod, which is visible right in front of the ship.
