# Items on a session's floor: weapons you can pick up, swap and drop

## Overview
Slice **S3b** of `gvex_session.md`. The floor of a session has weapons lying on it; a player picks one up, swaps weapons and drops one, and everybody can see what is on the floor and what the player holds. The server owns all of it: **a press is a request, and the server checks it against the floor as it is.**

- **What lies on the floor:** the weapons only, one of each that single play would have handed out by that floor: the pipe and the pistol, the shotgun from floor 2, the rifle from floor 3 (a session's players arrive with their hands and nothing carried over from earlier floors). Placed with the single-play rules (`PickupPool_SpawnForFloor`, the same way every time for the same floor). Ammo, medkits, stims, the flashlight and batteries come with the inventory slice.
- **What it looks like:** a pistol or a rifle is drawn as in single play (`Pickups_DrawGun`: the ring, the beam and the turning gun model, `weapons.md`); the other things are coloured boxes.
- **USE** takes the nearest weapon within 1.8 m. A free slot (a player holds at most two) takes it and it is in hand; with both full, the weapon in hand (or, with the hands in hand, the first held) goes on the floor in front of the player in its place. A gun comes with the rounds that come with it, in its magazine. A weapon already held is left where it is.
- **SWAP** goes round the hands and the held weapons. **DROP** puts the weapon in hand on the floor in front of the player (the rounds in its magazine stay with it, on the floor, and picking it up gives them back; wear is not carried over). The hands cannot be dropped; a full floor (24 items) refuses a drop.
- **A pipe works fully:** the server's hands (`RunHands`) now run whatever weapon is in hand, so a pipe hits with its own damage, reach and arc, wears with each swing that lands and **breaks** after its durability (30): it is gone, not dropped.
- **Guns fire** (slice S3c, `net_shots.md`): the server judges the shot and spends a round of the magazine; reload draws on the player's bag, which ammo boxes on the floor fill (walk over them). The floor of a session holds two boxes of the rounds of each gun it has.
- Downed players and the audience cannot do any of it (their buttons are taken out of their command, `docs/vitals.md`).

## Files
`src/weapons/pickups.c` and `pickups.h` (the pool: now an instance), `src/weapons/pickups_solo.c` (single play's one pool behind the old names, and the drawing), `src/net/net_gear.h` and `.c` (the rules), and the parts in `net_server.c`, `net_client.c`, `net_proto.c`, `net_play.c`, `play_hands.c`, `play_ui.c`, `hud.c`, `main.c`, `input*.c`.

### `pickups.h` and `pickups.c`: a pool of one's own
`PickupPool` (the array and its random state, and `flashlightSecs`) and `PickupPool_*` functions with the pool first (`Clear`, `SpawnForFloor(pool, map, floor, owned, weaponsOnly)`, `Count`, `Get`, `Update`, `Drop`, `NearestAmmo`, `Nearest`, `NearestWeapon`, `CollectAmmoNear`, `Take`). Single play's one pool and the old `Pickups_*` names moved to `pickups_solo.c` as thin wrappers, so nothing that used them changed. They are apart because `pickups.c` must link in the server with no drawing and no flashlight (`pickups_solo.c` has the raylib drawing and `Flashlight_Config`). Two pools share nothing: a session's server has its own. `weaponsOnly` (above) ignores `owned`.

### `net_gear.h` and `net_gear.c`
`NetGear_Pickup`, `NetGear_Drop`, `NetGear_Wire` (the owner state's bytes: the weapons held in id order, the one in hand, the magazine, the condition), `NetGear_ItemsNear` (the nearest items within a range, nearest first, as the snapshot lists them) and `NetGear_Blows` (melee wear and breaking). Pure rules over an `Arsenal` and a `PickupPool`.

## The wire (protocol 7)
`NetOwnerState` has five more bytes: `w0`, `w1` (the weapons held, `WeaponId`, 0 for none), `cur` (in hand), `mag` (the gun's rounds, 255 at most), `cond` (the melee weapon's condition, 255 new). The snapshot lists the **items within 40 m of the player, nearest first, at most 8** (`NetItem`: slot, kind, count, position in millimetres; 11 bytes each). `NET_BTN_DROP` is a new button. The decoder refuses a weapon id or an item kind that does not exist, and more than 8 items. (A full snapshot with 3 players, 32 creatures and 8 items is under 900 bytes of the 1200.)

## The server
A `PickupPool` per server, made with the floor. Each tick, after the player's step and before the hands: `RunGear` handles USE, SWAP, DROP from the command's buttons (one-off presses are in one command only, so one press is one request); `RunHands` skips the fire button for a gun in hand, and wears a melee weapon for a swing that lands. Each snapshot carries the player's gear and the nearest items.

## The client
`NetClient.gear` and `NetClient_Items` / `NetClient_ItemInReach` (the newest snapshot's items; the prompt). `PlayHands_Sync` makes the local arsenal hold what the server says (a weapon that changed in hand is brought up; the condition becomes wear; a gun's rounds), so the viewmodel draws the right weapon. `play_ui.c` draws each item as a small bobbing bar in the colour of what it is, the weapon readout (`HudWeapon_Draw`: a gun's rounds, a melee weapon's condition bar), and "USE: PICK UP <name>" when one is in reach. `main.c` makes the touch USE button exist when a weapon is in reach **or a downed teammate is** (a gap in the previous slice: the heal could only be done from a keyboard until now), and SWAP when two weapons are held. Keyboard: E uses, Q swaps, **G drops**.

## Tests
`tests/net_gear_headless.c` (33 checks): the rules on their own. `tests/net_gvex_test.c` (128 checks): on a real loopback link, the floor has weapons and nothing else; the screens list the items nearest first and only those within 40 m; USE with nothing in reach does nothing; USE takes the nearest into the hand and the item is gone on both screens; the second goes in the second slot; the third swaps in and the one in hand lies on the floor; SWAP goes round and back; DROP; two players pressing USE at the same item at once: one has it; a downed player picks nothing up; a pipe hits with its own damage and wears; a pistol in hand does not fire. `tests/weapons_headless.c`: two pools share nothing, a pool spawned as single play spawns is the same floor as the global one, weaponsOnly floors 1 to 4. `tests/play_hands_headless.c`: the sync. `tests/net_headless.c`: the new bytes and refusals.
**Mutation pass:** 39 deliberate breakages (the rules, the wire, the server's requests and snapshot, the client, the sync, the protocol checks, the floor's weapons); each was caught after tests were added, except **four that are equivalent**: the already-held guard of `NetGear_Pickup` and the zero-hits guard of `NetGear_Blows` (the `Arsenal` refuses both itself), `PlayHands_Sync`'s check before bringing a weapon up (`Arsenal_Equip` refuses the weapon already in hand), and the item-count guard in the decoder (the exact-length check refuses it too).

## Not built (next small slices)
- **Shooting (S3c) is built** (`net_shots.md`). **Medkits (the extra health), stims, the flashlight and batteries:** the inventory slice (items as requests the server checks); `NetVitals_GiveExtra` is ready for medkits.
- **A touch DROP button** (keyboard G only for now; swapping on pick-up drops the old weapon, so a touch player can still change weapons). Other players' held weapons are not drawn on their bodies. No sound for picking up.
- One of each weapon on a floor is a first guess: four players compete for four weapons at most.

## Fixes and Problems
- The first floor of weapons used single play's list, which gives one weapon a floor from floor 2: a session starting on floor 3 had a rifle and nothing else. Now one of each up to that floor.
- The touch USE button did not exist in sessions, so the heal of the previous slice could only be done from a keyboard. Fixed here (it exists when a weapon is in reach or a downed teammate is).
