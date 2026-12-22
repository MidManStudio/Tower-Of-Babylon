// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "floorgen_zones_headless.c"
// ============================================================================
// The office block and the storage hall (round R3, docs/design/08, section 8, "fg_zones.h"). (1) The plans on their own, for every zone
// size from 1 to 40 by 1 to 40: when a plan exists, how big it is, and what it looks like, checked from the walls it draws and not from its
// own fields: an office block's walls number 10k + 5 a side (k suites in a row), every suite is a closed 3 by 3 room with one door in its
// door wall, the corridor is one piece 3 wide, the block turned over is its mirror, and nothing stands within 3 tiles of the zone's edge; a
// storage hall's shelves are rows 4 apart with 3-tile aisles between them, runs of 7 and gaps of 3 along them, and the same margin.
// (2) The zones on 2,880 generated floors (60 seeds, floors 1 to 12, four sizes): an office zone on the map is its plan, wall for wall, one
// way up or the other, every open tile of it reachable on foot from the arrival, its walls full walls of the partition kind; a storage zone is
// its plan, shelf for shelf, in mid cover; both are 3 tiles clear of the zone's border; the report's counts of each zone type are the zones
// that have it; only normal zones have a fill, a zone with a room has a lounge or none, and every type turns up. Inside a macro so mray's
// build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DFLOORGEN_ZONES_HEADLESS_TEST -Isrc tests/floorgen_zones_headless.c src/dungeon/dungeon_generator.c -lm -o floorgen_zones_headless
// Run:
//   ./floorgen_zones_headless
#ifdef FLOORGEN_ZONES_HEADLESS_TEST

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dungeon/dungeon_generator.h"
#include "dungeon/floor_access.h"
#include "floorgen/fg_zones.h"

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

static FloorMap g_f;

// ---- the plans, drawn into a grid -------------------------------------------------------------------------------------------
#define PG 48
static unsigned char g_grid[PG][PG];       // 1 = a wall, 0 = open, as the plan says, for a zone whose top left is (0, 0)

static void DrawOffices(const FgOffices *p, int w, int h) { for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) g_grid[z][x] = (unsigned char)FgOffices_At(p, x, z); }
static void DrawStorage(const FgStorage *p, int w, int h) { for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) g_grid[z][x] = FgStorage_At(p, x, z) ? 1 : 0; }

static int Walls(int w, int h) { int n = 0; for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) n += g_grid[z][x]; return n; }

// The tiles of the zone nearer than 3 to its edge that are walls.
static int InMargin(int w, int h)
{
    int n = 0;
    for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) if (g_grid[z][x] && (x < MIN_CORRIDOR_TILES || z < MIN_CORRIDOR_TILES || x >= w - MIN_CORRIDOR_TILES || z >= h - MIN_CORRIDOR_TILES)) ++n;
    return n;
}

// Components of open tiles (4-connected) of the zone with the doors shut: a door is an open tile with a wall on both sides of it along one axis
// and open ground on the other (a corridor tile never has walls on both sides of it, and neither does a tile inside a suite, 3 wide).
// Returns how many components are exactly 9 tiles (the suites) and writes how many there are in all.
static int g_comp[PG][PG];
static int Components(int w, int h, int *all, int *nine, int *doors)
{
    static unsigned char shut[PG][PG];
    *doors = 0;
    for (int z = 0; z < h; ++z)
        for (int x = 0; x < w; ++x) {
            shut[z][x] = g_grid[z][x];
            if (g_grid[z][x]) continue;
            const int wx = x > 0 && x < w - 1 && g_grid[z][x - 1] && g_grid[z][x + 1], wz = z > 0 && z < h - 1 && g_grid[z - 1][x] && g_grid[z + 1][x];
            if (wx != wz) { shut[z][x] = 1; ++*doors; }        // one pair of walls only: a door
        }
    memset(g_comp, 0, sizeof g_comp);
    int n = 0, nines = 0;
    for (int z = 0; z < h; ++z)
        for (int x = 0; x < w; ++x) {
            if (shut[z][x] || g_comp[z][x]) continue;
            ++n;
            int stack[PG * PG], sp = 0, size = 0;
            stack[sp++] = z * PG + x; g_comp[z][x] = n;
            while (sp > 0) {
                const int cur = stack[--sp], cx = cur % PG, cz = cur / PG; ++size;
                static const int dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
                for (int k = 0; k < 4; ++k) {
                    const int nx = cx + dx[k], nz = cz + dz[k];
                    if (nx < 0 || nz < 0 || nx >= w || nz >= h || shut[nz][nx] || g_comp[nz][nx]) continue;
                    g_comp[nz][nx] = n; stack[sp++] = nz * PG + nx;
                }
            }
            if (size == 9) ++nines;
        }
    *all = n; *nine = nines;
    return nines;
}

// ---- generated floors ----------------------------------------------------------------------------------------------------------
static int g_seen[MAP_MAX * MAP_MAX], g_queue[MAP_MAX * MAP_MAX];
static void Reach(const FloorMap *f)
{
    const int W = f->w;
    memset(g_seen, 0, sizeof(int) * (size_t)(f->w * f->h));
    const int sx = (int)(f->startX / TILE_SIZE + 0.5f), sz = (int)(f->startZ / TILE_SIZE + 0.5f);      // the middle of the first spawn room (round R5)
    int head = 0, tail = 0;
    g_seen[sz * W + sx] = 1; g_queue[tail++] = sz * W + sx;
    while (head < tail) {
        const int cur = g_queue[head++], cx = cur % W, cz = cur / W;
        static const int dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
        for (int k = 0; k < 4; ++k) {
            const int nx = cx + dx[k], nz = cz + dz[k];
            if (nx < 0 || nz < 0 || nx >= f->w || nz >= f->h || f->grid[nz][nx].type == TILE_WALL || g_seen[nz * W + nx]) continue;
            g_seen[nz * W + nx] = 1; g_queue[tail++] = nz * W + nx;
        }
    }
}

int main(void)
{
    printf("The plans\n");
    {
        long sizes = 0, planWrong = 0, countWrong = 0, suiteWrong = 0, corrWrong = 0, mirrorWrong = 0, marginWrong = 0, fits = 0, fitsOne = 0, fitsTwo = 0;
        for (int w = 1; w <= 40; ++w)
            for (int h = 1; h <= 40; ++h) {
                ++sizes;
                FgOffices p0, p1;
                memset(&p0, 0, sizeof p0); memset(&p1, 0, sizeof p1);
                const int uw = w - 6, uh = h - 6, A = uw > uh ? uw : uh, B = uw > uh ? uh : uw;
                const int k = (A - 1) / 4;
                const int expectPlan = uw >= 1 && uh >= 1 && k >= 2 && B >= 8;
                const int has0 = FgOffices_Plan(0, 0, w, h, false, &p0), has1 = FgOffices_Plan(0, 0, w, h, true, &p1);
                if (has0 != expectPlan || has1 != expectPlan) { ++planWrong; continue; }
                if (!expectPlan) continue;
                ++fits;
                const int twoSides = B >= 13;
                if (twoSides) ++fitsTwo; else ++fitsOne;
                DrawOffices(&p0, w, h);
                if (Walls(w, h) != (twoSides ? 2 : 1) * (10 * k + 5)) ++countWrong;
                if (InMargin(w, h)) ++marginWrong;
                int all, nine, doors;
                Components(w, h, &all, &nine, &doors);
                if (nine != (twoSides ? 2 : 1) * k || doors != (twoSides ? 2 : 1) * k) ++suiteWrong;
                if (all != nine + 1) ++corrWrong;                                       // every suite closed, and the rest is the corridor and the outside in one piece
                static unsigned char keep[PG][PG];
                for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) keep[z][x] = g_grid[z][x];
                DrawOffices(&p1, w, h);
                // the turned-over block is the mirror image across the block's cross axis: the same number of walls, and not the same picture
                int same = 1;
                for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) if (keep[z][x] != g_grid[z][x]) same = 0;
                if (Walls(w, h) != (twoSides ? 2 : 1) * (10 * k + 5)) ++mirrorWrong;
                if (!twoSides && same) ++mirrorWrong;                                   // one side: flipping puts it on the other side
                if (InMargin(w, h)) ++marginWrong;
            }
        printf("      %ld zone sizes; an office block fits %ld of them (%ld with one row of suites, %ld with two)\n", sizes, fits, fitsOne, fitsTwo);
        Check(planWrong == 0, "an office plan exists exactly when the inside (3 tiles in from the edge) has room for 2 suites along and 8 across");
        Check(countWrong == 0, "its walls number 10k + 5 for each row of k suites (the back wall, the door wall with its k gaps, k + 1 walls of 3 between the suites)");
        Check(suiteWrong == 0 && corrWrong == 0, "k closed rooms of 3 by 3 a side, each with one door, and the corridor and everything else is one piece");
        Check(mirrorWrong == 0, "turned over, the block has as many walls and (with one row of suites) is a different picture");
        Check(marginWrong == 0, "no wall within 3 tiles of the zone's edge, either way up");

        long stPlanWrong = 0, stRows = 0, stAisle = 0, stRuns = 0, stMargin = 0, stCount = 0, stFits = 0;
        for (int w = 1; w <= 40; ++w)
            for (int h = 1; h <= 40; ++h) {
                FgStorage p;
                const int uw = w - 6, uh = h - 6, A = uw >= uh ? uw : uh, B = uw >= uh ? uh : uw;
                const int rem = A % 10, lenA = A - ((rem >= 1 && rem <= 2) ? rem : 0);
                const int expectPlan = uw >= 1 && uh >= 1 && lenA >= 5 && (B + 3) / 4 >= 1;
                if (FgStorage_Plan(0, 0, w, h, &p) != expectPlan) { ++stPlanWrong; continue; }
                if (!expectPlan) continue;
                ++stFits;
                DrawStorage(&p, w, h);
                if (InMargin(w, h)) ++stMargin;
                // the shelf rows: along the longer side; a row is a line of the grid with shelf tiles, rows are 4 apart, between two of them 3 open lines
                const int alongX = uw >= uh;
                int rows = 0, lastRow = -100, rowGap = 1, aisle = 1;
                long shelves = 0;
                for (int c = 0; c < (alongX ? h : w); ++c) {
                    int n = 0;
                    for (int a = 0; a < (alongX ? w : h); ++a) n += alongX ? g_grid[c][a] : g_grid[a][c];
                    if (!n) continue;
                    ++rows; shelves += n;
                    if (lastRow >= 0 && c - lastRow != 4) rowGap = 0;
                    lastRow = c;
                }
                // runs along a row: every run but the last is 7 long, the last 3 to 7, and the gaps between runs are 3
                int runsOk = 1;
                {
                    int firstRow = -1;
                    for (int c = 0; c < (alongX ? h : w) && firstRow < 0; ++c) { int n = 0; for (int a = 0; a < (alongX ? w : h); ++a) n += alongX ? g_grid[c][a] : g_grid[a][c]; if (n) firstRow = c; }
                    const int lim = alongX ? w : h;
                    int runLen[PG], gapLen[PG], nr = 0, ng = 0, cur = 0, gap = 0, started = 0;
                    for (int a = 0; a <= lim; ++a) {
                        const int v = a < lim ? (alongX ? g_grid[firstRow][a] : g_grid[a][firstRow]) : 0;
                        if (v) { if (!cur && started) gapLen[ng++] = gap; ++cur; gap = 0; started = 1; }
                        else { if (cur) { runLen[nr++] = cur; cur = 0; } if (started) ++gap; }
                    }
                    for (int i = 0; i < nr - 1; ++i) if (runLen[i] != 7) runsOk = 0;
                    if (nr < 1 || runLen[nr - 1] < 3 || runLen[nr - 1] > 7) runsOk = 0;
                    for (int i = 0; i < ng; ++i) if (gapLen[i] != 3) runsOk = 0;
                }
                if (!runsOk) ++stRuns;
                if (rows != (B + 3) / 4 || !rowGap) ++stRows;
                aisle = rowGap;                                                          // rows 4 apart leaves 3 open lines between them
                if (!aisle) ++stAisle;
                // the count: rows times the shelf tiles of one row
                long perRow = 0;
                for (int a = 0; a < lenA; ++a) if (a % 10 < 7) ++perRow;
                if (shelves != perRow * rows) ++stCount;
            }
        printf("      %ld storage plans fit among 1,600 zone sizes\n", stFits);
        Check(stPlanWrong == 0, "a storage plan exists exactly when the inside has a run of 5 or more along the long side (a stub of 1 or 2 at the end is left out)");
        Check(stRows == 0 && stAisle == 0, "shelf rows are 4 apart, as many as fit across (one per 4 tiles, the last one counted), so the aisles between them are 3 wide");
        Check(stRuns == 0, "a row is runs of shelf no longer than 7 with gaps of 3");
        Check(stCount == 0, "the shelf tiles number rows times the tiles of one row");
        Check(stMargin == 0, "nothing within 3 tiles of the zone's edge");
    }

    printf("\nThe zones on generated floors\n");
    {
        static const int SIZES[4] = { 45, 64, 81, 128 };
        long floors = 0, offices = 0, stores = 0, farms = 0, lounges = 0, halls = 0, safes = 0, arenas = 0;
        long officeBad = 0, officeFlipSeen[2] = { 0, 0 }, officeReach = 0, officeWall = 0, officeMargin = 0, storeBad = 0, storeReach = 0, storeMargin = 0, storeCover = 0;
        long reportBad = 0, fillBad = 0, roomBad = 0, socketBlocked = 0, bySize[4][2] = { { 0 } };
        for (int si = 0; si < 4; ++si)
            for (unsigned seed = 1; seed <= 60; ++seed)
                for (int fl = 1; fl <= 12; ++fl) {
                    GenerateFloorMapSized(&g_f, fl, 0xA000u + seed * 7919u, SIZES[si], SIZES[si]);
                    const FloorMap *f = &g_f;
                    ++floors;
                    int cnt[ZONE_FILL_LAST + 1] = { 0 };
                    Reach(f);
                    // the console and the generator, and a tile round each, and the elevator's car and the lane before its door, are open ground whatever fills their zone
                    for (int k = 0; k < f->socketCount; ++k) {
                        const Socket *s = &f->sockets[k];
                        if (s->kind == SOCKET_ELEVATOR) {            // a ring of wall round a car: the car and the lane in front of the door are open ground
                            int lx0, lz0, lx1, lz1;
                            FgDoor_Lane(s, &lx0, &lz0, &lx1, &lz1);
                            for (int z = lz0; z <= lz1; ++z) for (int x = lx0; x <= lx1; ++x) if (f->grid[z][x].type == TILE_WALL) ++socketBlocked;
                            for (int z = s->z0 + 1; z < s->z1; ++z) for (int x = s->x0 + 1; x < s->x1; ++x) if (f->grid[z][x].type == TILE_WALL) ++socketBlocked;
                            continue;
                        }
                        if (s->kind != SOCKET_CONSOLE && s->kind != SOCKET_POWER) continue;
                        for (int z = s->z0 - 1; z <= s->z1 + 1; ++z) for (int x = s->x0 - 1; x <= s->x1 + 1; ++x) if (x < 0 || z < 0 || x >= f->w || z >= f->h || f->grid[z][x].type == TILE_WALL) ++socketBlocked;
                    }
                    for (int i = 0; i < f->zoneCount; ++i) {
                        const Zone *q = &f->zones[i];
                        ++cnt[q->fill];
                        if (q->kind != ZONE_NORMAL && q->fill != ZONE_FILL_HALL) ++fillBad;
                        if (q->fill == ZONE_FILL_HALL || q->fill == ZONE_FILL_LOUNGE || q->fill == ZONE_FILL_CUBICLES || q->fill == ZONE_FILL_SAFE || q->fill == ZONE_FILL_ARENA || q->fill >= ZONE_FILL_GARDEN) {
                            for (int k = 0; k < f->socketCount; ++k)
                                if (f->sockets[k].zone == i && Socket_IsMission(f->sockets[k].kind) && q->fill != ZONE_FILL_LOUNGE && q->fill != ZONE_FILL_HALL && q->fill != ZONE_FILL_GARDEN && q->fill != ZONE_FILL_SPORE && q->fill != ZONE_FILL_MACHINE) ++roomBad;
                            continue;
                        }
                        const int zw = q->x1 - q->x0 + 1, zh = q->z1 - q->z0 + 1;
                        for (int k = 0; k < f->socketCount; ++k) if (f->sockets[k].zone == i && Socket_IsMission(f->sockets[k].kind)) ++roomBad;     // a room leaves no space for these
                        if (q->fill == ZONE_FILL_OFFICES) {
                            ++bySize[si][0];
                            int flipOk[2] = { 1, 1 };
                            for (int flip = 0; flip < 2; ++flip) {
                                FgOffices p;
                                if (!FgOffices_Plan(q->x0, q->z0, zw, zh, flip != 0, &p)) { flipOk[flip] = 0; continue; }
                                for (int z = q->z0; z <= q->z1 && flipOk[flip]; ++z)
                                    for (int x = q->x0; x <= q->x1; ++x) {
                                        const MapCell *c = &f->grid[z][x];
                                        const int want = FgOffices_At(&p, x, z);
                                        if (want) { if (c->type != TILE_WALL || c->cover != 0 || c->variant != WALL_PARTITION) { flipOk[flip] = 0; break; } }
                                        else if (c->type == TILE_WALL) { flipOk[flip] = 0; break; }
                                    }
                            }
                            if (!flipOk[0] && !flipOk[1]) ++officeBad;
                            else ++officeFlipSeen[flipOk[1] && !flipOk[0] ? 1 : 0];
                            for (int z = q->z0; z <= q->z1; ++z)
                                for (int x = q->x0; x <= q->x1; ++x) {
                                    const MapCell *c = &f->grid[z][x];
                                    if (c->type != TILE_WALL) { if (!g_seen[z * f->w + x]) ++officeReach; continue; }
                                    if (c->variant != WALL_PARTITION || c->cover) ++officeWall;
                                    if (x < q->x0 + MIN_CORRIDOR_TILES || x > q->x1 - MIN_CORRIDOR_TILES || z < q->z0 + MIN_CORRIDOR_TILES || z > q->z1 - MIN_CORRIDOR_TILES) ++officeMargin;
                                }
                        } else if (q->fill == ZONE_FILL_STORAGE) {
                            ++bySize[si][1];
                            FgStorage p;
                            int ok = FgStorage_Plan(q->x0, q->z0, zw, zh, &p);
                            for (int z = q->z0; z <= q->z1 && ok; ++z)
                                for (int x = q->x0; x <= q->x1; ++x) {
                                    const MapCell *c = &f->grid[z][x];
                                    const int want = FgStorage_At(&p, x, z);
                                    if (want) { if (c->type != TILE_WALL || c->cover != COVER_MID || c->variant != WALL_COVER) { ok = 0; break; } }
                                    else if (c->type == TILE_WALL) { ok = 0; break; }
                                }
                            if (!ok) ++storeBad;
                            for (int z = q->z0; z <= q->z1; ++z)
                                for (int x = q->x0; x <= q->x1; ++x) {
                                    const MapCell *c = &f->grid[z][x];
                                    if (c->type != TILE_WALL) { if (!g_seen[z * f->w + x]) ++storeReach; continue; }
                                    if (c->cover != COVER_MID) ++storeCover;
                                    if (x < q->x0 + MIN_CORRIDOR_TILES || x > q->x1 - MIN_CORRIDOR_TILES || z < q->z0 + MIN_CORRIDOR_TILES || z > q->z1 - MIN_CORRIDOR_TILES) ++storeMargin;
                                }
                        }
                    }
                    if (f->cubicleZones != cnt[ZONE_FILL_CUBICLES] || f->loungeZones != cnt[ZONE_FILL_LOUNGE] || f->officeZones != cnt[ZONE_FILL_OFFICES] || f->storageZones != cnt[ZONE_FILL_STORAGE]) {
                        // a floor with a safe zone or an arena counts its lounge fills apart from the zones it names
                        if (f->floorKind != FLOOR_KIND_BOSS && f->safeZone == 0) ++reportBad;
                        else if (f->officeZones != cnt[ZONE_FILL_OFFICES] || f->storageZones != cnt[ZONE_FILL_STORAGE] || f->cubicleZones != cnt[ZONE_FILL_CUBICLES]) ++reportBad;
                    }
                    farms += cnt[ZONE_FILL_CUBICLES]; lounges += cnt[ZONE_FILL_LOUNGE]; offices += cnt[ZONE_FILL_OFFICES]; stores += cnt[ZONE_FILL_STORAGE];
                    halls += cnt[ZONE_FILL_HALL]; safes += cnt[ZONE_FILL_SAFE]; arenas += cnt[ZONE_FILL_ARENA];
                }
        printf("      %ld floors: zones: %ld halls, %ld farms, %ld lounges, %ld office blocks, %ld storage halls, %ld safe, %ld arenas\n", floors, halls, farms, lounges, offices, stores, safes, arenas);
        printf("      office blocks by size: 45 %ld, 64 %ld, 81 %ld, 128 %ld; storage halls: 45 %ld, 64 %ld, 81 %ld, 128 %ld; flips seen %ld and %ld\n", bySize[0][0], bySize[1][0], bySize[2][0], bySize[3][0], bySize[0][1], bySize[1][1], bySize[2][1], bySize[3][1], officeFlipSeen[0], officeFlipSeen[1]);
        Check(officeBad == 0, "every office zone on a map is its plan, wall for wall, one way up or the other: full walls where the plan says and open ground everywhere else");
        Check(officeWall == 0 && officeMargin == 0, "its walls are partition walls (not cover), and none is within 3 tiles of the zone's edge");
        Check(officeReach == 0, "every open tile of an office zone, the suites included, can be reached on foot from the arrival (the doors are open)");
        Check(storeBad == 0 && storeCover == 0, "every storage zone is its plan, shelf for shelf, in mid cover, and has nothing else standing in it");
        Check(storeMargin == 0 && storeReach == 0, "its shelves are 3 tiles clear of the zone's edge and every open tile of it can be reached");
        Check(reportBad == 0, "the report's counts of office blocks and storage halls (and of farms and lounges, when no zone is special) are the zones that have that fill");
        Check(socketBlocked == 0, "no fill puts a wall on the console or the elevator or the tile round them");
        Check(fillBad == 0, "only a normal zone has a fill other than the hall");
        Check(roomBad == 0, "a zone with a room in it is a lounge, a hall or a theme's own cover fill, never a farm, an office block or a storage hall");
        Check(offices > 150 && stores > 50 && farms > 100 && lounges > 500, "every type turns up, many times (offices and storage need a big zone: they are rarer than the lounge)");
        Check(officeFlipSeen[0] > 20 && officeFlipSeen[1] > 20, "and an office block comes both ways up");
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
