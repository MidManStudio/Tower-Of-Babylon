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
// ---- levels (round R4): walking up and down connector stairs --------------------------------------------------------------------
// EnemyWalk_Blocked above closes the connector stairs to a walker (it is what the server's world still uses). A creature that climbs them
// uses these: the walls of the level it is on, a deck's edge and a stair step it cannot climb stop it, it does not step off a ledge, and
// when its target is on another level it walks to the stair that leads there.
#define ENEMY_LEDGE 0.6f          // it does not step off a drop higher than this
static inline bool EnemyWalk_BlockedAt(const FloorMap *map, float x, float z, float r, float y, float height)
{
    return Floor_BodyBlocked(map, EnemyTileOf(x - r), EnemyTileOf(z - r), y, height) || Floor_BodyBlocked(map, EnemyTileOf(x + r), EnemyTileOf(z - r), y, height) ||
           Floor_BodyBlocked(map, EnemyTileOf(x - r), EnemyTileOf(z + r), y, height) || Floor_BodyBlocked(map, EnemyTileOf(x + r), EnemyTileOf(z + r), y, height) ||
           Floor_StairBlocked(map, x, z, r, y, height);
}
static inline bool EnemyWalk_Ledge(const FloorMap *map, float x, float z, float y)      // would the next step put it over a drop?
{
    if (map->stack.levels < 2 || !Floor_InStack(map, EnemyTileOf(x), EnemyTileOf(z))) return false;
    return y - Floor_DeckGround(map, x, z, y) > ENEMY_LEDGE;
}
// The connector whose stair a point is on (inside it, between its two decks), or -1.
static inline int EnemyWalk_StairAt(const FloorMap *map, float x, float z, float y)
{
    for (int i = 0; i < map->stack.connectorCount; ++i) {
        const Connector *c = &map->stack.conn[i];
        float x0, x1, z0, z1;
        Floor_StairRect(c, &x0, &x1, &z0, &z1);
        const float base = (float)c->from * LEVEL_HEIGHT;
        if (x > x0 - 0.3f && x < x1 + 0.3f && z > z0 - 0.3f && z < z1 + 0.3f && y > base + 0.1f && y < base + LEVEL_HEIGHT + 0.05f) return i;      // (the top step, level with the deck, is still the stair)
    }
    return -1;
}
// Where a creature at `from` should walk when its target is on another level of the stacked zone: the near end of the stair that leads
// there, then over the stair to its far end. false: the target is on its own level (walk straight at it), or there is no stack.
static inline bool EnemyWalk_LevelWaypoint(const FloorMap *map, Vector3 from, Vector3 target, float *wx, float *wz)
{
    const Stack *s = &map->stack;
    if (s->levels < 2) return false;
    const int have = Floor_InStack(map, EnemyTileOf(from.x), EnemyTileOf(from.z)) ? Floor_LevelOfY(map, from.y + FLOOR_STEP_UP) : 0;
    const int onTarget = EnemyWalk_StairAt(map, target.x, target.z, target.y), onSelf = EnemyWalk_StairAt(map, from.x, from.z, from.y);
    int want = Floor_InStack(map, EnemyTileOf(target.x), EnemyTileOf(target.z)) ? Floor_LevelOfY(map, target.y + FLOOR_STEP_UP) : 0;
    if (onTarget >= 0) want = have <= s->conn[onTarget].from ? s->conn[onTarget].from + 1 : s->conn[onTarget].from;     // it is on a stair: meet it there
    if (onSelf >= 0) {                                                       // on a stair: go on to the end that leads to the target
        if (onTarget == onSelf) return false;                                // both on the same stair: walk at it
        const Connector *c = &s->conn[onSelf];
        Floor_StairPoint(c, want > c->from ? FLOOR_STAIR_LEN + 1.5f : -1.5f, wx, wz);
        return true;
    }
    if (have == want) return false;
    const bool up = want > have;
    const int from_lvl = up ? have : have - 1;
    int best = -1;
    float bestCost = 1e30f;
    for (int i = 0; i < s->connectorCount; ++i) {
        const Connector *c = &s->conn[i];
        if (c->from != from_lvl) continue;
        float nx, nz, fx, fz;
        Floor_StairPoint(c, up ? -1.5f : FLOOR_STAIR_LEN + 1.5f, &nx, &nz);
        Floor_StairPoint(c, up ? FLOOR_STAIR_LEN + 1.5f : -1.5f, &fx, &fz);
        const float cost = hypotf(nx - from.x, nz - from.z) + hypotf(fx - target.x, fz - target.z);
        if (cost < bestCost) { bestCost = cost; best = i; }
    }
    if (best < 0) return false;
    const Connector *c = &s->conn[best];
    float nx, nz;
    Floor_StairPoint(c, up ? -1.5f : FLOOR_STAIR_LEN + 1.5f, &nx, &nz);
    // Near the stair's end, and lined up with it: on over the stair. Otherwise to the end first.
    const float u = Floor_StairU(c, from.x, from.z);
    float x0, x1, z0, z1;
    Floor_StairRect(c, &x0, &x1, &z0, &z1);
    const bool alongX = c->dir == DIR_EAST || c->dir == DIR_WEST;
    const float across = alongX ? fabsf(from.z - (z0 + z1) * 0.5f) : fabsf(from.x - (x0 + x1) * 0.5f);
    const bool lined = across < 2.4f && (up ? (u > -3.0f && u < 0.4f) : (u > FLOOR_STAIR_LEN - 0.4f && u < FLOOR_STAIR_LEN + 3.0f));
    if (lined) Floor_StairPoint(c, up ? FLOOR_STAIR_LEN + 1.5f : -1.5f, wx, wz);
    else { *wx = nx; *wz = nz; }
    return true;
}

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
