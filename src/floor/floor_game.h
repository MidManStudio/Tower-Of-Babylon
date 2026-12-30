// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floor_run.md, section "floor_game.h and floor_game.c"
// ============================================================================
#ifndef FLOOR_GAME_H
#define FLOOR_GAME_H

#include <stdbool.h>
#include <stdint.h>

#include "raylib.h"
#include "../core/fixed_step.h"
#include "../dungeon/dungeon_types.h"
#include "../sim/sim_events.h"
#include "floor_run.h"

// The stair clock in the game (floor_run.c has the rules): where the console stands, drawing it, the fixed-step ticking, and
// doing what the rules ask for (call a monster, play a sound, lock or open the portals, make the floor fall, say who was still
// on it). One FloorGame is the clock of one world: all of its state is in the struct, so several worlds can run in one process
// (merge WP1, docs/merge_scope.md). It reaches into nothing that keeps state of its own: the monsters it wants and how fast they
// walk are handed back to the host, and its sounds and messages go into the queue the host passes in. The clock never plays a
// sound, shows text or touches the renderer; the collapse wave is read back with FloorGame_CollapseWave.
//
// A zeroed FloorGame (`FloorGame g = { 0 };`, or inside a memset struct) is ready to use: it has no floor and no clock.

typedef struct {
    FloorRun  run;                                  // the rules' state
    FixedStep step;                                 // FloorGame_Frame's own accumulator
    bool      live;                                 // this floor has a clock and it is running
    uint32_t  calls;                                // places tried for a called monster, over all floors: part of where the next one appears
    int       doorCount; float doorsX[4], doorsZ[4];    // the plan position of every portal that is built
    float     liftDoorX, liftDoorZ, liftOutX, liftOutZ; // the elevator door and the way out of it (for the lamp and the button)
    float     waveX, waveZ, waveR;                  // the collapse wave, for whoever draws the floor
} FloorGame;

// useHeld: USE is down and the console is the thing in reach (the older meaning). Round R5 adds usePressed (USE went down this step: the
// elevator's button) and useHeldAny (USE is down, whatever is in reach: the generator is worked by holding it); both default to false.
// events: where this step's sounds and messages go (NULL: nowhere).
typedef struct { float dt; const FloorMap *map; Vector3 player; bool alive; bool useHeld; int floorNumber; bool usePressed; bool useHeldAny; SimEventQueue *events; } FloorGameIn;
// monsters: where the clock wants one more monster, on the ground, already hunting, at the floor's tier. The host spawns them.
typedef struct { bool killPlayer; bool elevatorArrived; int monsterCount; Vector3 monsters[RUN_EVENT_CAP]; } FloorGameOut;

// ---- several players (a session, merge WP5) --------------------------------
// One player as the clock sees them this step.
typedef struct { Vector3 pos; bool alive, useHeld, usePressed, useHeldAny; } FloorPlayer;

// FloorGame_Tick with several players. The console and the generator are worked while anyone in reach holds USE (two are no faster), the
// elevator's button answers the first press that does something, the car counts everyone in it. *fallen gets bit i for each living
// player i who stands on floor that has gone (out->killPlayer is true when any bit is set).
void FloorGame_TickPlayers(FloorGame *f, const FloorMap *map, const FloorPlayer *players, int n, SimEventQueue *events, FloorGameOut *out, uint32_t *fallen);

// What USE offers at the floor's sites to a player standing at p. *nearGen: the generator is in reach and can be started. *elev: 0 nothing,
// 1 the button outside would open it, 2 the button inside would close it, 3 in reach but not usable yet.
void FloorGame_Sites(const FloorGame *f, const FloorMap *map, Vector3 p, bool *nearGen, int *elev);

// ---- what a session's screen is told -----------------------------------------
// Enough to draw the clock and fill the HUD, written into a FloorGame the screen made for the same floor with FloorGame_NewFloor.
typedef struct { bool live, held; uint8_t phase, power, elev; float progress, genProgress, countdown, wave, genLeft, liftOpen; } FloorTold;
void FloorGame_Tell(const FloorGame *f, FloorTold *out);
void FloorGame_Told(FloorGame *f, const FloorTold *told);

#define DOOR_FADE_SECS 0.4f          // after the last player steps through, the screen fades this long, then the floor changes

// Hands assets/config/floor.mdix to the config layer. Before GameConfig_Init, like Audio_Init. (The numbers are one table for the whole process.)
void FloorGame_Register(void);

// A floor begins. cleared: the stairs are already open and there is no clock on this floor (nothing in the game makes one any more: the
// tower only goes one way). viaElevator: the players arrived in the elevator, whose door stays open a few seconds.
void FloorGame_NewFloor(FloorGame *f, const FloorMap *map, int floorNumber, bool cleared, bool viaElevator, SimEventQueue *events);
// How many times faster than normal the floor's monsters walk now: 1, or floor.mdix's rage_speed once the portals are open. The host
// gives it to its monsters after NewFloor and after every Tick.
float FloorGame_Rage(const FloorGame *f);
// Whether the warp portals at the top of the staircases are open (the clock has ended, or there is no clock).
bool FloorGame_PortalOpen(const FloorGame *f);
// The generator (round R5): near it and it can still be worked; where it stands; 0 none / 1 off / 2 running / 3 on; its hold 0..1; seconds left of its run.
bool  FloorGame_NearGenerator(const FloorGame *f, Vector3 player);
bool  FloorGame_GeneratorPosition(const FloorGame *f, float *x, float *z);
int   FloorGame_PowerPhase(const FloorGame *f);
float FloorGame_GeneratorProgress(const FloorGame *f);
float FloorGame_PowerLeft(const FloorGame *f);
// The elevator: its phase (ElevPhase in floor_run.h; 0 when the floor has none), how open its door is 0..1 (for drawing), and whether the door
// should let a body through now. The caller writes that into the map with Floor_ElevatorDoorSet.
int   FloorGame_ElevatorPhase(const FloorGame *f);
float FloorGame_ElevatorOpen01(const FloorGame *f);
bool  FloorGame_ElevatorPassable(const FloorGame *f);
void  FloorGame_CheatPowerOn(FloorGame *f);                    // the solo cheat panel: the power is on at once
// Where the collapse centres are (one per portal, up to 4), for the renderer.
int   FloorGame_CollapseCentres(const FloorGame *f, float *cx, float *cz);

// The player is within reach of the console and it can still be worked (it is not once the stairs are unlocked).
bool FloorGame_NearConsole(const FloorGame *f, Vector3 player);

// Where the console stands. False when this floor has no clock.
bool FloorGame_ConsolePosition(const FloorGame *f, float *x, float *z);

void FloorGame_Tick(FloorGame *f, const FloorGameIn *in, FloorGameOut *out);    // once per simulation step (30 a second): the game's own fixed step
void FloorGame_Frame(FloorGame *f, const FloorGameIn *in, FloorGameOut *out);   // or once per frame, when the caller has no steps: it keeps its own accumulator
void FloorGame_Draw(const FloorGame *f, Vector3 viewer, float time);            // in the 3D view (floor_game_draw.c)
void FloorGame_CollapseWave(const FloorGame *f, float *cx, float *cz, float *radius); // where the collapse has got to (radius < 0: no wave); the caller gives it to DrawFloorMapCollapse

// For the HUD.
int   FloorGame_Phase(const FloorGame *f);              // 0 no clock on this floor, 1 find the console, 2 countdown, 3 collapsing
float FloorGame_ConsoleProgress(const FloorGame *f);    // 0..1
bool  FloorGame_ConsoleHeld(const FloorGame *f);
float FloorGame_CountdownLeft(const FloorGame *f);      // seconds
float FloorGame_CollapseLeft01(const FloorGame *f);     // 1 nothing gone .. 0 all gone

#endif
