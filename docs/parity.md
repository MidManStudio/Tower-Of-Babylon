# Multiplayer parity with single play, and the road to one game

The owner's goal: **single play and multiplayer end up as one game that uses the same logic** (keeping them apart is a cost every feature pays twice), but multiplayer has to reach parity with single play first, and only then does the real gameplay and the art pass start. This is the plan for that, in the order recommended, with what is done and what each step needs. It is a plan, not a promise: the owner reorders it.

## The shape of the end state

Single play is a **one-player session**: the same server code, hosted in the same process, with the player's screen as its only client (no sockets: the loopback transport exists). Then there is one rules module, `GameSim` made to take several players, and "single play" is `players = 1`. Today they are two programs of rules:

- `GameSim` (single play): one player, with the monsters, projectiles, pickups, props and the stair clock kept at file scope in their own modules (one simulation per process: `sim.md`, "For multiplayer").
- the netcode (`NetServer` + `NetSim_Step` + `NetGear` + `NetVitals` + `gvex_world`): the movement, creatures on Flecs, shots, vitals and items, written for several players.

**Every parity step should therefore move a rule into a module both can call**, not re-write it for the server. The two that already are: `items.mdix` (`item_types.c`) and `QuickUse_Fill` (`quick_use.c`); the others to do are the inventory itself, the stair/floor rules, the creatures' numbers (`monsters.mdix`) and the weapons' feel. When the last rule is shared, `GameSim` and `NetServer` are the same thing.

## Where multiplayer is today

Done in a session: walking with prediction (the shared `PlayerController`), the floor from the seed, the ghoul on Flecs with lag compensation, fists / melee / guns / shotgun pellets / reload / ammo boxes / weapon pickup and drop (touch buttons too), health with extra health, downed / revive / audience, hit feedback (hit marker, health bars, tracers, flash, knockback), the cheat panel, items as `.mdix`, **game modes** (TEAM and FREE FOR ALL, teams, players hurting each other, respawn: `modes.md`).

## The order (what is left, and why this order)

1. **The session bag** (next; the weapon wheel and the heal button's controls are already in, `quick_use.md`: the command carries `useItem`, the server just does not act on it yet). The same `Inventory` single play uses, on the server: 12 slots, stacks as `items.mdix` says (ammo 99, medkit 5, stim 5, battery 6), "carry whatever until the bag is full", server-checked pick-up / use / drop. The floor spawns medkits, stim shots, batteries and the flashlight too (today only weapons and ammo). Ammo moves **into** the bag (today a separate count per kind, outside the slots). `NET_BTN_MED` / `NET_BTN_STIM` and the counts in the owner state, so the quick-use buttons (`quick_use.md`) work in a session; the inventory screen in a session. A medkit gives extra health there (the vitals rule). The stim's stamina effect goes in the owner state so prediction matches. *Why first:* it is what makes every item matter, and the buttons you asked for need it.
2. **The flashlight and batteries in a session.** The light and its charge as server state (a player in the dark, a flat torch), other players' lights seen on their figures. Needs 1.
3. **Floors: stairs, the console, the stair clock, the next floor, doors.** A server that changes floors (today: one floor per server), all players moved together, doors that open for everyone, the stair clock as a server rule, the props seeded by the floor. The biggest rewrite of the globals (the stair modules and the props are process-global).
4. **The creatures.** The Aracnid (webs, light blinds) and the worm swarm with its Prime Specimen (S4), then the real numbers in `monsters.mdix` (S5: the ghoul's attack numbers are placeholders). Spawn pacing, creature sounds, drops. *Why after 3:* creatures belong to floors and their pacing.
5. **Feel parity.** Aim-down-sights spread on the wire (a button bit), lean, sounds for what other players and creatures do (positional), a sound for being hit, a flash or health bar on a hurt player's figure, the single-play HUD pieces still missing in a session (stats popup, damage vignette), a settings screen, spawn spreading and a few seconds' protection after a respawn.
6. **Match flow for the modes.** A score, a limit, a winner, a way to end and restart a round, a team choice in the lobby, the mode in the list of games.
7. **The merge.** `GameSim` takes several players and the server is built on it; single play becomes a one-player hosted session. Done last because by then every rule is already in a shared module and the merge is mostly deleting.

## Not on the list on purpose (parallel, no conflict with the above)

**The look.** The renderer, shaders and lighting (`src/lighting`, the dungeon renderer) do not touch the rules, so the atmosphere work can go on beside any step above without a merge fight. Opinion: the horror here will come from **darkness, light and sound** much more than from the polygon count: the flashlight's cone and flicker, how little can be seen, fog and distance, the creatures heard before they are seen, silence and the sudden sound. Low poly with good light and sound is a known recipe; so the study is worth doing on the lighting and the audio first, and the models can stay simple until the gvexes arrive.

## Housekeeping to keep in view

- `tests/android_script_check.sh` fails two checks on plain upstream (the `midnet-link.log` check and the `--help` midnet-stage check): from the `build_android.sh` / `android.yml` edits; waiting for the owner to say whether that is intended.
- Nothing of the HUD drawing (tags, MODE button, quick-use buttons) is under a headless test: it is raylib; every one of those slices is "compile-checked and tested at the logic, unseen on a phone". The first thing to do after applying any of them is to look.
