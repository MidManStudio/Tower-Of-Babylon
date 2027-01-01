// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/cheats.md, section "floor_places.h and floor_places.c"
// ============================================================================
#ifndef FLOOR_PLACES_H
#define FLOOR_PLACES_H

#include <stdbool.h>
#include <stdint.h>

#include "floor_game.h"

// The places of a floor the cheat panel can put a player, and the floors it can pick: one answer for single play (GameSim_Cheat*) and for a
// session's server (NetServer_CheatArg). No raylib calls.
typedef enum {
    PLACE_CONSOLE = 0,       // on the console
    PLACE_GENERATOR,         // beside the generator
    PLACE_BAY,               // the foot of the n-th staircase that is built
    PLACE_PORTAL,            // the top of it
    PLACE_ELEVATOR,          // two tiles out from the lift's door, facing it
    PLACE_STAIR,             // the foot of the stacked zone's first stair
    PLACE_SPAWN              // spawn room n (north, east, south, west)
} FloorPlaceKind;

// Where that is. n: which staircase (0 first) or spawn room. *yaw comes in as the player's and goes out as what they should face. False
// when the floor has no such place.
bool FloorPlace(const FloorMap *map, const FloorGame *clock, FloorPlaceKind kind, int n, Vector3 *pos, float *yaw);
// How many staircases are built.
int  FloorPlace_Stairs(const FloorMap *map);

// The next floor of the tower after `after` with a stacked zone, or with that theme (THEME_*); `after` when there is none.
int  Floor_NextStacked(uint32_t towerSeed, int after);
int  Floor_NextThemed(uint32_t towerSeed, int after, int theme);

#endif
