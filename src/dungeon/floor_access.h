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
// Until those rounds every answer is the one the old direct reads gave (a floor's size is its own since R1):
//  - there is one level, so `level` is accepted and not read (callers pass 0);
//  - a wall is a full wall unless its MapCell.cover says it is a cover wall (round R2), so the wall class is open, low, mid or full;
//  - there is one ceiling height, so the `y` of Floor_CeilY is accepted and not read;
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

// The stair shell of this floor (its size's alcoves, doors, pads, arrival and approach points).
static inline FloorShell Floor_Shell(const FloorMap *f) { return FloorShell_Make(f->w, f->h); }

static inline bool Floor_InBounds(const FloorMap *f, int x, int z)
{
    return x >= 0 && x < Floor_Width(f) && z >= 0 && z < Floor_Depth(f);
}

// The tile that world coordinate w (x or z) falls in. Tile t is centred on t * TILE_SIZE.
static inline int Floor_TileOfWorld(float w) { return (int)floorf((w + TILE_SIZE * 0.5f) / TILE_SIZE); }

// ---- walls ----------------------------------------------------------------------------------------------------------------
// Any wall class. A tile outside the floor is solid.
static inline bool Floor_Solid(const FloorMap *f, int level, int x, int z)
{
    (void)level;
    return !Floor_InBounds(f, x, z) || f->grid[z][x].type == TILE_WALL;
}

// The raw MapCell.cover byte of a wall tile (COVER_LOW, COVER_MID, or 0 for a full wall); 0 for anything that is not a wall.
static inline uint8_t Floor_Cover(const FloorMap *f, int level, int x, int z)
{
    (void)level;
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
    (void)level;
    return Floor_InBounds(f, x, z) ? f->grid[z][x].type : TILE_WALL;
}

// The wall style (WALL_SHELL, WALL_PARTITION, WALL_PILLAR) of a wall tile; WALL_SHELL outside the floor.
static inline uint8_t Floor_Variant(const FloorMap *f, int level, int x, int z)
{
    (void)level;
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
// Whether the column over tile (x, z) has a ceiling. The two stair alcoves (east of the shell's wallX, north of its upAlcoveZ1 or
// south of its downAlcoveZ0) are open to the shaft above, and so is everything outside the floor.
static inline bool Floor_HasCeiling(const FloorMap *f, int x, int z)
{
    const FloorShell s = Floor_Shell(f);
    return Floor_InBounds(f, x, z) && !(x >= s.wallX && (z <= s.upAlcoveZ1 || z >= s.downAlcoveZ0));
}

// The ceiling over world point (x, z): its height, or FLOOR_NO_CEILING where the column has none. `y` is where the caller is; it
// is not read until stacked levels (round R4) make "the lowest ceiling above y" a different thing from "the ceiling".
static inline float Floor_CeilY(const FloorMap *f, float x, float z, float y)
{
    (void)y;
    return Floor_HasCeiling(f, Floor_TileOfWorld(x), Floor_TileOfWorld(z)) ? WALL_HEIGHT : FLOOR_NO_CEILING;
}

// The height of the roof plane: the ceiling of every column that has one. For the callers that clamp or cast against the roof
// without asking whether the column under them has one (a ray that hits the roof, a swarm that stays under it). Round R4 replaces
// these calls with a walk over the decks of a column; until then the roof is one plane.
static inline float Floor_RoofY(const FloorMap *f) { (void)f; return WALL_HEIGHT; }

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

// Whether tile (tx, tz) is within `tiles` tiles of the middle of any start room: where nothing hostile may spawn.
static inline bool Floor_NearStart(const FloorMap *f, int tx, int tz, int tiles)
{
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        if (s->kind != SOCKET_START) continue;
        const int dx = tx - (s->x0 + s->x1) / 2, dz = tz - (s->z0 + s->z1) / 2;
        if (dx * dx + dz * dz < tiles * tiles) return true;
    }
    return false;
}

#endif
