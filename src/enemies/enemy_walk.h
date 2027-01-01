// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/enemies.md, section "enemy_walk.h"
// ============================================================================
#ifndef ENEMY_WALK_H
#define ENEMY_WALK_H

#include <math.h>
#include <stdbool.h>

#include "enemy_manager.h"      // ENEMY_STAIR_CLEARANCE
#include "enemy_plan.h"
#include "../dungeon/stair_collision.h"
#include "../dungeon/staircase.h"

// How a ghoul walks: the ground it stands on, the way to a target up or down the stairs, and what stops it. Single play (enemy_manager.c) and the
// server's world of creatures (gvex/gvex_world.c) both call these, so a ghoul climbs the same way in both. It needs the stair code (staircase.c,
// stair_collision.c) in the build, which is why it is not in enemy_plan.h.

#define ENEMY_FALL_SPEED      9.0f      // m/s when the ground drops away under it
#define ENEMY_PLAYER_HEIGHT   1.8f      // the player's height, for whether a blow can reach

// A block or railing of the corner flight stops it like a wall, unless it is a step it can climb.
static inline bool EnemyWalk_StairStops(const FloorMap *map, float x, float z, float radius, float y, float height)
{
    const float r = radius < ENEMY_STAIR_CLEARANCE ? radius : ENEMY_STAIR_CLEARANCE;
    return Staircase_Blocked(map, x, z, r, y, height);
}

// It stands on whatever is under it: the floor, a step of a flight (a step up of a quarter metre is nothing to it) or a deck. It falls when that drops away.
static inline void EnemyWalk_FollowGround(const FloorMap *map, Vector3 *pos, float dt)
{
    float gy = map ? Staircase_GroundHeight(map, pos->x, pos->z, pos->y) : 0.0f;
    if (map) { const float dg = Floor_DeckGround(map, pos->x, pos->z, pos->y); if (dg > gy) gy = dg; }       // a deck, or a connector stair (round R4)
    if (gy >= pos->y) { pos->y = gy; return; }
    pos->y -= ENEMY_FALL_SPEED * dt;
    if (pos->y < gy) pos->y = gy;
}

// A blow needs the two bodies to overlap in height: a player on the deck above or on a higher step is not in reach.
static inline bool EnemyWalk_SameLevel(float feet, float height, float playerFeet, float playerHeight)
{
    return playerFeet < feet + height && playerFeet + playerHeight > feet;
}

// Where to walk: straight at the target, unless the stairs are in the way (either of them on a flight), then along the switchback to the
// next corner, up or down, or over the stair of the stacked zone that leads to the target's level.
static inline void EnemyWalk_Heading(const FloorMap *map, Vector3 from, Vector3 target, float *gx, float *gz)
{
    float wx, wz;
    *gx = target.x; *gz = target.z;
    if (Stair_ChaseWaypoint(map, from, target, &wx, &wz)) { *gx = wx; *gz = wz; }
    else if (EnemyWalk_LevelWaypoint(map, from, target, &wx, &wz)) { *gx = wx; *gz = wz; }      // a stair of the stacked zone (round R4)
}

// One step of `step` metres along (mx, mz) (unit), then onto the ground there. An axis at a time, so it slides along a wall instead of
// sticking to it; it does not walk off a ledge.
static inline void EnemyWalk_Advance(const FloorMap *map, Vector3 *pos, float radius, float height, float mx, float mz, float step, float dt)
{
    const float nx = pos->x + mx * step;
    if (!EnemyWalk_BlockedAt(map, nx, pos->z, radius, pos->y, height) && !EnemyWalk_StairStops(map, nx, pos->z, radius, pos->y, height) &&
        !EnemyWalk_Ledge(map, nx, pos->z, pos->y)) pos->x = nx;
    const float nz = pos->z + mz * step;
    if (!EnemyWalk_BlockedAt(map, pos->x, nz, radius, pos->y, height) && !EnemyWalk_StairStops(map, pos->x, nz, radius, pos->y, height) &&
        !EnemyWalk_Ledge(map, pos->x, nz, pos->y)) pos->z = nz;
    EnemyWalk_FollowGround(map, pos, dt);
}

// Knocked (dx, dz) metres by a blow: the same walls and stairs stop it, a ledge does not (it falls). True when it moved.
static inline bool EnemyWalk_Shove(const FloorMap *map, Vector3 *pos, float radius, float height, float dx, float dz)
{
    bool moved = false;
    const float nx = pos->x + dx, nz = pos->z + dz;
    if (!EnemyWalk_BlockedAt(map, nx, pos->z, radius, pos->y, height) && !EnemyWalk_StairStops(map, nx, pos->z, radius, pos->y, height)) { pos->x = nx; moved = true; }
    if (!EnemyWalk_BlockedAt(map, pos->x, nz, radius, pos->y, height) && !EnemyWalk_StairStops(map, pos->x, nz, radius, pos->y, height)) { pos->z = nz; moved = true; }
    return moved;
}

#endif
