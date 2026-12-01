// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "fg_cover.h"
// ============================================================================
#ifndef FG_COVER_H
#define FG_COVER_H

#include <stdint.h>

#include "../dungeon/dungeon_types.h"
#include "fg_rng.h"

// Cover (docs/design/08, sections 5.5 and 8): the shapes of the cover clusters and the plan of a cubicle farm. Header only and integer only;
// nothing here touches a tile, the generator places what these make.

// Open tiles kept between a cover wall and any other wall (a lane is at least this wide), the same rule as MIN_CORRIDOR_TILES.
#define FG_LANE_TILES MIN_CORRIDOR_TILES

// ---- the cluster library -------------------------------------------------------------------------------------------------------
// A cluster is a few cover tiles of one class. The shapes are kept as rows of text ('#' is cover); every shape comes in 8 orientations
// (4 turns, each mirrored or not).
#define FG_CLUSTER_KINDS      6
#define FG_CLUSTER_ORIENTS    8
#define FG_CLUSTER_CELLS_MAX  8
#define FG_CLUSTER_SIDE_MAX   8     // the longest side of any shape

typedef struct { int8_t dx, dz; } FgCoverCell;
typedef struct { int w, h, n; FgCoverCell cell[FG_CLUSTER_CELLS_MAX]; uint8_t cls; } FgCluster;   // cls: COVER_LOW or COVER_MID

typedef struct { int w, h; const char *row[3]; int weight; } FgShape;

// segment of 3, segment of 5, an L, a pair with a two-tile gap, a U (a booth), a 2 by 2 island.
static const FgShape FG_SHAPES[FG_CLUSTER_KINDS] = {
    { 3, 1, { "###", 0, 0 }, 3 },
    { 5, 1, { "#####", 0, 0 }, 2 },
    { 3, 3, { "#..", "#..", "###" }, 2 },
    { 8, 1, { "###..###", 0, 0 }, 1 },
    { 3, 3, { "#.#", "#.#", "###" }, 2 },
    { 2, 2, { "##", "##", 0 }, 2 }
};
#define FG_SHAPE_WEIGHT_TOTAL 12

// Shape `kind` turned and mirrored as `orient` says (bit 0: swap the axes, bit 1: mirror x, bit 2: mirror z), as a list of cells from (0, 0).
static inline void FgCluster_Make(int kind, int orient, uint8_t cls, FgCluster *out)
{
    const FgShape *s = &FG_SHAPES[kind];
    out->n = 0;
    out->cls = cls;
    const bool swap = (orient & 1) != 0, mx = (orient & 2) != 0, mz = (orient & 4) != 0;
    out->w = swap ? s->h : s->w;
    out->h = swap ? s->w : s->h;
    for (int z = 0; z < s->h; ++z)
        for (int x = 0; x < s->w; ++x) {
            if (s->row[z][x] != '#') continue;
            int dx = swap ? z : x, dz = swap ? x : z;
            if (mx) dx = out->w - 1 - dx;
            if (mz) dz = out->h - 1 - dz;
            out->cell[out->n].dx = (int8_t)dx;
            out->cell[out->n].dz = (int8_t)dz;
            ++out->n;
        }
}

// One random cluster: the shape by weight, the orientation, and the class (a coin: low or mid).
static inline void FgCluster_Roll(FgPcg32 *rng, FgCluster *out)
{
    int pick = FgRng_Int(rng, 0, FG_SHAPE_WEIGHT_TOTAL - 1), kind = 0;
    while (pick >= FG_SHAPES[kind].weight) { pick -= FG_SHAPES[kind].weight; ++kind; }
    const int orient = FgRng_Int(rng, 0, FG_CLUSTER_ORIENTS - 1);
    const uint8_t cls = FgRng_Chance(rng, 500) ? COVER_MID : COVER_LOW;
    FgCluster_Make(kind, orient, cls, out);
}

// ---- the cubicle farm ----------------------------------------------------------------------------------------------------------
// Blocks of two rows of cubicles back to back across a 3-tile aisle, the open sides facing the aisle. A row is a back wall of `len`
// tiles (mid height) with a divider (low, or mid) every 3 tiles going 2 tiles towards the aisle, so a cubicle is 2 by 2 inside. Blocks
// are 3 tiles apart. The rows run along the longer side of the zone and the whole farm keeps FG_LANE_TILES from the zone's border.
//
//   row 0 (depth 0..2)   back at 0, dividers at 1 and 2     block depth FG_CUBICLE_BLOCK = 9
//   aisle (depth 3..5)
//   row 1 (depth 6..8)   back at 8, dividers at 6 and 7     the next block starts FG_CUBICLE_PITCH = 12 on
#define FG_CUBICLE_BLOCK 9
#define FG_CUBICLE_PITCH 12
#define FG_CUBICLE_BLOCKS_MAX 8

typedef struct {
    bool alongX;                 // the rows run along x
    int  usableX0, usableZ0;     // the zone's interior pulled in by FG_LANE_TILES on every side: the top left tile of it
    int  offA, offB;             // where the farm starts inside it (along the rows, across them)
    int  len;                    // the length of a row: 3 * cubicles + 1
    int  blocks;
} FgCubicle;

// Plans a farm for a zone interior of w by h tiles whose top left tile is (x0, z0). False when it does not fit (at least 2 cubicles to
// a row and one block).
static inline bool FgCubicle_Plan(int x0, int z0, int w, int h, FgCubicle *p)
{
    const int uw = w - 2 * FG_LANE_TILES, uh = h - 2 * FG_LANE_TILES;
    if (uw < 1 || uh < 1) return false;
    p->alongX = uw >= uh;
    const int A = p->alongX ? uw : uh, B = p->alongX ? uh : uw;
    const int k = (A - 1) / 3;
    if (k < 2 || B < FG_CUBICLE_BLOCK) return false;
    p->len = 3 * k + 1;
    p->blocks = 1 + (B - FG_CUBICLE_BLOCK) / FG_CUBICLE_PITCH;
    if (p->blocks > FG_CUBICLE_BLOCKS_MAX) p->blocks = FG_CUBICLE_BLOCKS_MAX;
    const int total = p->blocks * FG_CUBICLE_BLOCK + (p->blocks - 1) * (FG_CUBICLE_PITCH - FG_CUBICLE_BLOCK);
    p->offA = (A - p->len) / 2;
    p->offB = (B - total) / 2;
    p->usableX0 = x0 + FG_LANE_TILES;
    p->usableZ0 = z0 + FG_LANE_TILES;
    return true;
}

// The cover class on tile (x, z) of a farm, or 0 for none. `dividers[b]` is the class of block b's dividers.
static inline int FgCubicle_At(const FgCubicle *p, int x, int z, const uint8_t *dividers)
{
    const int a = (p->alongX ? x - p->usableX0 : z - p->usableZ0) - p->offA;
    int b = (p->alongX ? z - p->usableZ0 : x - p->usableX0) - p->offB;
    if (a < 0 || a >= p->len || b < 0) return 0;
    const int blk = b / FG_CUBICLE_PITCH;
    if (blk >= p->blocks) return 0;
    b %= FG_CUBICLE_PITCH;
    if (b >= FG_CUBICLE_BLOCK || (b >= 3 && b <= 5)) return 0;      // the lane between blocks, and the aisle
    if (b == 0 || b == 8) return COVER_MID;                         // a back wall
    return a % 3 == 0 ? dividers[blk] : 0;                          // a divider
}

#endif
