// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "The elevator (round R5)"
// ============================================================================
#ifndef FLOOR_ELEVATOR_H
#define FLOOR_ELEVATOR_H

#include <math.h>
#include <stddef.h>
#include <stdbool.h>
#include "dungeon_types.h"

// The elevator of a floor (round R5): a 5 by 5 block on the middle of the floor, the car (3 by 3) inside, a door of three tiles in one side.
// The generator leaves the door tiles open and flags them CELL_DOOR; the simulation shuts and opens them with Floor_ElevatorDoorSet, so the
// door is part of the map and everything that walks, sees or shoots through the map respects it with no extra code. Header only (no .c file
// to add to any test's build line), no raylib, usable by a server.

static inline const Socket *Floor_ElevatorSocket(const FloorMap *f)
{
    for (int i = 0; i < f->socketCount; ++i) if (f->sockets[i].kind == SOCKET_ELEVATOR) return &f->sockets[i];
    return NULL;
}

// Shuts (open false) or opens (true) the door. The map is the simulation's own; it is the only thing that ever changes after generation.
static inline void Floor_ElevatorDoorSet(FloorMap *f, bool open)
{
    const Socket *s = Floor_ElevatorSocket(f);
    if (!s) return;
    int x0, z0, x1, z1;
    FgDoor_Tiles(s, &x0, &z0, &x1, &z1);
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            f->grid[z][x].type = open ? TILE_FLOOR : TILE_WALL;
            f->grid[z][x].variant = WALL_SHELL;
        }
}

static inline bool Floor_ElevatorDoorIsOpen(const FloorMap *f)
{
    const Socket *s = Floor_ElevatorSocket(f);
    if (!s) return false;
    int x0, z0, x1, z1;
    FgDoor_Tiles(s, &x0, &z0, &x1, &z1);
    return f->grid[(z0 + z1) / 2][(x0 + x1) / 2].type != TILE_WALL;
}

// Whether a world point is inside the car (its 3 by 3 floor, a little inside the walls) and at floor level.
static inline bool Floor_ElevatorInside(const FloorMap *f, float x, float z, float y)
{
    const Socket *s = Floor_ElevatorSocket(f);
    if (!s || y > 1.6f) return false;
    const float cx = ((float)s->x0 + (float)s->x1) * 0.5f * TILE_SIZE, cz = ((float)s->z0 + (float)s->z1) * 0.5f * TILE_SIZE;
    return fabsf(x - cx) < 2.6f && fabsf(z - cz) < 2.6f;
}

// The middle of the door in the floor's own frame (world x, z), and the yaw to face it from the front.
static inline bool Floor_ElevatorDoorPoint(const FloorMap *f, float *x, float *z)
{
    const Socket *s = Floor_ElevatorSocket(f);
    if (!s) return false;
    int x0, z0, x1, z1;
    FgDoor_Tiles(s, &x0, &z0, &x1, &z1);
    *x = ((float)x0 + (float)x1) * 0.5f * TILE_SIZE;
    *z = ((float)z0 + (float)z1) * 0.5f * TILE_SIZE;
    return true;
}

// Whether a point is close enough to the door, outside the car, to press its button (a little to the side of the door, on the wall).
static inline bool Floor_ElevatorNearButton(const FloorMap *f, float x, float z, float y)
{
    float dx, dz;
    if (y > 1.6f || !Floor_ElevatorDoorPoint(f, &dx, &dz) || Floor_ElevatorInside(f, x, z, y)) return false;
    return hypotf(x - dx, z - dz) < 3.6f;
}

#endif
