# Multiplayer parity with single play, and the road to one game

The owner's goal: **single play and multiplayer end up as one game that uses the same logic** (keeping them apart is a cost every feature pays twice), but multiplayer has to reach parity with single play first, and only then does the real gameplay and the art pass start. This is the plan for that, in the order recommended, with what is done and what each step needs. It is a plan, not a promise: the owner reorders it.

## The shape of the end state

Single play is a **one-player session**: the same server code, hosted in the same process, with the player's screen as its only client (no sockets: the loopback transport exists). Then there is one rules module, `GameSim` made to take several players, and "single play" is `players = 1`. Today they are two programs of rules:

- `GameSim` (single play): one player, with the monsters, projectiles, pickups, props and the stair clock kept at file scope in their own modules (one simulation per process: `sim.md`, "For multiplayer").
- the netcode (`NetServer` + `NetSim_Step` + `NetGear` + `NetVitals` + `gvex_world`): the movement, creatures on Flecs, shots, vitals and items, written for several players.

**Every parity step should therefore move a rule into a module both can call**, not re-write it for the server. The two that already are: `items.mdix` (`item_types.c`) and `QuickUse_Fill` (`quick_use.c`); the others to do are the inventory itself, the stair/floor rules, the creatures' numbers (`monsters.mdix`) and the weapons' feel. When the last rule is shared, `GameSim` and `NetServer` are the same thing.

## Where multiplayer is today

Done in a session: walking with prediction (the shared `PlayerController`), the floor from the seed, the ghoul on Flecs with lag compensation, fists / melee / guns / shotgun pellets / reload / ammo boxes / weapon pickup and drop (touch buttons too), health with extra health, downed / revive / audience, hit feedback (hit marker, health bars, tracers, flash, knockback), the cheat panel, items as `.mdix`, **game modes** (TEAM and FREE FOR ALL, teams, players hurting each other, respawn: `modes.md`), **the flashlight and batteries** (`flashlight.md`, "The flashlight in a session": one torch per player on the server, the LIGHT button, the drain, batteries from the bag, your beam and the lamp on the others), **the session bag** (`inventory.md`: the same 12-slot bag as single play, ammo in it, medkits / stim shots / batteries / a flashlight on the floor, USE / use / drop checked by the server, extra health from a medkit, the stim shot with its prediction, the heal button and the inventory screen on the phone).

## The order (what is left, and why this order)

1. **The session bag: done** (`inventory.md`, "The bag in a session"). Left from it: a medkit will take time to administer (instant now), the arsenal's two weapon slots become bag items when the two games are merged.
2. **The flashlight and batteries in a session: done** (`flashlight.md`). Left from it: another player's torch lighting the world (the beam shader takes one light), and the light being predicted on your own screen (it waits for the server's answer).
3. **Floors: stairs, the console, the stair clock, the next floor, doors.** A server that changes floors (today: one floor per server), all players moved together, doors that open for everyone, the stair clock as a server rule, the props seeded by the floor. The biggest rewrite of the globals (the stair modules and the props are process-global).
4. **The creatures.** The Aracnid (webs, light blinds) and the worm swarm with its Prime Specimen (S4), then the real numbers in `monsters.mdix` (S5: the ghoul's are in since the merge's WP4: single play's, read by both). Spawn pacing, creature sounds, drops. *Why after 3:* creatures belong to floors and their pacing.
5. **Feel parity.** **Aim-down-sights and lean: done** (`aim_lean.md`; other players do not see them), sounds for what *creatures* do (positional; **other players' steps, slides, jumps, swings and shots, and your own hurt / heartbeat / death / pickup / item sounds are done**: `audio.md`), a flash or health bar on a hurt player's figure (done, `play_fx.c`), the single-play HUD pieces (the damage vignette was already in a session; **the stats popup is now too**, `hud.md`), and a settings screen, which is still missing. **Spawn spreading and protection after a respawn are done** (`spawn.md`), and so are **the sound of another player being hurt** and **the pump of another player's shotgun** (`audio.md`).
6. **Match flow for the modes.** A score, a limit, a winner, a way to end and restart a round, a team choice in the lobby, the mode in the list of games.
7. **The merge.** Single play becomes a one-player hosted session (the plan, the work packages, the order and the decisions to confirm are in **`merge_scope.md`**; it recommends making the server the one world and retiring `GameSim`, instead of growing `GameSim` to several players). Done last because by then every rule is already in a shared module and the merge is mostly deleting.

## Not on the list on purpose (parallel, no conflict with the above)

**The look.** The renderer, shaders and lighting (`src/lighting`, the dungeon renderer) do not touch the rules, so the atmosphere work can go on beside any step above without a merge fight. Opinion: the horror here will come from **darkness, light and sound** much more than from the polygon count: the flashlight's cone and flicker, how little can be seen, fog and distance, the creatures heard before they are seen, silence and the sudden sound. Low poly with good light and sound is a known recipe; so the study is worth doing on the lighting and the audio first, and the models can stay simple until the gvexes arrive.

## Housekeeping to keep in view

- `tests/android_script_check.sh` passes again (`build/android/link.log` keeps every failed attempt; the stage list names gindema).
- Nothing of the HUD drawing (tags, MODE button, quick-use buttons) is under a headless test: it is raylib; every one of those slices is "compile-checked and tested at the logic, unseen on a phone". The first thing to do after applying any of them is to look.

## Round R5: what moved toward one path

The stairs are instance code (they take the `FloorMap`), so a client, a server and the single player share them, and `play_ui.c` draws the four flights with no
code of its own. `FloorRun` (pure rules, no raylib) now holds the portals, the generator and the elevator, so a server can host the same rules; `floor_elevator.h`
is header only and works on any `FloorMap`. What is still two paths: `FloorGame` (the single player's adapter, with process-global state) is the only caller of
`FloorRun`; `NetServer` does not run the clock, the portals, the generator or the elevator, and does not replicate them; its creature world (`gvex_world.c`) still
walks with `EnemyWalk_Blocked` (the stairs closed) and measures by plan distance (a ghoul under a deck can reach a player on it). Next: give `NetServer` a `FloorRun` and
send its phase, the generator's progress and the elevator's state in the snapshot; start players in `Floor_SpawnRoomFor(map, team, teams)` (today room 0).

## Round R5 follow-up: broken railings

Which railing bars are broken (`Stair_RailBroken`) comes only from `FloorMap.seed`, `floorNumber` and the corner, by integer arithmetic, so a client and the server that hold the same floor agree with nothing sent. The server's creature code does not look at railings. The elevator's arrival rule (`FloorRun_ArriveByElevator`, the door held open while anyone is inside) is part of `FloorRun`, so it moves to the server with the rest of it (step 3 above).
