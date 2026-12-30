// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/sim.md, section "game_sim.h and game_sim.c"
// ============================================================================
#ifndef GAME_SIM_H
#define GAME_SIM_H

#include <stdbool.h>
#include <stdint.h>

#include "raylib.h"
#include "../dungeon/dungeon_types.h"
#include "../dungeon/floor_window.h"
#include "../floor/floor_game.h"
#include "../dungeon/staircase.h"
#include "../player/player_controller.h"
#include "../net/net_vitals.h"
#include "../inventory/inventory.h"
#include "../weapons/weapons.h"
#include "../flashlight/flashlight.h"
#include "../swarm/swarm.h"
#include "../input/input_latch.h"
#include "sim_events.h"

// The rules of the game with no window: one player on the tower, with what that player carries, the monsters and the swarm of the
// floor, the shots, the pickups, the stair clock. It was SimTick and its state in main.c; main.c now owns one of these and calls
// GameSim_Step 30 times a second (docs/sim.md). It draws nothing, plays nothing and reads no clock: commands go in (SimCmd, plus
// where the player is looking, which the host sets on the player before the step), events come out (SimEvent).
//
// The monsters, shots, pickups and props still keep their state at file scope in their own modules, so there is ONE simulation
// per process until those become part of this struct (docs/sim.md, "Not verified" and "For multiplayer"). The floors and the
// stair clock are members (floorGame, window): merge WP1's floor half.

#define SIM_STEP_SECS (1.0f / 30.0f)
#define SIM_MAX_STEPS_PER_FRAME 5

#define DOOR_OPEN_SECS 0.7f          // a door slides open this long, then the screen fades out...
                                     // ...this long (DOOR_FADE_SECS, floor/floor_game.h), then the floor changes
#define DEATH_FADE_SECS 1.2f         // after dying the screen fades out over this long...
#define DEATH_TOTAL_SECS 2.6f        // ...and the player comes back after this long: the respawn_secs of the SOLO row of modes.mdix (this is its value when the file has no such row)

typedef enum { SEQ_NONE = 0, SEQ_OPENING, SEQ_FADING } DoorSeq;

// The cheats of single play, for testing (docs/cheats.md, "Single play"; the panel is hud/solo_cheats.h). The switches are bits of GameSim.cheat and are read inside GameSim_Step.
#define SIMCHEAT_GOD     1u      // the creatures' blows and the swarm's bites do nothing to the player
#define SIMCHEAT_AMMO    2u      // the gun in hand is never empty: the magazine is kept full and the bag is not spent
#define SIMCHEAT_STAMINA 4u      // the stamina is kept full and the player rested, before and after every step
#define SIMCHEAT_FAST    8u      // the walking and sprinting speed times 2

typedef struct GameSim {
    FloorWindow window;              // three floors live here, in this struct
    FloorMap *map;                   // the floor the player is on (one of the three)
    FloorGame floorGame;             // the stair clock of that floor: console, generator, elevator, portals, collapse
    PlayerController player;
    NetVitals vit;                   // the player's health: the one model, the same a session has (docs/vitals.md); the mode is the SOLO row of modes.mdix
    Inventory inv;
    bool invOpen;                    // the inventory screen is open: only walking is live (set by the host's UI)
    Arsenal arsenal;                 // the combat state of whatever is in hand, kept in step with the inventory
    Flashlight torch;
    bool torchLowWarned;
    Swarm swarm;                     // the worm swarm of this floor (swarm/swarm.h)
    unsigned swarmHitsBase, swarmKillsBase;     // its hit and kill totals carried across floors, so a new floor does not look like a hit
    bool floorCleared;               // the player came down into this floor: its stairs are open and the clock is not run
    Vector3 prevEye;                 // where the camera was at the start of the last step (the picture blends from here)
    float prevAim, prevLean;         // the aim-down-sights and lean blends at the start of the last step (the view blends from them too)
    uint32_t shotRng;                // pellet spread and speed
    float gunNoiseT, gunNoiseM;      // the last shot can be heard for this long, out to this many metres
    float blockToastT;               // keeps "AMMO FULL" from repeating at every step
    unsigned lastHitCount, lastKillCount;
    DoorSeq seq;                     // a door opening, then the screen fading, then the floor changing
    int seqDoor;                     // the corner whose portal is being used, or -1 for the elevator (round R5)
    float portalOpen[CORNERS];       // 0..1, for drawing (1 once the clock has ended)
    float fadeOut;                   // 0..1 while leaving through a door, for drawing
    float deathT;                    // seconds since the player died
    unsigned long steps;             // how many steps have run
    unsigned cheat;                  // SIMCHEAT_* switches that are on (single play's cheat panel)
    SimEventQueue events;
} GameSim;

// Sets everything to its start and builds the tower's floor window from the seed. Call before the module inits below.
void GameSim_Init(GameSim *s, uint32_t towerSeed);        // floors of TOWER_FLOOR_TILES by TOWER_FLOOR_TILES (45 unless changed)
void GameSim_InitSized(GameSim *s, uint32_t towerSeed, int tiles);   // floors of tiles by tiles, FLOOR_TILES_MIN to FLOOR_TILES_MAX
// The first floor and the player on it: monsters, swarm, pickups, the stair clock. Call after InitObstaclesSystem, InitProjectilesSystem,
// InitEnemiesSystem and GameConfig_Init (the same order the game always used). Posts SIMEV_FLOOR.
void GameSim_Begin(GameSim *s);

// One step of the rules, SIM_STEP_SECS long. cmd is what the player wanted since the last step.
void GameSim_Step(GameSim *s, SimCmd cmd);

// What a shot fired now would scatter by, in degrees (the held gun's spread, narrowed by aiming down the sights).
float GameSim_SpreadDeg(const GameSim *s);
// Whether the DIVE button exists: in the air after a sprinting jump, and not yet diving (it takes the SLIDE button's place).
bool GameSim_DiveButtonShown(const GameSim *s);

// What the host's UI can do between steps: they take effect at once, not at the next step.
void GameSim_DropSlot(GameSim *s, int slot);
void GameSim_UseSlot(GameSim *s, int slot);
// The quick-use buttons (docs/quick_use.md): uses one of `item` from the bag without opening it: the first slot that holds it goes through GameSim_UseSlot, so every rule of
// using it from the inventory holds (a medkit at full health is kept, a second stim shot while one works is refused). False when the player is not able to act or carries none.
bool GameSim_UseItem(GameSim *s, ItemId item);

// Testing tools (docs/cheats.md, "Single play"). They take effect at once, between steps, like the inventory actions.
// A new floor of a size: the window is built again from the same tower seed with this floor in play, floors of `tiles` (clamped to FLOOR_TILES_MIN..FLOOR_TILES_MAX) and the player
// stands at its start (floor 1: a start room; any other: in front of its down door) with full health; what the player carries, the switches that are on and the tower stay. The
// monsters, swarm, pickups and stair clock of the floor are made as on any arrival, and a SIMEV_FLOOR is queued for the lights.
void GameSim_JumpToFloor(GameSim *s, int floorNumber, int tiles);
void GameSim_CheatToggle(GameSim *s, unsigned flag);      // a SIMCHEAT_* bit
void GameSim_CheatHeal(GameSim *s);                       // health to the top (not for a dead player: death brings the player back by itself)
int  GameSim_CheatKillAll(GameSim *s);                    // every creature of the floor dies, the swarm's health goes too; how many were killed (0: none were left)
bool GameSim_CheatGiveWeapon(GameSim *s, WeaponId id);    // in the hand, loaded, with a box of its ammo in the bag; a full arsenal gives up the one in hand; false for the hands or a dead player
bool GameSim_CheatToConsole(GameSim *s);                  // stand at the floor's console; false when the floor has none
void GameSim_CheatToDoor(GameSim *s);                     // the older name: the top landing of the first staircase, in front of its portal (GameSim_CheatToPortal(s, 0))                     // stand at the door that goes up, in reach of it (USE opens it once the clock has run)
bool GameSim_CheatToStair(GameSim *s);                    // stand at the foot of the stacked zone's first stair, facing up it; false when the floor has none
int  GameSim_NextThemedFloor(const GameSim *s, int after, int theme);   // the first floor above `after` (then from 1) whose recipe gives it this theme (round R6)
int  GameSim_NextStackedFloor(const GameSim *s, int after);   // the first floor above `after` (then from 1) whose recipe asks for a stacked zone
void GameSim_EquipSlot(GameSim *s, int slot);

// The flashlight drains by time and its beam follows the view, so it runs every frame, not every step (docs/sim.md).
void GameSim_TorchFrame(GameSim *s, float dt);

// Which portal (the corner of its staircase), pickup or console is within reach now (-1 for none).
void GameSim_FindNear(const GameSim *s, int *nearDoor, int *nearPickup, bool *nearConsole);
// Round R5: the generator and the elevator. nearGen: the generator is within reach and not yet started. elev: 0 nothing, 1 the button outside
// would open it, 2 the button inside would close it, 3 it is within reach but cannot be used yet (the terminal or the power is missing).
void GameSim_FindNearSites(const GameSim *s, bool *nearGen, int *elev);
// The testing tools for the new places: teleports (false when there is nothing to go to) and the power.
bool GameSim_CheatToBay(GameSim *s, int n);               // the foot of the n-th staircase that is built, facing in
bool GameSim_CheatToPortal(GameSim *s, int n);            // the top landing of the n-th staircase, in front of its portal
bool GameSim_CheatToElevator(GameSim *s);                 // in front of the elevator's door
bool GameSim_CheatToGenerator(GameSim *s);
bool GameSim_CheatToSpawn(GameSim *s, int room);          // into spawn room 0 north, 1 east, 2 south, 3 west
void GameSim_CheatPowerOn(GameSim *s);                    // the power is on at once
bool GameSim_SlideButtonShown(const GameSim *s);      // a forward sprint, or a slide in progress
void GameSim_FlatForward(const GameSim *s, float *fx, float *fz);   // forward on the floor plane, from the camera

bool GameSim_PopEvent(GameSim *s, SimEvent *out);

#endif
