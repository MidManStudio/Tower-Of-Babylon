# Merging single play and multiplayer: the scope

**The decision this document asks you to confirm:** single play becomes **a one-player session**. The same server code, hosted in the same process, over the loopback transport (no sockets), with the player's screen as its only client. `GameSim` is retired, not extended. After the merge there is one set of rules, so every feature is written once, and the gameplay you will describe afterwards goes in one place.

This replaces the short "end state" paragraph in `parity.md`, which says the same thing in three lines. `parity.md` stays the log of what parity steps are done; this file is the plan for the last one.

## Why this way round (opinion)

Two ways to end up with one program of rules:

- **A. Grow `GameSim` to several players, rebuild the server on it** (what `sim.md` and `parity.md` sketched first). Every multiplayer thing (downed / audience, modes, protection, lag compensation, the Flecs creatures, per-client history, snapshots) would be re-written inside `GameSim`.
- **B. Make the server the one world, and move what only `GameSim` has into it** (floors, doors, the stair clock, the swarm, the cheats). Single play is a local session. **Recommended.**

B is less work and less risk: the server already has the multi-player parts, and what `GameSim` has that it lacks is mostly *pure rules that already live in their own modules* (`FloorRun`, `Swarm`, the weapons, the bag) which only have to be *called* from the server. B also means single play exercises the netcode (prediction, reconciliation, snapshots) all the time, so a netcode bug shows up when you play alone, not only with a friend. The price is that single play pays the server's costs (a snapshot per tick, a client mirror of the world); on one thread and one process those are small, and they can be optimised later by handing structs over in memory instead of encoding bytes.

## Where the two programs stand today (the facts, from the code)

"Shared" means one implementation called from both. "Two" means the same rule written twice.

| Area | Single play (`GameSim`) | A session (`NetServer`) | State |
|---|---|---|---|
| Walking, sprint, slide, dive, lean, sights, stamina | `PlayerController` | the same `PlayerController` through `NetSim_Step` | shared; two step wrappers |
| Bag and items | `Inventory`, `bag_rules`, `items.mdix` | the same, one per client | shared |
| Weapons in hand, magazines, reload, wear | `Arsenal` | the same `Arsenal` inside `NetGear` | shared core, two wrappers |
| Flashlight | `torch_rules` | the same | shared |
| **Health** (regeneration, extra health, stim, medkit) | `NetVitals` in `GameSim.vit` (since WP3) | `NetVitals` (plus downed, audience, modes, protection, hurt counter) | **one** (WP3 done) |
| Shots | `Gunfire_Plan`, `projectiles`, enemy hit tests | `Gunfire_Plan` + `NetShot` seeds + lag compensation | planner shared; target finding and applying a hit are **two** |
| **Creatures** | `enemy_manager` + `spider` (file-scope state), the `Swarm` | `gvex_world` on Flecs (the ghoul only) | **two** |
| Pickups | `pickups.c` + `pickups_solo.c` (file scope) | `pickups.c` placed and owned by the server (`PICKUPS_SESSION`) | partly shared |
| **Floors**: stairs, the stair clock, portals, generator, elevator, doors that change the floor | `FloorGame` (adapter, an instance since WP1) around `FloorRun` (pure rules) and `GameSim`'s door sequence | **one floor per server**; no clock, no portals, no generator, no elevator | single play only |
| Props / obstacles | `obstacles` (file scope) | none | single play only |
| Cheats | `GameSim_Cheat*` + the solo panel (13 ops) | server cheat operations + the session panel (`NET_CHEAT_*`) | **two** sets |
| Death and coming back | fade, then the start of the floor after 2.6 s | modes: downed, audience, respawn after `respawn_secs` | **two** |
| Events (sounds, toasts, hit markers) | `SimEvent` queue read by the host | derived from the owner state, snapshot flags and the fx list | **two** feeders |
| Drawing the hands and the HUD | `Viewmodel` from the arsenal, `HudView` | `PlayHands` mirrors the server's gear into the same drawing; `HudView` filled from the screen's state | drawing shared; two drivers |
| Prediction, reconciliation, lag | none (same thread) | `NetClient` | session only |

The "file scope" entries are the real blocker: **one simulation per process** (`sim.md`). A server that hosts a world needs its creatures, shots, pickups, props and clock as *instances*, not globals.

## The target

```
GameWorld  (instance state, no globals; no raylib; no clock)
  floors (the window of three), players[N] (controller, bag, arsenal, torch, vitals),
  creatures (Flecs), swarm, shots, pickups, props, the stair clock (FloorRun),
  the mode (modes.mdix: TEAM, FREE FOR ALL, and a SOLO row), events out per player
NetServer  = GameWorld + commands in + snapshots out + lag compensation + modes
LocalSession = NetServer + NetClient + the loopback transport, in one process (single play)
Hosted / joined session = the same NetServer behind mid-net, the same NetClient
```

Everything the player sees and hears comes from the **client's mirror** of the world, in single play too, so there is one HUD path, one audio path and one set of cheats (server-gated).

## The work packages

Each package ends with the suite green and the game playable, so the work can stop after any of them. "You" is the floors / doors / stairs restructure you are doing yourself; "me" is everything else.

**WP0. A safety net before anything moves** (me, first). (a) The suite is green again: `net_play_headless` (the DIVE check) and 12 checks in the gvex test fail on the current upstream (they passed before your last sync; the ghoul placement, the medkit / flashlight timings and the pellet-through-wall checks look floor related). (b) A **standing differential test**: the same scripted command streams (walk, sprint, shoot, reload, pick up, use items, die) are played through `GameSim` and through a one-player `LocalSession`, and the observables compared (position, health, ammo, bag, events). `sim.md` records the one-off differential test that moved `SimTick` out of `main.c`; this one stays until `GameSim` is deleted, and is the proof that single play did not change. *Done when:* the suite is green, and the differential test runs the scripts through the old path and reports the differences that exist today (so we know the starting gap). **Done: see "WP0: the local session and the differential test" below.**

**WP1. Instances instead of file-scope state** (you for floors / stairs / the clock / doors; me for the rest if you want). `enemy_manager`, `projectiles`, `pickups`, `obstacles`, `FloorGame` become structs that a `GameWorld` owns; the functions take the pointer. *Done when:* a test can create two worlds in one process and run both without either seeing the other. **Floor half done: see "WP1: the floor side" at the end.**

**WP2. Several players in the rules** (me). The creatures, the swarm and the stair clock take the nearest / every player. `GameWorld_Step` takes `NetCmd[]`. The per-player state (bag, arsenal, torch, vitals) is already per client in `NetServer`: it moves into `GameWorld`.

**WP3. One health model** (me). `PlayerHealth` goes; `NetVitals` is the one. A new **SOLO** mode row in `modes.mdix` (one team, `downed` off, the run starts again after 2.6 s with the fade) makes single play's death a mode, not a special case. **Done: see "WP3" below.**

**WP4. One creature system** (me, after WP1). The ghoul is on Flecs; the Aracnid and the worm swarm with its Prime Specimen are ported to it, with the numbers in `monsters.mdix` (S4, S5 in `parity.md`). `enemy_manager`, `spider` and the file-scope enemy state are deleted.

**WP5. Floors on the server** (you, then me for the wire). `NetServer` runs a `FloorRun`: the clock, the portals, the generator, the elevator, the door sequence (`SEQ_OPENING` / `SEQ_FADING` become a server phase plus a client fade), the floor change for everyone, props seeded by the floor. The snapshot carries the phase, the generator's progress and the elevator's state; players start in `Floor_SpawnRoomFor`. This is the item your R5 notes already name as next.

**WP6. Shots, pickups and props in the world** (me). The server owns projectile entities (not only hitscan), pickups (one placement path: `pickups_solo` and `PICKUPS_SESSION` become one) and props; the snapshot carries them.

**WP7. The events path** (me). `SimEvent` becomes what the server posts per player and sends (a small reliable message; in a `LocalSession` it is handed over in memory). The sounds, toasts and markers that single play gets from events then come the same way in a session, replacing the places where the session derives them from state differences.

**WP8. The switch** (me). `main.c`'s single-play path is replaced by a `LocalSession` behind a switch; the old path stays until the differential test shows no difference and you have played it on the phone; then the cheats move to the server's operations (the solo panel's 13 ops become server ops; `cheats.md` has both lists), the solo HUD code merges into the session's, and **`GameSim`, `FloorGame` and the solo cheat code are deleted**. The 157 checks of `game_sim_headless.c` are **moved to test `GameWorld`, not dropped**.

**Order and dependencies:** WP0 first. WP1 and WP2 / WP3 can go side by side (different files). WP4 needs WP1; WP5 needs WP1 and WP2; WP6 needs WP1; WP7 can start after WP2; WP8 needs all. WP5 (yours) is on the critical path.

## How we avoid stepping on each other

- One owner per file per round. You own `floor_*`, `dungeon/*`, `floorgen/*`, `stair*`; I will not edit them. When a package needs a hook in one of your files I send it as a **new file plus a few-line hook**, as before, and say which lines.
- A tarball overwrites whole files, so each package says which of your files it touches and is based on your **current upstream** (a `git fetch` first, every time).
- A rule moves into a module both sides call **before** the paths are joined, never copied (`parity.md`'s rule, kept).

## Decisions (the first four confirmed by you; 5 and 6 stand unless you say otherwise)

1. **Direction B** above: the server is the world; `GameSim` is retired. *Confirmed.*
2. **SOLO mode:** a death restarts the match: the player is back on floor one. No downed state, no audience for now; more options when you decide them. *Confirmed, changed from "back at the start of the floor after 2.6 s".*
3. **Pause:** the single-play menu pauses by not stepping the local server; hosted sessions never pause. *Confirmed.*
4. **Cheats:** in a hosted session the host's setting decides (as `cheats.md` says now). The cheat panel of the merged game is the **single-play one** (`hud/solo_cheats.h`), because it has more features: the session panel is retired and its cheats become server operations the single-play panel sends (WP8). *Confirmed.*
5. **Saves:** the game has none today; nothing in the merge adds or removes one.
6. **The look is untouched** by the merge (the renderer does not touch the rules, `parity.md`): the new gun and arm models, the atmosphere work and the characters can go on beside it. The arm and gun models in `models.md` came earlier, at the owner's word (`weapons.md`, "vm_model.h and vm_model.c"): they only change how the hands are drawn, in single play and in a session.

## Risks and how each is held

| Risk | Hold |
|---|---|
| Single play feels different (latency, input) | The loopback has no delay; the client predicts as it does now; the differential test compares the result; the old path stays behind a switch until you have played the new one |
| Speed on the phone (a server and a client in one process, Flecs) | In-memory hand-over instead of byte encoding for the local transport; measure on the phone after WP6 and WP8 with the diagnostics |
| Breaking your restructure | The owner-per-file rule above; WP5 is yours |
| Losing a rule while moving it | Nothing is deleted before its checks are moved and green; the differential test is the proof |
| Android / WASM are single-threaded | The local session runs on the game's thread; mid-net's driver is not involved locally |

## When it is done

- Single play runs as a `LocalSession`; `GameSim_Step`, `FloorGame` and the solo cheat code are gone.
- No rule exists twice: the "two" rows of the table above are all "shared".
- The suite is green, the differential test showed no difference for every script before the old path was removed, and the phone check (walk, fight, items, floors, die and come back, cheats) is done by you.
- The gameplay you describe next goes into `GameWorld` and works the same alone, hosted and joined.

## WP0: the local session and the differential test (done)

**The two red checks were tests, not game rules.** Both were tied to what the floor generator happened to make, and the generator changed in your restructure.
- `net_play_headless.c`, "a press of DIVE": the old test sprinted for a second and pressed DIVE after it. On the new floor a wall stands 7 cm ahead at the end of that second, and a dive into a wall is no dive. The press now goes in the moment the sprint is at speed (50 ms steps), and a way that is blocked at once is given up for the next one. The player controller was right.
- `net_gvex_test.c`, twelve checks, one cause: on seed 4242 the plan now puts a ghoul 12 m from the second player's spawn spot. That is outside the 8-tile no-spawn ring round the room's middle (16 m) and inside the ghoul's 14 m sight, so it woke in almost every scenario and hurt the players. The test now takes the first seed from 4242 whose ghouls are all at least 24 m from the start (`PickSeed`, 4251 today) and says which it took; `FindSide` wants clear floor on both sides of a creature (the blows push it away from the player); the pistol knockback test stands 7 m back (a creature that has reached its attack distance holds there and closes again over any smaller push). **For the game, not the tests:** a ghoul can sit in sight of a spawn spot without breaking the no-spawn ring, because players spawn up to 4.5 m off the room's middle. Nothing to change unless you want a wider ring.
- The rule for tests on a generated floor: do not assume a layout; check what the scenario needs (a quiet start, room ahead, clear sides) or choose a floor that has it, and fail with a message that names it.

**`LocalSession`** (`src/net/local_session.h`, `.c`): a `NetServer`, a `NetClient` and the in-process `NetLoopback` between them, driven one server tick at a time (`LocalSession_NextTick`) with the player's commands coming from a function, as the screen's input does. No socket, no delay, no loss; the commands go through the real wire encoding for now (the in-memory hand-over is a later step, see Risks). It draws and plays nothing. This is the shape single play takes at WP8; today only the test uses it.

**The differential test** (`tests/sim_diff_headless.c`). Thirteen scripts of one `NetCmd` per tick (the wire's own rounding; `GameSim` is given the same rounded numbers): stand, walk, walk and turn, strafe, sprint, sprint and slide, sprint sideways and dive, sprint and jump, sprint until tired, fire and reload, use a medkit when hurt, put the gun away and back, stand beside a creature. Each runs through `GameSim` and through a one-player session from the same floor and the same start (the player, the arsenal and the bag are copied from one to the other at the first command), and 14 observables are compared tick by tick: x, y, z, stamina, the body's flags, speed, health, extra health, magazine, reserve rounds, medkits, sights, lean, the weapon in hand. Every command reached the server on time in every script (checked). Single play's creatures are put out for all but the last script, so where the generator puts them cannot change what the others say (the session of this build has none either).

What it found, today:

| Where they differ | Evidence | Closed by |
|---|---|---|
| ~~Medkit~~ | closed by WP3: both give 40 extra health; the test listed it, noticed it gone, and the entry was taken off | WP3 (done) |
| Creatures | "stand beside a creature": the player stands 1.4 m from single play's first cylinder enemy, which hits for 10 a blow (health 100 -> 70 in 5 s) and pushes the player some 4 m; the session of this build has no creature there (and its own, `gvex_world`, are another system again) | WP4 |
| The elevator door | 3 tiles (`CELL_DOOR`): single play shuts them when a floor begins (`GameSim_Begin`), a session leaves them open; every other tile of floor 1 is the same | WP5 |
| Events | single play posts 4 to 13 per script (floor, sounds, toasts); a session posts none (the screen derives them) | WP7 |

Everything else is the same in all the other scripts: walking, turning, strafing, sprint, slide, dive, jump, stamina, the sights and the lean, firing, reload, the weapon in hand. Movement and gun handling are already one rule in both programs; the merge is about everything around them. A lone player also starts where single play's player does.

How it guards: `KNOWN_GAPS` in the test lists each differing pair with its reason. A pair that differs and is not listed fails (the two programs moved apart), and a listed pair that no longer differs fails too (a gap closed: take it off). Broken one change at a time it noticed: the jump after the step instead of before (in the session), no slide (in single play), no lean for the session, no weapon equip and no reload in single play. The first run found two slips of the harness itself (the server counts a tick before it runs it) which are fixed and noted in the test.

Not covered yet, and the next scripts to add as the packages land: pickups and drops (WP6), doors and floors (WP5), death and coming back, the solo cheats, the flashlight and a stim shot, aiming down the sights while holding the fire pad (the session's client strips the bit without a screen), props (single play only, cleared for the session run).

## WP3: one health model, and the SOLO mode (done)

Single play's health is now the session's: `NetVitals` (`vitals.md`), kept in `GameSim.vit`, with the numbers of `vitals.mdix`. The controller has no health of its own any more; it keeps what its own rules read, `alive` (set by the host from the vitals) and `hitGrace` (the grace after a blow, and a dive's). `DamagePlayer` is now `PlayerBlow(player, from)`: the grace gate, the flash, the shake and the push, returning whether the blow landed; the host takes the damage off the vitals when it did. `HealPlayer` and `ResetPlayerHealth` are gone (`ResetPlayerHit` is left). The sim does for the player what the server does for one: a stim's health is given back as `stimHealRate` times what ran out in the step, a medkit gives extra health, the vitals tick every step, a fall or a blow goes through `Hurt`.

**The SOLO row** of `modes.mdix`: `teams = 1`, `downed = 0`, `respawn_secs = 2.6`, `protect_secs = 0`, and a new key `hosted = 0` (the lobby's MODE button steps only over modes with `hosted = 1`; the first mode must be hosted). The sim reads the row for the two things a mode decides: no downed state (at 0 health the player is out at once) and how long until the run starts again. Change the row and single play follows.

**What changes for the player in single play** (you will feel these on the phone; the numbers are `vitals.mdix`'s, so tune them there):
- **A medkit is extra health**, not health: 40 extra on top, taken first by blows, never regenerating; at the cap it is kept and says "EXTRA HEALTH IS FULL". The heal button greys at the cap of the extra health. The extra health shows as the bar above the stamina bar, as in a session.
- **Health regenerates** after a quiet spell (6 s without a hit, then 12 a second), as in a session. Single play had none.
- **A death restarts the match**: after the fade (the SOLO row's 2.6 s) the player is on **floor one** of the same tower, with an empty bag and the fists in hand, full health, and what was switched on for testing (the cheats) still on. Before, it was the start of the same floor with the bag kept. This is one function (`RestartRun` in `game_sim.c`): if you would rather keep the bag, it is a few lines.

**What is still different between the two** (so the next packages know): the grace after a blow and a dive's grace are the controller's and only single play's blows use them; a session's creature blows go straight to the vitals (a ghoul's own cooldown spaces them). One path for blows comes with the creatures (WP4).

Tests: `game_sim_headless.c` gained a section (extra health first, the grace on the sim's own blows, the regeneration with its delay, out at once and never downed, the respawn time read from the row, the restart on floor one with a new bag, the cheats kept, the screen told once); `health_headless.c` now tests the blow, the grace and the reset; `movement_headless.c` tests that the stim counts down and that what runs out times `stimHealRate` is the heal; `modes_headless.c` has the third built-in row, the `hosted` key and its refusals and the lobby's tap. Broken one change at a time, 14 of 14 were noticed (the medkit healing health, no regeneration, a downed state in SOLO, the row's respawn time ignored, the same floor again, no stim heal, no grace in the controller or in the sim's blows, the lobby stopping on SOLO, `hosted` ignored, the first mode unchecked). The differential test saw the medkit gap close and failed until its list was told, which is what it is for.

## WP4: the creatures (first slice done: the ghoul's numbers and its blows)

The ghoul's numbers are one table, `monsters.mdix` (`enemies.md`), read by single play's cylinder enemy and by the session's ghoul, and they are single play's real ones. The ghoul's rhythm is now single play's too (`cooldown_secs` is from one blow to the next, its windup the last part of it), and creature blows in a session go through `PlayerBlow`, so the 0.9 s grace and a dive's grace work there as they do alone.

The differential test now also runs with the session's creature world (`gvex_check.sh`). With the creatures made equal (all put out in the movement scripts, one beside the player in the creature script) **all twelve movement scripts match** with real creatures running, and the push from a blow is identical. What is left beside a ghoul: after a blow shoves the player out of reach, single play restarts the ghoul's windup, the session keeps its rhythm (and the two judge "in reach" a little differently on the way back in), so in five seconds the session lands five blows' damage to single play's three. **A choice for the owner**: forget on a shove (single play, more forgiving) or keep the rhythm (session, steadier). The grades and `attack_hold` were each neutralised and did not change it.

**The swarm is in the server's world** (protocol 19; `swarm.md`, "net_swarm.h and net_swarm.c"). The differential test has a fourteenth script, "stand by the swarm" (run with the creatures, `gvex_check.sh`): the swarm is put 5 m from the player on both sides, and for 240 ticks, through the waking, the crawl, every bite and the player falling, the swarm's box and health and everything about the player are the same in both programs. The one difference it found while being written: single play keeps the dots out of a dead player's body and the server did not; the server now does.

**The Aracnid is in the server's world** (protocol 20; `enemies.md`, "net_spiders.h and net_spiders.c"), so every creature of single play is now in a session. It was not rewritten on Flecs, as the package above said it would be: its state became an object (`SpiderPack`) that both programs own, which keeps one rule with nothing copied. Before and after that change single play's spiders are identical bit for bit (12 floors, 1200 ticks each, with bites and damage). The differential test has a fifteenth script, "stand by the spider": 240 ticks with no difference.

WP4 is done except the deletion of `enemy_manager` and the file-scope enemy state, which single play still uses: that goes with WP8.

## What is left (after the ghouls' stairs)

| Package | What is left | Size (opinion) |
|---|---|---|
| WP6 shots | **decided: instant for now** (the owner, 2026-12-30), and always the server's call; travelling bullets come back per weapon in the weapon rework. Left: single play takes the judged shot at the switch; its one leftover test crate (`obstacles.c`) goes | with WP8 |
| WP7 events | creature and other sounds, markers, toasts posted by the server (the stair clock's are done) | 1 |
| WP8 the switch | single play runs as a local session (the SOLO mode: no downed state); HUD merges; shots become the judged ones; `GameSim` and the old enemy code are deleted; their tests move. The cheat panel is merged already | 2 |

Done: WP0, WP1's floor side, WP3, WP4, WP5, and WP2 (every rule takes several players). In effort about two thirds.

**Creatures on stairs are done** (2027-01-01): both programs walk their ghouls with `enemies/enemy_walk.h`; the differential test has one follow a player two runs up a flight, with no difference. Two small ghoul rules single play still has alone, to move before the switch: the stagger after a blow, and the lower eye of a lying player.

**WP5 is done** (`floor_run.md`, "In a session"). The differential test climbs a floor in both programs, once by console and portal and once by generator and elevator: no difference.

## WP1: the floor side (done)

The floors were already instances (`FloorWindow`, `FloorMap`). The stair clock was not: `floor_game.c` kept 16 variables at file scope. It is now a `FloorGame` struct that its owner holds (`GameSim.floorGame`), with the console, the generator, the elevator, the portals and the collapse; every `FloorGame_` function takes it, and a zeroed one is a floor with no clock. The clock also stopped reaching into other modules' globals:

| It used to call | Now | What the host does |
|---|---|---|
| `Enemies_SpawnAt` | `FloorGameOut.monsters[]` | spawns them in **its** creature world, hunting, at the floor's tier |
| `Enemies_SetRage` | `FloorGame_Rage(f)` | hands it to its creatures after `NewFloor` and after each tick |
| `SimOut_Sound` / `SimOut_Toast` (a bound, process-wide queue) | the queue passed in `FloorGameIn.events` | `SimOut_*` is deleted: the clock was its only user |

**Single play did not change.** A trace of every step (player, clock, monsters, events) through the terminal, the generator, an elevator ride, a portal, a collapse death and two restarts, on four seeds and three floor sizes (8501 steps each), is identical byte for byte before and after. The trace was run once and is not kept. `floor_game_headless.c` runs two clocks on two floors turn about and compares each with its own run alone; `game_sim_headless.c` checks the spawning, the tier, the speed and that a restart does not replay the monster places. Broken one change at a time, 8 of 8 were noticed.

**What this does not give yet.** Two whole `GameSim`s still cannot share a process: `enemy_manager`, `spider`, `projectiles`, `pickups` and `obstacles` are file scope. Floor generation uses static scratch buffers: fine for many worlds on one thread, not for two threads.

**For WP2 and WP5.** `FloorGameIn` still carries one player, so "the stair clock takes every player" (WP2) changes `floor_game.c`, a floor-side file. WP5 is then: `NetServer` owns a `FloorGame` and a `FloorWindow`, spawns `monsters[]` through `gvex_world`, and the door sequence (`GameSim.seq`, `seqDoor`, `fadeOut`) moves out of `GameSim` into a module both call.
