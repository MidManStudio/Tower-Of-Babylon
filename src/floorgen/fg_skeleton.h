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

#define FG_GRID_MAX 8                          // zones along one side of the grid, at most (a 128 floor has 7 by 8)
#define FG_ZONE_MIN_INTERIOR 8                 // no zone is narrower or lower than this inside
#define FG_FAIR_PERCENT 125                    // fairness: the farthest start may be this percent of the nearest, at most
#define FG_EDGES_MAX 320
#define FG_SAFE_MIN_INTERIOR 13               // a safe zone is at least this big inside: its shop room (7 by 7) and the lane all round it

typedef struct {
    int cols, rows;
    int bx[FG_GRID_MAX + 1];                   // the wall columns: bx[0] = 0 (the west wall) ... bx[cols] = w - 9 (the east strip's wall)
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
// About 16 tiles to a zone: round((w - 10) / 16) columns by round((h - 2) / 16) rows west of the east strip, the boundaries of the
// grid moved a little (at most 3 tiles), now and then two neighbouring cells merged into one zone, and the middle of the east
// strip as a zone of its own. Fills f->zones and f->zoneCount.
// With `arena` (a boss floor) the whole hall west of the strip is one zone: no grid, no merges.
static inline void FgSkeleton_Build(FloorMap *f, FgPcg32 *rng, FgSkeleton *sk, bool arena)
{
    const int w = f->w, h = f->h;
    int cols = (w - 10 + 8) / 16, rows = (h - 2 + 8) / 16;
    if (arena) cols = rows = 1;
    cols = FgIClamp(cols, 1, FG_GRID_MAX);
    rows = FgIClamp(rows, 1, FG_GRID_MAX);
    sk->cols = cols;
    sk->rows = rows;
    const int spanX = w - 9, spanZ = h - 1;
    sk->bx[0] = 0; sk->bx[cols] = spanX;
    for (int i = 1; i < cols; ++i) {
        const int nominal = i * spanX / cols + FgRng_Int(rng, -3, 3);
        sk->bx[i] = FgIClamp(nominal, sk->bx[i - 1] + FG_ZONE_MIN_INTERIOR + 1, spanX - (FG_ZONE_MIN_INTERIOR + 1) * (cols - i));
    }
    sk->bz[0] = 0; sk->bz[rows] = spanZ;
    for (int j = 1; j < rows; ++j) {
        const int nominal = j * spanZ / rows + FgRng_Int(rng, -3, 3);
        sk->bz[j] = FgIClamp(nominal, sk->bz[j - 1] + FG_ZONE_MIN_INTERIOR + 1, spanZ - (FG_ZONE_MIN_INTERIOR + 1) * (rows - j));
    }

    // Merges: a cell with its right neighbour, or failing that the one below, in about one case in six, at most one per five cells.
    uint8_t used[FG_GRID_MAX][FG_GRID_MAX], mergeKind[FG_GRID_MAX][FG_GRID_MAX];   // mergeKind: 0 none, 1 with the right cell, 2 with the one below
    for (int r = 0; r < rows; ++r) for (int c = 0; c < cols; ++c) { used[r][c] = 0; mergeKind[r][c] = 0; }
    const int mergeMax = (cols * rows) / 5;
    int merges = 0;
    for (int r = 0; r < rows && merges < mergeMax; ++r)
        for (int c = 0; c < cols && merges < mergeMax; ++c) {
            if (used[r][c]) continue;
            if (!FgRng_Chance(rng, 170)) continue;
            if (c + 1 < cols && !used[r][c + 1])      { used[r][c] = used[r][c + 1] = 1; mergeKind[r][c] = 1; ++merges; }
            else if (r + 1 < rows && !used[r + 1][c]) { used[r][c] = used[r + 1][c] = 1; mergeKind[r][c] = 2; ++merges; }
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
    // The middle of the east strip, between the two alcoves.
    Zone strip;
    strip.x0 = (uint8_t)(w - 8); strip.x1 = (uint8_t)(w - 2); strip.z0 = 9; strip.z1 = (uint8_t)(h - 10);
    strip.kind = ZONE_STRIP; strip.fill = ZONE_FILL_HALL;
    f->zones[count++] = strip;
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

// The safe zone (round R3): a normal zone at least FG_SAFE_MIN_INTERIOR inside each way, with two or more chosen edges, that is not a cut
// vertex (the rest of the floor stays joined without it), cut down to exactly two of them, its two gates, in a way that makes no new
// bridge. The zones are tried in a shuffled order from `rng`. Returns the zone, or -1 when none will do; the edges are cut in place.
static inline int FgGraph_PickSafe(const FloorMap *f, FgEdge *e, int n, FgPcg32 *rng)
{
    const int Z = f->zoneCount;
    int order[ZONES_MAX], oc = 0;
    for (int i = 0; i < Z; ++i) {
        const Zone *q = &f->zones[i];
        if (q->kind != ZONE_NORMAL || q->x1 - q->x0 + 1 < FG_SAFE_MIN_INTERIOR || q->z1 - q->z0 + 1 < FG_SAFE_MIN_INTERIOR) continue;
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

// One try at giving out the sockets, with the stream `rng`: start rooms (floor 1 only, one per team), then the console, then the elevator.
// The choice is made with fairness in mind rather than checked afterwards: a new start has to be within FG_FAIR_PERCENT percent of
// the starts already chosen in its walking distance to the up stairs (the farthest of those that are, from the starts so far, so the
// teams are apart), and the console is the zone, of those that keep every start within the same ratio of each other, that is as far
// from the starts as it can be. fairPercent is FG_FAIR_PERCENT, or something huge to take any choice (the fallback floor). Returns false when there is no such choice for as many starts as teams (two or more), in which case
// the caller tries again with the next stream; a single team always succeeds. Clears and fills f->sockets, f->startCount, f->consoleSet.
// Start rooms round a boss arena (round R3): all in the one zone, one per team up to 4, on the west edge, the north edge twice and the south
// edge, apart. There is no fairness to choose: every room looks at the same arena. Returns how many fit.
static inline int FgArena_Starts(FloorMap *f, FgPcg32 *rng, int teams, int zone)
{
    const Zone *q = &f->zones[zone];
    const int h = f->h, zw = q->x1 - q->x0 + 1;
    const int R = (q->x1 - START_ROOM_TILES) - (q->x0 + 1) + 1;            // the room's top-left x can be this many different tiles
    int placed = 0;
    for (int s = 0; s < FgIMin(teams, 4); ++s) {
        if (s == 0) {                                                       // west, near the middle of the wall
            const int lo = FgIClamp(h / 2 - 8, q->z0 + 1, q->z1 - START_ROOM_TILES), hi = FgIClamp(h / 2 - 1, lo, q->z1 - START_ROOM_TILES);
            const int zr = FgRng_Int(rng, lo, hi);
            FgAddSocket(f, SOCKET_START, zone, 0, zr, START_ROOM_TILES - 1, zr + START_ROOM_TILES - 1, s, DIR_EAST);
        } else {
            if (zw < 2 * START_ROOM_TILES + 8 || R < 20) break;
            const bool north = s == 1, left = s != 3;                       // slot 1 north-left, slot 2 south-left, slot 3 south-right
            const int a = left ? q->x0 + 1 : q->x0 + 1 + R / 2 + 5, b = left ? q->x0 + 1 + R / 2 - 5 : q->x1 - START_ROOM_TILES;
            if (b < a) break;
            const int xr = FgRng_Int(rng, a, b);
            if (north) FgAddSocket(f, SOCKET_START, zone, xr, 0, xr + START_ROOM_TILES - 1, START_ROOM_TILES - 1, s, DIR_SOUTH);
            else       FgAddSocket(f, SOCKET_START, zone, xr, h - START_ROOM_TILES, xr + START_ROOM_TILES - 1, h - 1, s, DIR_NORTH);
        }
        ++placed;
    }
    return placed;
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
                    if (sk->kind == SOCKET_ELEVATOR) continue;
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

static inline bool FgSockets_Assign(FloorMap *f, FgPcg32 *rng, const FgGraph *g, int teams, int fairPercent, const FgRecipe *rec, const FgTemplateSet *tpls)
{
    const int w = f->w, h = f->h;
    const FloorShell sh = FloorShell_Make(w, h);
    f->socketCount = 0; f->startCount = 0; f->consoleSet = false;
    const int zUp = FgZoneAt(f, sh.upApproachX, sh.upApproachZ), zDown = FgZoneAt(f, sh.downApproachX, sh.downApproachZ);

    int startZone[4];
    int starts = 0, wanted = 0;
    const int safeZone = f->safeZone - 1;
    if (rec->kind == FLOOR_KIND_BOSS && teams >= 1) {
        int az = -1;
        for (int i = 0; i < f->zoneCount; ++i) if (f->zones[i].kind == ZONE_NORMAL) { az = i; break; }
        if (az >= 0) {
            starts = FgArena_Starts(f, rng, teams, az);
            for (int s = 0; s < starts; ++s) startZone[s] = az;
            f->startCount = starts;
        }
    } else if (f->floorNumber == 1 && teams >= 1) {
        // Edge zones away from the stairs that are big enough for a 9 by 9 room and a lane in front of its door.
        int cand[ZONES_MAX], cn = 0;
        for (int i = 0; i < f->zoneCount; ++i) {
            const Zone *q = &f->zones[i];
            if (q->kind != ZONE_NORMAL || q->x1 == w - 10 || i == safeZone) continue;
            if (!(q->x0 == 1 || q->z0 == 1 || q->z1 == h - 2)) continue;
            if (q->x1 - q->x0 + 1 < START_ROOM_TILES + 2 || q->z1 - q->z0 + 1 < START_ROOM_TILES + 2) continue;
            cand[cn++] = i;
        }
        wanted = FgIMin(FgIMin(teams, 4), cn);
        if (wanted > 0) {
            startZone[starts++] = cand[FgRng_Int(rng, 0, cn - 1)];
            while (starts < wanted) {
                int best = -1, bestD = -1;
                for (int k = 0; k < cn; ++k) {
                    int taken = 0, fair = 1, nearest = 1 << 30;
                    const int dk = zUp >= 0 ? g->dist[cand[k]][zUp] : 0;
                    for (int s = 0; s < starts; ++s) {
                        if (startZone[s] == cand[k]) taken = 1;
                        const int ds = zUp >= 0 ? g->dist[startZone[s]][zUp] : 0;
                        if (dk * 100 > ds * fairPercent || ds * 100 > dk * fairPercent) fair = 0;
                        const int d = FgIAbs(FgZoneCx(&f->zones[cand[k]]) - FgZoneCx(&f->zones[startZone[s]])) + FgIAbs(FgZoneCz(&f->zones[cand[k]]) - FgZoneCz(&f->zones[startZone[s]]));
                        if (d < nearest) nearest = d;
                    }
                    if (!taken && fair && nearest > bestD) { bestD = nearest; best = cand[k]; }
                }
                if (best < 0) break;
                startZone[starts++] = best;
            }
            if (starts < wanted) return false;                      // no fair set of starts from this first one
        }
        for (int s = 0; s < starts; ++s) {
            const Zone *q = &f->zones[startZone[s]];
            if (q->x0 == 1) {                                       // the west edge: the room's west wall is the floor's own
                const int zr = FgRng_Int(rng, q->z0 + 1, q->z1 - START_ROOM_TILES);
                FgAddSocket(f, SOCKET_START, startZone[s], 0, zr, START_ROOM_TILES - 1, zr + START_ROOM_TILES - 1, s, DIR_EAST);
            } else if (q->z0 == 1) {                                // the north edge
                const int xr = FgRng_Int(rng, q->x0 + 1, q->x1 - START_ROOM_TILES);
                FgAddSocket(f, SOCKET_START, startZone[s], xr, 0, xr + START_ROOM_TILES - 1, START_ROOM_TILES - 1, s, DIR_SOUTH);
            } else {                                                // the south edge
                const int xr = FgRng_Int(rng, q->x0 + 1, q->x1 - START_ROOM_TILES);
                FgAddSocket(f, SOCKET_START, startZone[s], xr, h - START_ROOM_TILES, xr + START_ROOM_TILES - 1, h - 1, s, DIR_NORTH);
            }
        }
        f->startCount = starts;
    }

    // The console: not the stairs' zone (a boss floor's arena is the stairs' zone and the only one, so it is allowed there), not a start, with at least three portals where there is one; with starts, only a zone that
    // keeps them within the ratio of each other, and the one farthest from the nearest of them; with none, farthest from the arrival.
    {
        int best = -1, bestScore = -1;
        for (int pass = 0; pass < 2 && best < 0; ++pass)
            for (int i = 0; i < f->zoneCount; ++i) {
                const Zone *q = &f->zones[i];
                if (q->kind != ZONE_NORMAL || i == safeZone) continue;
                if (rec->kind != FLOOR_KIND_BOSS && (i == zUp || i == zDown)) continue;     // on a boss floor the one zone is the stairs' zone too
                int isStart = 0;
                for (int s = 0; s < starts; ++s) if (startZone[s] == i) isStart = 1;
                if (isStart && rec->kind != FLOOR_KIND_BOSS) continue;          // on a boss floor the one zone is both
                if (pass == 0 && g->degree[i] < 3) continue;
                if (q->x1 - q->x0 + 1 < 5 || q->z1 - q->z0 + 1 < 5) continue;
                int score;
                if (starts > 0) {
                    int lo = 1 << 30, hi = 0;
                    for (int s = 0; s < starts; ++s) { const int d = g->dist[startZone[s]][i]; if (d < lo) lo = d; if (d > hi) hi = d; }
                    if (starts >= 2 && hi * 100 > lo * fairPercent) continue;
                    score = lo;
                } else score = zDown >= 0 ? g->dist[zDown][i] : 0;
                if (score > bestScore) { bestScore = score; best = i; }
            }
        if (best >= 0) {
            const Zone *q = &f->zones[best];
            const int cx = FgZoneCx(q), cz = FgZoneCz(q);
            FgAddSocket(f, SOCKET_CONSOLE, best, cx - 1, cz - 1, cx + 1, cz + 1, 0, 0);
            f->consoleSet = true;
        } else if (starts >= 2) return false;                       // no console that is fair to all the starts
    }

    // The elevator: next to the stair shell, in the middle of the east strip.
    for (int i = 0; i < f->zoneCount; ++i)
        if (f->zones[i].kind == ZONE_STRIP) {
            const Zone *q = &f->zones[i];
            const int cx = FgZoneCx(q), cz = FgZoneCz(q);
            FgAddSocket(f, SOCKET_ELEVATOR, i, cx - 1, cz - 1, cx + 1, cz + 1, 0, 0);
            break;
        }
    FgSockets_Rooms(f, g, rec, tpls, startZone, starts);
    return true;
}

#endif
