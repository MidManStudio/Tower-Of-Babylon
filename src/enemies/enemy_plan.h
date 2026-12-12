// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/enemies.md, section "enemy_plan.h"
// ============================================================================
#ifndef ENEMY_PLAN_H
#define ENEMY_PLAN_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "raylib.h"
#include "../dungeon/dungeon_probes.h"
#include "../dungeon/dungeon_types.h"
#include "../dungeon/floor_access.h"

// The rules a cylinder enemy (a ghoul, G.V.E.X.-X0-01) shares between the single-player game (enemy_manager.c) and the server's world of creatures
// (src/gvex/gvex_world.c): where they spawn on a floor, what they look like, where they can stand and what they can see. Header-only on purpose
// (every test and program lists its sources, and these need nothing but the floor): one copy of the rules, so a session and the solo game cannot drift.

#define ENEMY_LATTICE     3      // candidate spawn tiles sit on every third tile
#define ENEMY_SAFE_TILES  16.0f  // no spawns this close to either arrival point
#define ENEMY_MAX_CANDIDATES 2048        // 256 was enough for 45 by 45; the lattice of a 128 by 128 floor has about 1,700 points

typedef struct { float x, z; uint32_t hash; } EnemySpawn;      // where, and the hash that gives its looks and variant

static inline uint32_t EnemyHash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352dU;
    x ^= x >> 15; x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

static inline int EnemyTileOf(float world) { return (int)floorf((world + TILE_SIZE * 0.5f) / TILE_SIZE); }

// A cylinder of the given radius is blocked if any corner of its bounding square lies in a solid tile.
static inline bool EnemyWalk_Blocked(const FloorMap *map, float x, float z, float r)
{
    return Floor_GroundBlocked(map, EnemyTileOf(x - r), EnemyTileOf(z - r)) || Floor_GroundBlocked(map, EnemyTileOf(x + r), EnemyTileOf(z - r)) ||
           Floor_GroundBlocked(map, EnemyTileOf(x - r), EnemyTileOf(z + r)) || Floor_GroundBlocked(map, EnemyTileOf(x + r), EnemyTileOf(z + r));
}

// The height of an eye above the feet: a standing player's (player_controller.h: 0.63 m; lying it is 0.40) and, the same, a creature's. One
// number for both so that what sees over a wall is seen over it too.
#define ENEMY_EYE_STAND 0.63f

// Does a sight line that runs between heights lo and hi over tile (x, z) hit anything there? A wall stops it below its top; in the
// stacked zone the deck slabs and the walls on them do too (round R4).
static inline bool EnemyWalk_ColumnBlocks(const FloorMap *map, int x, int z, float lo, float hi)
{
    if (map->stack.levels < 2) return Floor_Solid(map, 0, x, z) && lo < Floor_WallTopY(map, 0, x, z);
    FloorSpan span[2 * LEVELS_MAX];
    const int n = Floor_Spans(map, x, z, span);
    for (int i = 0; i < n; ++i) if (lo < span[i].y1 && hi > span[i].y0) return true;
    return false;
}

// Can an eye at `from` see an eye at `to`? Both are points in the world (y is the height of the eye). The line is walked tile by tile in
// the plan view; a tile that is a wall stops it unless the line is higher than the wall's top (Floor_WallTopY) all the way across the tile,
// so a full wall always stops it and a cover wall only when the line is below the top of it: a standing eye (0.63) sees over a low wall
// (0.45) and not over a mid one (0.85), a lying eye (0.40) is hidden by both. Ray space is tile units with tile centres at +0.5.
static inline bool EnemyWalk_LineOfSightEyes(const FloorMap *map, Vector3 from, Vector3 to)
{
    const float ox = from.x / TILE_SIZE + 0.5f, oz = from.z / TILE_SIZE + 0.5f;
    const float dx = (to.x - from.x) / TILE_SIZE, dz = (to.z - from.z) / TILE_SIZE;
    const float len = sqrtf(dx * dx + dz * dz);
    int cx = (int)floorf(ox), cz = (int)floorf(oz);
    if (len < 1e-4f) {
        if (map->stack.levels >= 2) return !EnemyWalk_ColumnBlocks(map, cx, cz, fminf(from.y, to.y), fmaxf(from.y, to.y));
        return !Floor_Solid(map, 0, cx, cz) || from.y >= Floor_WallTopY(map, 0, cx, cz);
    }
    const float ux = dx / len, uz = dz / len;
    const float rise = (to.y - from.y) / len;                                     // metres of height per tile of the plan
    const int stepX = ux > 0.0f ? 1 : -1, stepZ = uz > 0.0f ? 1 : -1;
    const float tDeltaX = ux != 0.0f ? fabsf(1.0f / ux) : 1e30f, tDeltaZ = uz != 0.0f ? fabsf(1.0f / uz) : 1e30f;
    float tMaxX = ux > 0.0f ? ((float)(cx + 1) - ox) * tDeltaX : (ux < 0.0f ? (ox - (float)cx) * tDeltaX : 1e30f);
    float tMaxZ = uz > 0.0f ? ((float)(cz + 1) - oz) * tDeltaZ : (uz < 0.0f ? (oz - (float)cz) * tDeltaZ : 1e30f);
    float tIn = 0.0f;
    for (;;) {
        const float tOut = fminf(fminf(tMaxX, tMaxZ), len);
        const float yIn = from.y + rise * tIn, yOut = from.y + rise * tOut;          // the heights the line has in this tile
        if (EnemyWalk_ColumnBlocks(map, cx, cz, fminf(yIn, yOut), fmaxf(yIn, yOut))) return false;
        if (tOut >= len) return true;
        if (tMaxX < tMaxZ) { cx += stepX; tMaxX += tDeltaX; } else { cz += stepZ; tMaxZ += tDeltaZ; }
        tIn = tOut;
    }
}

// The same between two creatures standing at `from` and `to` (feet; y is the ground): both look from ENEMY_EYE_STAND above it.
static inline bool EnemyWalk_LineOfSight(const FloorMap *map, Vector3 from, Vector3 to)
{
    from.y += ENEMY_EYE_STAND;
    to.y += ENEMY_EYE_STAND;
    return EnemyWalk_LineOfSightEyes(map, from, to);
}

static inline bool EnemyPlan_Candidate(const FloorMap *map, int x, int z)
{
    if (Floor_Reserved(map, x, z) || Floor_NoSpawn(map, x, z)) return false;      // not in a start room, nor in the safe zone or at its gates
    const TileType type = Floor_Type(map, 0, x, z);
    if (type != TILE_FLOOR && type != TILE_CORRIDOR) return false;
    const FloorShell sh = Floor_Shell(map);                                   // the arrival points of a floor of this size
    if (hypotf((float)(x - sh.arriveBelowX), (float)(z - sh.arriveBelowZ)) < ENEMY_SAFE_TILES) return false;
    if (hypotf((float)(x - sh.arriveAboveX), (float)(z - sh.arriveAboveZ)) < ENEMY_SAFE_TILES) return false;
    if (Floor_NearStart(map, x, z, (int)ENEMY_SAFE_TILES)) return false;     // nor near a start room (floor 1)
    return true;
}

// The spawns of a floor: `6 + 2 * tier` of them (at most `max`), on a lattice of tiles shuffled from the floor's seed so they spread over the whole
// floor. Returns how many were written. tier is the floor's tier, at least 1.
static inline int EnemyPlan_Spawns(const FloorMap *map, int tier, EnemySpawn *out, int max)
{
    if (!map || tier < 1 || max < 1) return 0;
    int cand[ENEMY_MAX_CANDIDATES];
    int n = 0;
    const int W = map->w;                                                     // a floor's own size, never MAP_WIDTH (dungeon_types.h)
    for (int z = ENEMY_LATTICE; z < map->h - 2 && n < ENEMY_MAX_CANDIDATES; z += ENEMY_LATTICE)
        for (int x = ENEMY_LATTICE; x < W - 2 && n < ENEMY_MAX_CANDIDATES; x += ENEMY_LATTICE)
            if (EnemyPlan_Candidate(map, x, z)) cand[n++] = z * W + x;

    uint32_t rng = EnemyHash32(map->seed ^ 0xE4E31E5Du);
    if (rng == 0) rng = 1;
    for (int i = n - 1; i > 0; --i) {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        const int j = (int)(rng % (uint32_t)(i + 1));
        const int t = cand[i]; cand[i] = cand[j]; cand[j] = t;
    }

    int target = 6 + 2 * tier;
    if (target > max) target = max;
    if (target > n) target = n;
    for (int i = 0; i < target; ++i) {
        out[i].x = (float)(cand[i] % W) * TILE_SIZE;
        out[i].z = (float)(cand[i] / W) * TILE_SIZE;
        out[i].hash = EnemyHash32(map->seed + (uint32_t)i * 0x9e3779b1U);
    }
    return target;
}

// Size and colour from a spawn's hash.
static inline void EnemyLook(uint32_t h, float *height, float *radius, Color *tint)
{
    *height = 2.0f + (float)(h % 100) * 0.018f;
    *radius = 0.40f + (float)((h >> 8) % 100) * 0.003f;
    switch ((h >> 16) % 3) {
        case 0:  *tint = (Color){ 210, 60, 40, 255 };   break;  // hazard orange
        case 1:  *tint = (Color){ 95, 105, 115, 255 };  break;  // inmate steel
        default: *tint = (Color){ 140, 40, 160, 255 };  break;  // alien mutation
    }
}

// Whether a swing from `eye`, facing (fx, fz) on the floor plane, with `reach` metres (measured from the creature's surface) and a half-angle of arcDeg,
// reaches a creature standing at `pos` with the given body: the eye is within a body's height of it (a little slack above and below), its surface is
// within reach, and it is inside the arc, unless it is within half a metre of the surface (too close for the arc to matter). The rule of the
// single-player EnemiesMeleeHit, taken out so the server judges a punch in a session the same way.
static inline bool EnemyMelee_Reaches(Vector3 eye, float fx, float fz, float reach, float arcDeg, Vector3 pos, float radius, float height)
{
    if (eye.y < pos.y - 0.3f || eye.y > pos.y + height + 0.3f) return false;
    const float dx = pos.x - eye.x, dz = pos.z - eye.z;
    const float dist = sqrtf(dx * dx + dz * dz);
    const float edge = dist - radius;
    if (edge > reach) return false;
    if (dist > 0.01f && edge > 0.5f && (dx * fx + dz * fz) / dist < cosf(arcDeg * (PI / 180.0f))) return false;     // outside the arc
    return true;
}

#endif
