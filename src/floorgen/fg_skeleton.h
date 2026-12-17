// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "fg_skeleton.h"
// ============================================================================
#ifndef FG_SKELETON_H
#define FG_SKELETON_H

// Stages 1 to 3 of the floor pipeline (docs/design/08, sections 5.2 to 5.4): the skeleton (a warped grid of rectangular zones), the
// zone graph (which zones are joined, and by which portals) and the sockets (start rooms, console, elevator). Integer only, no
// libm, like the rest of src/floorgen: every number here is the same on every machine. Nothing here touches a tile; the generator
// reads the zones, portals and sockets out of the FloorMap and stamps them (dungeon_generator.c).

#include <stdbool.h>
#include <stdint.h>

#include "../dungeon/dungeon_types.h"
#include "fg_recipe.h"
#include "fg_rng.h"
#include "fg_template.h"

#define FG_GRID_MAX 9                          // zones along one side of the grid, at most (a 128 floor has 7 by 7)
#define FG_ZONE_MIN_INTERIOR 8                 // no zone is narrower or lower than this inside
#define FG_FAIR_PERCENT 125                    // (round R1 to R4: the fairness of the floor-1 start rooms; round R5 has none, the spawn rooms are symmetric by construction)
#define FG_CORNER_ZONE_MIN 14                  // the grid's boundary nearest a corner is at least this far from it: the zone holds a 9 by 9 stair bay and a lane
#define FG_CENTRE_HALF 8                       // the middle cell of the grid reaches this far from the middle of the floor each way: room for the elevator and a spawn room
#define FG_EDGES_MAX 320
#define FG_SAFE_MIN_INTERIOR 13               // a safe zone is at least this big inside: its shop room (7 by 7) and the lane all round it

typedef struct {
    int cols, rows;
    int bx[FG_GRID_MAX + 1];                   // the wall columns: bx[0] = 0 (the west wall) ... bx[cols] = w - 1 (the east wall)
    int bz[FG_GRID_MAX + 1];                   // the wall rows: bz[0] = 0 (the north wall) ... bz[rows] = h - 1 (the south wall)
    int openCount;                             // the wall segments that merging two cells took away
    struct { uint8_t vertical, coord, lo, hi; } open[FG_GRID_MAX * FG_GRID_MAX];
} FgSkeleton;

// Zone graph state that outlives the stage: the walking distances between zones, for the fairness check.
typedef struct {
    int32_t dist[ZONES_MAX][ZONES_MAX];        // along the portals, in tiles between zone centres; a large number when not joined
    uint8_t degree[ZONES_MAX];                 // portals (edges) at each zone
} FgGraph;

static inline int FgIMin(int a, int b) { return a < b ? a : b; }
static inline int FgIMax(int a, int b) { return a > b ? a : b; }
static inline int FgIAbs(int a) { return a < 0 ? -a : a; }
static inline int FgIClamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ---- stage 1: the skeleton -------------------------------------------------------------------------------------------------------
// Round R5: the grid covers the whole floor (no east strip any more). An odd number of columns and of rows, about 16 tiles to a zone
// (floor((w - 2) / 16), made odd, 3 to 9), so that the middle cell is on the middle of the floor: the elevator stands in it and a spawn room
// stands against the edge in each of the four middle cells. The boundaries are moved a little (at most 3 tiles) but the one nearest each
// corner keeps FG_CORNER_ZONE_MIN tiles from it (the corner zone holds a stair bay) and the middle cell keeps FG_CENTRE_HALF tiles on each
// side of the middle. Now and then two neighbouring inner cells are merged into one zone; the corner cells, the edge cells and the middle
// cell never are. Fills f->zones and f->zoneCount. With `arena` (a boss floor) the whole hall is one zone: no grid, no merges.
static inline int FgGrid_Count(int size)
{
    int n = (size - 2) / 16;
    if ((n & 1) == 0) ++n;
    return FgIClamp(n, 3, FG_GRID_MAX);
}

// The boundaries of one axis: b[0] = 0 ... b[n] = size - 1. cornerMin keeps the first and last cell wide enough for a bay.
static inline void FgGrid_Axis(FgPcg32 *rng, int size, int n, int *b)
{
    const int span = size - 1, mid = size / 2, m = n / 2;
    b[0] = 0; b[n] = span;
    for (int i = 1; i < n; ++i) {
        int v = i * span / n + FgRng_Int(rng, -3, 3);
        int lo = b[i - 1] + FG_ZONE_MIN_INTERIOR + 1, hi = span - (FG_ZONE_MIN_INTERIOR + 1) * (n - i);
        if (i == 1)     lo = FgIMax(lo, FG_CORNER_ZONE_MIN);
        if (i == n - 1) hi = FgIMin(hi, span - FG_CORNER_ZONE_MIN);
        if (i == m)     hi = FgIMin(hi, mid - FG_CENTRE_HALF);
        if (i == m + 1) lo = FgIMax(lo, mid + FG_CENTRE_HALF);
        if (hi < lo) hi = lo;
        b[i] = FgIClamp(v, lo, hi);
    }
}

static inline void FgSkeleton_Build(FloorMap *f, FgPcg32 *rng, FgSkeleton *sk, bool arena)
{
    const int w = f->w, h = f->h;
    int cols = FgGrid_Count(w), rows = FgGrid_Count(h);
    if (arena) cols = rows = 1;
    sk->cols = cols;
    sk->rows = rows;
    if (arena) { sk->bx[0] = 0; sk->bx[1] = w - 1; sk->bz[0] = 0; sk->bz[1] = h - 1; }
    else { FgGrid_Axis(rng, w, cols, sk->bx); FgGrid_Axis(rng, h, rows, sk->bz); }

    // Merges: a cell with its right neighbour, or failing that the one below, in about one case in six, at most one per five cells; only inner
    // cells (not on the edge of the grid) and never the middle one.
    uint8_t used[FG_GRID_MAX][FG_GRID_MAX], mergeKind[FG_GRID_MAX][FG_GRID_MAX];   // mergeKind: 0 none, 1 with the right cell, 2 with the one below
    for (int r = 0; r < rows; ++r) for (int c = 0; c < cols; ++c) { used[r][c] = 0; mergeKind[r][c] = 0; }
    const int mergeMax = arena ? 0 : (cols * rows) / 5;
    int merges = 0;
    for (int r = 1; r < rows - 1 && merges < mergeMax; ++r)
        for (int c = 1; c < cols - 1 && merges < mergeMax; ++c) {
            if (used[r][c] || (r == rows / 2 && c == cols / 2)) continue;
            if (!FgRng_Chance(rng, 170)) continue;
            const bool rightOk = c + 1 < cols - 1 && !used[r][c + 1] && !(r == rows / 2 && c + 1 == cols / 2);
            const bool belowOk = r + 1 < rows - 1 && !used[r + 1][c] && !(r + 1 == rows / 2 && c == cols / 2);
            if (rightOk)      { used[r][c] = used[r][c + 1] = 1; mergeKind[r][c] = 1; ++merges; }
            else if (belowOk) { used[r][c] = used[r + 1][c] = 1; mergeKind[r][c] = 2; ++merges; }
        }

    // The zones, in raster order; a merged pair is one zone and leaves a gap in the wall between its cells.
    int count = 0;
    sk->openCount = 0;
    uint8_t covered[FG_GRID_MAX][FG_GRID_MAX];
    for (int r = 0; r < rows; ++r) for (int c = 0; c < cols; ++c) covered[r][c] = 0;
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            if (covered[r][c]) continue;
            Zone z;
            z.x0 = (uint8_t)(sk->bx[c] + 1); z.x1 = (uint8_t)(sk->bx[c + 1] - 1);
            z.z0 = (uint8_t)(sk->bz[r] + 1); z.z1 = (uint8_t)(sk->bz[r + 1] - 1);
            z.kind = ZONE_NORMAL; z.fill = ZONE_FILL_HALL;
            covered[r][c] = 1;
            if (mergeKind[r][c] == 1) {
                z.x1 = (uint8_t)(sk->bx[c + 2] - 1);
                covered[r][c + 1] = 1;
                sk->open[sk->openCount].vertical = 1; sk->open[sk->openCount].coord = (uint8_t)sk->bx[c + 1];
                sk->open[sk->openCount].lo = (uint8_t)(sk->bz[r] + 1); sk->open[sk->openCount].hi = (uint8_t)(sk->bz[r + 1] - 1);
                ++sk->openCount;
            } else if (mergeKind[r][c] == 2) {
                z.z1 = (uint8_t)(sk->bz[r + 2] - 1);
                covered[r + 1][c] = 1;
                sk->open[sk->openCount].vertical = 0; sk->open[sk->openCount].coord = (uint8_t)sk->bz[r + 1];
                sk->open[sk->openCount].lo = (uint8_t)(sk->bx[c] + 1); sk->open[sk->openCount].hi = (uint8_t)(sk->bx[c + 1] - 1);
                ++sk->openCount;
            }
            f->zones[count++] = z;
        }
    f->zoneCount = count;
}

// ---- stage 2: the zone graph -----------------------------------------------------------------------------------------------------
typedef struct { uint8_t a, b, vertical, coord, lo, hi; bool chosen; int16_t weight; int16_t hops; } FgEdge;

static inline int FgZoneCx(const Zone *z) { return ((int)z->x0 + (int)z->x1) / 2; }
static inline int FgZoneCz(const Zone *z) { return ((int)z->z0 + (int)z->z1) / 2; }

// The zones that share a border at least 3 tiles long, as candidate edges.
static inline int FgGraph_Candidates(const FloorMap *f, FgEdge *e)
{
    int n = 0;
    for (int a = 0; a < f->zoneCount; ++a)
        for (int b = a + 1; b < f->zoneCount && n < FG_EDGES_MAX; ++b) {
            const Zone *A = &f->zones[a], *B = &f->zones[b];
            int vertical = -1, coord = 0, lo = 0, hi = 0;
            if (A->x1 + 2 == B->x0 || B->x1 + 2 == A->x0) {
                coord = (A->x1 + 2 == B->x0) ? A->x1 + 1 : B->x1 + 1;
                lo = FgIMax(A->z0, B->z0); hi = FgIMin(A->z1, B->z1);
                if (hi - lo + 1 >= 3) vertical = 1;
            }
            if (vertical < 0 && (A->z1 + 2 == B->z0 || B->z1 + 2 == A->z0)) {
                coord = (A->z1 + 2 == B->z0) ? A->z1 + 1 : B->z1 + 1;
                lo = FgIMax(A->x0, B->x0); hi = FgIMin(A->x1, B->x1);
                if (hi - lo + 1 >= 3) vertical = 0;
            }
            if (vertical < 0) continue;
            e[n].a = (uint8_t)a; e[n].b = (uint8_t)b; e[n].vertical = (uint8_t)vertical;
            e[n].coord = (uint8_t)coord; e[n].lo = (uint8_t)lo; e[n].hi = (uint8_t)hi;
            e[n].chosen = false; e[n].weight = 0; e[n].hops = 0;
            ++n;
        }
    return n;
}

static inline int FgUfFind(uint8_t *p, int x) { while (p[x] != x) { p[x] = p[p[x]]; x = p[x]; } return x; }

// Bridges of the graph of the chosen edges (Tarjan's low-link method). Writes the edge indices to out[], returns how many.
typedef struct { const FgEdge *e; int n, zones; int low[ZONES_MAX], disc[ZONES_MAX]; int timer; int *out; int outN; } FgBridgeState;

static inline void FgBridgeDfs(FgBridgeState *s, int u, int parentEdge)
{
    s->disc[u] = s->low[u] = ++s->timer;
    for (int i = 0; i < s->n; ++i) {
        if (!s->e[i].chosen || i == parentEdge) continue;
        int v;
        if (s->e[i].a == u) v = s->e[i].b; else if (s->e[i].b == u) v = s->e[i].a; else continue;
        if (s->disc[v]) { if (s->disc[v] < s->low[u]) s->low[u] = s->disc[v]; }
        else {
            FgBridgeDfs(s, v, i);
            if (s->low[v] < s->low[u]) s->low[u] = s->low[v];
            if (s->low[v] > s->disc[u]) s->out[s->outN++] = i;
        }
    }
}

static inline int FgGraph_Bridges(const FgEdge *e, int n, int zones, int *out)
{
    FgBridgeState s;
    s.e = e; s.n = n; s.zones = zones; s.timer = 0; s.out = out; s.outN = 0;
    for (int i = 0; i < zones; ++i) s.disc[i] = s.low[i] = 0;
    for (int i = 0; i < zones; ++i) if (!s.disc[i]) FgBridgeDfs(&s, i, -1);
    return s.outN;
}

// The zones on one side of an edge that is left out: comp[i] = 1 for the zones reachable from `from` without it.
static inline void FgGraph_Side(const FgEdge *e, int n, int zones, int skipEdge, int from, uint8_t *comp)
{
    int stack[ZONES_MAX], sp = 0;
    for (int i = 0; i < zones; ++i) comp[i] = 0;
    comp[from] = 1; stack[sp++] = from;
    while (sp > 0) {
        const int u = stack[--sp];
        for (int i = 0; i < n; ++i) {
            if (!e[i].chosen || i == skipEdge) continue;
            int v;
            if (e[i].a == u) v = e[i].b; else if (e[i].b == u) v = e[i].a; else continue;
            if (!comp[v]) { comp[v] = 1; stack[sp++] = v; }
        }
    }
}

// Chooses the edges (a spanning tree, then loops, then whatever removes the bridges) and cuts a portal for each; writes
// f->portals and fills the graph's distances. `loops` is how many extra edges beyond the tree are wanted. Returns the portal count.
// Is every zone but `skip` still joined to the others by the chosen edges that do not touch `skip`?
static inline bool FgGraph_JoinedWithout(const FgEdge *e, int n, int zones, int skip)
{
    uint8_t parent[ZONES_MAX];
    for (int i = 0; i < zones; ++i) parent[i] = (uint8_t)i;
    for (int i = 0; i < n; ++i)
        if (e[i].chosen && e[i].a != skip && e[i].b != skip) parent[FgUfFind(parent, e[i].a)] = (uint8_t)FgUfFind(parent, e[i].b);
    int root = -1;
    for (int i = 0; i < zones; ++i) {
        if (i == skip) continue;
        const int r = FgUfFind(parent, i);
        if (root < 0) root = r; else if (r != root) return false;
    }
    return true;
}

// Does the zone hold a stair bay, a spawn room or the elevator? Known from the floor's size alone, so it can be asked before the sockets are
// given out (the safe zone is chosen first and never goes to such a zone: the bunker is a place of its own, round R5).
static inline bool FgZone_FixedSite(const FloorMap *f, int zi)
{
    const Zone *q = &f->zones[zi];
    const int w = f->w, h = f->h;
    int pts[9][2], n = 0;
    for (int c = 0; c < CORNERS; ++c) { int x0, z0, x1, z1; Bay_Block(w, h, c, &x0, &z0, &x1, &z1); pts[n][0] = (x0 + x1) / 2; pts[n][1] = (z0 + z1) / 2; ++n; }
    pts[n][0] = w / 2; pts[n][1] = 2;       ++n;
    pts[n][0] = w - 3; pts[n][1] = h / 2;   ++n;
    pts[n][0] = w / 2; pts[n][1] = h - 3;   ++n;
    pts[n][0] = 2;     pts[n][1] = h / 2;   ++n;
    for (int i = 0; i < n; ++i)
        if (pts[i][0] >= q->x0 && pts[i][0] <= q->x1 && pts[i][1] >= q->z0 && pts[i][1] <= q->z1) return true;
    return pts[0][0] < 0 || (w / 2 >= q->x0 && w / 2 <= q->x1 && h / 2 >= q->z0 && h / 2 <= q->z1);
}

// The safe zone (round R3): a normal zone at least FG_SAFE_MIN_INTERIOR inside each way, with two or more chosen edges, that is not a cut
// vertex (the rest of the floor stays joined without it), cut down to exactly two of them, its two gates, in a way that makes no new
// bridge. The zones are tried in a shuffled order from `rng`. Returns the zone, or -1 when none will do; the edges are cut in place.
static inline int FgGraph_PickSafe(const FloorMap *f, FgEdge *e, int n, FgPcg32 *rng)
{
    const int Z = f->zoneCount;
    int order[ZONES_MAX], oc = 0;
    for (int i = 0; i < Z; ++i) {
        const Zone *q = &f->zones[i];
        if (q->kind != ZONE_NORMAL || q->x1 - q->x0 + 1 < FG_SAFE_MIN_INTERIOR || q->z1 - q->z0 + 1 < FG_SAFE_MIN_INTERIOR || FgZone_FixedSite(f, i)) continue;
        int chosen = 0;
        for (int k = 0; k < n; ++k) if (e[k].chosen && (e[k].a == i || e[k].b == i)) ++chosen;
        if (chosen >= 2) order[oc++] = i;
    }
    for (int i = oc - 1; i > 0; --i) { const int j = FgRng_Int(rng, 0, i); const int t = order[i]; order[i] = order[j]; order[j] = t; }
    int before[FG_EDGES_MAX];
    const int bridgesBefore = FgGraph_Bridges(e, n, Z, before);
    for (int oi = 0; oi < oc; ++oi) {
        const int s = order[oi];
        if (!FgGraph_JoinedWithout(e, n, Z, s)) continue;
        bool backup[FG_EDGES_MAX];
        int inc[FG_EDGES_MAX], ic = 0;
        for (int k = 0; k < n; ++k) { backup[k] = e[k].chosen; if (e[k].chosen && (e[k].a == s || e[k].b == s)) inc[ic++] = k; }
        const int keepA = FgRng_Int(rng, 0, ic - 1);
        int keepB = FgRng_Int(rng, 0, ic - 2);
        if (keepB >= keepA) ++keepB;
        for (int k = 0; k < ic; ++k) if (k != keepA && k != keepB) e[inc[k]].chosen = false;
        int after[FG_EDGES_MAX];
        if (FgGraph_Bridges(e, n, Z, after) <= bridgesBefore) return s;
        for (int k = 0; k < n; ++k) e[k].chosen = backup[k];
    }
    return -1;
}

static inline int FgGraph_Build(FloorMap *f, FgPcg32 *rng, int loops, FgGraph *g, FgPcg32 *safeRng)
{
    FgEdge e[FG_EDGES_MAX];
    const int Z = f->zoneCount;
    const int n = FgGraph_Candidates(f, e);
    for (int i = 0; i < n; ++i) e[i].weight = (int16_t)FgRng_Int(rng, 1, 100);

    // Kruskal: the edges by (weight, index), joined unless they close a cycle.
    int order[FG_EDGES_MAX];
    for (int i = 0; i < n; ++i) order[i] = i;
    for (int i = 1; i < n; ++i) {                                  // insertion sort, stable by construction
        const int v = order[i];
        int j = i - 1;
        while (j >= 0 && (e[order[j]].weight > e[v].weight)) { order[j + 1] = order[j]; --j; }
        order[j + 1] = v;
    }
    uint8_t parent[ZONES_MAX];
    for (int i = 0; i < Z; ++i) parent[i] = (uint8_t)i;
    for (int k = 0; k < n; ++k) {
        const int i = order[k];
        const int ra = FgUfFind(parent, e[i].a), rb = FgUfFind(parent, e[i].b);
        if (ra != rb) { parent[ra] = (uint8_t)rb; e[i].chosen = true; }
    }

    // Hops in the tree between the two ends of every edge left out; the edges far apart in the tree make the best loops.
    static int16_t hop[ZONES_MAX][ZONES_MAX];                      // static: 36 KB as ints on the stack would be over half of the web build's 64 KB
    for (int s = 0; s < Z; ++s) {
        for (int i = 0; i < Z; ++i) hop[s][i] = -1;
        int queue[ZONES_MAX], head = 0, tail = 0;
        hop[s][s] = 0; queue[tail++] = s;
        while (head < tail) {
            const int u = queue[head++];
            for (int i = 0; i < n; ++i) {
                if (!e[i].chosen) continue;
                int v;
                if (e[i].a == u) v = e[i].b; else if (e[i].b == u) v = e[i].a; else continue;
                if (hop[s][v] < 0) { hop[s][v] = (int16_t)(hop[s][u] + 1); queue[tail++] = v; }
            }
        }
    }
    for (int i = 0; i < n; ++i) e[i].hops = (int16_t)(e[i].chosen ? 0 : FgIMax(hop[e[i].a][e[i].b], 0));

    // The loop candidates: the edges left out, far apart in the tree first (ties: lighter, then lower index).
    int cand[FG_EDGES_MAX], cn = 0;
    for (int i = 0; i < n; ++i) if (!e[i].chosen) cand[cn++] = i;
    for (int i = 1; i < cn; ++i) {
        const int v = cand[i];
        int j = i - 1;
        while (j >= 0 && (e[cand[j]].hops < e[v].hops || (e[cand[j]].hops == e[v].hops && e[cand[j]].weight > e[v].weight))) { cand[j + 1] = cand[j]; --j; }
        cand[j + 1] = v;
    }
    int added = 0;
    for (int k = 0; k < cn && added < loops; ++k) { e[cand[k]].chosen = true; ++added; }

    // No bridge may be left that something can cover: a team must never be shut in a room with one door.
    for (int iter = 0; iter < 64; ++iter) {
        int bridges[FG_EDGES_MAX];
        const int nb = FgGraph_Bridges(e, n, Z, bridges);
        if (nb == 0) break;
        bool fixed = false;
        for (int bi = 0; bi < nb && !fixed; ++bi) {
            uint8_t side[ZONES_MAX];
            FgGraph_Side(e, n, Z, bridges[bi], e[bridges[bi]].a, side);
            for (int k = 0; k < cn; ++k) {
                const int i = cand[k];
                if (e[i].chosen) continue;
                if (side[e[i].a] != side[e[i].b]) { e[i].chosen = true; fixed = true; break; }
            }
        }
        if (!fixed) break;
    }

    // The safe zone, when the recipe asked for one (safeRng is not NULL): cut down to its two gates.
    int safe = -1;
    f->safeZone = 0;
    if (safeRng) { safe = FgGraph_PickSafe(f, e, n, safeRng); if (safe >= 0) f->safeZone = safe + 1; }

    // The portals: three to five tiles wide, at least two tiles from the ends of the border where it is long enough, two on a long one
    // (one only at the safe zone, which has exactly two gates).
    int pc = 0;
    for (int i = 0; i < n && pc < PORTALS_MAX - 1; ++i) {
        if (!e[i].chosen) continue;
        const int lo = e[i].lo, hi = e[i].hi, L = hi - lo + 1;
        const int count = (L >= 14 && pc < PORTALS_MAX - 2 && e[i].a != safe && e[i].b != safe) ? 2 : 1;
        int segLo = lo + 2, segHi = hi - 2;
        if (segHi - segLo + 1 < 3) { segLo = lo; segHi = hi; }
        for (int k = 0; k < count; ++k) {
            int a = segLo, b = segHi;
            if (count == 2) { const int mid = (segLo + segHi) / 2; if (k == 0) b = mid; else a = mid + 1; }
            int width = FgRng_Int(rng, 3, 5);
            if (width > b - a + 1) width = b - a + 1;
            if (width < 3) { a = lo; b = hi; width = 3; }
            const int start = a + FgRng_Int(rng, 0, (b - a + 1) - width);
            Portal *p = &f->portals[pc++];
            p->a = e[i].a; p->b = e[i].b; p->vertical = e[i].vertical; p->pad = 0;
            if (e[i].vertical) { p->x0 = p->x1 = e[i].coord; p->z0 = (uint8_t)start; p->z1 = (uint8_t)(start + width - 1); }
            else               { p->z0 = p->z1 = e[i].coord; p->x0 = (uint8_t)start; p->x1 = (uint8_t)(start + width - 1); }
        }
    }
    f->portalCount = pc;

    // Distances along the portals (Floyd-Warshall on at most 96 zones): between zone centres, in tiles.
    for (int i = 0; i < Z; ++i) { g->degree[i] = 0; for (int j = 0; j < Z; ++j) g->dist[i][j] = (i == j) ? 0 : 1000000; }
    for (int i = 0; i < n; ++i) {
        if (!e[i].chosen) continue;
        const int a = e[i].a, b = e[i].b;
        const int d = FgIAbs(FgZoneCx(&f->zones[a]) - FgZoneCx(&f->zones[b])) + FgIAbs(FgZoneCz(&f->zones[a]) - FgZoneCz(&f->zones[b]));
        if (d < g->dist[a][b]) { g->dist[a][b] = g->dist[b][a] = d; }
        ++g->degree[a]; ++g->degree[b];
    }
    for (int k = 0; k < Z; ++k)
        for (int i = 0; i < Z; ++i)
            for (int j = 0; j < Z; ++j)
                if (g->dist[i][k] + g->dist[k][j] < g->dist[i][j]) g->dist[i][j] = g->dist[i][k] + g->dist[k][j];
    return pc;
}

// ---- stage 3: the sockets ----------------------------------------------------------------------------------------------------------
static inline int FgZoneAt(const FloorMap *f, int x, int z)
{
    for (int i = 0; i < f->zoneCount; ++i) {
        const Zone *q = &f->zones[i];
        if (x >= q->x0 && x <= q->x1 && z >= q->z0 && z <= q->z1) return i;
    }
    return -1;
}

static inline void FgAddSocket(FloorMap *f, int kind, int zone, int x0, int z0, int x1, int z1, int slot, int dir)
{
    if (f->socketCount >= SOCKETS_MAX) return;
    Socket *s = &f->sockets[f->socketCount++];
    s->kind = (uint8_t)kind; s->zone = (uint8_t)zone; s->x0 = (uint8_t)x0; s->z0 = (uint8_t)z0; s->x1 = (uint8_t)x1; s->z1 = (uint8_t)z1;
    s->slot = (uint8_t)slot; s->dir = (uint8_t)dir;
}

// The sockets of rooms (round R3): the safe zone, then mission sites (large, medium, small) and special rooms as the recipe asks. Each goes
// to the zone, of those with room for one of its templates and no other room, that is farthest from the console, the starts and the rooms
// already given out. The footprint is left empty: the generator stamps a template in the zone and fills it in. Fewer than asked is fine.
static inline void FgSockets_Rooms(FloorMap *f, const FgGraph *g, const FgRecipe *rec, const FgTemplateSet *tpls, const int *startZone, int starts)
{
    if (f->safeZone > 0) {
        const Zone *q = &f->zones[f->safeZone - 1];
        FgAddSocket(f, SOCKET_SAFE, f->safeZone - 1, q->x0, q->z0, q->x1, q->z1, 255, 0);
    }
    const int kinds[4] = { SOCKET_MISSION_L, SOCKET_MISSION_M, SOCKET_MISSION_S, SOCKET_SPECIAL };
    const int counts[4] = { rec->missionL, rec->missionM, rec->missionS, rec->special };
    for (int ki = 0; ki < 4; ++ki)
        for (int c = 0; c < counts[ki]; ++c) {
            int best = -1, bestScore = -1;
            for (int i = 0; i < f->zoneCount; ++i) {
                const Zone *q = &f->zones[i];
                if (q->kind != ZONE_NORMAL || i == f->safeZone - 1) continue;
                const int zw = q->x1 - q->x0 + 1, zh = q->z1 - q->z0 + 1;
                if (!FgTemplates_Any(tpls, kinds[ki] - 3, f->floorNumber, zw, zh)) continue;
                bool busy = false;
                int score = 1 << 30;
                for (int k = 0; k < f->socketCount; ++k) {
                    const Socket *sk = &f->sockets[k];
                    if (sk->zone == i) { busy = true; break; }
                    if (g->dist[i][sk->zone] < score) score = g->dist[i][sk->zone];
                }
                for (int s = 0; s < starts; ++s) if (startZone[s] == i) busy = true;
                if (busy) continue;
                if (score == (1 << 30)) score = 0;
                if (score > bestScore) { bestScore = score; best = i; }
            }
            if (best < 0) break;
            FgAddSocket(f, kinds[ki], best, 0, 0, 0, 0, 255, 0);
        }
}

// ---- round R5: where the fixed things stand ------------------------------------------------------------------------------------
// The four spawn rooms stand against the middle of the four edges, always in the same place (index 0 north, 1 east, 2 south, 3 west), 9 long by
// 5 deep, the door in the long side that faces in. The four stair bays are the corners. The elevator is the 5 by 5 block on the middle of the
// floor (not on a boss floor, where the boss stands in the middle). The console and the generator are 3 by 3 and go where a zone has room.
static inline void FgSpawnRoom_Rect(int w, int h, int room, int *x0, int *z0, int *x1, int *z1, int *dir)
{
    const int cx = w / 2, cz = h / 2, L = SPAWN_LONG_TILES / 2;      // 4
    switch (room) {
        case 0:  *x0 = cx - L; *x1 = cx + L; *z0 = 0;                    *z1 = SPAWN_DEEP_TILES - 1;           *dir = DIR_SOUTH; break;
        case 1:  *x0 = w - SPAWN_DEEP_TILES; *x1 = w - 1; *z0 = cz - L;  *z1 = cz + L;                         *dir = DIR_WEST;  break;
        case 2:  *x0 = cx - L; *x1 = cx + L; *z0 = h - SPAWN_DEEP_TILES; *z1 = h - 1;                          *dir = DIR_NORTH; break;
        default: *x0 = 0; *x1 = SPAWN_DEEP_TILES - 1; *z0 = cz - L;      *z1 = cz + L;                         *dir = DIR_EAST;  break;
    }
}

// Is the rectangle (grown by `margin` tiles) clear of every socket already given out and of every portal (grown by 1)? The doors' lanes count.
static inline bool FgRect_Clear(const FloorMap *f, int x0, int z0, int x1, int z1, int margin)
{
    x0 -= margin; z0 -= margin; x1 += margin; z1 += margin;
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *k = &f->sockets[i];
        if (k->kind == 0 || k->kind == SOCKET_SAFE) continue;
        int a0 = k->x0, b0 = k->z0, a1 = k->x1, b1 = k->z1;
        if (FgSocket_HasRing(k->kind)) {
            int lx0, lz0, lx1, lz1;
            FgDoor_Lane(k, &lx0, &lz0, &lx1, &lz1);
            if (!(lx1 < x0 || x1 < lx0 || lz1 < z0 || z1 < lz0)) return false;
        }
        if (!(a1 < x0 || x1 < a0 || b1 < z0 || z1 < b0)) return false;
    }
    for (int i = 0; i < f->portalCount; ++i) {
        const Portal *p = &f->portals[i];
        if (!(p->x1 + 1 < x0 || x1 < p->x0 - 1 || p->z1 + 1 < z0 || z1 < p->z0 - 1)) return false;
    }
    return true;
}

// A 3 by 3 socket in zone `zone`: the place nearest the zone's middle (then in raster order) that is clear of everything with a margin of 1
// (and of every door's lane) and keeps 2 tiles from the zone's walls. False when the zone has none.
static inline bool FgPlace3x3(const FloorMap *f, int zone, int *outX, int *outZ)
{
    const Zone *q = &f->zones[zone];
    const int mx = FgZoneCx(q), mz = FgZoneCz(q);
    int best = 1 << 30, bx = 0, bz = 0;
    for (int z = q->z0 + 2; z <= q->z1 - 2; ++z)
        for (int x = q->x0 + 2; x <= q->x1 - 2; ++x) {
            const int d = FgIAbs(x - mx) + FgIAbs(z - mz);
            if (d >= best || !FgRect_Clear(f, x - 1, z - 1, x + 1, z + 1, 1)) continue;
            best = d; bx = x; bz = z;
        }
    if (best == 1 << 30) return false;
    *outX = bx; *outZ = bz;
    return true;
}

// Zones that hold a stair bay, a spawn room or the elevator: the console and the generator keep to the others where they can.
static inline bool FgZone_Special(const FloorMap *f, int zone)
{
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *k = &f->sockets[i];
        if (k->zone == zone && (k->kind == SOCKET_STAIRS || k->kind == SOCKET_SPAWN || k->kind == SOCKET_ELEVATOR)) return true;
    }
    return false;
}

// Gives a 3 by 3 socket of `kind` to the best zone: the one farthest (graph distance) from the zones in avoid[0..n), preferring ordinary zones
// and then ones with three or more portals. A zone with no room is passed over. Returns false when no zone can hold it.
static inline bool FgSockets_Place3x3(FloorMap *f, const FgGraph *g, int kind, const int *avoid, int nAvoid, int skipZone)
{
    const int safeZone = f->safeZone - 1;
    int bestZone = -1, bestScore = -1, bestX = 0, bestZ = 0;
    for (int pass = 0; pass < 3 && bestZone < 0; ++pass)
        for (int i = 0; i < f->zoneCount; ++i) {
            const Zone *q = &f->zones[i];
            if (q->kind != ZONE_NORMAL || i == safeZone || i == skipZone) continue;
            if (pass == 0 && (FgZone_Special(f, i) || g->degree[i] < 3)) continue;
            if (pass == 1 && FgZone_Special(f, i)) continue;
            int near = 1 << 30;
            for (int k = 0; k < nAvoid; ++k) if (g->dist[i][avoid[k]] < near) near = g->dist[i][avoid[k]];
            if (nAvoid == 0) near = 0;
            if (near <= bestScore) continue;
            int px, pz;
            if (!FgPlace3x3(f, i, &px, &pz)) continue;
            bestScore = near; bestZone = i; bestX = px; bestZ = pz;
        }
    if (bestZone < 0) return false;
    FgAddSocket(f, kind, bestZone, bestX - 1, bestZ - 1, bestX + 1, bestZ + 1, 0, 0);
    return true;
}

// The sockets of a floor, in this order: the four stair bays, the four spawn rooms, the elevator (not on a boss floor), the console, the
// generator, then the rooms the recipe asks for. Nothing here depends on the number of teams (the spawn rooms are always all four) and
// nothing is chosen for fairness: the layout is the same seen from every spawn room. Clears and fills f->sockets and f->consoleSet.
static inline bool FgSockets_Assign(FloorMap *f, FgPcg32 *rng, const FgGraph *g, int teams, int fairPercent, const FgRecipe *rec, const FgTemplateSet *tpls)
{
    (void)rng; (void)teams; (void)fairPercent;
    const int w = f->w, h = f->h;
    f->socketCount = 0; f->startCount = 0; f->consoleSet = false;
    for (int c = 0; c < CORNERS; ++c) {
        int x0, z0, x1, z1;
        Bay_Block(w, h, c, &x0, &z0, &x1, &z1);
        FgAddSocket(f, SOCKET_STAIRS, FgZoneAt(f, (x0 + x1) / 2, (z0 + z1) / 2), x0, z0, x1, z1, c, Bay_DoorDir(c));
    }
    int spawnZone[SPAWN_ROOMS];
    for (int r = 0; r < SPAWN_ROOMS; ++r) {
        int x0, z0, x1, z1, dir;
        FgSpawnRoom_Rect(w, h, r, &x0, &z0, &x1, &z1, &dir);
        spawnZone[r] = FgZoneAt(f, (x0 + x1) / 2, (z0 + z1) / 2);
        if (spawnZone[r] < 0) return false;
        FgAddSocket(f, SOCKET_SPAWN, spawnZone[r], x0, z0, x1, z1, r, dir);
    }
    if (rec->kind != FLOOR_KIND_BOSS) {
        static const uint8_t doorDir[4] = { DIR_SOUTH, DIR_EAST, DIR_NORTH, DIR_WEST };
        const int cx = w / 2, cz = h / 2, zone = FgZoneAt(f, cx, cz);
        if (zone < 0) return false;
        FgAddSocket(f, SOCKET_ELEVATOR, zone, cx - 2, cz - 2, cx + 2, cz + 2, 0, doorDir[f->floorNumber & 3]);
    }
    // The console: farthest from the spawn rooms; the generator: farthest from the console and the spawn rooms.
    int avoid[SPAWN_ROOMS + 1], na = 0;
    for (int r = 0; r < SPAWN_ROOMS; ++r) avoid[na++] = spawnZone[r];
    f->consoleSet = FgSockets_Place3x3(f, g, SOCKET_CONSOLE, avoid, na, -1);
    if (f->consoleSet) {
        int consoleZone = 0;
        for (int i = 0; i < f->socketCount; ++i) if (f->sockets[i].kind == SOCKET_CONSOLE) consoleZone = f->sockets[i].zone;
        avoid[na++] = consoleZone;
        if (rec->kind != FLOOR_KIND_BOSS) FgSockets_Place3x3(f, g, SOCKET_POWER, avoid, na, -1);          // no generator in the arena of a boss floor; the console's own zone is the last choice, not out of the question
    }
    FgSockets_Rooms(f, g, rec, tpls, spawnZone, 0);
    return true;
}

#endif
