// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floor_run.md, section "floor_run.h and floor_run.c"
// ============================================================================
#ifndef FLOOR_RUN_H
#define FLOOR_RUN_H

#include <stdbool.h>

#include "../core/timers.h"

// The stair clock of one floor (docs/design/01-game-loop.md): work the unlock console, a countdown starts, at zero the top door
// opens and the floor collapses in a wave from the far edge toward the stairs. Pure rules, no drawing and no raylib, stepped in
// fixed ticks, so a server can run the same code. Everything the game has to *do* about it (spawn a monster, play a sound, kill
// the player) comes out as events; main.c / floor_game.c does those.

typedef enum { RUN_EXPLORING = 0, RUN_COUNTDOWN, RUN_COLLAPSING } RunPhase;

typedef enum {
    RUN_EV_NONE = 0,
    RUN_EV_CONSOLE_START,        // the hold began from nothing
    RUN_EV_CONSOLE_ABORT,        // the hold was let go before it finished
    RUN_EV_MONSTER,              // the console calls one monster (value: how many are still to come)
    RUN_EV_UNLOCKED,             // the hold finished: the countdown starts
    RUN_EV_COUNT,                // a second of the last ten of the countdown (value: whole seconds left)
    RUN_EV_DOOR_OPEN,            // the countdown ended
    RUN_EV_COLLAPSE_BEGIN,       // and the floor starts to go
    // Round R5: the generator (power) and the elevator.
    RUN_EV_GEN_START,            // the generator's hold began from nothing
    RUN_EV_GEN_ABORT,            // the hold was let go before it finished
    RUN_EV_GEN_MONSTER,          // the running generator calls one monster (value: how many are still to come)
    RUN_EV_POWER_ON,             // the generator has run its course: the power is on
    RUN_EV_ELEV_READY,           // the terminal is done and the power is on: the elevator can be used
    RUN_EV_ELEV_OPEN,            // its button was pressed: the door starts to open
    RUN_EV_ELEV_CLOSE,           // the button inside was pressed: the door starts to close
    RUN_EV_ELEV_MOVE,            // the door is shut: the car "moves" (it does not, it only seems to)
    RUN_EV_ELEV_ARRIVE           // the trip is over: the caller loads the next floor and opens the door there
} RunEventKind;

typedef struct { RunEventKind kind; float value; } RunEvent;
#define RUN_EVENT_CAP 16

// All of it comes from assets/config/floor.mdix (floor_config.h); these are the numbers used before it is read.
typedef struct {
    float holdSecs;              // USE held this long at the console unlocks the stairs
    float drainPerSec;           // when let go, the progress falls by this much of the whole per second (0 = it is kept)
    float reach;                 // metres from the console's middle within which USE works
    int   monstersOnStart;       // how many monsters the console calls once, from the first moment it is worked
    float monsterGapSecs;        // between one call and the next
    float countdownSecs;         // from unlocked to the door opening
    float collapseSecs;          // from the door opening to the last of the floor being gone
    int   collapseEase;          // TweenEase of the wave front
    float rageSpeed;             // monsters walk this many times faster once the door has opened
    // Round R5. Not in assets/config/floor.mdix yet (the mission is a stand-in: floor_config.c leaves these at their defaults).
    float genHoldSecs;           // USE held this long at the generator starts it
    float genRunSecs;            // it runs this long, calling monsters, and then the power is on
    int   genMonsters;           // how many it calls over its run
    float elevDoorSecs;          // the elevator's door takes this long to open, and to close
    float elevTravelSecs;        // the car "moves" for this long once shut
} FloorRunConfig;
typedef enum { POWER_NONE = 0, POWER_OFF, POWER_RUNNING, POWER_ON } PowerPhase;      // NONE: the floor has no generator (the elevator then needs no power)
typedef enum { ELEV_NONE = 0, ELEV_LOCKED, ELEV_SHUT, ELEV_OPENING, ELEV_OPEN, ELEV_CLOSING, ELEV_MOVING, ELEV_ARRIVED } ElevPhase;   // NONE: the floor has no elevator

typedef struct {
    FloorRunConfig cfg;
    RunPhase phase;
    float consoleX, consoleZ, doorX, doorZ;
    float maxRadius;             // from the door to the farthest bit of floor
    float progress;              // the console, 0..1
    bool  holding, called;       // called: the console has summoned its monsters (once per floor)
    int   monstersLeft; float monsterTimer;
    CountdownTimer countdown; int lastWhole;
    Tween wave; float waveRadius;
    RunEvent ev[RUN_EVENT_CAP]; int evHead, evCount;
    // Round R5: up to four portals (the first is doorX, doorZ), the generator, the elevator.
    int   doorCount; float doorsX[4], doorsZ[4];
    PowerPhase power; float genX, genZ, genProgress, genRunLeft, genTimer; bool genHolding; int genMonstersLeft;
    ElevPhase elev; float elevX, elevZ, elevT;
    bool terminalDone;           // the console's hold has finished
} FloorRun;

void FloorRun_DefaultConfig(FloorRunConfig *out);

// Starts a floor: the console where it stands, the door the wave runs toward, how far the floor reaches from that door.
void FloorRun_Begin(FloorRun *r, const FloorRunConfig *cfg, float consoleX, float consoleZ, float doorX, float doorZ, float maxRadius);

// One fixed tick. reachable: the player is within reach of the console (and able to use it); useHeld: USE is down.
void FloorRun_Step(FloorRun *r, float dt, bool reachable, bool useHeld);

bool FloorRun_PopEvent(FloorRun *r, RunEvent *out);       // oldest first; false when there is none

// Round R5: every portal at the top of a staircase opens when the clock ends, and the collapse runs toward the nearest of them. Call after Begin.
void FloorRun_SetDoors(FloorRun *r, int count, const float *xs, const float *zs, float maxRadius);
// The generator's place, then the elevator's. A floor with neither has no power mission and no elevator.
void FloorRun_SetGenerator(FloorRun *r, float x, float z);
void FloorRun_SetElevator(FloorRun *r, float x, float z);
// One fixed tick of the generator: reachable: the player is within reach of it; useHeld: USE is down. Holding it starts it, then it runs by
// itself, calling monsters, until the power is on.
void FloorRun_StepPower(FloorRun *r, float dt, bool reachable, bool useHeld);
// One fixed tick of the elevator; inside: how many players stand in the car. The caller reads the events (OPEN, CLOSE, MOVE, ARRIVE).
void FloorRun_StepElevator(FloorRun *r, float dt, int inside);
#define FLOOR_RUN_ARRIVE_OPEN_SECS 4.0f   // a car that has brought players to this floor keeps its door open this long after the last of them has left
void FloorRun_ArriveByElevator(FloorRun *r);   // this floor was reached by the elevator: the car's door is open, and it cannot shut with anyone inside
// The elevator's button, pressed from outside (inside false: opens a shut one) or from inside (true: closes an open one). True when it did something.
bool FloorRun_ElevatorPress(FloorRun *r, bool insideCar);
void FloorRun_ForcePower(FloorRun *r);                  // the power is on at once (the solo cheat panel); a floor with no generator is unchanged
bool FloorRun_PowerOn(const FloorRun *r);                 // the floor has no generator, or it has run its course
float FloorRun_ElevatorOpen01(const FloorRun *r);         // 0 shut .. 1 wide open, for drawing
bool  FloorRun_DoorOpen(const FloorRun *r);               // the countdown has ended
bool  FloorRun_Gone(const FloorRun *r, float x, float z); // the floor at this point has fallen away
float FloorRun_CountdownLeft(const FloorRun *r);          // seconds; the full countdown before it starts, 0 after it ends

#endif
