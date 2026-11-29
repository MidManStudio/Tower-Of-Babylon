// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "floorgen_skeleton_headless.c"
// ============================================================================
// The zone skeleton, the zone graph, the sockets and the start rooms (docs/design/08, sections 5.2 to 5.4 and 10), checked against
// oracles written in this file straight from the tiles. 1,000 seeds at each of four sizes (45 by 45, 64 by 64, 81 by 81, 128 by 128):
// the zones are disjoint and inside the floor and every open tile is in one of them (or a portal, or the stair shell); every border
// between two zones is wall except where a portal is cut; the zone graph is connected; nothing is cut off; the portals are 3 to 5
// tiles wide; floor 1 has its start room (9 by 9, 7 by 7 inside, one door of three tiles, in an edge zone, reachable, facing its
// door) and no other floor has one; every floor has a console and an elevator socket on open ground. Then two to four teams on the
// sizes made for them: one room each, in different zones, and the farthest start no more than 125 percent of the nearest to the console
// and to the stairs, the distance recomputed here along the portals. Each rule is also broken on purpose in a copy of the generator
// (docs/floorgen.md says how). Inside a macro so mray's build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DFLOORGEN_SKELETON_HEADLESS_TEST -Isrc tests/floorgen_skeleton_headless.c src/dungeon/dungeon_generator.c -lm -o floorgen_skeleton_headless
// Run:
//   ./floorgen_skeleton_headless
#ifdef FLOORGEN_SKELETON_HEADLESS_TEST

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dungeon/dungeon_generator.h"
#include "dungeon/floor_access.h"
#include "floorgen/fg_hash.h"
#include "floorgen/fg_skeleton.h"

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

static FloorMap g_f, g_g;

// A wall the layout passes built (partition or pillar): the skeleton's own walls are all reserved.
static int Built(const FloorMap *f, int x, int z) { return x >= 0 && z >= 0 && x < f->w && z < f->h && f->grid[z][x].type == TILE_WALL && !(f->grid[z][x].flags & CELL_RESERVED); }

static int Solid(const FloorMap *f, int x, int z) { return x < 0 || z < 0 || x >= f->w || z >= f->h || f->grid[z][x].type == TILE_WALL; }

// ---- oracles -----------------------------------------------------------------------------------------------------------------
static int InZone(const FloorMap *f, int x, int z)
{
    for (int i = 0; i < f->zoneCount; ++i) {
        const Zone *q = &f->zones[i];
        if (x >= q->x0 && x <= q->x1 && z >= q->z0 && z <= q->z1) return i;
    }
    return -1;
}

// Open ground that belongs to no zone: the stair shell's alcoves and their doors (docs/design/08, section 2).
static int InShell(const FloorMap *f, int x, int z)
{
    const int wallX = f->w - 9;
    if (x >= wallX && (z <= 8 || z >= f->h - 9)) return 1;       // the alcoves and the doors in their west wall
    return 0;
}

// Tiles reachable on foot from the arrival in front of the down door, 4-connected.
static int g_seen[MAP_MAX * MAP_MAX], g_queue[MAP_MAX * MAP_MAX];
static int Reach(const FloorMap *f)
{
    const int W = f->w;
    memset(g_seen, 0, sizeof(int) * (size_t)(f->w * f->h));
    const int sx = f->w - 7, sz = f->h - 5;
    int head = 0, tail = 0, n = 0;
    g_seen[sz * W + sx] = 1; g_queue[tail++] = sz * W + sx;
    while (head < tail) {
        const int cur = g_queue[head++]; ++n;
        const int cx = cur % W, cz = cur / W;
        const int dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
        for (int k = 0; k < 4; ++k) {
            const int nx = cx + dx[k], nz = cz + dz[k];
            if (Solid(f, nx, nz) || g_seen[nz * W + nx]) continue;
            g_seen[nz * W + nx] = 1; g_queue[tail++] = nz * W + nx;
        }
    }
    return n;
}

// Zone to zone walking distance along the portals (centre to centre, in tiles), recomputed here.
static int g_dist[ZONES_MAX][ZONES_MAX];
static void ZoneDistances(const FloorMap *f)
{
    const int Z = f->zoneCount;
    for (int i = 0; i < Z; ++i) for (int j = 0; j < Z; ++j) g_dist[i][j] = i == j ? 0 : 1000000;
    for (int p = 0; p < f->portalCount; ++p) {
        const Zone *A = &f->zones[f->portals[p].a], *B = &f->zones[f->portals[p].b];
        const int d = abs((A->x0 + A->x1) / 2 - (B->x0 + B->x1) / 2) + abs((A->z0 + A->z1) / 2 - (B->z0 + B->z1) / 2);
        if (d < g_dist[f->portals[p].a][f->portals[p].b]) g_dist[f->portals[p].a][f->portals[p].b] = g_dist[f->portals[p].b][f->portals[p].a] = d;
    }
    for (int k = 0; k < Z; ++k) for (int i = 0; i < Z; ++i) for (int j = 0; j < Z; ++j) if (g_dist[i][k] + g_dist[k][j] < g_dist[i][j]) g_dist[i][j] = g_dist[i][k] + g_dist[k][j];
}

static int g_uf[ZONES_MAX];
static int Find(int x) { while (g_uf[x] != x) { g_uf[x] = g_uf[g_uf[x]]; x = g_uf[x]; } return x; }

int main(void)
{
    static const int SIZES[4] = { 45, 64, 81, 128 };
    printf("The skeleton on 1,000 seeds at each of four sizes (floor 1, one team)\n");
    long floors = 0, fallbacks = 0;
    long badValid = 0, badZones = 0, badStray = 0, badBorder = 0, badGraph = 0, badReach = 0, badPortal = 0, badRoom = 0, badFacing = 0, badSock = 0, badNoStart = 0, badPoint = 0, badDet = 0, badBridge = 0, badBorderRes = 0, badMargin = 0, badLane = 0, badConsoleZone = 0;
    for (int si = 0; si < 4; ++si) {
        const int n = SIZES[si];
        for (int k = 0; k < 1000; ++k) {
            const uint32_t seed = 0x2000u + (uint32_t)k * 7919u + (uint32_t)si * 104729u;
            for (int floorNo = 1; floorNo <= (k < 100 ? 2 : 1); ++floorNo) {       // floor 2 (no start room) and the determinism check on the first 100 seeds
                char why[100];
                GenerateFloorMapSized(&g_f, floorNo, seed, n, n);
                const FloorMap *f = &g_f;
                ++floors;
                if (f->usedFallback) ++fallbacks;
                if (!ValidateFloorMap(f, why, sizeof why)) ++badValid;

                // zones: inside the floor, apart, and the strip one of them
                int strips = 0;
                for (int a = 0; a < f->zoneCount; ++a) {
                    const Zone *A = &f->zones[a];
                    if (A->x0 < 1 || A->z0 < 1 || A->x1 > f->w - 2 || A->z1 > f->h - 2) ++badZones;
                    if (A->kind == ZONE_STRIP) ++strips;
                    else if (A->x1 - A->x0 + 1 < 8 || A->z1 - A->z0 + 1 < 8) ++badZones;     // no zone is narrower or lower than 8 inside
                    for (int b = a + 1; b < f->zoneCount; ++b) { const Zone *B = &f->zones[b]; if (!(A->x1 < B->x0 || B->x1 < A->x0 || A->z1 < B->z0 || B->z1 < A->z0)) ++badZones; }
                }
                if (strips != 1 || f->zoneCount < 2) ++badZones;

                // every open tile is in a zone, a portal or the stair shell; every tile of a border between two zones is wall or portal
                for (int z = 1; z < f->h - 1; ++z)
                    for (int x = 1; x < f->w - 1; ++x)
                        if (!Solid(f, x, z) && InZone(f, x, z) < 0 && !(f->grid[z][x].flags & CELL_PORTAL) && !InShell(f, x, z)) ++badStray;
                for (int a = 0; a < f->zoneCount; ++a)
                    for (int b = a + 1; b < f->zoneCount; ++b) {
                        const Zone *A = &f->zones[a], *B = &f->zones[b];
                        if (A->x1 + 2 == B->x0 || B->x1 + 2 == A->x0) {
                            const int x = A->x1 + 2 == B->x0 ? A->x1 + 1 : B->x1 + 1;
                            for (int z = FgIMax(A->z0, B->z0); z <= FgIMin(A->z1, B->z1); ++z) {
                                if (!Solid(f, x, z) && !(f->grid[z][x].flags & CELL_PORTAL)) ++badBorder;
                                else if (Solid(f, x, z) && !(f->grid[z][x].flags & CELL_RESERVED)) ++badBorderRes;
                            }
                        } else if (A->z1 + 2 == B->z0 || B->z1 + 2 == A->z0) {
                            const int z = A->z1 + 2 == B->z0 ? A->z1 + 1 : B->z1 + 1;
                            for (int x = FgIMax(A->x0, B->x0); x <= FgIMin(A->x1, B->x1); ++x) {
                                if (!Solid(f, x, z) && !(f->grid[z][x].flags & CELL_PORTAL)) ++badBorder;
                                else if (Solid(f, x, z) && !(f->grid[z][x].flags & CELL_RESERVED)) ++badBorderRes;
                            }
                        }
                    }

                // the zone graph: connected through the portals
                for (int i = 0; i < f->zoneCount; ++i) g_uf[i] = i;
                for (int p = 0; p < f->portalCount; ++p) g_uf[Find(f->portals[p].a)] = Find(f->portals[p].b);
                for (int i = 1; i < f->zoneCount; ++i) if (Find(i) != Find(0)) { ++badGraph; break; }

                // no portal is a bridge: with any one of them closed (when no other portal joins the same two zones) every zone is still reached
                for (int p = 0; p < f->portalCount; ++p) {
                    int same = 0;
                    for (int q = 0; q < f->portalCount; ++q)
                        if ((f->portals[q].a == f->portals[p].a && f->portals[q].b == f->portals[p].b) || (f->portals[q].a == f->portals[p].b && f->portals[q].b == f->portals[p].a)) ++same;
                    if (same > 1) continue;
                    for (int i = 0; i < f->zoneCount; ++i) g_uf[i] = i;
                    for (int q = 0; q < f->portalCount; ++q) if (q != p) g_uf[Find(f->portals[q].a)] = Find(f->portals[q].b);
                    int cut = 0;
                    for (int i = 1; i < f->zoneCount; ++i) if (Find(i) != Find(0)) { cut = 1; break; }
                    if (cut) { ++badBridge; break; }
                }

                // nothing is cut off
                int open = 0;
                for (int z = 0; z < f->h; ++z) for (int x = 0; x < f->w; ++x) if (!Solid(f, x, z)) ++open;
                if (Reach(f) != open) ++badReach;

                // portals: 3 to 5 wide, two tiles from the ends of a border at least 7 long, open
                for (int p = 0; p < f->portalCount; ++p) {
                    const Portal *q = &f->portals[p];
                    const int len = q->vertical ? q->z1 - q->z0 + 1 : q->x1 - q->x0 + 1;
                    if (len < 3 || len > 5) ++badPortal;
                    for (int zz = q->z0; zz <= q->z1; ++zz) for (int xx = q->x0; xx <= q->x1; ++xx) if (Solid(f, xx, zz) || !(f->grid[zz][xx].flags & CELL_PORTAL)) ++badPortal;   // every tile of it is open and marked
                    const Zone *A = &f->zones[q->a], *B = &f->zones[q->b];
                    const int lo = q->vertical ? FgIMax(A->z0, B->z0) : FgIMax(A->x0, B->x0), hi = q->vertical ? FgIMin(A->z1, B->z1) : FgIMin(A->x1, B->x1);
                    const int p0 = q->vertical ? q->z0 : q->x0, p1 = q->vertical ? q->z1 : q->x1;
                    if (p0 < lo || p1 > hi) ++badPortal;
                    if (hi - lo + 1 >= 7 && (p0 < lo + 2 || p1 > hi - 2)) ++badPortal;
                    // nothing the layout builds (a wall that is not reserved) in the portal or the two tiles in front of it on either side. The
                    // corners of the margin are left out on purpose: the pocket fill may wall a cut-off leftover there (2 floors in 4,000).
                    for (int zz = q->z0 - (q->vertical ? 0 : 2); zz <= q->z1 + (q->vertical ? 0 : 2); ++zz)
                        for (int xx = q->x0 - (q->vertical ? 2 : 0); xx <= q->x1 + (q->vertical ? 2 : 0); ++xx)
                            if (Built(f, xx, zz)) ++badMargin;
                }

                // sockets
                int rooms = 0, consoles = 0, elevators = 0;
                for (int i = 0; i < f->socketCount; ++i) {
                    const Socket *s = &f->sockets[i];
                    if (s->kind == SOCKET_START) {
                        ++rooms;
                        const int z = InZone(f, (s->x0 + s->x1) / 2, (s->z0 + s->z1) / 2);
                        const Zone *q = &f->zones[s->zone];
                        const int edge = q->x0 == 1 || q->z0 == 1 || q->z1 == f->h - 2;
                        if (z != s->zone || !edge || q->kind != ZONE_NORMAL || s->x1 - s->x0 != 8 || s->z1 - s->z0 != 8) ++badRoom;
                        int wallsOnRing = 0, openInside = 0;
                        for (int zz = s->z0; zz <= s->z1; ++zz) for (int xx = s->x0; xx <= s->x1; ++xx) {
                            const int ring = xx == s->x0 || xx == s->x1 || zz == s->z0 || zz == s->z1;
                            if (ring && Solid(f, xx, zz)) ++wallsOnRing;
                            if (!ring && !Solid(f, xx, zz) && (f->grid[zz][xx].flags & CELL_RESERVED)) ++openInside;
                        }
                        if (wallsOnRing != 32 - 3 || openInside != 49) ++badRoom;          // a ring of 32 tiles with a door of three, 7 by 7 inside
                        float px, pz, yaw;
                        if (!Floor_StartPoint(f, s->slot, &px, &pz, &yaw)) { ++badPoint; continue; }
                        // facing: four tiles ahead of the middle is the door
                        const int dx = (int)lroundf(sinf(yaw)), dz = (int)lroundf(cosf(yaw));      // the player's forward is (sin yaw, cos yaw), as player_controller.c's look direction
                        const int mx = (s->x0 + s->x1) / 2, mz = (s->z0 + s->z1) / 2;
                        if (fabsf(px - (float)mx * TILE_SIZE) > 0.01f || fabsf(pz - (float)mz * TILE_SIZE) > 0.01f) ++badPoint;
                        if (Solid(f, mx + 4 * dx, mz + 4 * dz) || (dx == 0 && dz == 0)) ++badFacing;
                        // the lane in front of the door, 5 wide and 3 deep, has nothing built in it
                        for (int a = 2; a <= 6; ++a)
                            for (int d = 1; d <= 3; ++d) {
                                int lx = 0, lz = 0;
                                switch (s->dir) {
                                    case DIR_EAST:  lx = s->x1 + d; lz = s->z0 + a; break;
                                    case DIR_WEST:  lx = s->x0 - d; lz = s->z0 + a; break;
                                    case DIR_SOUTH: lx = s->x0 + a; lz = s->z1 + d; break;
                                    default:        lx = s->x0 + a; lz = s->z0 - d; break;
                                }
                                if (Built(f, lx, lz)) ++badLane;
                            }
                    } else if (s->kind == SOCKET_CONSOLE) {
                        ++consoles;
                        for (int zz = s->z0; zz <= s->z1; ++zz) for (int xx = s->x0; xx <= s->x1; ++xx) if (Solid(f, xx, zz) || InShell(f, xx, zz)) ++badSock;
                        for (int zz = s->z0 - 1; zz <= s->z1 + 1; ++zz) for (int xx = s->x0 - 1; xx <= s->x1 + 1; ++xx) if (Built(f, xx, zz)) ++badLane;
                        {
                            const FloorShell sh = FloorShell_Make(f->w, f->h);
                            const int zUp = InZone(f, sh.upApproachX, sh.upApproachZ), zDown = InZone(f, sh.downApproachX, sh.downApproachZ);
                            if (s->zone == zUp || s->zone == zDown) ++badConsoleZone;                // not in the zone of either stairs
                            for (int j = 0; j < f->socketCount; ++j) if (f->sockets[j].kind == SOCKET_START && f->sockets[j].zone == s->zone) ++badConsoleZone;   // nor in a start room's zone
                        }
                        float cx, cz;
                        if (!Floor_ConsolePoint(f, &cx, &cz) || fabsf(cx - (float)((s->x0 + s->x1) / 2) * TILE_SIZE) > 0.01f) ++badSock;
                    } else if (s->kind == SOCKET_ELEVATOR) {
                        ++elevators;
                        for (int zz = s->z0; zz <= s->z1; ++zz) for (int xx = s->x0; xx <= s->x1; ++xx) if (Solid(f, xx, zz)) ++badSock;
                        if (f->zones[s->zone].kind != ZONE_STRIP) ++badSock;
                        for (int zz = s->z0 - 1; zz <= s->z1 + 1; ++zz) for (int xx = s->x0 - 1; xx <= s->x1 + 1; ++xx) if (Built(f, xx, zz)) ++badLane;
                    }
                }
                if (consoles != 1 || elevators != 1) ++badSock;
                if (floorNo == 1 && rooms != 1) ++badNoStart;
                if (floorNo != 1 && (rooms != 0 || f->startCount != 0)) ++badNoStart;
                if (f->startCount != rooms) ++badNoStart;

                // determinism
                if (k < 100) {
                    GenerateFloorMapSized(&g_g, floorNo, seed, n, n);
                    if (FgFloorHash(&g_g) != FgFloorHash(f)) ++badDet;
                }
            }
        }
    }
    Check(floors == 4400, "4,400 floors: floor 1 of 1,000 seeds at each of 45, 64, 81 and 128, and floor 2 of the first 100 of each");
    Check(badValid == 0, "every floor passes ValidateFloorMap, which now checks the skeleton as well");
    Check(badZones == 0, "the zones lie inside the floor, do not overlap, and there is one east strip zone");
    Check(badStray == 0, "every open tile is in a zone, a portal or the stair shell");
    Check(badBorder == 0, "a border between two zones is wall everywhere except where a portal is cut");
    Check(badGraph == 0, "the zone graph is connected through the portals");
    Check(badReach == 0, "every open tile can be reached on foot from the arrival: nothing is cut off");
    Check(badPortal == 0, "portals are 3 to 5 tiles wide, open, inside the border they cut, two tiles from its ends where it is long enough");
    Check(badRoom == 0 && badPoint == 0, "a start room is 9 by 9 with 7 by 7 inside and a door of three tiles, in an edge zone, and Floor_StartPoint is its middle");
    Check(badFacing == 0, "and the player starts facing its door");
    Check(badNoStart == 0, "floor 1 has its start room and no other floor has one");
    Check(badBorderRes == 0, "every wall of a border between two zones is reserved, so the layout passes leave it alone");
    Check(badBridge == 0, "no portal is a bridge: close any one and every zone is still reached (no room with one door)");
    Check(badMargin == 0, "nothing is built in a portal or the two tiles in front of it on either side");
    Check(badLane == 0, "nothing is built in front of a start room's door (5 by 3) or within a tile of the console or the elevator");
    Check(badConsoleZone == 0, "the console is in neither stairs' zone and not in a start room's zone");
    Check(badSock == 0, "every floor has one console and one elevator socket, on open ground, the console outside the alcoves");
    Check(badDet == 0, "the same seed and size give the same floor, skeleton included (the first 100 seeds)");
    printf("      (%ld of %ld floors fell back to the plain layout)\n", fallbacks, floors);
    Check(fallbacks * 100 <= floors, "at most 1 floor in 100 needs the fallback layout");

    printf("\nTwo to four teams\n");
    static const struct { int teams, size; } TEAMS[] = { { 2, 64 }, { 2, 81 }, { 3, 81 }, { 3, 100 }, { 4, 100 }, { 4, 128 } };
    long tFloors = 0, tFallback = 0, badCount = 0, badZoneShare = 0, badFair = 0, badTeamValid = 0;
    long fairBad[6] = { 0 };
    for (int ti = 0; ti < 6; ++ti)
        for (int k = 0; k < 300; ++k) {
            const GenParams gp = { TEAMS[ti].size, TEAMS[ti].size, TEAMS[ti].teams };
            char why[100];
            GenerateFloorMapEx(&g_f, 1, 0x3000u + (uint32_t)k * 6029u, &gp);
            const FloorMap *f = &g_f;
            ++tFloors;
            if (!ValidateFloorMap(f, why, sizeof why)) ++badTeamValid;
            if (f->usedFallback) { ++tFallback; continue; }                        // the fallback takes any starts: fairness is not promised there
            if (f->startCount != TEAMS[ti].teams) { ++badCount; continue; }
            int zones[4], zc = 0, consoleZone = -1;
            for (int i = 0; i < f->socketCount; ++i) {
                if (f->sockets[i].kind == SOCKET_START) zones[zc++] = f->sockets[i].zone;
                if (f->sockets[i].kind == SOCKET_CONSOLE) consoleZone = f->sockets[i].zone;
            }
            for (int a = 0; a < zc; ++a) for (int b = a + 1; b < zc; ++b) if (zones[a] == zones[b]) ++badZoneShare;
            const int up = InZone(f, f->w - 10, 4);
            ZoneDistances(f);
            for (int metric = 0; metric < 2; ++metric) {
                const int target = metric == 0 ? consoleZone : up;
                int lo = 1 << 30, hi = 0;
                for (int a = 0; a < zc; ++a) { const int d = g_dist[zones[a]][target]; if (d < lo) lo = d; if (d > hi) hi = d; }
                if (target < 0 || hi * 100 > lo * 125) { ++badFair; ++fairBad[ti]; break; }
            }
        }
    Check(tFloors == 1800, "1,800 floors: 300 seeds for each of 2 teams at 64 and 81, 3 teams at 81 and 100, 4 teams at 100 and 128");
    Check(badTeamValid == 0, "every one passes ValidateFloorMap");
    printf("      (%ld of %ld fell back)\n", tFallback, tFloors);
    Check(tFallback * 50 <= tFloors, "at most 1 floor in 50 needs the fallback layout with several teams");
    Check(badCount == 0, "every other floor has one start room for each team");
    Check(badZoneShare == 0, "in different zones");
    Check(badFair == 0, "and the farthest start is within 125 percent of the nearest to the console and to the up stairs, by distances recomputed along the portals");

    if (g_failures) { printf("\nFAILED (%d failure%s)\n", g_failures, g_failures == 1 ? "" : "s"); return 1; }
    printf("\nALL PASSED (0 failures)\n");
    return 0;
}

#endif
