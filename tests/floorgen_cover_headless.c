// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "floorgen_cover_headless.c"
// ============================================================================
// Cover (round R2): the low and mid walls, from the shapes that make them to what shots, sight and light do at them. The cluster library
// and the cubicle plan; the rules of the generator over 4,000 floors of four sizes (every cover wall is a whole cluster or a farm, stays
// three tiles from every other wall, keeps the portals, sockets and stair doors clear, leaves every zone connected, and the fallback
// layout has none); then, on floors built by hand, that a shot at 0.63 m passes over a low wall and hits a mid one, one at 0.40 m hits
// both, that a standing eye sees over a low wall and not a mid one, that a lying eye sees over neither, that light passes over both and not
// over a full wall, and that a sphere above a cover wall passes it and one beside it is pushed out. Each rule was also broken on purpose in
// a copy of the tree and the test failed (docs/floorgen.md says which).
// Inside a macro so mray's build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DFLOORGEN_COVER_HEADLESS_TEST -Isrc -Iraylib/src tests/floorgen_cover_headless.c src/lighting/lighting.c src/dungeon/dungeon_raycast.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -o floorgen_cover_headless
// Run:
//   ./floorgen_cover_headless
#ifdef FLOORGEN_COVER_HEADLESS_TEST

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "dungeon/dungeon_generator.h"
#include "dungeon/dungeon_raycast.h"
#include "dungeon/floor_access.h"
#include "enemies/enemy_plan.h"
#include "floorgen/fg_cover.h"
#include "floorgen/fg_hash.h"
#include "lighting/lighting.h"

void rlBegin(int mode) { (void)mode; }
void rlEnd(void) {}
void rlColor4ub(unsigned char r, unsigned char g, unsigned char b, unsigned char a) { (void)r; (void)g; (void)b; (void)a; }
void rlVertex3f(float x, float y, float z) { (void)x; (void)y; (void)z; }
bool rlCheckRenderBatchLimit(int n) { (void)n; return false; }
void rlDrawRenderBatchActive(void) {}

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

static FloorMap g_f, g_hand;

// ---- floors built by hand --------------------------------------------------------------------------------------------------------
// 45 by 45, a full wall round the edge, open ground inside.
static void BuildOpen(FloorMap *f)
{
    memset(f, 0, sizeof *f);
    f->w = f->h = 45;
    f->floorNumber = 1;
    f->seed = 5u;
    for (int z = 0; z < 45; ++z)
        for (int x = 0; x < 45; ++x) {
            const bool edge = x == 0 || z == 0 || x == 44 || z == 44;
            f->grid[z][x].type = edge ? TILE_WALL : TILE_FLOOR;
        }
}
// cls: COVER_LOW or COVER_MID, or 0 for a full wall.
static void PutWall(FloorMap *f, int x, int z, uint8_t cls)
{
    f->grid[z][x].type = TILE_WALL;
    f->grid[z][x].variant = cls ? WALL_COVER : WALL_PARTITION;
    f->grid[z][x].cover = cls;
}

static float TileCentre(int t) { return (float)t * TILE_SIZE; }

// ---- the generator over many floors ------------------------------------------------------------------------------------------------
static int ZoneOf(const FloorMap *f, int x, int z)
{
    for (int i = 0; i < f->zoneCount; ++i)
        if (x >= f->zones[i].x0 && x <= f->zones[i].x1 && z >= f->zones[i].z0 && z <= f->zones[i].z1) return i;
    return -1;
}
static bool IsCover(const FloorMap *f, int x, int z) { return x >= 0 && z >= 0 && x < f->w && z < f->h && f->grid[z][x].type == TILE_WALL && f->grid[z][x].cover != 0; }
static bool IsFullWall(const FloorMap *f, int x, int z) { return !Floor_InBounds(f, x, z) || (f->grid[z][x].type == TILE_WALL && f->grid[z][x].cover == 0); }

static int g_uf[MAP_MAX * MAP_MAX];
static int Find(int a) { while (g_uf[a] != a) { g_uf[a] = g_uf[g_uf[a]]; a = g_uf[a]; } return a; }

// Does a group of cover tiles (every tile of it, as offsets from its top left) match one of the library's shapes in some orientation, with
// one class throughout?
static bool MatchesLibrary(const int *gx, const int *gz, const uint8_t *gc, int n)
{
    int minX = 1 << 20, minZ = 1 << 20, maxX = -1, maxZ = -1;
    for (int i = 0; i < n; ++i) { if (gx[i] < minX) minX = gx[i]; if (gz[i] < minZ) minZ = gz[i]; if (gx[i] > maxX) maxX = gx[i]; if (gz[i] > maxZ) maxZ = gz[i]; }
    for (int i = 1; i < n; ++i) if (gc[i] != gc[0]) return false;
    for (int kind = 0; kind < FG_CLUSTER_KINDS; ++kind)
        for (int o = 0; o < FG_CLUSTER_ORIENTS; ++o) {
            FgCluster cl;
            FgCluster_Make(kind, o, gc[0], &cl);
            if (cl.n != n || cl.w != maxX - minX + 1 || cl.h != maxZ - minZ + 1) continue;
            bool all = true;
            for (int i = 0; i < n && all; ++i) {
                bool found = false;
                for (int k = 0; k < cl.n; ++k) if (cl.cell[k].dx == gx[i] - minX && cl.cell[k].dz == gz[i] - minZ) { found = true; break; }
                all = found;
            }
            if (all) return true;
        }
    return false;
}

int main(void)
{
    printf("The cluster library and the cubicle plan\n");
    {
        int okCount = 1, okInside = 1, okDistinct = 1, okOrients = 1;
        static const int WANT[FG_CLUSTER_KINDS] = { 3, 5, 5, 6, 7, 4 };
        for (int kind = 0; kind < FG_CLUSTER_KINDS; ++kind) {
            int distinctSets = 0;
            static unsigned long long seen[FG_CLUSTER_ORIENTS];
            for (int o = 0; o < FG_CLUSTER_ORIENTS; ++o) {
                FgCluster cl;
                FgCluster_Make(kind, o, COVER_LOW, &cl);
                if (cl.n != WANT[kind] || cl.n > FG_CLUSTER_CELLS_MAX) okCount = 0;
                unsigned long long bits = 0;
                for (int i = 0; i < cl.n; ++i) {
                    if (cl.cell[i].dx < 0 || cl.cell[i].dz < 0 || cl.cell[i].dx >= cl.w || cl.cell[i].dz >= cl.h) okInside = 0;
                    if (cl.w > FG_CLUSTER_SIDE_MAX || cl.h > FG_CLUSTER_SIDE_MAX) okInside = 0;
                    const unsigned long long b = 1ull << (cl.cell[i].dz * 8 + cl.cell[i].dx);
                    if (bits & b) okDistinct = 0;
                    bits |= b;
                }
                int fresh = 1;
                for (int j = 0; j < o; ++j) if (seen[j] == bits) fresh = 0;
                seen[o] = bits;
                distinctSets += fresh;
            }
            if (kind == 2 && distinctSets != 4) okOrients = 0;                  // an L turned and mirrored has 4 looks, not 8
            if (kind == 4 && distinctSets != 4) okOrients = 0;                  // so has a U
            if (kind == 0 && distinctSets != 2) okOrients = 0;                  // a segment is horizontal or vertical
        }
        Check(okCount, "every shape has the number of tiles it is drawn with, in all 8 orientations");
        Check(okInside && okDistinct, "its tiles are distinct and inside its own width and height");
        Check(okOrients, "the segment has 2 looks, the L and the U have 4: the turns and mirrors are real");
        {
            FgCluster pair;
            FgCluster_Make(3, 0, COVER_LOW, &pair);
            int has[8] = { 0 };
            for (int i = 0; i < pair.n; ++i) if (pair.cell[i].dz == 0 && pair.cell[i].dx >= 0 && pair.cell[i].dx < 8) has[pair.cell[i].dx] = 1;
            Check(pair.w == 8 && pair.h == 1 && has[0] && has[1] && has[2] && !has[3] && !has[4] && has[5] && has[6] && has[7], "the pair is two segments of 3 with a gap of exactly 2 tiles between them");
        }

        FgPcg32 r;
        FgStream(&r, FgFloorSeed64(7u), FG_STREAM_COVER, 0, 0);
        int kinds[FG_CLUSTER_KINDS] = { 0 }, lows = 0, mids = 0;
        for (int i = 0; i < 12000; ++i) {
            FgCluster cl;
            FgCluster_Roll(&r, &cl);
            for (int k = 0; k < FG_CLUSTER_KINDS; ++k) if (cl.n == WANT[k] && cl.w * cl.h == FG_SHAPES[k].w * FG_SHAPES[k].h) { ++kinds[k]; break; }
            if (cl.cls == COVER_LOW) ++lows; else if (cl.cls == COVER_MID) ++mids;
        }
        Check(lows + mids == 12000 && lows > 5400 && lows < 6600, "a rolled cluster is low or mid, half and half");
        Check(kinds[0] > 2700 && kinds[0] < 3300 && kinds[3] > 800 && kinds[3] < 1200, "and the shapes come by their weights (a segment of 3 in a quarter of the rolls, the pair in a twelfth)");

        int planOk = 1, planNone = 1, classesOk = 1, backsOk = 1, margin = 1;
        for (int w = 6; w <= 42; ++w)
            for (int h = 6; h <= 42; ++h) {
                FgCubicle p;
                const bool fits = FgCubicle_Plan(10, 20, w, h, &p);
                const int uw = w - 2 * MIN_CORRIDOR_TILES, uh = h - 2 * MIN_CORRIDOR_TILES;
                const int A = uw >= uh ? uw : uh, B = uw >= uh ? uh : uw;
                const bool want = (A - 1) / 3 >= 2 && B >= FG_CUBICLE_BLOCK;
                if (fits != want) planNone = 0;
                if (!fits) continue;
                if (p.len < 7 || p.len % 3 != 1 || p.blocks < 1 || p.alongX != (uw >= uh)) planOk = 0;
                uint8_t div[FG_CUBICLE_BLOCKS_MAX];
                for (int b = 0; b < FG_CUBICLE_BLOCKS_MAX; ++b) div[b] = (uint8_t)(b % 2 ? COVER_MID : COVER_LOW);
                int cells = 0, minX = 999, minZ = 999, maxX = -1, maxZ = -1;
                for (int z = 20; z < 20 + h; ++z)
                    for (int x = 10; x < 10 + w; ++x) {
                        const int c = FgCubicle_At(&p, x, z, div);
                        if (c != 0 && c != COVER_LOW && c != COVER_MID) classesOk = 0;
                        if (!c) continue;
                        ++cells;
                        if (x < minX) minX = x;
                        if (x > maxX) maxX = x;
                        if (z < minZ) minZ = z;
                        if (z > maxZ) maxZ = z;
                    }
                if (minX < 10 + MIN_CORRIDOR_TILES || minZ < 20 + MIN_CORRIDOR_TILES || maxX > 10 + w - 1 - MIN_CORRIDOR_TILES || maxZ > 20 + h - 1 - MIN_CORRIDOR_TILES) margin = 0;
                // per row of k cubicles: a back wall of 3k + 1 tiles and k + 1 dividers of 2 tiles; two rows to a block
                const int k = (p.len - 1) / 3, perRow = p.len + (k + 1) * 2;
                if (cells != p.blocks * 2 * perRow) planOk = 0;
                // the back wall of the first row is mid, whatever its dividers are
                const int bx = p.alongX ? p.usableX0 + p.offA : p.usableX0 + p.offB, bz = p.alongX ? p.usableZ0 + p.offB : p.usableZ0 + p.offA;
                if (FgCubicle_At(&p, bx, bz, div) != COVER_MID) backsOk = 0;
            }
        Check(planNone, "a farm fits a zone exactly when 2 cubicles fit a row inside the lanes and one block of 9 fits across");
        Check(planOk, "a row is 3 cubicles + 1 long at least 7, and a block has 2 rows of back wall and dividers: the tile count is exact (zones 6 to 42 on a side)");
        Check(classesOk && backsOk, "a farm tile is low or mid, and the back walls are mid");
        Check(margin, "a farm stays 3 tiles from the border of its zone on every side");
    }

    printf("\nThe generator, floor 1 of 1,000 seeds at each of four sizes\n");
    {
        static const int SIZES[4] = { 45, 64, 81, 128 };
        long floors = 0, withCover = 0, withCubicle = 0, withLounge = 0, fallbacks = 0, fallbackWithCover = 0;
        long badValid = 0, badShape = 0, badLane = 0, badKeep = 0, badZone = 0, badConnect = 0, badReport = 0, badFarm = 0, badStrip = 0;
        long cubicleOn[4] = { 0 }, loungeOn[4] = { 0 };
        for (int si = 0; si < 4; ++si)
            for (int k = 0; k < 1000; ++k) {
                GenerateFloorMapSized(&g_f, 1, 0x2000u + (uint32_t)k * 7919u + (uint32_t)si * 104729u, SIZES[si], SIZES[si]);
                const FloorMap *f = &g_f;
                ++floors;
                char why[128];
                if (!ValidateFloorMap(f, why, sizeof why)) ++badValid;
                if (f->usedFallback) { ++fallbacks; if (f->coverTiles) ++fallbackWithCover; }
                // the open tiles in front of the doors that matter: every flight's bay, every spawn room, the elevator (round R5)
                int apX[12], apZ[12], apN = 0;
                for (int k = 0; k < f->socketCount && apN < 12; ++k) {
                    const Socket *so = &f->sockets[k];
                    if (so->kind == SOCKET_STAIRS && ((f->stairMask >> so->slot) & 1)) { Bay_Approach(f->w, f->h, so->slot, &apX[apN], &apZ[apN]); ++apN; }
                    else if (so->kind == SOCKET_SPAWN || so->kind == SOCKET_ELEVATOR) {
                        int a, b, c2, d;
                        FgDoor_Tiles(so, &a, &b, &c2, &d);
                        apX[apN] = (a + c2) / 2 + (so->dir == DIR_EAST ? 2 : (so->dir == DIR_WEST ? -2 : 0));
                        apZ[apN] = (b + d) / 2 + (so->dir == DIR_SOUTH ? 2 : (so->dir == DIR_NORTH ? -2 : 0));
                        ++apN;
                    }
                }

                // every cover tile: where it stands
                int coverCount = 0, cubicles = 0, lounges = 0;
                for (int i = 0; i < f->zoneCount; ++i) { if (f->zones[i].fill == ZONE_FILL_CUBICLES) ++cubicles; if (f->zones[i].fill == ZONE_FILL_LOUNGE) ++lounges; if (f->zones[i].fill && f->zones[i].kind != ZONE_NORMAL) ++badStrip; }
                for (int z = 0; z < f->h; ++z)
                    for (int x = 0; x < f->w; ++x) {
                        if (!IsCover(f, x, z)) continue;
                        ++coverCount;
                        const MapCell *c = &f->grid[z][x];
                        if (c->variant != WALL_COVER || c->cover > COVER_MID || (c->flags & (CELL_RESERVED | CELL_PORTAL))) ++badKeep;
                        const int zi = ZoneOf(f, x, z);
                        const bool inRoom = (c->flags & CELL_SOCKET) != 0;                       // a room's own cover (round R3): not part of what is checked here
                        if (zi < 0 || (f->zones[zi].fill == ZONE_FILL_HALL && !inRoom)) { ++badZone; continue; }
                        if (inRoom) continue;
                        // three tiles clear of every full wall, the border, a start room: nothing but cover within 3 tiles in any direction
                        for (int dz = -MIN_CORRIDOR_TILES; dz <= MIN_CORRIDOR_TILES; ++dz)
                            for (int dx = -MIN_CORRIDOR_TILES; dx <= MIN_CORRIDOR_TILES; ++dx)
                                if (IsFullWall(f, x + dx, z + dz)) ++badLane;
                        // the places the layout keeps clear
                        for (int p = 0; p < f->portalCount; ++p)
                            if (x >= f->portals[p].x0 - 2 && x <= f->portals[p].x1 + 2 && z >= f->portals[p].z0 - 2 && z <= f->portals[p].z1 + 2) ++badKeep;
                        for (int s = 0; s < f->socketCount; ++s)
                            if (x >= f->sockets[s].x0 - 1 && x <= f->sockets[s].x1 + 1 && z >= f->sockets[s].z0 - 1 && z <= f->sockets[s].z1 + 1) ++badKeep;
                        for (int a = 0; a < apN; ++a) {
                            const int du = (x - apX[a]) * (x - apX[a]) + (z - apZ[a]) * (z - apZ[a]);
                            if (du <= 4 * 4) ++badKeep;                      // FRONT_RADIUS_TILES in the generator: 4
                        }
                    }
                if (coverCount != f->coverTiles || cubicles != f->cubicleZones || lounges != f->loungeZones) ++badReport;
                if (coverCount) ++withCover;
                if (cubicles) ++withCubicle;
                if (lounges) ++withLounge;
                cubicleOn[si] += cubicles > 0;
                loungeOn[si] += lounges > 0;

                // groups of cover tiles, 3 tiles apart at most: a lounge's groups are whole shapes, a farm is exactly its plan
                if (coverCount) {
                    for (int i = 0; i < f->w * f->h; ++i) g_uf[i] = i;
                    for (int z = 0; z < f->h; ++z)
                        for (int x = 0; x < f->w; ++x) {
                            if (!IsCover(f, x, z)) continue;
                            for (int dz = 0; dz <= MIN_CORRIDOR_TILES; ++dz)
                                for (int dx = -MIN_CORRIDOR_TILES; dx <= MIN_CORRIDOR_TILES; ++dx) {
                                    if (dz == 0 && dx <= 0) continue;
                                    if (IsCover(f, x + dx, z + dz)) g_uf[Find(z * f->w + x)] = Find((z + dz) * f->w + x + dx);
                                }
                        }
                    for (int i = 0; i < f->zoneCount; ++i) {
                        const Zone *q = &f->zones[i];
                        if (q->fill == ZONE_FILL_LOUNGE) {
                            static int tx[512], tz[512], troot[512];
                            static unsigned char done[512];
                            int nt = 0;
                            for (int z = q->z0; z <= q->z1; ++z)
                                for (int x = q->x0; x <= q->x1; ++x)
                                    if (IsCover(f, x, z) && nt < 512) { tx[nt] = x; tz[nt] = z; troot[nt] = Find(z * f->w + x); done[nt] = 0; ++nt; }
                            for (int a0 = 0; a0 < nt; ++a0) {
                                if (done[a0]) continue;
                                int gx[64], gz[64], n = 0;
                                uint8_t gc[64];
                                for (int b0 = a0; b0 < nt; ++b0)
                                    if (!done[b0] && troot[b0] == troot[a0]) { done[b0] = 1; if (n < 64) { gx[n] = tx[b0]; gz[n] = tz[b0]; gc[n] = f->grid[tz[b0]][tx[b0]].cover; ++n; } }
                                if (n >= 64 || !MatchesLibrary(gx, gz, gc, n)) { ++badShape; break; }
                            }
                        } else if (q->fill == ZONE_FILL_CUBICLES) {
                            FgCubicle p;
                            if (!FgCubicle_Plan(q->x0, q->z0, q->x1 - q->x0 + 1, q->z1 - q->z0 + 1, &p)) { ++badFarm; continue; }
                            uint8_t div[FG_CUBICLE_BLOCKS_MAX];
                            for (int b = 0; b < p.blocks; ++b) {                   // the class of the dividers of block b, read off the first divider tile
                                div[b] = 0;
                                for (int z = q->z0; z <= q->z1 && !div[b]; ++z)
                                    for (int x = q->x0; x <= q->x1; ++x) {
                                        const int a = (p.alongX ? x - p.usableX0 : z - p.usableZ0) - p.offA, bb = (p.alongX ? z - p.usableZ0 : x - p.usableX0) - p.offB;
                                        if (a == 0 && bb >= b * FG_CUBICLE_PITCH + 1 && bb <= b * FG_CUBICLE_PITCH + 2) { div[b] = f->grid[z][x].cover; break; }
                                    }
                                if (div[b] != COVER_LOW && div[b] != COVER_MID) ++badFarm;
                            }
                            for (int z = q->z0; z <= q->z1; ++z)
                                for (int x = q->x0; x <= q->x1; ++x)
                                    if ((IsCover(f, x, z) ? f->grid[z][x].cover : 0) != FgCubicle_At(&p, x, z, div)) { ++badFarm; z = q->z1 + 1; break; }
                        }
                    }
                }

                // a typed zone is still one piece: from the middle of its first portal, every other portal and socket of the zone is reached
                for (int i = 0; i < f->zoneCount; ++i) {
                    const Zone *q = &f->zones[i];
                    if (!q->fill) continue;
                    static unsigned char seen[MAP_MAX][MAP_MAX];
                    static int queue[MAP_MAX * MAP_MAX];
                    for (int z = q->z0 - 1; z <= q->z1 + 1; ++z) for (int x = q->x0 - 1; x <= q->x1 + 1; ++x) seen[z][x] = 0;
                    int want[PORTALS_MAX + SOCKETS_MAX][2], nw = 0;
                    for (int p = 0; p < f->portalCount; ++p) if (f->portals[p].a == i || f->portals[p].b == i) { want[nw][0] = (f->portals[p].x0 + f->portals[p].x1) / 2; want[nw][1] = (f->portals[p].z0 + f->portals[p].z1) / 2; ++nw; }
                    for (int s = 0; s < f->socketCount; ++s) if (f->sockets[s].zone == i && !(f->sockets[s].kind == SOCKET_STAIRS && !((f->stairMask >> f->sockets[s].slot) & 1))) { want[nw][0] = (f->sockets[s].x0 + f->sockets[s].x1) / 2; want[nw][1] = (f->sockets[s].z0 + f->sockets[s].z1) / 2; ++nw; }
                    if (nw < 2) continue;
                    int head = 0, tail = 0;
                    queue[tail++] = want[0][1] * MAP_MAX + want[0][0];
                    seen[want[0][1]][want[0][0]] = 1;
                    while (head < tail) {
                        const int cur = queue[head++], cx = cur % MAP_MAX, cz = cur / MAP_MAX;
                        static const int ox[4] = { 1, -1, 0, 0 }, oz[4] = { 0, 0, 1, -1 };
                        for (int d = 0; d < 4; ++d) {
                            const int nx = cx + ox[d], nz = cz + oz[d];
                            if (nx < q->x0 - 1 || nx > q->x1 + 1 || nz < q->z0 - 1 || nz > q->z1 + 1 || seen[nz][nx] || Floor_Solid(f, 0, nx, nz)) continue;
                            seen[nz][nx] = 1;
                            queue[tail++] = nz * MAP_MAX + nx;
                        }
                    }
                    for (int d = 0; d < nw; ++d) if (!seen[want[d][1]][want[d][0]]) { ++badConnect; break; }
                }
            }
        Check(badValid == 0, "every floor passes ValidateFloorMap, which now checks the cover bytes and the fills");
        Check(badKeep == 0, "a cover wall is a WALL_COVER wall of class low or mid, not on a reserved, portal or socket tile, not within 2 of a portal or 1 of a socket, not within 4 of the open ground before a door (a bay, a spawn room, the elevator)");
        Check(badZone == 0, "it stands in a zone that is a cubicle farm or a lounge, never in a hall zone or a wall");
        Check(badStrip == 0, "and only normal zones have a fill, not the east strip");
        Check(badLane == 0, "every cover wall has no full wall, border or start room within 3 tiles of it: the lanes are at least 3 wide");
        Check(badShape == 0, "every group of cover tiles in a lounge (tiles 3 apart or less) is one whole shape of the library, turned or mirrored, of one class: no two clusters are closer than a lane");
        Check(badFarm == 0, "every cubicle farm is exactly the plan for its zone, with dividers of one class to a block");
        Check(badConnect == 0, "a filled zone is still one piece: its portals and sockets reach each other over open ground inside it");
        Check(badReport == 0, "the report counts (cover tiles, cubicle zones, lounge zones) are the counts on the map");
        Check(fallbackWithCover == 0, "the fallback layout has no cover");
        printf("      (%ld floors; cover on %ld, a farm on %ld, a lounge on %ld; fallback %ld; farms on floors of 45/64/81/128: %ld/%ld/%ld/%ld; lounges: %ld/%ld/%ld/%ld of 1,000 each)\n",
               floors, withCover, withCubicle, withLounge, fallbacks, cubicleOn[0], cubicleOn[1], cubicleOn[2], cubicleOn[3], loungeOn[0], loungeOn[1], loungeOn[2], loungeOn[3]);
        Check(loungeOn[0] > 700 && loungeOn[1] > 850 && cubicleOn[2] > 400 && cubicleOn[3] > 900, "cover is common: a lounge on most floors of every size; a farm (which needs a zone of 17 or more inside) on half of 81 and nearly all of 128, on none of 45 and 64 (round R5: their zones are 13 to 20 wide with a bay or a room in each)");
        Check(fallbacks <= 4, "at most 4 floors in 4,000 fall back to the plain layout");

        // the same seed twice gives the same cover
        GenerateFloorMapSized(&g_f, 1, 0x2000u + 123u * 7919u + 64u * 0u, 64, 64);
        const uint32_t first = FgFloorHash(&g_f);
        GenerateFloorMapSized(&g_hand, 3, 99u, 128, 128);
        GenerateFloorMapSized(&g_f, 1, 0x2000u + 123u * 7919u + 64u * 0u, 64, 64);
        Check(FgFloorHash(&g_f) == first, "a floor made again after another is the same floor, cover and all");
    }

    printf("\nAn accessor for each class\n");
    {
        BuildOpen(&g_hand);
        PutWall(&g_hand, 10, 10, COVER_LOW);
        PutWall(&g_hand, 12, 10, COVER_MID);
        PutWall(&g_hand, 14, 10, 0);
        const FloorMap *f = &g_hand;
        Check(Floor_WallClass(f, 0, 10, 10) == WALL_CLASS_LOW && Floor_WallClass(f, 0, 12, 10) == WALL_CLASS_MID && Floor_WallClass(f, 0, 14, 10) == WALL_CLASS_FULL && Floor_WallClass(f, 0, 11, 10) == WALL_CLASS_OPEN, "low, mid, full and open come out as their classes");
        Check(Floor_Solid(f, 0, 10, 10) && Floor_Solid(f, 0, 12, 10), "a cover wall is solid: nothing walks through it");
        Check(fabsf(Floor_WallTopY(f, 0, 10, 10) - 0.45f) < 1e-6f && fabsf(Floor_WallTopY(f, 0, 12, 10) - 0.85f) < 1e-6f && Floor_WallTopY(f, 0, 14, 10) == WALL_HEIGHT && Floor_WallTopY(f, 0, 11, 10) == 0.0f, "the tops are 0.45, 0.85 and the wall height, and 0 over open ground");
        Check(Floor_LightOpen(f, 0, 10, 10) && Floor_LightOpen(f, 0, 12, 10) && Floor_LightOpen(f, 0, 11, 10) && !Floor_LightOpen(f, 0, 14, 10) && !Floor_LightOpen(f, 0, -1, 5), "light passes over open ground and cover and stops at a full wall and at the edge");
        Check(Floor_Cover(f, 0, 10, 10) == COVER_LOW && Floor_Cover(f, 0, 14, 10) == 0 && Floor_Cover(f, 0, 11, 10) == 0 && Floor_Cover(f, 0, -3, 10) == 0, "Floor_Cover is the byte on a wall tile and 0 elsewhere");
        Check(Floor_WallClass(f, 0, -1, 4) == WALL_CLASS_FULL && Floor_WallClass(f, 0, 4, 99) == WALL_CLASS_FULL, "outside the floor is a full wall");
    }

    printf("\nShots (Dungeon_Raycast): from 14 tiles of the wall, flying level\n");
    {
        BuildOpen(&g_hand);
        PutWall(&g_hand, 20, 10, COVER_LOW);
        PutWall(&g_hand, 20, 14, COVER_MID);
        PutWall(&g_hand, 20, 18, 0);
        const FloorMap *f = &g_hand;
        const Vector3 fwd = { 1.0f, 0.0f, 0.0f };
        struct { int z; float y; int expectHit; const char *name; } cases[] = {
            { 10, 0.40f, 1, "a lying eye's shot hits a low wall" },
            { 10, 0.63f, 0, "a standing eye's shot goes over a low wall" },
            { 14, 0.63f, 1, "a standing eye's shot hits a mid wall" },
            { 14, 1.00f, 0, "a shot at 1.0 m goes over a mid wall" },
            { 14, 0.40f, 1, "a lying eye's shot hits a mid wall" },
            { 18, 0.63f, 1, "a standing eye's shot hits a full wall" },
            { 18, 5.00f, 1, "and so does one at 5 m" },
        };
        int hitsOk = 1, distOk = 1;
        for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
            DungeonHit h;
            const bool hit = Dungeon_Raycast(f, (Vector3){ TileCentre(14), cases[i].y, TileCentre(cases[i].z) }, fwd, 12.0f, &h) && h.hit;
            // beyond the wall there is only the far edge of the floor (x = 44 * 2 - 1 = 87), more than 12 m away
            Check(hit == (cases[i].expectHit != 0), cases[i].name);
            if (hit != (cases[i].expectHit != 0)) hitsOk = 0;
            if (hit && fabsf(h.t - (TileCentre(20) - 1.0f - TileCentre(14))) > 1e-3f) distOk = 0;
        }
        Check(hitsOk && distOk, "a hit is at the near face of the tile, 5 m on");
        DungeonHit d;
        const bool top = Dungeon_Raycast(f, (Vector3){ TileCentre(20), 0.80f, TileCentre(10) }, (Vector3){ 0.0f, -1.0f, 0.0f }, 2.0f, &d) && d.hit;
        Check(top && fabsf(d.point.y - 0.45f) < 1e-3f && d.normal.y > 0.99f, "a shot from above lands on the top of a low wall, 0.45 m up, and the surface faces up");
    }

    printf("\nSight (EnemyWalk_LineOfSightEyes): the same walls, 12 tiles apart\n");
    {
        BuildOpen(&g_hand);
        PutWall(&g_hand, 20, 10, COVER_LOW);
        PutWall(&g_hand, 20, 14, COVER_MID);
        PutWall(&g_hand, 20, 18, 0);
        const FloorMap *f = &g_hand;
        struct { int z, xa, xb; float ya, yb; int sees; const char *name; } cases[] = {
            { 10, 14, 26, 0.63f, 0.63f, 1, "a standing eye sees a standing eye over a low wall" },
            { 10, 19, 31, 0.40f, 0.63f, 0, "a lying eye right behind a low wall is hidden from a standing one 12 tiles off" },
            { 10, 31, 19, 0.63f, 0.40f, 0, "and a standing eye cannot see it over the wall (the line is at 0.41 m where it crosses)" },
            { 10, 14, 26, 0.40f, 0.63f, 1, "a lying eye 6 tiles from a low wall sees a standing one over it: the line has risen to 0.51 m at the wall" },
            { 10, 14, 26, 0.40f, 0.40f, 0, "two lying eyes cannot see each other over a low wall" },
            { 14, 14, 26, 0.63f, 0.63f, 0, "a mid wall hides a standing eye from a standing one" },
            { 14, 14, 26, 0.40f, 0.40f, 0, "and a lying one from a lying one" },
            { 14, 14, 26, 1.50f, 1.50f, 1, "an eye at 1.5 m sees another over a mid wall" },
            { 14, 14, 26, 1.50f, 0.63f, 1, "and a tall creature sees a standing player over it, since its line is above the wall where it crosses" },
            { 18, 14, 26, 5.90f, 5.90f, 0, "a full wall stops even an eye at 5.9 m" },
            { 18, 14, 26, 6.10f, 6.10f, 1, "and only an eye above its top gets over it" },
            { 12, 14, 26, 0.20f, 0.20f, 1, "a row with no wall in it is open to anyone" },
        };
        int symmetric = 1;
        for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
            const Vector3 a = { TileCentre(cases[i].xa), cases[i].ya, TileCentre(cases[i].z) }, b = { TileCentre(cases[i].xb), cases[i].yb, TileCentre(cases[i].z) };
            const bool s = EnemyWalk_LineOfSightEyes(f, a, b);
            Check(s == (cases[i].sees != 0), cases[i].name);
            if (EnemyWalk_LineOfSightEyes(f, b, a) != s) symmetric = 0;
        }
        Check(symmetric, "sight is symmetric: if A sees B then B sees A");
        // a sloped line: a creature at 1.2 m, 3 tiles before the wall, looking down at a lying eye 1 tile behind it. The line is at
        // 1.2 - (0.8 * (3 - 0.5) / 4) = 0.70 m where it enters the wall tile and 0.60 where it leaves: over a low wall (0.45), under a mid one (0.85).
        {
            const Vector3 a = { TileCentre(17), 1.20f, TileCentre(10) }, b = { TileCentre(21), 0.40f, TileCentre(10) };
            Check(EnemyWalk_LineOfSightEyes(f, a, b), "a slope: a creature at 1.2 m sees a lying eye one tile behind a low wall (the line is at 0.6 m over it)");
            const Vector3 a2 = { TileCentre(17), 1.20f, TileCentre(14) }, b2 = { TileCentre(21), 0.40f, TileCentre(14) };
            Check(!EnemyWalk_LineOfSightEyes(f, a2, b2), "and does not see it behind a mid wall (0.85 m)");
        }
        {   // a line that rises through the face of a low wall: under the top where it enters the tile, over it where it leaves. It hit the wall.
            const Vector3 a = { TileCentre(19), 0.20f, TileCentre(10) }, b = { TileCentre(21), 1.00f, TileCentre(10) };
            Check(!EnemyWalk_LineOfSightEyes(f, a, b) && !EnemyWalk_LineOfSightEyes(f, b, a), "a line that goes through the face of a low wall and clears the top further on is stopped: it is the lowest point in a tile that counts");
        }
        Check(EnemyWalk_LineOfSight(f, (Vector3){ TileCentre(14), 0, TileCentre(10) }, (Vector3){ TileCentre(26), 0, TileCentre(10) }) &&
              !EnemyWalk_LineOfSight(f, (Vector3){ TileCentre(14), 0, TileCentre(14) }, (Vector3){ TileCentre(26), 0, TileCentre(14) }),
              "the call that takes feet puts both eyes at 0.63 m: over a low wall, not over a mid one");
        // from inside a wall tile
        Check(!EnemyWalk_LineOfSightEyes(f, (Vector3){ TileCentre(18), 0.63f, TileCentre(18) }, (Vector3){ TileCentre(20), 0.63f, TileCentre(18) }) &&
              !EnemyWalk_LineOfSightEyes(f, (Vector3){ TileCentre(20), 0.63f, TileCentre(18) }, (Vector3){ TileCentre(22), 0.63f, TileCentre(18) }), "an eye inside a full wall sees nothing, and nothing sees it");
        // on real floors, an eye above every wall (7 m) sees everything and one at the floor sees no further than one that sees over cover
        long over = 0, tested = 0, monotone = 1;
        for (int k = 0; k < 60; ++k) {
            GenerateFloorMapSized(&g_f, 1, 0x3000u + (uint32_t)k * 31u, 64, 64);
            for (int i = 0; i < 40; ++i) {
                const int ax = 2 + (i * 7 + k) % 60, az = 2 + (i * 13 + k * 3) % 60, bx = 2 + (i * 11 + k * 5) % 60, bz = 2 + (i * 5 + k * 7) % 60;
                if (Floor_Solid(&g_f, 0, ax, az) || Floor_Solid(&g_f, 0, bx, bz)) continue;
                ++tested;
                if (EnemyWalk_LineOfSightEyes(&g_f, (Vector3){ TileCentre(ax), 7.0f, TileCentre(az) }, (Vector3){ TileCentre(bx), 7.0f, TileCentre(bz) })) ++over;
                const bool low = EnemyWalk_LineOfSightEyes(&g_f, (Vector3){ TileCentre(ax), 0.40f, TileCentre(az) }, (Vector3){ TileCentre(bx), 0.40f, TileCentre(bz) });
                const bool standing = EnemyWalk_LineOfSightEyes(&g_f, (Vector3){ TileCentre(ax), 0.63f, TileCentre(az) }, (Vector3){ TileCentre(bx), 0.63f, TileCentre(bz) });
                const bool tall = EnemyWalk_LineOfSightEyes(&g_f, (Vector3){ TileCentre(ax), 0.90f, TileCentre(az) }, (Vector3){ TileCentre(bx), 0.90f, TileCentre(bz) });
                if ((low && !standing) || (standing && !tall)) monotone = 0;       // a higher level eye never sees less
            }
        }
        Check(tested > 500 && over == tested, "on 60 real floors, two eyes at 7 m (above every wall) always see each other");
        Check(monotone, "and a higher level eye never sees less than a lower one (0.40, 0.63, 0.90 m)");
    }

    printf("\nLight (Lighting_Tile): a lamp 2 tiles before a wall that runs the height of the floor\n");
    {
        BuildOpen(&g_hand);
        // x = 22: z 1..14 a full wall, 15..28 low, 29..43 mid
        for (int z = 1; z <= 43; ++z) PutWall(&g_hand, 22, z, z <= 14 ? 0 : (z <= 28 ? COVER_LOW : COVER_MID));
        Lighting_BuildForFloor(&g_hand, 1);
        Lighting_SetAllModes(LIGHT_DEAD);
        int lampFull = -1, lampLow = -1, lampMid = -1;
        for (int i = 0; i < Lighting_FixtureCount(); ++i) {
            const Fixture *fx = Lighting_Fixture(i);
            if (!fx->hasPanel || fx->tx != 20) continue;
            if (fx->tz >= 3 && fx->tz <= 13 && lampFull < 0) lampFull = i;
            if (fx->tz >= 17 && fx->tz <= 27 && lampLow < 0) lampLow = i;
            if (fx->tz >= 31 && fx->tz <= 41 && lampMid < 0) lampMid = i;
        }
        Check(lampFull >= 0 && lampLow >= 0 && lampMid >= 0, "there is a lamp 2 tiles before each stretch of the wall");
        if (lampFull >= 0 && lampLow >= 0 && lampMid >= 0) {
            Lighting_SetMode(lampFull, LIGHT_ON); Lighting_SetMode(lampLow, LIGHT_ON); Lighting_SetMode(lampMid, LIGHT_ON);
            Lighting_Update(0.0f);
            const float before = Lighting_Tile(21, Lighting_Fixture(lampLow)->tz), full = Lighting_Tile(23, Lighting_Fixture(lampFull)->tz);
            const float low = Lighting_Tile(23, Lighting_Fixture(lampLow)->tz), mid = Lighting_Tile(23, Lighting_Fixture(lampMid)->tz);
            Check(before > 0.2f, "the tile before the wall is lit by its lamp");
            Check(full < 0.001f, "the tile behind a full wall gets nothing from it");
            Check(low > 0.05f && mid > 0.05f, "the tiles behind a low wall and behind a mid wall are lit: the light goes over them");
        }
    }

    printf("\nA sphere against cover (Dungeon_PushOutSphere): what a spider does\n");
    {
        BuildOpen(&g_hand);
        PutWall(&g_hand, 20, 10, COVER_LOW);
        PutWall(&g_hand, 20, 14, 0);
        Vector3 over = { TileCentre(20), 0.90f, TileCentre(10) };
        const bool movedOver = Dungeon_PushOutSphere(&g_hand, &over, 0.30f);
        Check(!movedOver && over.y == 0.90f, "a sphere of 0.3 m centred 0.9 m up over a low wall (0.45) is not touching it, and stays");
        Vector3 into = { TileCentre(20), 0.50f, TileCentre(10) };
        Dungeon_PushOutSphere(&g_hand, &into, 0.30f);
        Check(into.y >= 0.45f + 0.30f - 1e-3f, "one centred 0.5 m up is pushed up out of the top: spiders walk over cover");
        Vector3 beside = { TileCentre(20) - 1.10f, 0.30f, TileCentre(10) };
        Dungeon_PushOutSphere(&g_hand, &beside, 0.30f);
        Check(beside.x <= TileCentre(20) - 1.30f + 1e-3f && beside.x > TileCentre(20) - 1.5f, "one beside it, level with it, is pushed back out sideways");
        Vector3 aboveFull = { TileCentre(20), 0.90f, TileCentre(14) };
        Dungeon_PushOutSphere(&g_hand, &aboveFull, 0.30f);
        Check(fabsf(aboveFull.x - TileCentre(20)) > 0.5f || aboveFull.y > 5.0f, "the same sphere over a full wall is a sphere inside it, and is put out");
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
