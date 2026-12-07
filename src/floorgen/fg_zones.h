// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "fg_zones.h"
// ============================================================================
#ifndef FG_ZONES_H
#define FG_ZONES_H

#include <stdbool.h>

#include "../dungeon/dungeon_types.h"
#include "fg_cover.h"

// The plans of two more zone types (round R3, docs/design/08 section 8): a storage hall and an office block. Like the cubicle farm in
// fg_cover.h they only say what is on a tile; the generator checks that it fits and puts it on the map whole or not at all. Both keep
// MIN_CORRIDOR_TILES from the zone's border on every side. Header only and integer only.

// ---- storage: shelf rows (mid cover, so they hide a standing player and stop sight) across 3-tile aisles ------------------------------
// Rows of shelf one tile thick, 4 tiles apart (the aisle is 3 wide). Along a row, 7 tiles of shelf and a 3-tile gap to cross by, again and
// again; a stub of 1 or 2 tiles at the end is left out. The rows run along the longer side of the zone.
#define FG_SHELF_RUN   7
#define FG_SHELF_PERIOD 10
#define FG_SHELF_PITCH 4

typedef struct { bool alongX; int ux0, uz0, offA, offB, lenA, rows; } FgStorage;

static inline bool FgStorage_Plan(int x0, int z0, int w, int h, FgStorage *p)
{
    const int uw = w - 2 * MIN_CORRIDOR_TILES, uh = h - 2 * MIN_CORRIDOR_TILES;
    if (uw < 1 || uh < 1) return false;
    p->alongX = uw >= uh;
    const int A = p->alongX ? uw : uh, B = p->alongX ? uh : uw;
    const int rem = A % FG_SHELF_PERIOD;
    p->lenA = A - ((rem >= 1 && rem <= 2) ? rem : 0);
    if (p->lenA < 5) return false;
    p->rows = (B + (FG_SHELF_PITCH - 1)) / FG_SHELF_PITCH;
    if (p->rows < 1) return false;
    const int total = p->rows + (p->rows - 1) * (FG_SHELF_PITCH - 1);
    p->offA = (A - p->lenA) / 2;
    p->offB = (B - total) / 2;
    p->ux0 = x0 + MIN_CORRIDOR_TILES;
    p->uz0 = z0 + MIN_CORRIDOR_TILES;
    return true;
}

static inline int FgStorage_At(const FgStorage *p, int x, int z)
{
    const int a = (p->alongX ? x - p->ux0 : z - p->uz0) - p->offA;
    const int b = (p->alongX ? z - p->uz0 : x - p->ux0) - p->offB;
    if (a < 0 || a >= p->lenA || b < 0 || b % FG_SHELF_PITCH != 0 || b / FG_SHELF_PITCH >= p->rows) return 0;
    return (a % FG_SHELF_PERIOD) < FG_SHELF_RUN ? COVER_MID : 0;
}

// ---- offices: suites along a corridor spine, full walls with door gaps -----------------------------------------------------------------
// Across the block (c): 0 a back wall, 1 to 3 the suites (3 deep), 4 the door wall, 5 to 7 the corridor (3 wide); with room for it the
// same again on the other side of the corridor (8 the door wall, 9 to 11 suites, 12 a back wall). Along it (a): walls between the suites
// every 4 tiles, so a suite is 3 by 3 inside, with a one-tile door in the door wall in the middle of it. At least 2 suites to a row.
#define FG_OFFICE_PITCH 4
#define FG_OFFICE_ONE   8
#define FG_OFFICE_TWO   13

typedef struct { bool alongX, flip; int ux0, uz0, offA, offB, len, cross, sides; } FgOffices;

static inline bool FgOffices_Plan(int x0, int z0, int w, int h, bool flip, FgOffices *p)
{
    const int uw = w - 2 * MIN_CORRIDOR_TILES, uh = h - 2 * MIN_CORRIDOR_TILES;
    if (uw < 1 || uh < 1) return false;
    p->alongX = uw >= uh;
    const int A = p->alongX ? uw : uh, B = p->alongX ? uh : uw;
    const int k = (A - 1) / FG_OFFICE_PITCH;
    if (k < 2 || B < FG_OFFICE_ONE) return false;
    p->sides = B >= FG_OFFICE_TWO ? 2 : 1;
    p->cross = p->sides == 2 ? FG_OFFICE_TWO : FG_OFFICE_ONE;
    p->len = FG_OFFICE_PITCH * k + 1;
    p->flip = flip;
    p->offA = (A - p->len) / 2;
    p->offB = (B - p->cross) / 2;
    p->ux0 = x0 + MIN_CORRIDOR_TILES;
    p->uz0 = z0 + MIN_CORRIDOR_TILES;
    return true;
}

// 1 where a full wall stands on tile (x, z) of the block, 0 elsewhere.
static inline int FgOffices_At(const FgOffices *p, int x, int z)
{
    const int a = (p->alongX ? x - p->ux0 : z - p->uz0) - p->offA;
    int c = (p->alongX ? z - p->uz0 : x - p->ux0) - p->offB;
    if (a < 0 || a >= p->len || c < 0 || c >= p->cross) return 0;
    if (p->flip) c = p->cross - 1 - c;
    if (c == 0 || (p->sides == 2 && c == 12)) return 1;                                     // a back wall
    if (c == 4 || (p->sides == 2 && c == 8)) return a % FG_OFFICE_PITCH == 2 ? 0 : 1;      // a door wall with a door in the middle of each suite
    if ((c >= 1 && c <= 3) || (p->sides == 2 && c >= 9 && c <= 11)) return a % FG_OFFICE_PITCH == 0 ? 1 : 0;   // the walls between the suites
    return 0;                                                                                // the corridor
}

#endif
