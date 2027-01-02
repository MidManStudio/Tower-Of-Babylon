# Enemies module

Cylinder enemies and procedural spiders for Tower of Babylon, plus the hook that lets projectiles hurt them.

## Overview

Two kinds of enemy share one entry point, `enemy_manager.h`, which the simulation (`src/sim/game_sim.c`) calls.

A third kind, the worm swarm, is not a body with one health bar and lives apart from this module: see `swarm.md`. `GameSim` offers every shot to the monsters first and then to the swarm's health box.

Cylinder enemies are tall procedural cylinders. For each floor the manager picks spawn tiles on a lattice, shuffles them from the floor seed so the enemies spread over the whole floor, and varies height, radius, colour and health from a hash of the seed. They stay idle until they see the player, chase while they have line of sight and for three seconds after losing it, and stop at attack range. Line of sight uses the same grid ray caster as the dungeon generator. Movement is split by axis so an enemy slides along a wall instead of sticking to it or passing through it.

Spiders are eight-legged crawlers that walk on floors, walls and the ceiling, built from a locomotion memo: anchor on the surface, front legs touch a new surface before the anchor switches, alternating leg groups, three-ray terrain search, body orientation from the plane of the feet, and two-bone leg IK. They find their way through the maze with a path field computed from the player's tile. They stalk along the ceiling while the player is far, and when the player is within 9 m they commit to coming down a wall to the floor.

Spawn counts: cylinder enemies `6 + 2 * floor` up to 24, spiders `1 + floor / 4` up to 4. Neither kind spawns within 16 tiles (18 for spiders) of either arrival point.

## Modules

### `enemy_types.h`

`Enemy` and `EnemyState`. The fields are `id`, `position` (centre of the base), `radius`, `height`, `tint`, `health`, `state`, `aggroRange`, `attackRange`, `moveSpeed`, `alertTimer` and `active`.

### `enemy_plan.h` (round 9)
**What it does:** the rules a cylinder enemy (a ghoul, `G.V.E.X.-X0-01`) shares between the solo game (`enemy_manager.c`) and the server's world of creatures (`src/gvex/gvex_world.c`, `gvex_session.md`): `EnemyPlan_Spawns(map, tier, out, max)` (where they spawn: `6 + 2 * tier` of them on a lattice of every third tile of the floor's own size, shuffled from the floor's seed, never within 16 tiles of an arrival point (`Floor_Shell`), and the hash that gives each its looks and its mobility grade), `EnemyLook(hash, ...)` (height, radius and colour), `EnemyWalk_Blocked` (the cylinder's footprint against the walls), `EnemyWalk_LineOfSightEyes(map, from, to)` and `EnemyWalk_LineOfSight(map, from, to)` (see "Sight and cover"), and the small hash.
**Levels (round R4):** a ghoul climbs the connector stairs of a stacked zone (2026-12-12): it walks with `EnemyWalk_BlockedAt` (walls of its level, deck edges, stair steps it cannot climb), follows the deck and stair ground (`Floor_DeckGround`), does not step off a drop higher than 0.6 m (`EnemyWalk_Ledge`), and when its target is on another level walks to the stair that leads there (`EnemyWalk_LevelWaypoint`: near end, then over the stair to the far end). It attacks only a player on its own level (feet below its head, head above its feet), so one under a deck goes for the stair instead of swinging at nothing. `EnemyWalk_LineOfSight` reads the whole column (`Floor_Spans`) so a deck stops a sight line and a hole lets it through; hearing is by plan distance, so noise on a deck brings ghouls up. Spawns and the spiders' and swarm's route fields still use `Floor_GroundBlocked` (a wall or a tile under a connector stair): **the swarm does not climb** and the spiders crawl as they always did. The session's ghouls climb as single play's do (2027-01-01, `enemy_walk.h`). Melee, spider bites and the swarm compare heights, so a creature under a deck cannot hit a player on it.
**Safe zones (round R3):** a tile with `CELL_SAFE` or `CELL_NOSPAWN` (`Floor_NoSpawn`: a safe zone, its two gates and the 3 tiles outside each gate) is never a candidate, so no creature spawns in or at the door of a safe zone; `spider_ai.c` and `swarm.c` keep off the same tiles when they place themselves. `floorgen_sockets_headless.c` checks the planner on every tile of 2,400 floors.
**The melee rule (round 10):** `EnemyMelee_Reaches(eye, fx, fz, reach, arcDeg, pos, radius, height)`: the eye is within the creature's height (0.3 m of slack above and below), its surface is within `reach` (measured from the surface, not the centre), and it is inside the half-angle `arcDeg` of the facing, unless it is within half a metre of the surface. It was inside `EnemiesMeleeHit`; it is taken out so the server judges a punch in a session the same way (`gvex_session.md`, S3a). Tests in `enemies_headless.c`: ahead, the reach edge, behind, close behind, to the side, the arc edge, above and below, no reach.
**Decisions:** header-only and `static inline`, because every test and program lists its sources and these need nothing but the floor; moved out of `enemy_manager.c` unchanged (the enemy, game-sim, sim, spider and swarm tests pass without a change), so there is one copy of the rules and a session cannot drift from the solo game. Rebased on the floors of any size (round R1a): the candidate list holds 2,048 and the walk reads `map->w` and `map->h`.

### `enemy_walk.h`
**What it does:** one tick of how a ghoul walks, called by single play (`enemy_manager.c`) and by the session's world (`gvex/gvex_world.c`): `EnemyWalk_FollowGround` (the floor, a flight's step or a deck under it; falls at 9 m/s when that drops away), `EnemyWalk_Heading` (straight at the target, or the next corner of a corner flight, or the stacked zone's stair), `EnemyWalk_Advance` (one axis at a time; walls, stair blocks and railings stop it, it does not walk off a ledge), `EnemyWalk_Shove` (a knockback: the same walls and stairs, but a ledge does not stop it) and `EnemyWalk_SameLevel` (a blow needs the two bodies to overlap in height).
**Decisions:** header-only, but apart from `enemy_plan.h` because it needs `staircase.c` and `stair_collision.c` in the build; the functions were moved out of `enemy_manager.c` unchanged. **In a session too (2027-01-01):** a ghoul hit by a blow or a shot stands still for single play's moment (`GvexWorld_Stagger`), and a lying or diving player is seen at their lower eye (`GvexWorld_SetEyes`), so low cover hides them.

### `monsters.mdix`: one set of numbers for the ghoul and the Aracnid

`assets/config/monsters.mdix` holds the ghoul's numbers in `ghoul:` and the Aracnid's in `aracnid:` (below), read by single play and by a session, so a change there changes both. `monsters_config.c` has the built-in numbers (the same ones), `monsters_load.c` checks the file (each key needed, ranges, grades that do not get slower; a refused file changes nothing), the game and the server register it, and `node tools/mdix_bake.mjs` bakes it (the baker takes both tables). The ghoul's started as single play's numbers, which were the real ones; the session's were placeholders.

| Number | Now | Read by |
|---|---|---|
| `alert_secs`, `sight_range`, `attack_range` | 3 s, 14 m, 1.8 m | both |
| `windup_secs`, `cooldown_secs`, `damage` | 0.35 s, 1.1 s from one blow to the next, 10 | both |
| `chase_speed`, `chase_speed_step` | 3.6 m/s, +0.3 per tier | both |
| `grade_slow`, `grade_medium`, `grade_runner` | 0.75, 1, 1.25 times the chase speed | the session (single play has no grades) |
| `hit_slack`, `attack_hold` | 1.15, 1.35 times the reach | the session |

| `aracnid:` | Now |
|---|---|
| `damage`, `windup_secs`, `cooldown_secs`, `reach` | 15, 0.45 s, 1.2 s from one bite to the next, 0.60 m past touching |
| `chase_speed` | 4.4 m/s |
| `health`, `health_per_tier` | 90, plus 30 per floor |

**Creature blows and the grace.** A session's player now takes a creature's blow through `PlayerBlow`, as in single play: nothing lands during the 0.9 s after the last blow or during a dive's grace. A downed player has neither, and players shooting each other do not use it (every shot counts).

**What still differs** (`merge_scope.md`, WP4): after a blow shoves the player out of reach, single play restarts the ghoul's timer (its next try comes early and the grace swallows it), while the session's ghoul keeps its rhythm, so it lands more blows in the same seconds. Which one the merged game keeps is a choice for the owner.

Tests: `monsters_headless.c` (the loader and the built-in numbers), `enemies_headless.c` and `gvex_test.c` (each system follows a changed damage, windup and interval), `gvex_check.sh` (the differential test with the session's creatures).

### `enemy_manager.h` and `enemy_manager.c`

The enemy system. `InitEnemiesSystem`, `SpawnEnemiesForFloor(floorMap, tier)`, `UpdateEnemiesSystem(dt, playerPos, floorMap)`, `DrawEnemiesSystem`, `UnloadEnemiesSystem`, `CheckAndHandleEnemyDamage(pos, radius, damage)` and `CountActiveEnemies`. Each call also drives the spider system, so `main.c` never touches spiders directly. A damage check tests cylinders first and then spiders. The pool holds `MAX_FLOOR_ENEMIES` cylinders in static storage.

### Sight and cover (round R2)
`EnemyWalk_LineOfSightEyes(map, fromEye, toEye)` takes two points in the world, each at the height of an eye, and walks the line tile by tile in the plan view. A wall tile stops it unless the line is **higher than the top of the wall all the way across that tile**: the lowest height the line has inside the tile is compared with `Floor_WallTopY`, so a full wall (6 m) always stops it, a cover wall stops it only when the line is lower than 0.45 m (low) or 0.85 m (mid) somewhere in the tile, and a line that climbs through the face of a low wall and clears the top further on is stopped. Both eyes are `ENEMY_EYE_STAND` (0.63 m) above the feet when the creature stands, the same as a standing player's, so what sees over a wall is seen over it too, and sight is symmetric. `EnemyWalk_LineOfSight(map, from, to)` takes feet and puts both eyes at `ENEMY_EYE_STAND` (the server's world, `gvex_world.c`, uses it, and does not know whether a player lies: a lying player is seen as a standing one there). `Enemies_SetPlayerEye(metres)` (once a frame, the sim calls it with the camera's height above the feet: about 0.63 standing, 0.37 to 0.40 diving or lying) tells the solo game's enemies how high the player's eye is; `Enemies_PlayerEye()` reads it back. What follows: a low wall hides a lying player only when the player is close behind it (a creature's eye at 0.63 m looks down to 0.40 at the player, so 3 tiles back the line is still over a low wall), a mid wall hides a standing player, a full wall anyone. Cover does **not** hide anyone from what hears (`Enemies_SetPlayerNoise`) or scans (the Clanckers). The nav of the monsters and the swarm still treat a cover wall as solid, so they walk round it. A ceiling spider that decides to come down seeks the nearest **full** wall (`NearestWallDir`): sent to a cover wall it stayed on the ceiling (with that bug 17 of 24 hunts in `spider_headless.c` reached the player; 24 of 24 without it). Spiders themselves crawl over cover: the raycast and sphere push-out read wall tops.

### Stairs, `Enemies_SpawnAt`, `Enemies_At`, `Enemies_SetRage`
The cylinder enemies now stand on whatever is under them: each frame they follow `Staircase_GroundHeight` (a step up of a quarter metre is nothing, and if the ground drops away they fall at 9 m/s), are blocked by the flight's steps and railings with the player's 0.3 m clearance, and ask `Stair_ChaseWaypoint` where to head when the player or they are on the flight (`dungeon.md`, `stair_collision.c`). `Enemies_SpawnAt(pos, tier, alerted)` adds one enemy at a place the game chooses (the stair clock's console calls monsters with it; -1 when every slot is used; a killed enemy's slot is reused). `Enemies_At(slot)` is a read-only look at a slot. `Enemies_SetRage(m)` makes every monster walk m times faster; a new floor puts it back to 1.

### `enemies.h` and `enemies.c`

Retired. Two competing implementations existed and the build could not link, so everything was merged into `enemy_manager.c`. `enemies.h` is kept as a one-line compatibility include. `enemies.c` is a placeholder because an archive cannot delete a file. Both can be deleted with mray (option 4, then 3).

### `spider_math.h`

Small vector helpers local to the spider code. The notable one is `V3Transport`, which carries a direction across a surface switch by the rotation that turns the old normal into the new one. This is parallel transport: the direction of travel does not flip when the spider goes from a wall onto a ceiling.

### `spider.h`

`Spider` and `SpiderLeg`, the locomotion API (`Spider_Init`, `Spider_Step`, `Spider_BodySpheres`) and the enemy-system API (`Spiders_*`). Locomotion takes a wished direction and speed and knows nothing about the player, which is what lets the tests drive it directly.

### `spider.c`

Locomotion, in the order the memo gives:

1. Steering projects the wish onto the current surface and turns at a capped rate.
2. The anchor advances along the surface and is re-attached by firing a ray back along the normal. If a move would leave the surface, it slides along the two in-plane axes separately, so the edge of a wall acts as a boundary.
3. Corner detection. Concave: a forward ray meets a surface that is turned away by more than 60 degrees and faces the spider head-on. Convex: a short step ahead the surface is gone, so a ray fired backward from under the edge finds the surface that wraps around it. The spider slows to stop 0.73 m from a wall (head reach plus a 0.28 m gap) and 0.18 m from an edge.
4. Front legs first. When a switch starts, the two front legs reach for the new surface without waiting for the gait. The landing spot is the ideal landing projected onto the new surface and pushed 0.5 m further along it, snapped to real geometry, fixed for the whole swing, and lifted higher than a normal step. The anchor switches only when both front feet have landed. If they have not after 1.4 s the switch is forced and counted as a failsafe.
5. Gait. Legs alternate in two groups (L1 R2 L3 R4 against R1 L2 R3 L4) with a small phase shift toward the rear. Frequency is `1.4 + 1.15 * speed / 2.2` Hz up to 4.6 Hz. A foot steps when a cycle ends and it is 0.10 m off its ideal spot, when it reaches 98% of leg length, or when standing still and 0.75 m off. A leg lifts only when its left-right partner and its front and back neighbours are all planted. The landing target leads the ideal spot by the distance the body covers during the swing plus half the stance. Swings use smoothstep with a sine lift along a blend of takeoff normal, landing normal and body up.
6. Terrain search for each landing: a ray from the leg root to a slightly extended target (a wall in the way gives footing), then straight down from above the target, then horizontally from beneath the target back toward the body (the underside of an edge). If none hit, the foot folds under the root and the leg retries every frame.
7. Body. Up is 35% weighted support normal plus 65% normal of the plane through the feet, found with Newell's method over the ring of foot tips. Support normals from surfaces close to the anchor's surface weigh more. A swinging leg counts at its takeoff point until it lands. Position blends anchor and foot centroid 35:65 and is followed with a critically damped spring. A landing adds a small downward impulse. Three spheres on head, thorax and abdomen are pushed out of the terrain.
8. Two-bone IK from hip to ankle, with the knee up and outward, and a short tarsus from ankle to foot tip.

Not implemented from the memo: shifting the centre of mass toward support legs, tilting with inertia, the underdamped landing bounce, Verlet chains for tufts and palps, and feet that ride on a moving box. None apply yet, since nothing in the tower moves.

### `spider_ai.c`

The spiders' AI. All of a floor's state is in a `SpiderPack` (no other file-scope state but a scratch queue): single play keeps one behind the `Spiders_` functions, a session's server keeps its own, so the rules are one. It keeps a path-distance field from each prey's tile (a breadth-first search, refreshed when the prey changes tile or every 0.5 s). Each spider hunts the prey the fewest steps away among those near enough to notice, the standing before the downed, and stays with it until another is 2 steps nearer. It bites one prey at a time, and turning to another starts the wind-up again. Then it chooses a wish each frame:

- Floor: head for the centre of the neighbouring tile closest to the player by path.
- Ceiling: the same, unless the player is close or the ceiling ends ahead, in which case head for the nearest wall so a concave corner takes it down.
- Wall: climb while the player is far, descend when the player is close, and drift along the wall toward the path.

"Close" is 9 m horizontally and is latched: once a spider commits to coming down it stays committed until it is on the floor and the player is more than 15 m away. Spiders beyond 34 path steps stay still. Within 2.4 m of the player a spider stops.

### `spider_draw.c`

Head, thorax and abdomen spheres, two red eyes and three cylinders per leg. Sphere and cylinder detail is low on purpose. All joint positions are computed during the update, so drawing does no maths beyond issuing calls.

### Chase speed and hearing

Cylinder enemies chase at `ENEMY_CHASE_SPEED_BASE` (3.6 m/s) plus 0.3 per tier (mod 4), so up to 4.5, the speed of a walking player; spiders at `SPIDER_CHASE_SPEED` (4.4). Before, they were 2.2 to 2.8 (spiders 2.8), slower than a walk. `Enemies_SetPlayerNoise(metres)` sets how far the player can be heard (see `player.md`, "The cost of running"): a cylinder enemy within that distance is alerted without line of sight, and spiders hunt out to `HUNT_BASE_TILES` (12) of path distance plus one tile per metre of noise (`Spiders_SetNoise`). With no call the cylinder noise is 0 (sight only, as before) and the spider noise is 22 m, which keeps the old 34-tile hunt for tests. `enemies_headless.c` checks that a quiet player behind a wall is not noticed (no enemy moves) and a loud one is (most set off).

### Attacks on the player

`EnemiesAttackPlayer(dt, playerPos, playerHeight, &damage, &from)` in `enemy_manager.c` advances every attack timer and reports at most one blow landing that frame, with its damage and where it came from (the player controller turns that into knockback). A cylinder is "in reach" when its state is `ENEMY_STATE_ATTACK` (within `attackRange`, 1.8 m) and the player's body overlaps its height, so a player on the stairs above it is safe. In reach it counts down `ENEMY_WINDUP_SECS` (0.35 s), strikes for `CYLINDER_DAMAGE` (10), then strikes again every `ENEMY_COOLDOWN_SECS` (1.1 s). Leaving reach resets the wind-up, and a fresh enemy starts in wind-up.

`Spiders_AttackPlayer` in `spider_ai.c` does the same for spiders (`SpiderPack_Attack` with one prey). A spider is touching when any of its three body spheres is within `reach` of the player's body, treated as a vertical capsule of radius 0.35 m; the numbers are `monsters.mdix`'s `aracnid:` table. `EnemiesAttackPlayer` calls it, so `main.c` makes one call. The player has a 0.9 s grace period after any hit, so a crowd of enemies cannot stack blows within it.

### Spider bite range and attack animation

The spider used to stop 2.4 m from the player (`ATTACK_DIST`) while its bite reached about 0.8 m, so it stood and never hit. It now closes to 1.35 m, and the bite reaches `SPIDER_REACH` (0.60 m) past the touching distance, so any spider that arrives is in range. The headless hunt test now keeps the player still for 8 more seconds after the spider arrives and requires a bite in at least 80% of runs (24 of 24).

The attack has three visible parts, all drawn in `spider_draw.c` and none of it touching the locomotion code:

1. **Rear** (the 0.45 s wind-up, `SPIDER_WINDUP_SECS`): the head and front of the body lift and lean back, the front pair of legs rise, the eyes grow and turn amber.
2. **Lunge** (`SPIDER_LUNGE_SECS`, 0.25 s): at the bite the whole body and the front legs throw forward about half a metre.
3. **Hurt** (`SPIDER_HURT_SECS`, 0.18 s after a player shot lands): the body and legs flash near white and shudder, and the spider's speed drops to a fifth, so a hit staggers it.

### Cylinder enemy animation and hit feedback

Before a blow a cylinder crouches (10% shorter), swells (22% wider) and turns warm orange for the last 0.35 s; at the blow it lunges half a metre toward the player and stretches 6% taller for 0.25 s. When a shot lands it flashes near white for 0.15 s and stops moving for that time. Its wire outline is drawn 2% larger than the body, so it no longer fights the surface for depth. `EnemyHitsLanded()` and `EnemyKillsLanded()` are running totals of shots that did damage (a probe with zero damage is not counted); `main.c` watches them to show the hit marker. `DrawEnemiesSystem(viewer)` and `Spiders_Draw(viewer)` skip anything farther than 40 m.

### Melee hits

`EnemiesMeleeHit(floorMap, eye, fx, fz, reach, arcDeg, damage, knockback)` is the player's melee blow (see `docs/weapons.md`). It hits every cylinder enemy within `reach` of its edge, inside `arcDeg` either side of the aim direction (anything within 0.5 m is hit whatever the angle), and level with the eye (the eye must be within its height plus 0.3 m, so a player on the stairs does not hit the floor below). Struck cylinders flash and stagger for 0.24 s and are pushed back `knockback` metres along the line from the player, one axis at a time so they slide along walls. `Spiders_MeleeHit` does the same for spiders but in 3D, since a spider can be on a wall or the ceiling: any of its three body spheres within reach counts, and a struck spider staggers for 0.35 s. Hits and kills go into the same `EnemyHitsLanded` and `EnemyKillsLanded` totals as shots, so the hit marker works for melee too.

### `net_spiders.h` and `net_spiders.c`

The Aracnids in a session (protocol 20). The server owns a `NetSpiders`: a `SpiderPack` spawned as single play spawns the floor's, every player in the game as prey (with the noise each makes; the audience is not there), bites through the same gates as a ghoul's blow. A shot sees each spider as its three body spheres under one id (`NetShoot_Judge` counts a body of several shapes once per pellet), a blow uses the melee rule, both **where the attacker's screen had the body** (64 ticks kept). KILL ALL kills them.

The snapshot carries 18 bytes per living spider: slot, hurt, health, rear, lunge, speed, the body's centre (cm), its up and facing. **Legs are not sent.** Each screen keeps its own copies (`NetSpidersView`) and moves their legs under the told body with `Spider_Follow` (the same gait and joints as `Spider_Step`, no steering), so feet differ between phones. A copy more than 1.5 m from the told place is made again there. Tracers end on the drawn spheres (`PlayFx_SetSpheres`). A screen has no spider sounds of its own yet, as before.

### `projectiles.h` and `projectiles.c`

The existing projectile system with one addition, `ResolveProjectileHits(hit, radius, damage)`. It offers every live projectile to a callback and removes the ones that hit, so the projectile module never includes the enemy module. `GameSim` passes `HitAnything` (`CheckAndHandleEnemyDamage`, then the swarm).

### `enemies_headless.c` and `spider_headless.c`

Tests that need no window. `enemies_headless.c` now also covers the attacks: the wind-up, the cooldown, reach, a player on another level, and spider bites. Each sits inside its own macro so mray's build, which compiles every `.c` file, does not see a second `main()`. They stub the few raylib draw calls they link against. Build lines are in each file header.

## CI and Workflows

None.

## Fixes and Problems

### The state the enemy code arrived in

- Nine lines of `main.c` held pasted text of the form `[span_N](start_span)`, from another tool's citation format. They caused the "expected expression" errors and, through them, the "undeclared identifier player" cascade. They were removed.
- `main.c` called `DrawFloorMap` with one argument, but the renderer takes the viewer position and a height offset.
- `enemies.c` and `enemy_manager.c` both defined the same functions and both owned a static pool. The headers declared a third and fourth set of names. The `Enemy` struct lacked fields both files used (`id`, `colorTint`, `speed`, `aiState`) and the `AI_STATE_*` constants did not exist. These were merged into one module that matches the names `main.c` calls.
- `CheckAndHandleEnemyDamage` was never called, so enemies could not be killed. The projectile hook fixes that.
- Enemies walked straight at the player through walls, and spawned on a fixed lattice that could land on the arrival point. Movement now respects walls and spawns keep clear of both arrival points.

### Problems met while building the spider

- The anchor can run ahead of the body. A limiter slowed the anchor when the lag was large, but it also stopped the gait phase, so the legs that needed to close the gap never stepped. The limiter now has a floor and a looser threshold.
- Placing the new anchor from the body after a convex switch put it off the surface, because the body hovers 0.5 m out from the face it is leaving. The projection of the old anchor onto the new plane is on the surface, and the contact point found by the ray is the fallback.
- A wish that was mostly "down" with a little sideways drift walked the anchor off the end of a wall. The move failed every frame and the spider froze. A failed move now slides along the surface axes.
- Any wall within the look-ahead counted as a corner, so oblique walls started accidental climbs. A wall now has to be turned away by more than 60 degrees and face the spider head-on.
- A spider near the 9 m threshold climbed and descended over and over. The decision now latches.

### Verified so far

All on the build machine (x86, not a phone), with no rendering.

- Cylinder enemies, 48 floors: counts follow the formula, nothing spawns near either arrival point or inside a wall, spawning is deterministic, 5 of 6 enemies with a clear line closed the distance, none ended inside a wall, hits reduce and then remove an enemy.
- Spider, scripted: floor to wall to ceiling to wall to floor in four switches with no failsafes, and 6 switches around a pillar with no failsafes. Body spheres never penetrated geometry in either run. Planted feet were on a surface in all but 19 of 2477 foot-frames around the pillar (worst 0.6 m).
- Spider, hunting on generated floors: 24 of 24 runs reached a player 18 to 28 path steps away, in 25.7 s on average, using the ceiling in all 24 and a wall in all 24. Body spheres stayed clear of geometry in all 37037 frames.
- Cost: four spiders cost 0.015 ms per frame on the build machine.
- Every source compiles with `-Wall -Wextra` against the raylib headers inside the project, and no symbol is defined twice.

Not verified: how the spider looks and moves on screen, speed on the phone, and the WASM build.

### Known limits

- Attacks are contact only: no ranged attack, and a monster beside the flight can bite a player on it through a railing (it cannot walk through one). The cylinder wind-up is a crouch and swell, not a proper limb animation (the cylinders have no limbs yet).
- A monster walks to the player by line of sight, and up the flight by the route; across the rest of the floor it does not path-find, so it still gets stuck behind a wall that is not on the way.
- Cylinder enemies chase by line of sight and a three second memory, not by path, so they can lose the player around a corner. Spiders use the path field.
- Spiders do not avoid each other and can overlap.
- A spider on the ceiling cannot cross into a stair alcove, since there is no ceiling there. It comes down a wall first.
- The first feet-off-surface count above comes from front-foot probes around pillar corners, where the landing spot can fall outside the face.

### Drawing between steps
`Enemies_BeginTick` (before each simulation step: remembers each monster's and spider's position) and `Enemies_SetRenderAlpha` (before drawing: how far between the last two steps) let the picture blend monsters between 30 Hz steps (`sim.md`). A new monster starts with nothing to blend from. Spiders: the body and the hips blend, the planted feet do not.

**Floors of any size (round R1a).** The spiders' nav field and the monster spawn candidate lists are sized for 128 by 128 floors (`MAX_CANDIDATES` 1,024 for spiders, 2,048 for `enemy_manager`) and use the floor's own size and shell (the arrival and safe-distance points). A nav field over a whole 128 by 128 floor takes about 0.27 ms on x86, when the player changes tile or at most every 0.5 s. The counts of monsters are not scaled with the area yet.
