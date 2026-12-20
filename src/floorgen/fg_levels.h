// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "fg_levels.h"
// ============================================================================
// The stacked zone: where its connector stairs and holes go, what stands on its decks, and the check that every level can be reached
// (round R4). Integer only.
#ifndef FG_LEVELS_H
#define FG_LEVELS_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "../dungeon/dungeon_types.h"
#include "fg_cover.h"
#include "fg_rng.h"

#define FG_STACK_SHORT_MIN (HOLE_WIDE_TILES + 2 * HOLE_MARGIN_TILES)   // 11: the shortest side a zone needs for one hole
#define FG_STACK_LONG_MIN  (STAIR_RUN_TILES + 2 * HOLE_MARGIN_TILES)   // 12: and the longest
#define FG_HOLE_GAP        3                                           // tiles of deck between two holes
#define FG_PILLAR_PITCH    6                                           // the pillar lattice of a stacked zone
#define FG_PILLAR_LANE     2                                           // open tiles kept between a pillar and a hole
#define FG_STACK_SPAN      (STACK_SIDE_MAX + 2)                        // the interior and its border, for the flood
#define FG_MEZZ_SHORT_MIN  (HOLE_WIDE_TILES + 2 * MEZZ_MARGIN_TILES)   // 7: the smallest mezzanine, round R5 follow-up
#define FG_MEZZ_LONG_MIN   (STAIR_RUN_TILES + 2 * MEZZ_MARGIN_TILES)   // 8

static inline int FgStack_Margin(const Stack *s) { return s->margin ? s->margin : HOLE_MARGIN_TILES; }

// What a mezzanine's connector may stand on: its hole is open ground, the three tiles of the stair itself are not protected (they become walls
// while the layout is made), and the three tiles before the first step are open ground. NULL for a whole-zone stack (its zone is empty).
typedef struct { const FloorMap *f; const bool (*prot)[MAP_MAX]; } FgGround;

static inline bool FgStack_ZoneFits(const Zone *q)
{
    const int w = q->x1 - q->x0 + 1, h = q->z1 - q->z0 + 1;
    const int lo = w < h ? w : h, hi = w < h ? h : w;
    return w <= STACK_SIDE_MAX && h <= STACK_SIDE_MAX && lo >= FG_STACK_SHORT_MIN && hi >= FG_STACK_LONG_MIN;
}

// The three level 0 columns or rows of the stair itself (the rest of the hole is the drop beside it).
static inline void FgStack_StairTiles(const Connector *c, int *x0, int *z0, int *x1, int *z1)
{
    const int off = c->side ? HOLE_WIDE_TILES - STAIR_WIDE_TILES : 0;
    if (c->dir == DIR_EAST || c->dir == DIR_WEST) { *x0 = c->x0; *x1 = c->x1; *z0 = c->z0 + off; *z1 = *z0 + STAIR_WIDE_TILES - 1; }
    else { *z0 = c->z0; *z1 = c->z1; *x0 = c->x0 + off; *x1 = *x0 + STAIR_WIDE_TILES - 1; }
}

// The i-th (0 to 2) tile just before the first step (head false) or just after the last one (head true), outside the hole.
static inline void FgStack_EndTile(const Connector *c, bool head, int i, int *x, int *z)
{
    int x0, z0, x1, z1;
    FgStack_StairTiles(c, &x0, &z0, &x1, &z1);
    switch (c->dir) {
        case DIR_EAST:  *x = head ? x1 + 1 : x0 - 1; *z = z0 + i; break;
        case DIR_WEST:  *x = head ? x0 - 1 : x1 + 1; *z = z0 + i; break;
        case DIR_SOUTH: *z = head ? z1 + 1 : z0 - 1; *x = x0 + i; break;
        default:        *z = head ? z0 - 1 : z1 + 1; *x = x0 + i; break;
    }
}

// May a hole go here? Far enough inside the zone, far enough from the other holes, and outside the open discs of the approaches.
static inline bool FgStack_GroundOk(const FgGround *g, const Connector *c)
{
    const FloorMap *f = g->f;
    for (int z = c->z0; z <= c->z1; ++z)
        for (int x = c->x0; x <= c->x1; ++x) if (f->grid[z][x].type != TILE_FLOOR) return false;
    int x0, z0, x1, z1;
    FgStack_StairTiles(c, &x0, &z0, &x1, &z1);
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) if (g->prot[z][x]) return false;
    for (int i = 0; i < STAIR_WIDE_TILES; ++i) {
        int x, z;
        FgStack_EndTile(c, false, i, &x, &z);
        if (x < 0 || z < 0 || x >= f->w || z >= f->h || f->grid[z][x].type != TILE_FLOOR) return false;
    }
    return true;
}

static inline bool FgStack_HoleOk(const Stack *s, const Connector *c, int keep[2][2], int keepRadius, const FgGround *g)
{
    const int m = FgStack_Margin(s);
    if (c->x0 < s->x0 + m || c->x1 > s->x1 - m) return false;
    if (c->z0 < s->z0 + m || c->z1 > s->z1 - m) return false;
    if (g) {                                                       // the stair stands on one side of the hole, chosen later: one of the two must do
        Connector t = *c;
        t.side = 0; const bool a = FgStack_GroundOk(g, &t);
        t.side = 1; const bool b = FgStack_GroundOk(g, &t);
        if (!a && !b) return false;
    }
    for (int i = 0; i < s->connectorCount; ++i) {
        const Connector *o = &s->conn[i];
        if (c->x0 <= o->x1 + FG_HOLE_GAP && o->x0 <= c->x1 + FG_HOLE_GAP && c->z0 <= o->z1 + FG_HOLE_GAP && o->z0 <= c->z1 + FG_HOLE_GAP) return false;
    }
    for (int i = 0; i < 2; ++i) {
        const int px = keep[i][0], pz = keep[i][1];
        const int nx = px < c->x0 ? c->x0 : (px > c->x1 ? c->x1 : px), nz = pz < c->z0 ? c->z0 : (pz > c->z1 ? c->z1 : pz);
        if ((nx - px) * (nx - px) + (nz - pz) * (nz - pz) <= keepRadius * keepRadius) return false;
    }
    return true;
}

// One connector from level `from`, picked evenly among every place that is allowed. false when there is none.
static inline bool FgStack_Place(Stack *s, int from, int keep[2][2], int keepRadius, FgPcg32 *rng, const FgGround *g)
{
    if (s->connectorCount >= CONNECTORS_MAX) return false;
    int pick = -1;
    for (int pass = 0; pass < 2; ++pass) {
        int seen = 0;
        for (int dir = 0; dir < 4; ++dir) {
            const bool alongX = dir == DIR_EAST || dir == DIR_WEST;
            const int w = alongX ? STAIR_RUN_TILES : HOLE_WIDE_TILES, h = alongX ? HOLE_WIDE_TILES : STAIR_RUN_TILES;
            for (int z = s->z0; z + h - 1 <= s->z1; ++z)
                for (int x = s->x0; x + w - 1 <= s->x1; ++x) {
                    Connector c = { (uint8_t)x, (uint8_t)z, (uint8_t)(x + w - 1), (uint8_t)(z + h - 1), (uint8_t)dir, 0, (uint8_t)from };
                    if (!FgStack_HoleOk(s, &c, keep, keepRadius, g)) continue;
                    if (pass == 1 && seen == pick) {
                        c.side = (uint8_t)FgRng_Int(rng, 0, 1);
                        if (g && !FgStack_GroundOk(g, &c)) c.side = (uint8_t)(1 - c.side);        // (one draw either way)
                        s->conn[s->connectorCount++] = c;
                        return true;
                    }
                    ++seen;
                }
        }
        if (pass == 0) { if (seen == 0) return false; pick = FgRng_Int(rng, 0, seen - 1); }
    }
    return false;
}

// Places the connectors for up to `levels` levels with up to `holes` holes in each deck. Every pair of levels gets its first one
// before any pair gets a second. Returns the levels achieved, or 0 when not even two fit.
// The rectangle (x0, z0) to (x1, z1) of zone zi, with margin 0 (a whole zone) or MEZZ_MARGIN_TILES (a mezzanine, with `g` the ground to check).
static inline int FgStack_PlanRect(Stack *s, int zi, int x0, int z0, int x1, int z1, int margin, int levels, int holes, int keep[2][2], int keepRadius, FgPcg32 *rng, const FgGround *g)
{
    memset(s, 0, sizeof *s);
    s->zone = (uint8_t)zi;
    s->x0 = (uint8_t)x0; s->z0 = (uint8_t)z0; s->x1 = (uint8_t)x1; s->z1 = (uint8_t)z1;
    s->margin = (uint8_t)margin;
    int got = 1;
    for (int p = 0; p < levels - 1; ++p) { if (!FgStack_Place(s, p, keep, keepRadius, rng, g)) break; ++got; }
    if (got < 2) return 0;
    for (int p = 0; p < got - 1; ++p)
        for (int e = 1; e < holes; ++e)
            if (!FgStack_Place(s, p, keep, keepRadius, rng, g)) break;
    s->levels = (uint8_t)got;
    return got;
}

static inline int FgStack_Plan(Stack *s, const Zone *q, int zi, int levels, int holes, int keep[2][2], int keepRadius, FgPcg32 *rng)
{
    return FgStack_PlanRect(s, zi, q->x0, q->z0, q->x1, q->z1, 0, levels, holes, keep, keepRadius, rng, NULL);
}

// The pillar lattice: pillars run through every level.
static inline bool FgStack_Pillar(const Stack *s, int x, int z)
{
    const int m = FgStack_Margin(s);
    const int dx = x - (s->x0 + m), dz = z - (s->z0 + m);
    if (dx < 0 || dz < 0 || x > s->x1 - m || z > s->z1 - m) return false;
    if (dx % FG_PILLAR_PITCH != 0 || dz % FG_PILLAR_PITCH != 0) return false;
    for (int i = 0; i < s->connectorCount; ++i) {
        const Connector *c = &s->conn[i];
        if (x >= c->x0 - FG_PILLAR_LANE && x <= c->x1 + FG_PILLAR_LANE && z >= c->z0 - FG_PILLAR_LANE && z <= c->z1 + FG_PILLAR_LANE) return false;
    }
    return true;
}

static inline uint8_t *FgStack_Cell(Stack *s, int level, int x, int z) { return &s->deck[level - 1][(z - s->z0) * STACK_SIDE_MAX + (x - s->x0)]; }
static inline int FgStack_CellAt(const Stack *s, int level, int x, int z) { return s->deck[level - 1][(z - s->z0) * STACK_SIDE_MAX + (x - s->x0)]; }

// Cover on a deck keeps the same lanes as on the ground: FG_LANE_TILES from the border and from every other piece, and 2 from a hole
// (so the tiles at the head and the foot of a stair stay clear).
static inline bool FgStack_CoverOk(const Stack *s, int level, int x, int z)
{
    if (x < s->x0 + FG_LANE_TILES || x > s->x1 - FG_LANE_TILES || z < s->z0 + FG_LANE_TILES || z > s->z1 - FG_LANE_TILES) return false;
    for (int i = 0; i < s->connectorCount; ++i) {
        const Connector *c = &s->conn[i];
        if (x >= c->x0 - 2 && x <= c->x1 + 2 && z >= c->z0 - 2 && z <= c->z1 + 2) return false;
    }
    for (int dz = -FG_LANE_TILES; dz <= FG_LANE_TILES; ++dz)
        for (int dx = -FG_LANE_TILES; dx <= FG_LANE_TILES; ++dx) {
            const int nx = x + dx, nz = z + dz;
            if (nx < s->x0 || nx > s->x1 || nz < s->z0 || nz > s->z1) continue;
            if (FgStack_CellAt(s, level, nx, nz) >= DECK_PILLAR) return false;
        }
    return true;
}

// Fills the decks: the pillars that stand on level 0 (read back from the grid), the holes, then cover clusters.
static inline void FgStack_Decks(FloorMap *f, FgPcg32 *rng)
{
    Stack *s = &f->stack;
    const int w = s->x1 - s->x0 + 1, h = s->z1 - s->z0 + 1;
    memset(s->deck, 0, sizeof s->deck);
    for (int k = 1; k < s->levels; ++k)
        for (int z = s->z0; z <= s->z1; ++z)
            for (int x = s->x0; x <= s->x1; ++x)
                if (FgStack_Pillar(s, x, z) && f->grid[z][x].type == TILE_WALL) *FgStack_Cell(s, k, x, z) = DECK_PILLAR;
    for (int i = 0; i < s->connectorCount; ++i) {
        const Connector *c = &s->conn[i];
        for (int z = c->z0; z <= c->z1; ++z)
            for (int x = c->x0; x <= c->x1; ++x) *FgStack_Cell(s, c->from + 1, x, z) = DECK_HOLE;
    }
    for (int k = 1; k < s->levels; ++k) {
        const int want = 1 + w * h / 90;
        int made = 0;
        for (int t = 0; t < 40 + 20 * want && made < want; ++t) {
            FgCluster cl;
            FgCluster_Roll(rng, &cl);
            const int px = FgRng_Int(rng, s->x0, s->x1), pz = FgRng_Int(rng, s->z0, s->z1);
            bool ok = true;
            for (int i = 0; ok && i < cl.n; ++i) ok = FgStack_CoverOk(s, k, px + cl.cell[i].dx, pz + cl.cell[i].dz);
            if (!ok) continue;
            for (int i = 0; i < cl.n; ++i) *FgStack_Cell(s, k, px + cl.cell[i].dx, pz + cl.cell[i].dz) = cl.cls == COVER_LOW ? DECK_LOW : DECK_MID;
            ++made;
        }
    }
}

// Can a walker on level 0 stand on this tile? (A connector stair is climbed, not walked across.)
static inline bool FgStack_Ground(const FloorMap *f, int x, int z)
{
    if (x < 0 || z < 0 || x >= f->w || z >= f->h) return false;
    return f->grid[z][x].type != TILE_WALL && !(f->grid[z][x].flags & CELL_STAIR);
}

// NULL when the stacked zone is sound: the holes are where they may be, every stair stands on something and has its stair tiles
// marked, every pair of levels is joined, and from the zone's openings every deck tile of every level can be reached.
static inline const char *FgStack_Error(const FloorMap *f)
{
    const Stack *s = &f->stack;
    if (s->levels < 2 || s->levels > LEVELS_MAX) return "the number of levels is out of range";
    if (s->zone >= f->zoneCount) return "the stacked zone does not exist";
    const Zone *q = &f->zones[s->zone];
    if (q->kind != ZONE_NORMAL || q->fill != ZONE_FILL_ATRIUM) return "the stacked zone is not an atrium";
    const int margin = FgStack_Margin(s);
    if (s->margin != 0 && s->margin != MEZZ_MARGIN_TILES) return "a stack has an unknown margin";
    if (s->margin == 0) {
        if (q->x0 != s->x0 || q->z0 != s->z0 || q->x1 != s->x1 || q->z1 != s->z1) return "the stack and its zone differ";
        if (!FgStack_ZoneFits(q)) return "the stacked zone is too small or too large";
    } else {                                                        // a mezzanine: a rectangle inside the zone, clear of every place built in it
        if (s->x0 < q->x0 || s->z0 < q->z0 || s->x1 > q->x1 || s->z1 > q->z1) return "a mezzanine reaches out of its zone";
        const int w = s->x1 - s->x0 + 1, h = s->z1 - s->z0 + 1, lo = w < h ? w : h, hi = w < h ? h : w;
        if (lo < FG_MEZZ_SHORT_MIN || hi < FG_MEZZ_LONG_MIN || w > STACK_SIDE_MAX || h > STACK_SIDE_MAX) return "a mezzanine is too small or too large";
        if (s->levels != 2) return "a mezzanine has more than two levels";
        for (int k = 0; k < f->socketCount; ++k) {                 // the rectangle clear of every built place; its ring only on a room's wall, never on a stair bay
            const Socket *o = &f->sockets[k];
            for (int z = s->z0 - 1; z <= s->z1 + 1; ++z)
                for (int x = s->x0 - 1; x <= s->x1 + 1; ++x) {
                    if (x < o->x0 || x > o->x1 || z < o->z0 || z > o->z1) continue;
                    const bool ring = x < s->x0 || x > s->x1 || z < s->z0 || z > s->z1;
                    if (!ring || o->kind == SOCKET_STAIRS || f->grid[z][x].type != TILE_WALL) return "a mezzanine overlaps a place built on the floor";
                }
        }
    }
    if (s->connectorCount < s->levels - 1 || s->connectorCount > CONNECTORS_MAX) return "too few connectors";
    int joined = 0;
    for (int i = 0; i < s->connectorCount; ++i) {
        const Connector *c = &s->conn[i];
        const bool alongX = c->dir == DIR_EAST || c->dir == DIR_WEST;
        if (c->dir > DIR_NORTH || c->side > 1 || c->from + 1 >= s->levels) return "a connector is malformed";
        if (c->x1 - c->x0 + 1 != (alongX ? STAIR_RUN_TILES : HOLE_WIDE_TILES) || c->z1 - c->z0 + 1 != (alongX ? HOLE_WIDE_TILES : STAIR_RUN_TILES)) return "a hole has the wrong size";
        if (c->x0 < s->x0 + margin || c->x1 > s->x1 - margin || c->z0 < s->z0 + margin || c->z1 > s->z1 - margin) return "a hole is too near the border";
        joined |= 1 << c->from;
        for (int j = 0; j < i; ++j) {
            const Connector *o = &s->conn[j];
            if (c->x0 <= o->x1 + FG_HOLE_GAP && o->x0 <= c->x1 + FG_HOLE_GAP && c->z0 <= o->z1 + FG_HOLE_GAP && o->z0 <= c->z1 + FG_HOLE_GAP) return "two holes are too close";
        }
        for (int z = c->z0; z <= c->z1; ++z)
            for (int x = c->x0; x <= c->x1; ++x) {
                if (FgStack_CellAt(s, c->from + 1, x, z) != DECK_HOLE) return "a hole is not open";
                if (c->from > 0 && FgStack_CellAt(s, c->from, x, z) != DECK_OPEN) return "a stair stands on nothing";
            }
        int x0, z0, x1, z1;
        FgStack_StairTiles(c, &x0, &z0, &x1, &z1);
        if (c->from == 0)
            for (int z = z0; z <= z1; ++z)
                for (int x = x0; x <= x1; ++x)
                    if (f->grid[z][x].type == TILE_WALL || !(f->grid[z][x].flags & CELL_STAIR)) return "a ground stair's tiles are not marked";
    }
    if (joined != (1 << (s->levels - 1)) - 1) return "two levels are not joined";
    for (int k = 1; k < s->levels; ++k)
        for (int z = s->z0; z <= s->z1; ++z)
            for (int x = s->x0; x <= s->x1; ++x)
                if (FgStack_CellAt(s, k, x, z) == DECK_HOLE) {
                    bool owned = false;
                    for (int i = 0; i < s->connectorCount; ++i) {
                        const Connector *c = &s->conn[i];
                        if (c->from == k - 1 && x >= c->x0 && x <= c->x1 && z >= c->z0 && z <= c->z1) owned = true;
                    }
                    if (!owned) return "a hole with no way back up";
                }

    // The flood: over the interior and its border, level by level, up and down the stairs.
    static uint8_t seen[LEVELS_MAX][FG_STACK_SPAN * FG_STACK_SPAN];
    static int queue[LEVELS_MAX * FG_STACK_SPAN * FG_STACK_SPAN];
    memset(seen, 0, sizeof seen);
    const int ox = s->x0 - 1, oz = s->z0 - 1, w = s->x1 - ox + 2, h = s->z1 - oz + 2;
    int head = 0, tail = 0;
    for (int z = 0; z < h; ++z)
        for (int x = 0; x < w; ++x)
            if ((x == 0 || z == 0 || x == w - 1 || z == h - 1) && FgStack_Ground(f, ox + x, oz + z)) {
                seen[0][z * FG_STACK_SPAN + x] = 1;
                queue[tail++] = z * FG_STACK_SPAN + x;
            }
    while (head < tail) {
        const int code = queue[head++];
        const int k = code / (FG_STACK_SPAN * FG_STACK_SPAN), rest = code % (FG_STACK_SPAN * FG_STACK_SPAN);
        const int x = ox + rest % FG_STACK_SPAN, z = oz + rest / FG_STACK_SPAN;
        int nk[4 + CONNECTORS_MAX], nx[4 + CONNECTORS_MAX], nz[4 + CONNECTORS_MAX], n = 0;
        static const int DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
        for (int d = 0; d < 4; ++d) { nk[n] = k; nx[n] = x + DX[d]; nz[n] = z + DZ[d]; ++n; }
        for (int i = 0; i < s->connectorCount; ++i) {
            const Connector *c = &s->conn[i];
            for (int e = 0; e < STAIR_WIDE_TILES; ++e) {
                int ax, az, bx, bz;
                FgStack_EndTile(c, false, e, &ax, &az);
                FgStack_EndTile(c, true, e, &bx, &bz);
                if (k == c->from && x == ax && z == az) { nk[n] = k + 1; nx[n] = bx; nz[n] = bz; ++n; break; }
                if (k == c->from + 1 && x == bx && z == bz) { nk[n] = k - 1; nx[n] = ax; nz[n] = az; ++n; break; }
            }
        }
        for (int i = 0; i < n; ++i) {
            const int cx = nx[i] - ox, cz = nz[i] - oz;
            if (cx < 0 || cz < 0 || cx >= w || cz >= h) continue;
            bool walk;
            if (nk[i] == 0) walk = FgStack_Ground(f, nx[i], nz[i]);
            else walk = nx[i] >= s->x0 && nx[i] <= s->x1 && nz[i] >= s->z0 && nz[i] <= s->z1 && FgStack_CellAt(s, nk[i], nx[i], nz[i]) == DECK_OPEN;
            if (!walk || seen[nk[i]][cz * FG_STACK_SPAN + cx]) continue;
            seen[nk[i]][cz * FG_STACK_SPAN + cx] = 1;
            queue[tail++] = nk[i] * (FG_STACK_SPAN * FG_STACK_SPAN) + cz * FG_STACK_SPAN + cx;
        }
    }
    for (int k = 1; k < s->levels; ++k)
        for (int z = s->z0; z <= s->z1; ++z)
            for (int x = s->x0; x <= s->x1; ++x)
                if (FgStack_CellAt(s, k, x, z) == DECK_OPEN && !seen[k][(z - oz) * FG_STACK_SPAN + (x - ox)]) return "a deck tile cannot be reached";
    return NULL;
}

#endif // FG_LEVELS_H
