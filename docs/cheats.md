# The cheat panel (for testing)

## Overview
A panel of cheats you can tap, so a tester can get to the thing under test without playing up to it. There is **one panel** for single play and for a session ("One panel", below).

**It is the server that decides.** A cheat is a request (`NET_MSG_CHEAT`, reliable) and the server does it only if it **allows cheats**; otherwise it counts the request and ignores it. The Welcome tells every client whether cheats are allowed, and the panel and its button are not shown when they are not. A game hosted from a phone allows them while the build has `TOWER_CHEATS` 1 (platform.h; it is 1 now, because the owner is testing; a release build passes `-DTOWER_CHEATS=0`); the dedicated server allows them only with `--cheats`. They are per player: god mode on one phone is not on for the other.

**In a session it is the server that does them**; in single play the game does them itself. The sections below about the session's old panel (`cheat_panel.h`) are history.

## The cheats (`net_cheat.h`)
| Cheat | What it does |
|---|---|
| GOD MODE (switch) | the creatures' blows do nothing to the player |
| INFINITE AMMO (switch) | a gun in hand never runs out: the magazine is kept full at every tick and the bag shown as full (the bag itself is not touched); read by `RunHands` (`net_shots.md`) |
| INFINITE STAMINA (switch) | the stamina is kept full and the player rested, before and after every step, on both ends |
| DOUBLE SPEED (switch) | the walking and sprinting speed times 2 (`PlayerController.speedMul`, applied in `PlayerStep`) |
| FULL HEAL | health and extra health to the top (refused for a downed player: use REVIVE) |
| +25 EXTRA HEALTH | up to the cap; refused when full |
| GET DOWNED | the health goes to 0 (the extra health goes first, so it is a big blow), to try the downed state, healing and the audience |
| REVIVE ME | up again from downed or from the audience, with a revive's health |
| GIVE PIPE / PISTOL / SHOTGUN / RIFLE | into the hand without a floor item (`NetGear_Grant`): a free slot, else it replaces the one in hand (two at most; nothing is dropped); a gun comes loaded, with a box of its rounds in the bag to reload from (every tap adds a box); one already held is made fresh. With INFINITE AMMO on, the magazine stays full, so there is nothing to reload |
| KILL ALL GHOULS | every creature on the floor dies (false when there are none) |
| GO TO A GHOUL | the player is put 2.2 m from the nearest ghoul, on a side with clear floor and sight, wherever they were |
| RESTOCK WEAPONS | the floor's weapons are put back as they were laid |

## How it works
- **Protocol 8:** `NET_MSG_CHEAT` (`NetCheat`: the op, an unused argument), `NetWelcome.cheats` (0 or 1), and `NetOwnerState.cheat` (the switches that are on, so the screen shows them and predicts under them). The decoder refuses an op outside 1 to 15, a cheats byte above 1 and cheat flags outside the four.
- **Server (`net_server.c`):** `NetServer.cheats` (set by `NetHostConfig.cheats`), `NetServerClient.cheat`, `NetServer_Cheat(s, slot, op)` and `OnCheat`. The player is stepped with `NetSim_StepWith(…, cheat flags)`; the creatures' blows skip a god-mode player.
- **Movement under cheats (`net_move_sim.c`):** `NetSim_StepWith(p, cmd, map, flags)`, which both ends call with the flags the server last said, so a cheat never makes the screen run ahead of the server (the client predicts and replays under them). With no flags it is `NetSim_Step`, byte for byte (tested).
- **Client:** `NetClient.cheats` and `.cheatFlags`, `NetClient_SendCheat`. `main.c` sends the op the panel returns and keeps fingers off the button and the open panel (`CheatPanel_Blocked`); `play_ui.c` draws the panel over everything.

### `net_cheat.h`
The list (`CheatOp`), `Cheat_IsSwitch`, `Cheat_Flag` and `Cheat_Label`. A compile-time check keeps the list and the wire's count together.

### `cheat_panel.h` and `cheat_panel.c`
The layout and the taps, with no drawing (so tests need no raylib; `cheat_panel_draw.c` draws): the button at (10, 44), the panel where the stats popup is (clear of every touch control, tested), two columns of buttons at least 120 x 24 (switches, health and revive on the left; weapons and the world on the right). `CheatPanel_Tap` takes the button, the X, a cheat's button and any gap of an open panel (a tap on the panel is never a tap on the game behind it), and gives the cheat tapped; with the panel shut only the button takes taps.

## One panel (2026-12-31)

Asked for by the owner: the same panel in single player and multiplayer. It is `solo_cheats.h`. In a session:

- The button sits under the header (10, 44) and there is a fourth page, **MORE**: extra health, restock weapons, go to a ghoul, get downed, revive. Single play has no downed state, so it has no such page.
- A tap is a request (`NetClient_SendCheatArg`); the server does it only when it allows cheats.
- **FLOOR** (GO) and **POWER ON** change the one floor, so they happen for **everyone**. GO: everyone is put on the floor picked, at the size picked, up and at full health, keeping what they carry.
- The **go-to** places (console, stair foot, portal, elevator, generator, spawn room, deck stair) move **only the player who tapped**. One who has gone up cannot be moved back.
- Protocol 22: the floor's size travels in every snapshot, so a screen builds the same floor.

**Old session panel:** `cheat_panel.c`, `cheat_panel.h`, `cheat_panel_draw.c` and `tests/cheat_panel_headless.c` are left empty, because an update tarball cannot delete files. Delete them when convenient.

### `floor_places.h` and `floor_places.c`
**What it does:** where each place of a floor is (`FloorPlace`), and the panel's next stacked or themed floor. `GameSim_Cheat*` and the server's `NetServer_CheatArg` both call it, so there is one answer.

## Single play (2026-12-08)
_Round R4 (2026-12-10) added to the FLOOR tab a LEVELS: n entry in the line about the picked floor (blue when the recipe asks for a stacked zone), a **NEXT STACKED** button that picks the next floor above the one picked (wrapping at 999) whose recipe asks for a stack (`GameSim_NextStackedFloor`; the build can still give none on a small floor, about 1 in 9 at size 45), and to the CHEATS tab GO TO DECK STAIR. The panel is 270 high, so the 13th button's row is 31 apart._
Asked for by the owner for testing: the panel in single play, and a way to go to a new floor of a size he picks (45 to the cap of 128) so each size can be felt on the phone. It is not the session's panel (`cheat_panel.h`, protocol 8): there is no server to ask, so a cheat is done to the game at once, and `src/net` is not touched.

**The CHEAT button** sits beside STATS at (92, 8), 78 by 32; it is red while a switch is on. It opens the panel where the stats popup is (they share the place: opening one shuts the other, and the inventory shuts both). It shows while `TOWER_CHEATS` is 1 (platform.h; a release build passes `-DTOWER_CHEATS=0` and the button never appears). The panel has two tabs.

**CHEATS** (13 buttons, two columns and one across): GOD MODE, INFINITE AMMO, INFINITE STAMINA, DOUBLE SPEED (switches: they show ON or OFF), FULL HEAL, KILL ALL GHOULS; GIVE PIPE, PISTOL, SHOTGUN, RIFLE; GO TO CONSOLE, GO TO UP DOOR; and, across the panel, GO TO DECK STAIR (round R4).

| Cheat | What it does (`game_sim.c`) |
|---|---|
| GOD MODE | the creatures' blows and the swarm's bites do nothing (`SIMCHEAT_GOD`); the floor collapse still kills, so it can be tested |
| INFINITE AMMO | the gun in hand's magazine is kept full before and after every attack and the bag is not spent (`SIMCHEAT_AMMO`) |
| INFINITE STAMINA | the stamina is kept full and the player rested before and after every step (`SIMCHEAT_STAMINA`) |
| DOUBLE SPEED | `PlayerController.speedMul` is 2 (`SIMCHEAT_FAST`) |
| FULL HEAL | the health to the top; does nothing for a dead player (death brings the player back by itself) |
| KILL ALL GHOULS | every creature of the floor and the swarm's health (`GameSim_CheatKillAll`: a damage call of the reach of the whole floor, repeated until nothing is left) |
| GIVE PIPE / PISTOL / SHOTGUN / RIFLE | into the hand, a gun loaded and with a box of its ammo in the bag; a weapon already held but away is taken in hand; with two held, the one in hand goes back to the bag; a pipe is made fresh |
| GO TO CONSOLE | stand at the floor's console (a floor of 128 can put it 300 m from the stairs); refused while a door is opening |
| GO TO UP DOOR | stand at the door that goes up, in reach of it (`Staircase_SpawnAbove` is deliberately just outside the reach, so the cheat stands half way to the door) |
| THEME (FLOOR page, round R6) | picks the next floor, from the one picked, whose recipe has the next theme: floral, fungal, mechanical, corporate, round again (`GameSim_NextThemedFloor`); GO goes there; the info line shows the theme of the floor picked |
| GO TO DECK STAIR | stand on the middle tile of the foot of the stacked zone's first stair (a mezzanine's too), facing up it (`GameSim_CheatToStair`); does nothing on a floor with no stacked zone. NEXT STACKED works at any floor size now (on 45 and 64 tiles the stack is a mezzanine) |

**FLOOR** is the way to a new floor: a **floor number** (steps of -10, -1, +1, +10 and presets 1, 3, 5, 10, 20; 1 to 999) and a **size** (steps of -8, -1, +1, +8 and presets 45, 64, 81, 100, 128; 45 to the cap of 128), a line saying what the choice is (`N x N tiles, M x M m`) and what the recipe says of that floor (BOSS FLOOR, or whether a safe zone is asked for and how many rooms), a **GO TO FLOOR** button and what is in play now. GO is `GameSim_JumpToFloor(floor, tiles)`: the floor window is built again from the same tower seed with that floor in play and floors of that size, the player stands at its start with full health (floor 1: a start room; any other floor: in front of its down door), its monsters, swarm, pickups and stair clock are made as on any arrival, the screen fades in and the lights are rebuilt (a `SIMEV_FLOOR` is queued). **What the player carries, and the switches that are on, stay.** The floor is the floor the tower makes for that number and size, so the same number and size on another phone with the same seed is the same floor (the test compares the hash with a direct build). Boss floors are the multiples of 10 (`boss_every`); safe zones come from floor 3, about one floor in five, so presets 3, 5, 10 and 20 cover the cases and the steppers find the rest.

### `solo_cheats.h` and `solo_cheats.c`
The layout and the taps with no drawing (`solo_cheats_draw.c` draws), like `cheat_panel.c`: `SoloCheat_Tap` returns whether the panel took the tap (a tap anywhere on the open panel is never a tap on the game behind it) and which op was tapped (`SoloCheatOp`; the steppers and presets only change what is picked, and GO is only on the FLOOR page), `SoloCheat_Blocked` the rectangles touch fingers must stay off (the button, and the panel while open), `SoloCheat_Floor` and `SoloCheat_Size` what is picked. The panel is the stats popup's rectangle, which `input_headless.c` already checks is clear of every touch control; the button is clear of STATS, INV, the stick zone and the round buttons (checked by the new test). `main.c`: `DoSoloCheat` maps an op to the sim, the tap is taken before the HUD's, and the recipe line is `GenerateRecipeFor` on the picked floor (an integer roll, cheap).

### `game_sim.h` and `game_sim.c` (the tools)
`SIMCHEAT_*` bits in `GameSim.cheat` (read inside `GameSim_Step`), `GameSim_JumpToFloor`, `GameSim_CheatToggle`, `_CheatHeal`, `_CheatKillAll`, `_CheatGiveWeapon`, `_CheatToConsole`, `_CheatToDoor`. Called between steps they take effect at once, like the inventory actions (`sim.md`).

### Tests and what was checked
`tests/solo_cheats_headless.c` (85 checks): the layout (inside the screen, clear of the STATS and INV buttons, the stick zone and every touch control; every button of both pages inside the panel, at least 36 by 24, none overlapping), the taps and the limits of the steppers, 25 jumps (floors 1, 2, 3, 10 and 37 at sizes 45, 64, 81, 100 and 128: the right size and floor everywhere, the hash of a direct build, alive on open ground at the start room or in front of the down door, the lights told, a boss floor exactly at 10, still alive two seconds later), what the player carries and the switches surviving a jump, twelve jumps in a row, and each cheat's effect with a control run without it (god mode against the swarm and against a ghoul, stamina, speed, ammo with an empty and a full bag, heal, kill all, each weapon and the two-weapon limit, the console, the door). **Broken on purpose, 44 breaks in copies of the tree, 39 caught.** The five that were not are not observable: clamping the size and the floor in `GameSim_JumpToFloor` (`FloorWindow_InitSized` clamps both itself, and the panel clamps what it picks: three layers), refilling the magazine before the attack as well as after (the first shot only), keeping only the stamina and not its delay (the controller clears the exhausted flag itself once the stamina is full), and refusing `WEAPON_HANDS` by hand (`Item_ForWeapon` gives no item for it). Found by the test: the first version of GO TO UP DOOR stood on the landing `Staircase_SpawnAbove` gives, 0.2 m outside the door's reach.

**Not verified:** on the phone (the button's place, the panel on the thumb, the frame time of building 128 floors in the middle of play: the jump generates 3 floors, about 20 ms at 128 on this machine's scale, so a visible hitch is possible on the A13), in the browser. Jumping while the inventory screen is open is not possible (a tap on the panel is not taken then). The cheats are not in a session's panel and nothing here is on the wire.

## Tests
`tests/cheat_panel_headless.c` (25 checks): the layout (inside the screen, under the header, clear of LEAVE and the bars, every cheat has a button inside the panel that overlaps no other), the taps, what fingers must stay off, the switches' bits. `tests/net_headless.c`: the new message, welcome and owner bytes and their refusals; the movement step (identical with no cheats; double speed covers about twice the distance in 12 ticks; infinite stamina keeps full after six seconds of sprinting; god and infinite ammo do not change movement). `tests/net_gvex_test.c` (161 checks): on a real loopback link, a server that does not allow cheats says so, counts two requests and does nothing; one that does says so; each switch toggles on and off for the player who asked and nobody else, and the screen shows it; double speed covers more distance and the screen keeps up (no hard snap); infinite stamina is full after eight seconds of sprinting on the server and the screen; god mode costs nothing beside a swinging ghoul for five seconds (off, it hurts again); full heal, extra health to the cap, getting downed (and not twice), a heal that does not bring the downed up, revive (also from the audience); each weapon given, the third replacing the one in hand with nothing dropped, a weapon already held made fresh; restock, going to a ghoul, killing them all (none on either screen), and each of those doing nothing when there is nothing to do.
**Mutation pass:** 34 deliberate breakages of the new code (requests honoured when off, the switches, god mode, the step on both ends, the flags and the welcome, each cheat's rule, the protocol checks, the movement step, the panel's taps, blocked rects and layout) were each caught except one: **the client replaying its history without the cheat flags** (`Reconcile`): it only differs when a small correction happens during a cheat that changes movement, which no test here can make happen on purpose.

## Not built
- A keyboard shortcut to open either panel (tap CHEAT). More cheats (spawn a ghoul, noclip, set the floor). The cheat flags are lost when a player leaves (they start again off).

**Found with the shooting slice (round 14):** `InitPlayerController` did not set `speedMul`, so a controller that was not zeroed first (the movement and sim tests start one on the stack) read garbage: `movement_headless.c` failed 24 to 49 checks, a different number on each build. It sets it to 0 now (the ordinary speed). The game was not affected (its controllers start zeroed), but a controller started again would have kept the double speed.

## The PLACES page (round R5)

A third tab on the single-play panel, six buttons: GO TO STAIR FOOT and GO TO PORTAL (each tap goes to the next staircase that is built, wrapping), GO TO ELEVATOR
(in front of its door), GO TO GENERATOR, POWER ON (the power at once: with the terminal done the elevator is ready) and GO TO SPAWN ROOM (north, east, south, west in turn).
The older GO TO DOOR goes to the first portal's top landing. Everything that is new in round R5 can be reached from here. `GameSim_CheatToBay/Portal/Elevator/Generator/Spawn`, `GameSim_CheatPowerOn`.
