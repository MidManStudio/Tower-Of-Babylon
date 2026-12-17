// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "staircase.h and staircase.c"
// ============================================================================
#ifndef STAIRCASE_H
#define STAIRCASE_H

#include <stdbool.h>
#include "raylib.h"
#include "dungeon_types.h"

// Largest ledge the player walks onto without jumping. One stair step is STEP_RISE.
#define STEP_RISE    0.25f
#define STEP_UP_MAX  0.30f

// Round R5: up to four flights per floor, one in each corner bay named by FloorMap.stairMask (dungeon_types.h, "the four stair bays"), each
// four storeys (32 m) tall with a warp portal at the top. Nothing here is global state: every call takes the floor. The solid geometry
// is in stair_collision.h; this file is the player's two queries, the places a flight is entered and left, and the drawing.

// ---- Physics ---------------------------------------------------------------
// Height of the highest standable surface under (x, z) that is no more than STEP_UP_MAX above y. Never below 0 (the floor).
float Staircase_GroundHeight(const FloorMap *floor, float x, float z, float y);

// True when a body of the given radius and height standing at (x, z, y) would be inside a stair block, railing or shaft wall that it cannot
// step onto.
bool Staircase_Blocked(const FloorMap *floor, float x, float z, float radius, float y, float height);

// ---- Places -----------------------------------------------------------------
// The foot of corner c's flight: the open tile in front of the bay's door, and which way a player looks to walk in (the yaw along (sin, cos)).
void Staircase_FootPoint(const FloorMap *floor, int corner, Vector3 *pos, float *yaw);

// The top landing of corner c's flight, standing in front of the portal and facing it.
void Staircase_TopPoint(const FloorMap *floor, int corner, Vector3 *pos, float *yaw);

// ---- Drawing ---------------------------------------------------------------
// Draws the flights of the floor that are built: the shaft, the four storeys, the railings, the portal at the top. portalOpen[c] runs from 0
// (dark, shut) to 1 (open) for corner c. Only what is within range of the viewer is drawn.
void DrawStairs(const FloorMap *floor, const float portalOpen[CORNERS], Vector3 viewer);

#endif
