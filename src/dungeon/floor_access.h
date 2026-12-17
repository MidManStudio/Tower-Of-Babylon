// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "floor_access.h"
// ============================================================================
#ifndef FLOOR_ACCESS_H
#define FLOOR_ACCESS_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "dungeon_types.h"

// The one way the rest of the game reads a floor (docs/design/08, section 6.3). Nothing outside the generator and this file
// touches FloorMap.grid[][], TILE_WALL or WALL_HEIGHT any more, so the storage can change behind these functions (a floor of its
// own size in round R1, wall classes in R2, stacked levels in R4) without moving a call site again.
//
// What the answers are:
//  - level 0 is the floor itself; levels 1 to 3 exist only inside a floor's stacked zone (round R4, FloorMap.stack), where everything
//    outside the zone's interior is solid;
//  - a wall is a full wall unless it is a cover wall (round R2), so the wall class is open, low, mid or full;
//  - the ceiling is 6 m, except in the stacked zone, where it is the next deck up or 6 m times the number of levels;
//  - every tile outside the floor is a full wall.

// Wall classes (design/08 section 6.1): what a wall tile is for the things that move, shoot, see and light through it.
#define WALL_CLASS_OPEN 0
#define WALL_CLASS_LOW  1
#define WALL_CLASS_MID  2
#define WALL_CLASS_FULL 3

// What Floor_CeilY answers over a column with no ceiling (the two stair alcoves are open to the shaft above).
#define FLOOR_NO_CEILING 1.0e9f

// ---- size -----------------------------------------------------------------------------------------------------------------
static inline int Floor_Width(const FloorMap *f) { return f->w; }    // tiles along x
static inline int Floor_Depth(const FloorMap *f) { return f->h; }    // tiles along z (not a height in metres)

// ---- the stair bays (round R5) ---------------------------------------------------------------------------------------------------
// Whether corner c holds a flight, how many do, and which bay a tile is in (-1 for none): the 9 by 9 block of the corner, border and ring
// included. Floor_BayInterior is the open 7 by 7 inside of a bay that holds a flight, the part with no ceiling.
static inline bool Floor_StairActive(const FloorMap *f, int corner) { return ((f->stairMask >> corner) & 1) != 0; }
static inline int  Floor_StairCount(const FloorMap *f) { int n = 0; for (int c = 0; c < CORNERS; ++c) n += (f->stairMask >> c) & 1; return n; }
static inline int  Floor_BayAt(const FloorMap *f, int x, int z)
{
    for (int c = 0; c < CORNERS; ++c) {
        int x0, z0, x1, z1;
        Bay_Block(f->w, f->h, c, &x0, &z0, &x1, &z1);
        if (x >= x0 && x <= x1 && z >= z0 && z <= z1) return c;
    }
    return -1;
}
static inline int Floor_BayInterior(const FloorMap *f, int x, int z)
{
    const int c = Floor_BayAt(f, x, z);
    if (c < 0 || !Floor_StairActive(f, c)) return -1;
    int x0, z0, x1, z1;
    Bay_Block(f->w, f->h, c, &x0, &z0, &x1, &z1);
    return (x > x0 && x < x1 && z > z0 && z < z1) ? c : -1;
}

static inline bool Floor_InBounds(const FloorMap *f, int x, int z)
{
    return x >= 0 && x < Floor_Width(f) && z >= 0 && z < Floor_Depth(f);
}

// The tile that world coordinate w (x or z) falls in. Tile t is centred on t * TILE_SIZE.
static inline int Floor_TileOfWorld(float w) { return (int)floorf((w + TILE_SIZE * 0.5f) / TILE_SIZE); }

// ---- the stacked zone (round R4) -------------------------------------------------------------------------------------------
#define FLOOR_STEP_UP   0.30f      // staircase.h's STEP_UP_MAX: a ledge this high is walked onto
#define FLOOR_BELOW     (-1.0e9f)  // the bottom of a level 0 wall in Floor_Spans

static inline int Floor_Levels(const FloorMap *f) { return f->stack.levels >= 2 ? f->stack.levels : 1; }
static inline bool Floor_InStack(const FloorMap *f, int x, int z)       // the stacked zone's interior
{
    const Stack *s = &f->stack;
    return s->levels >= 2 && x >= s->x0 && x <= s->x1 && z >= s->z0 && z <= s->z1;
}
static inline bool Floor_InStackRing(const FloorMap *f, int x, int z)   // the interior and the border round it
{
    const Stack *s = &f->stack;
    return s->levels >= 2 && x >= s->x0 - 1 && x <= s->x1 + 1 && z >= s->z0 - 1 && z <= s->z1 + 1;
}
// DECK_* of level 1..levels-1 on a tile of the interior; DECK_HOLE for anything else.
static inline int Floor_Deck(const FloorMap *f, int level, int x, int z)
{
    if (level < 1 || level >= Floor_Levels(f) || !Floor_InStack(f, x, z)) return DECK_HOLE;
    return f->stack.deck[level - 1][(z - f->stack.z0) * STACK_SIDE_MAX + (x - f->stack.x0)];
}

// ---- walls ----------------------------------------------------------------------------------------------------------------
// Any wall class. A tile outside the floor is solid, and so is everything on an upper level outside the stacked zone.
static inline bool Floor_Solid(const FloorMap *f, int level, int x, int z)
{
    if (level > 0) {
        if (level >= Floor_Levels(f) || !Floor_InStack(f, x, z)) return true;
        return Floor_Deck(f, level, x, z) >= DECK_PILLAR;
    }
    return !Floor_InBounds(f, x, z) || f->grid[z][x].type == TILE_WALL;
}

// The raw MapCell.cover byte of a wall tile (COVER_LOW, COVER_MID, or 0 for a full wall); 0 for anything that is not a wall.
static inline uint8_t Floor_Cover(const FloorMap *f, int level, int x, int z)
{
    if (level > 0) {
        const int d = Floor_Deck(f, level, x, z);
        return d == DECK_LOW ? (uint8_t)COVER_LOW : (d == DECK_MID ? (uint8_t)COVER_MID : (uint8_t)0);
    }
    return Floor_InBounds(f, x, z) && f->grid[z][x].type == TILE_WALL ? f->grid[z][x].cover : (uint8_t)0;
}

// WALL_CLASS_OPEN to WALL_CLASS_FULL. A cover wall is solid like any other (nothing walks through it), but it is low: see
// Floor_WallTopY, Floor_LightOpen and EnemyWalk_LineOfSight for what it lets through.
static inline int Floor_WallClass(const FloorMap *f, int level, int x, int z)
{
    if (!Floor_Solid(f, level, x, z)) return WALL_CLASS_OPEN;
    const uint8_t c = Floor_Cover(f, level, x, z);
    return c == COVER_LOW ? WALL_CLASS_LOW : (c == COVER_MID ? WALL_CLASS_MID : WALL_CLASS_FULL);
}

// World height of the top of the wall on this tile, measured from the surface of the level; 0 where there is no wall.
static inline float Floor_WallTopY(const FloorMap *f, int level, int x, int z)
{
    switch (Floor_WallClass(f, level, x, z)) {
        case WALL_CLASS_LOW:  return WALL_LOW_HEIGHT;
        case WALL_CLASS_MID:  return WALL_MID_HEIGHT;
        case WALL_CLASS_FULL: return WALL_HEIGHT;
        default:              return 0.0f;
    }
}

// ---- the safe zone, the sockets and the markers (round R3) ---------------------------------------------------------------------
// Inside the safe zone or its gates: nothing fights here (the simulation's rule; it reads this).
static inline bool Floor_Safe(const FloorMap *f, int level, int x, int z)
{
    (void)level;
    return Floor_InBounds(f, x, z) && (f->grid[z][x].flags & CELL_SAFE) != 0;
}
// Where no monster is placed: the safe zone, its gates, and a margin outside the gates.
static inline bool Floor_NoSpawn(const FloorMap *f, int x, int z)
{
    return Floor_InBounds(f, x, z) && (f->grid[z][x].flags & (CELL_SAFE | CELL_NOSPAWN)) != 0;
}
// The safe zone's index, or -1 when the floor has none.
static inline int Floor_SafeZone(const FloorMap *f)
{
    return f->safeZone > 0 && f->safeZone <= f->zoneCount ? f->safeZone - 1 : -1;
}
// How many sockets of a kind the floor has, and the i-th of them (false when there is none).
static inline int Floor_SocketCount(const FloorMap *f, int kind)
{
    int n = 0;
    for (int i = 0; i < f->socketCount; ++i) if (f->sockets[i].kind == kind) ++n;
    return n;
}
static inline bool Floor_Socket(const FloorMap *f, int kind, int index, Socket *out)
{
    int n = 0;
    for (int i = 0; i < f->socketCount; ++i)
        if (f->sockets[i].kind == kind) { if (n++ == index) { *out = f->sockets[i]; return true; } }
    return false;
}
// The markers of a kind (a sentinel spot, the shop, loot, a monster spot, the boss spot): how many, and the world position of the i-th.
static inline int Floor_MarkerCount(const FloorMap *f, int kind)
{
    int n = 0;
    for (int i = 0; i < f->markerCount; ++i) if (f->markers[i].kind == kind) ++n;
    return n;
}
static inline bool Floor_Marker(const FloorMap *f, int kind, int index, float *x, float *z)
{
    int n = 0;
    for (int i = 0; i < f->markerCount; ++i)
        if (f->markers[i].kind == kind) { if (n++ == index) { *x = Tile_ToWorld(f->markers[i].x); *z = Tile_ToWorld(f->markers[i].z); return true; } }
    return false;
}

// Whether light passes through the tile: open ground, and a cover wall (its top is far below the lights). Outside the floor, and a
// full wall, stop it.
static inline bool Floor_LightOpen(const FloorMap *f, int level, int x, int z)
{
    return Floor_Solid(f, level, x, z) ? Floor_WallClass(f, level, x, z) != WALL_CLASS_FULL : true;
}

// ---- what a tile is ---------------------------------------------------------------------------------------------------------
// The TileType (TILE_WALL outside the floor).
static inline TileType Floor_Type(const FloorMap *f, int level, int x, int z)
{
    if (level > 0) return Floor_Solid(f, level, x, z) ? TILE_WALL : TILE_FLOOR;
    return Floor_InBounds(f, x, z) ? f->grid[z][x].type : TILE_WALL;
}

// The wall style (WALL_SHELL, WALL_PARTITION, WALL_PILLAR) of a wall tile; WALL_SHELL outside the floor.
static inline uint8_t Floor_Variant(const FloorMap *f, int level, int x, int z)
{
    if (level > 0) return Floor_Cover(f, level, x, z) ? (uint8_t)WALL_COVER : (Floor_Deck(f, level, x, z) == DECK_PILLAR ? (uint8_t)WALL_PILLAR : (uint8_t)WALL_SHELL);
    return Floor_InBounds(f, x, z) ? f->grid[z][x].variant : (uint8_t)WALL_SHELL;
}

// The CELL_* flag bits of a tile (0 outside the floor).
static inline uint8_t Floor_Flags(const FloorMap *f, int x, int z)
{
    return Floor_InBounds(f, x, z) ? f->grid[z][x].flags : (uint8_t)0;
}

// The stair alcoves and what the generator must not touch (CELL_RESERVED).
static inline bool Floor_Reserved(const FloorMap *f, int x, int z) { return (Floor_Flags(f, x, z) & CELL_RESERVED) != 0; }

// ---- ceilings -------------------------------------------------------------------------------------------------------------
// Whether the column over tile (x, z) has a ceiling. The inside of a stair bay that holds a flight is open to the shaft above (round R5:
// the shaft is 32 m tall, stair_collision.h), and so is everything outside the floor.
static inline bool Floor_HasCeiling(const FloorMap *f, int x, int z)
{
    return Floor_InBounds(f, x, z) && Floor_BayInterior(f, x, z) < 0;
}

// The lowest ceiling above height `y` at world point (x, z), or FLOOR_NO_CEILING where the column has none: 6 m, or in the stacked
// zone the underside of the next deck up, or the zone's roof.
static inline float Floor_CeilY(const FloorMap *f, float x, float z, float y)
{
    const int tx = Floor_TileOfWorld(x), tz = Floor_TileOfWorld(z);
    if (!Floor_HasCeiling(f, tx, tz)) return FLOOR_NO_CEILING;
    if (!Floor_InStack(f, tx, tz)) return WALL_HEIGHT;
    for (int k = 1; k < Floor_Levels(f); ++k)
        if (Floor_Deck(f, k, tx, tz) != DECK_HOLE && (float)k * LEVEL_HEIGHT - DECK_THICK > y - 0.001f) return (float)k * LEVEL_HEIGHT - DECK_THICK;
    return (float)Floor_Levels(f) * LEVEL_HEIGHT;
}

// The height of the roof plane of every column outside the stacked zone. For the callers that clamp or cast against the roof
// without asking whether the column under them has one (a ray that hits the roof, a swarm that stays under it).
static inline float Floor_RoofY(const FloorMap *f) { (void)f; return WALL_HEIGHT; }

// ---- levels, decks and connector stairs (round R4) ------------------------------------------------------------------------------
static inline int Floor_LevelOfY(const FloorMap *f, float y)
{
    int k = (int)(y / LEVEL_HEIGHT);
    if (k >= Floor_Levels(f)) k = Floor_Levels(f) - 1;
    return k < 0 ? 0 : k;
}
// The level a body with its feet at height y is on, over world point (x, z): 0 anywhere but in the stacked zone.
static inline int Floor_LevelAt(const FloorMap *f, float x, float z, float y)
{
    return Floor_InStack(f, Floor_TileOfWorld(x), Floor_TileOfWorld(z)) ? Floor_LevelOfY(f, y + FLOOR_STEP_UP) : 0;
}

// The solid vertical intervals of the column over tile (x, z): the level 0 wall (from FLOOR_BELOW), the border of the stacked zone
// above 6 m, and in the zone every deck slab with what stands on it. At most 2 * LEVELS_MAX of them.
typedef struct { float y0, y1; } FloorSpan;
static inline int Floor_Spans(const FloorMap *f, int x, int z, FloorSpan out[2 * LEVELS_MAX])
{
    int n = 0;
    if (Floor_Solid(f, 0, x, z)) out[n++] = (FloorSpan){ FLOOR_BELOW, Floor_WallTopY(f, 0, x, z) };
    if (!Floor_InStackRing(f, x, z)) return n;
    if (!Floor_InStack(f, x, z)) { out[n++] = (FloorSpan){ LEVEL_HEIGHT, (float)Floor_Levels(f) * LEVEL_HEIGHT }; return n; }
    for (int k = 1; k < Floor_Levels(f); ++k) {
        if (Floor_Deck(f, k, x, z) == DECK_HOLE) continue;
        out[n++] = (FloorSpan){ (float)k * LEVEL_HEIGHT - DECK_THICK, (float)k * LEVEL_HEIGHT + Floor_WallTopY(f, k, x, z) };
    }
    return n;
}

// Does tile (x, z) stand in the way of a body with its feet at y and the given height? A wall of any level the body is in does (a
// cover wall too: nobody vaults), and so does a deck slab it would walk into from the side (one it cannot step onto).
static inline bool Floor_BodyBlocked(const FloorMap *f, int x, int z, float y, float height)
{
    if (!Floor_InStackRing(f, x, z)) return Floor_Solid(f, 0, x, z);
    const int lo = Floor_LevelOfY(f, y + FLOOR_STEP_UP), hi = Floor_LevelOfY(f, y + height - 0.05f);
    for (int k = lo; k <= hi; ++k)
        if (Floor_Solid(f, k, x, z)) return true;
    for (int k = 1; k < Floor_Levels(f); ++k) {
        const float top = (float)k * LEVEL_HEIGHT;
        if (Floor_Deck(f, k, x, z) != DECK_HOLE && top > y + FLOOR_STEP_UP + 0.001f && top - DECK_THICK < y + height) return true;
    }
    return false;
}

// The stair of a connector: its footprint in world units, how far along it (from the foot edge, 0 to 12 m) a point is, and its
// i-th step as a box. Step i is a solid block from the level's surface to 0.25 * (i + 1) above it.
static inline void Floor_StairRect(const Connector *c, float *x0, float *x1, float *z0, float *z1)
{
    const bool alongX = c->dir == DIR_EAST || c->dir == DIR_WEST;
    const int off = c->side ? HOLE_WIDE_TILES - STAIR_WIDE_TILES : 0;
    const int ax = alongX ? c->x0 : c->x0 + off, az = alongX ? c->z0 + off : c->z0;
    *x0 = ((float)ax - 0.5f) * TILE_SIZE;
    *z0 = ((float)az - 0.5f) * TILE_SIZE;
    *x1 = *x0 + (float)(alongX ? STAIR_RUN_TILES : STAIR_WIDE_TILES) * TILE_SIZE;
    *z1 = *z0 + (float)(alongX ? STAIR_WIDE_TILES : STAIR_RUN_TILES) * TILE_SIZE;
}
static inline float Floor_StairU(const Connector *c, float x, float z)
{
    float x0, x1, z0, z1;
    Floor_StairRect(c, &x0, &x1, &z0, &z1);
    switch (c->dir) {
        case DIR_EAST:  return x - x0;
        case DIR_WEST:  return x1 - x;
        case DIR_SOUTH: return z - z0;
        default:        return z1 - z;
    }
}
// The point `u` metres along the stair's middle line from the foot edge (negative: before the first step; more than the stair's length:
// past the top).
static inline void Floor_StairPoint(const Connector *c, float u, float *x, float *z)
{
    float x0, x1, z0, z1;
    Floor_StairRect(c, &x0, &x1, &z0, &z1);
    switch (c->dir) {
        case DIR_EAST:  *x = x0 + u; *z = (z0 + z1) * 0.5f; break;
        case DIR_WEST:  *x = x1 - u; *z = (z0 + z1) * 0.5f; break;
        case DIR_SOUTH: *z = z0 + u; *x = (x0 + x1) * 0.5f; break;
        default:        *z = z1 - u; *x = (x0 + x1) * 0.5f; break;
    }
}
#define FLOOR_STAIR_LEN   ((float)STAIR_RUN_TILES * TILE_SIZE)
#define FLOOR_STAIR_TREAD (FLOOR_STAIR_LEN / (float)STAIR_STEPS)
#define FLOOR_STAIR_RISE  (LEVEL_HEIGHT / (float)STAIR_STEPS)
static inline float Floor_StairTop(const Connector *c, float u)      // the top of the step at u, in world height
{
    int i = (int)(u / FLOOR_STAIR_TREAD);
    if (i < 0) i = 0;
    if (i >= STAIR_STEPS) i = STAIR_STEPS - 1;
    return (float)c->from * LEVEL_HEIGHT + (float)(i + 1) * FLOOR_STAIR_RISE;
}
static inline void Floor_StairStep(const Connector *c, int i, float lo[3], float hi[3])
{
    float x0, x1, z0, z1;
    Floor_StairRect(c, &x0, &x1, &z0, &z1);
    const float a = (float)i * FLOOR_STAIR_TREAD, b = a + FLOOR_STAIR_TREAD;
    switch (c->dir) {
        case DIR_EAST:  x1 = x0 + b; x0 = x0 + a; break;
        case DIR_WEST:  x0 = x1 - b; x1 = x1 - a; break;
        case DIR_SOUTH: z1 = z0 + b; z0 = z0 + a; break;
        default:        z0 = z1 - b; z1 = z1 - a; break;
    }
    lo[0] = x0; lo[1] = (float)c->from * LEVEL_HEIGHT; lo[2] = z0;
    hi[0] = x1; hi[1] = (float)c->from * LEVEL_HEIGHT + (float)(i + 1) * FLOOR_STAIR_RISE; hi[2] = z1;
}

// The highest deck or connector step under world point (x, z) that is no more than a step above y; 0 (the floor) when there is none.
// The main flight in the up alcove is not here (Staircase_GroundHeight).
static inline float Floor_DeckGround(const FloorMap *f, float x, float z, float y)
{
    if (f->stack.levels < 2) return 0.0f;
    const float reach = y + FLOOR_STEP_UP + 0.001f;
    float ground = 0.0f;
    const int tx = Floor_TileOfWorld(x), tz = Floor_TileOfWorld(z);
    for (int k = Floor_Levels(f) - 1; k >= 1; --k)
        if (Floor_Deck(f, k, tx, tz) != DECK_HOLE && (float)k * LEVEL_HEIGHT <= reach) { ground = (float)k * LEVEL_HEIGHT; break; }
    for (int i = 0; i < f->stack.connectorCount; ++i) {
        const Connector *c = &f->stack.conn[i];
        float x0, x1, z0, z1;
        Floor_StairRect(c, &x0, &x1, &z0, &z1);
        if (x < x0 || x > x1 || z < z0 || z > z1) continue;
        const float top = Floor_StairTop(c, Floor_StairU(c, x, z));
        if (top <= reach && top > ground) ground = top;
    }
    return ground;
}

// True when a body of the given radius and height at (x, z, y) would be inside a connector stair that it cannot step onto.
static inline bool Floor_StairBlocked(const FloorMap *f, float x, float z, float radius, float y, float height)
{
    if (f->stack.levels < 2) return false;
    for (int i = 0; i < f->stack.connectorCount; ++i) {
        const Connector *c = &f->stack.conn[i];
        float x0, x1, z0, z1;
        Floor_StairRect(c, &x0, &x1, &z0, &z1);
        if (x < x0 - radius || x > x1 + radius || z < z0 - radius || z > z1 + radius) continue;
        const float top = Floor_StairTop(c, Floor_StairU(c, x, z));       // the step under the middle of the body (a fast climber is never stopped by the next one)
        if (top > y + FLOOR_STEP_UP + 0.001f && (float)c->from * LEVEL_HEIGHT < y + height - 0.05f) return true;
    }
    return false;
}

// Where something that walks on level 0 and cannot climb a connector may not be: a wall, or under a connector stair.
static inline bool Floor_GroundBlocked(const FloorMap *f, int x, int z)
{
    return Floor_Solid(f, 0, x, z) || (f->grid[z][x].flags & CELL_STAIR) != 0;
}

// ---- the skeleton and its sockets (round R1) -----------------------------------------------------------------------------------
// How many start rooms the floor has (floor 1 only; one per team, as many as fit and are fair).
static inline int Floor_StartCount(const FloorMap *f) { return f->startCount; }

// Where team slot `slot` starts: the middle of its start room, and the way it faces (towards the room's door). False when there is no
// such room (every floor but the first, or a slot beyond the rooms): the caller then arrives from below, at the down door.
static inline bool Floor_StartPoint(const FloorMap *f, int slot, float *x, float *z, float *yaw)
{
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        if (s->kind != SOCKET_START || s->slot != slot) continue;
        *x = ((float)s->x0 + (float)s->x1) * 0.5f * TILE_SIZE;
        *z = ((float)s->z0 + (float)s->z1) * 0.5f * TILE_SIZE;
        const float pi2 = 1.5707963f;
        *yaw = s->dir == DIR_EAST ? pi2 : (s->dir == DIR_WEST ? -pi2 : (s->dir == DIR_SOUTH ? 0.0f : 2.0f * pi2));   // the player looks along (sin yaw, cos yaw): +z is south
        return true;
    }
    return false;
}

// The console socket (world x, z of the middle of its 3 by 3 footprint), or false when the floor has none.
static inline bool Floor_ConsolePoint(const FloorMap *f, float *x, float *z)
{
    if (!f->consoleSet) return false;
    *x = f->consoleX;
    *z = f->consoleZ;
    return true;
}

// ---- spawn rooms, the elevator, the generator (round R5) -----------------------------------------------------------------------
// The four spawn rooms stand at the middle of the north (0), east (1), south (2) and west (3) edge on every floor. Which team starts in which
// room rotates from floor to floor: with one, three or four teams team t is in room (floor - 1 + t) mod 4 (a floor's number counts from 1), with
// two teams they take rooms that face each other (t * 2). The portal at the top of a staircase leads to the room of the team that climbed it.
static inline int Floor_SpawnRoomFor(const FloorMap *f, int team, int teams)
{
    const int step = teams == 2 ? 2 : 1;
    return ((f->floorNumber > 0 ? f->floorNumber - 1 : 0) + team * step) & 3;
}

static inline bool Floor_SpawnPoint(const FloorMap *f, int room, float *x, float *z, float *yaw)
{
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        if (s->kind != SOCKET_SPAWN || s->slot != room) continue;
        *x = ((float)s->x0 + (float)s->x1) * 0.5f * TILE_SIZE;
        *z = ((float)s->z0 + (float)s->z1) * 0.5f * TILE_SIZE;
        const float pi2 = 1.5707963f;
        *yaw = s->dir == DIR_EAST ? pi2 : (s->dir == DIR_WEST ? -pi2 : (s->dir == DIR_SOUTH ? 0.0f : 2.0f * pi2));
        return true;
    }
    return false;
}

// The generator's socket (world x, z of its middle), or false when the floor has none (a boss floor has no console and so none either).
static inline bool Floor_PowerPoint(const FloorMap *f, float *x, float *z)
{
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        if (s->kind != SOCKET_POWER) continue;
        *x = ((float)s->x0 + (float)s->x1) * 0.5f * TILE_SIZE;
        *z = ((float)s->z0 + (float)s->z1) * 0.5f * TILE_SIZE;
        return true;
    }
    return false;
}

// The distance in metres from a world point to the middle of the nearest start room or spawn room (a large number when the floor has none).
static inline float Floor_ArrivalDist(const FloorMap *f, float x, float z)
{
    float best = 1e9f;
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        if (s->kind != SOCKET_START && s->kind != SOCKET_SPAWN) continue;
        const float dx = x - ((float)s->x0 + (float)s->x1) * 0.5f * TILE_SIZE, dz = z - ((float)s->z0 + (float)s->z1) * 0.5f * TILE_SIZE;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d < best) best = d;
    }
    return best;
}

// Whether tile (tx, tz) is within `tiles` tiles of the middle of any start room or spawn room, or of the foot of a staircase that is built:
// where nothing hostile may spawn.
static inline bool Floor_NearArrival(const FloorMap *f, int tx, int tz, int tiles)
{
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        if (s->kind != SOCKET_START && s->kind != SOCKET_SPAWN) continue;
        const int dx = tx - (s->x0 + s->x1) / 2, dz = tz - (s->z0 + s->z1) / 2;
        if (dx * dx + dz * dz < tiles * tiles) return true;
    }
    for (int c = 0; c < CORNERS; ++c) {
        if (!Floor_StairActive(f, c)) continue;
        int ax, az;
        Bay_Approach(f->w, f->h, c, &ax, &az);
        const int dx = tx - ax, dz = tz - az;
        if (dx * dx + dz * dz < tiles * tiles) return true;
    }
    return false;
}

// Whether tile (tx, tz) is within `tiles` tiles of the middle of any start room or spawn room: where nothing hostile may spawn.
static inline bool Floor_NearStart(const FloorMap *f, int tx, int tz, int tiles)
{
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        if (s->kind != SOCKET_START && s->kind != SOCKET_SPAWN) continue;
        const int dx = tx - (s->x0 + s->x1) / 2, dz = tz - (s->z0 + s->z1) / 2;
        if (dx * dx + dz * dz < tiles * tiles) return true;
    }
    return false;
}

#endif
