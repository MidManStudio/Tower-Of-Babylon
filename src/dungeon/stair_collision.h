// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "stair_collision.h and stair_collision.c"
// ============================================================================
#ifndef STAIR_COLLISION_H
#define STAIR_COLLISION_H

#include <stdbool.h>
#include "raylib.h"
#include "dungeon_types.h"

// The flights of stairs as solid geometry, with no drawing in it: boxes the player walks on, a ray and a sphere test so shots stop at the
// stairs and spiders crawl over them, and the route a walking monster follows up and down. Round R5: every floor has up to four flights, one
// in each corner bay that FloorMap.stairMask names, each four storeys (32 m) tall. The boxes are laid out once, for the north east corner of
// a 45 by 45 floor (the "base frame"); each query moves the point into the frame of the bay it is in (Bay_Local* in dungeon_types.h) and
// moves what it hands back out again. Nothing here is global state: every query takes the floor.
//
// Staircase_GroundHeight and Staircase_Blocked (the player's queries) are declared in staircase.h and defined here.

typedef struct { float x0, x1, z0, z1, y0, y1; unsigned char kind; unsigned short rail; } StairBox;   // kind: see below; rail: a railing's id (storey * 32 + unit)
#define STAIR_BOX_SOLID 0     // a step or a landing: walked on, drawn
#define STAIR_BOX_RAIL  1     // a railing: blocks, never stood on, shots pass between its bars; one bar over two steps, so it follows the slope
#define STAIR_RAIL_UNITS 30   // railing units per storey, ids 0..29 (stair_collision.c lists them); a unit's id is storey * 32 + unit
#define STAIR_BOX_WALL  2     // the shaft's own wall above the tile walls: blocks everything, not drawn as a step

// The i-th box of the base frame, or NULL past the last one (for drawing and for the tests); Stair_BoxCount is how many there are.
const StairBox *Stair_Box(int i);
int Stair_BoxCount(void);

// Whether railing `id` of corner c's flight is broken on this floor (a gap a body walks through: so a player can fall). Decided by the floor's seed,
// its number and the corner alone, so the server and every client see the same gaps. Never the first storey's, never the connector's or the top landing's.
bool Stair_RailBroken(const FloorMap *f, int corner, int id);

// The box in the floor's own frame for corner c (axis-aligned either way: a mirror swaps the ends).
StairBox Stair_WorldBox(const FloorMap *f, int corner, const StairBox *b);

// Whether (x, z) is inside the plan of corner c's bay, grown by `margin` metres. Used to skip a flight that is far away.
bool Stair_InBay(const FloorMap *f, int corner, float x, float z, float margin);

// Nearest hit of a ray on the solid flights (railings are bars, shots pass between them). dir must be a unit vector. A ray that starts
// inside a box ignores that box, like a ray starting inside a wall tile. On a hit *t is the distance and *normal the unit normal of the
// face, pointing out.
bool Stair_Raycast(const FloorMap *f, Vector3 origin, Vector3 dir, float maxDist, float *t, Vector3 *normal);

// Pushes a sphere out of the solid flights. Returns true if it moved.
bool Stair_PushOutSphere(const FloorMap *f, Vector3 *center, float radius);

// Distance from a point to the nearest face of a solid flight (0 inside). Large (1e9) when the flights are far.
float Stair_SurfaceDistance(const FloorMap *f, Vector3 p);

// True when the point is on a flight itself: inside a flight's footprint and above the floor.
bool Stair_OnFlight(const FloorMap *f, float x, float z, float y);

// Where a walking monster should head to reach a target, when the stairs are involved: a waypoint on the way to the foot of the flight, along
// the switchbacks of every storey, or back down. False when they are not (neither stands on a flight), and the monster should simply walk at
// the target. Flights of different corners are independent: both ends must be in the same bay's column.
bool Stair_ChaseWaypoint(const FloorMap *f, Vector3 from, Vector3 to, float *waypointX, float *waypointZ);

// The warp portal at the top of corner c's flight: the middle of its opening, in the floor's own frame, and which way it faces (the yaw a
// player looks along to face into it).
void Stair_PortalPoint(const FloorMap *f, int corner, float *x, float *y, float *z, float *facingYaw);

// The corner whose portal the point can step into (close to its opening, on the top landing), or -1.
int Stair_PortalNear(const FloorMap *f, Vector3 pos);

#endif
