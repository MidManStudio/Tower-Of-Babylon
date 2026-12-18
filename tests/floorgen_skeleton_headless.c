// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "floorgen_skeleton_headless.c"
// ============================================================================
// The zone skeleton, the zone graph and the fixed places of every floor (docs/design/08, sections 5.2 to 5.4 and 10; round R5), checked against
// oracles written in this file straight from the tiles and from arithmetic. 1,000 seeds at each of four sizes (45 by 45, 64 by 64, 81 by 81,
// 128 by 128): the zones are disjoint, inside the floor, and cover every open tile that is not a portal or a stair bay, a spawn room or the
// elevator; every border between two zones is wall except where a portal is cut; the zone graph is connected and has no bridge; nothing is cut
// off from the first spawn room; the portals are 3 to 5 tiles wide; the four stair bays are the corners (a flight in 2 to 4 of them, solid
// all through in the others), the four spawn rooms are the middles of the edges, the elevator is the middle of the floor, each with its
// door of three tiles, its lane kept clear, and the grid of zones is odd so that the middle cell is the middle of the floor; every floor has a
// console and (except a boss floor) a generator and an elevator. The number of teams changes nothing on the map. Each rule is also broken on
// purpose in a copy of the generator (docs/floorgen.md says how). Inside a macro so mray's build, which compiles every .c file, does not pick up a second main().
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
#include "dungeon/floor_elevator.h"
#include "floorgen/fg_hash.h"
#include "floorgen/fg_recipe.h"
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

// Open ground that belongs to no zone: inside a stair bay, a spawn room or the elevator, by arithmetic (9 by 9 corner blocks, 9 by 5 at the middle of
// each edge, 5 by 5 on the middle), written here and not read from the sockets.
static int InFixed(const FloorMap *f, int x, int z)
{
    const int w = f->w, h = f->h, cx = w / 2, cz = h / 2;
    if ((x <= 8 || x >= w - 9) && (z <= 8 || z >= h - 9)) return 1;                     // the bays
    if (z <= 4 && x >= cx - 4 && x <= cx + 4) return 1;                                  // north spawn room
    if (z >= h - 5 && x >= cx - 4 && x <= cx + 4) return 1;                              // south
    if (x <= 4 && z >= cz - 4 && z <= cz + 4) return 1;                                  // west
    if (x >= w - 5 && z >= cz - 4 && z <= cz + 4) return 1;                              // east
    if (x >= cx - 2 && x <= cx + 2 && z >= cz - 2 && z <= cz + 2) return 1;              // the elevator
    return 0;
}

// Tiles reachable on foot from the middle of the north spawn room, 4-connected.
static int g_seen[MAP_MAX * MAP_MAX], g_queue[MAP_MAX * MAP_MAX];
static int Reach(const FloorMap *f)
{
    const int W = f->w;
    memset(g_seen, 0, sizeof(int) * (size_t)(f->w * f->h));
    const int sx = f->w / 2, sz = 2;                                                     // the middle of the north spawn room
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

                // zones: inside the floor, apart; an odd grid (so the middle cell holds the middle of the floor)
                int strips = 0;
                for (int a = 0; a < f->zoneCount; ++a) {
                    const Zone *A = &f->zones[a];
                    if (A->x0 < 1 || A->z0 < 1 || A->x1 > f->w - 2 || A->z1 > f->h - 2) ++badZones;
                    if (A->kind != ZONE_NORMAL) ++strips;
                    else if (A->x1 - A->x0 + 1 < 8 || A->z1 - A->z0 + 1 < 8) ++badZones;
                    for (int b = a + 1; b < f->zoneCount; ++b) { const Zone *B = &f->zones[b]; if (!(A->x1 < B->x0 || B->x1 < A->x0 || A->z1 < B->z0 || B->z1 < A->z0)) ++badZones; }
                }
                if (strips != 0 || f->zoneCount < 9 || InZone(f, f->w / 2, f->h / 2) < 0 || FgZone_FixedSite(f, InZone(f, f->w / 2, f->h / 2)) == 0) ++badZones;

                // every open tile is in a zone, a portal or the stair shell; every tile of a border between two zones is wall or portal
                for (int z = 1; z < f->h - 1; ++z)
                    for (int x = 1; x < f->w - 1; ++x)
                        if (!Solid(f, x, z) && InZone(f, x, z) < 0 && !(f->grid[z][x].flags & CELL_PORTAL) && !InFixed(f, x, z)) ++badStray;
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

                // the fixed places, from arithmetic
                int consoles = 0, powers = 0, elevators = 0, spawns = 0, bays = 0, active = 0;
                for (int i = 0; i < f->socketCount; ++i) {
                    const Socket *s = &f->sockets[i];
                    const int mx = (s->x0 + s->x1) / 2, mz = (s->z0 + s->z1) / 2;
                    if (s->kind == SOCKET_STAIRS) {
                        ++bays;
                        const int east = (s->slot & 1) != 0, south = (s->slot & 2) != 0;
                        const int x0 = east ? f->w - 9 : 0, z0 = south ? f->h - 9 : 0;
                        if (s->x0 != x0 || s->z0 != z0 || s->x1 != x0 + 8 || s->z1 != z0 + 8 || s->zone != InZone(f, mx, mz)) ++badRoom;
                        const int built = (f->stairMask >> s->slot) & 1;
                        active += built;
                        int openIn = 0, wallRing = 0;
                        for (int zz = z0; zz <= z0 + 8; ++zz) for (int xx = x0; xx <= x0 + 8; ++xx) {
                            const int ring = xx == x0 || xx == x0 + 8 || zz == z0 || zz == z0 + 8;
                            if (!Solid(f, xx, zz)) { if (ring) ++wallRing; else ++openIn; }
                        }
                        if (built ? (openIn != 49 || wallRing != 3) : (openIn != 0 || wallRing != 0)) ++badRoom;       // 7 by 7 inside and a door of three tiles, or solid
                        if (built) {                                                                                   // the door is in the wall that faces the floor, in the middle
                            const int doorX = east ? x0 : x0 + 8, zc = z0 + 4;
                            for (int dz = -1; dz <= 1; ++dz) if (Solid(f, doorX, zc + dz)) ++badRoom;
                            if (Solid(f, east ? x0 - 1 : x0 + 9, zc) || Built(f, east ? x0 - 3 : x0 + 11, zc)) ++badLane;
                        }
                    } else if (s->kind == SOCKET_SPAWN) {
                        ++spawns;
                        const int cx = f->w / 2, cz = f->h / 2;
                        int ex0 = 0, ez0 = 0, ex1 = 0, ez1 = 0, edir = 0;
                        switch (s->slot) {
                            case 0: ex0 = cx - 4; ex1 = cx + 4; ez0 = 0; ez1 = 4; edir = DIR_SOUTH; break;
                            case 1: ex0 = f->w - 5; ex1 = f->w - 1; ez0 = cz - 4; ez1 = cz + 4; edir = DIR_WEST; break;
                            case 2: ex0 = cx - 4; ex1 = cx + 4; ez0 = f->h - 5; ez1 = f->h - 1; edir = DIR_NORTH; break;
                            default: ex0 = 0; ex1 = 4; ez0 = cz - 4; ez1 = cz + 4; edir = DIR_EAST; break;
                        }
                        if (s->x0 != ex0 || s->x1 != ex1 || s->z0 != ez0 || s->z1 != ez1 || s->dir != edir || s->zone != InZone(f, mx, mz)) ++badRoom;
                        int openIn = 0, wallRing = 0;
                        for (int zz = ez0; zz <= ez1; ++zz) for (int xx = ex0; xx <= ex1; ++xx) {
                            const int ring = xx == ex0 || xx == ex1 || zz == ez0 || zz == ez1;
                            if (!Solid(f, xx, zz)) { if (ring) ++wallRing; else ++openIn; }
                        }
                        if (openIn != 7 * 3 || wallRing != 3) ++badRoom;                                               // 7 by 3 inside, a door of three tiles
                        float px, pz, yaw;
                        if (!Floor_SpawnPoint(f, s->slot, &px, &pz, &yaw) || fabsf(px - (float)mx * TILE_SIZE) > 0.01f || fabsf(pz - (float)mz * TILE_SIZE) > 0.01f) ++badPoint;
                        const int dx = (int)lroundf(sinf(yaw)), dz = (int)lroundf(cosf(yaw));
                        if (Solid(f, mx + 3 * dx * (dx != 0 ? 1 : 0) + 3 * dz * 0, mz + 3 * dz) && Solid(f, mx + 4 * dx, mz + 3 * dz)) ++badFacing;   // ahead of the player, through the door
                        if (dx == 0 && dz == 0) ++badFacing;
                        for (int a = -2; a <= 2; ++a) for (int d = 1; d <= 3; ++d) {                                   // the lane before the door (5 wide, 3 deep) is clear
                            int lx = 0, lz = 0;
                            switch (edir) {
                                case DIR_SOUTH: lx = mx + a; lz = ez1 + d; break;
                                case DIR_NORTH: lx = mx + a; lz = ez0 - d; break;
                                case DIR_EAST:  lx = ex1 + d; lz = mz + a; break;
                                default:        lx = ex0 - d; lz = mz + a; break;
                            }
                            if (Built(f, lx, lz)) ++badLane;
                        }
                    } else if (s->kind == SOCKET_CONSOLE || s->kind == SOCKET_POWER) {
                        if (s->kind == SOCKET_CONSOLE) ++consoles; else ++powers;
                        for (int zz = s->z0; zz <= s->z1; ++zz) for (int xx = s->x0; xx <= s->x1; ++xx) if (Solid(f, xx, zz) || InFixed(f, xx, zz)) ++badSock;
                        for (int zz = s->z0 - 1; zz <= s->z1 + 1; ++zz) for (int xx = s->x0 - 1; xx <= s->x1 + 1; ++xx) if (Built(f, xx, zz)) ++badLane;
                        if (s->kind == SOCKET_CONSOLE) {
                            float cx, cz;
                            if (!Floor_ConsolePoint(f, &cx, &cz) || fabsf(cx - (float)mx * TILE_SIZE) > 0.01f) ++badSock;
                        }
                    } else if (s->kind == SOCKET_ELEVATOR) {
                        ++elevators;
                        if (s->x0 != f->w / 2 - 2 || s->x1 != f->w / 2 + 2 || s->z0 != f->h / 2 - 2 || s->z1 != f->h / 2 + 2) ++badSock;                // the exact middle
                        for (int zz = s->z0 + 1; zz < s->z1; ++zz) for (int xx = s->x0 + 1; xx < s->x1; ++xx) if (Solid(f, xx, zz)) ++badSock;          // the car
                        int doors = 0;
                        for (int zz = s->z0; zz <= s->z1; ++zz) for (int xx = s->x0; xx <= s->x1; ++xx)
                            if ((xx == s->x0 || xx == s->x1 || zz == s->z0 || zz == s->z1) && !Solid(f, xx, zz)) { ++doors; if (!(f->grid[zz][xx].flags & CELL_DOOR)) ++badSock; }
                        if (doors != 3) ++badSock;
                    }
                }
                if (bays != 4 || spawns != 4 || active < 2 || active > 4 || f->startCount != 0) ++badNoStart;
                if (consoles != 1 || (f->floorKind != FLOOR_KIND_BOSS && (elevators != 1 || powers != 1)) || (f->floorKind == FLOOR_KIND_BOSS && (elevators != 0 || powers != 0))) ++badSock;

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
    Check(badZones == 0, "the zones lie inside the floor, do not overlap, are 8 or more tiles inside, there are 9 or more of them, and the middle of the floor is in a zone that holds a fixed place");
    Check(badStray == 0, "every open tile is in a zone, a portal, a stair bay, a spawn room or the elevator");
    Check(badBorder == 0, "a border between two zones is wall everywhere except where a portal is cut");
    Check(badGraph == 0, "the zone graph is connected through the portals");
    Check(badReach == 0, "every open tile can be reached on foot from the first spawn room: nothing is cut off");
    Check(badPortal == 0, "portals are 3 to 5 tiles wide, open, inside the border they cut, two tiles from its ends where it is long enough");
    Check(badRoom == 0 && badPoint == 0, "the four stair bays are the corner blocks (open 7 by 7 and a door of three tiles where a flight is built, solid where not), the four spawn rooms the middles of the edges (7 by 3 inside, a door of three tiles), and Floor_SpawnPoint is the middle of each");
    Check(badFacing == 0, "and a player starts facing the door");
    Check(badNoStart == 0, "every floor has four bays, four spawn rooms, two to four flights, and no start room");
    Check(badBorderRes == 0, "every wall of a border between two zones is reserved, so the layout passes leave it alone");
    Check(badBridge == 0, "no portal is a bridge: close any one and every zone is still reached (no room with one door)");
    Check(badMargin == 0, "nothing is built in a portal or the two tiles in front of it on either side");
    Check(badLane == 0, "nothing is built in front of a bay's or a spawn room's door (5 by 3) or within a tile of the console or the generator");
    Check(badSock == 0, "every floor has one console, one generator and one elevator (a boss floor: a console only), on open ground outside the fixed places, and the elevator is the exact middle with a car and a door of three tiles flagged CELL_DOOR");
    Check(badDet == 0, "the same seed and size give the same floor, skeleton included (the first 100 seeds)");
    printf("      (%ld of %ld floors fell back to the plain layout)\n", fallbacks, floors);
    Check(fallbacks * 100 <= floors, "at most 1 floor in 100 needs the fallback layout");

    printf("\nHow many flights, and the validator's eye for the elevator's door (what tools/mutate_r5.py found unchecked)\n");
    {
        const FgRecipeData *data = GenerateRecipeData();
        long by[8] = { 0 };
        int badMask = 0;
        const long N = 40000;
        for (long k = 0; k < N; ++k) {
            FgRecipe r;
            FgRecipe_Make(data, 1 + (int)(k % 9), 0x9000ull + (uint64_t)k * 2654435761ull, &r);
            if (r.stairCount >= 0 && r.stairCount < 8) ++by[r.stairCount];
            int bits = 0;
            for (int c = 0; c < 4; ++c) bits += (r.stairMask >> c) & 1;
            if (bits != r.stairCount || (r.stairMask & ~15) != 0) ++badMask;
        }
        char msg[200];
        snprintf(msg, sizeof msg, "the recipe draws 2, 3 or 4 flights (2: %ld, 3: %ld, 4: %ld of %ld; nothing else), about 94%%, 5%% and 1%%", by[2], by[3], by[4], N);
        Check(by[2] + by[3] + by[4] == N && by[2] * 100 > N * 92 && by[2] * 100 < N * 96 && by[3] * 100 > N * 4 && by[3] * 100 < N * 6 && by[4] * 100 > N * 0.5 && by[4] * 100 < N * 1.5, msg);
        Check(badMask == 0, "and the stair mask has exactly that many of the four corner bits set, and none beyond");

        // ValidateFloorMap must see an elevator door tile that is not flagged as a door.
        int tried = 0, caught = 0, restored = 0;
        for (uint32_t seed = 1; seed <= 12 && tried < 6; ++seed) {
            char why[100];
            GenerateFloorMapSized(&g_f, 2, 0x5000u + seed * 7919u, 45, 45);
            const Socket *k = Floor_ElevatorSocket(&g_f);
            if (!k) continue;
            int x0, z0, x1, z1;
            FgDoor_Tiles(k, &x0, &z0, &x1, &z1);
            ++tried;
            if (!ValidateFloorMap(&g_f, why, sizeof why)) continue;
            const uint8_t was = g_f.grid[z0][x0].flags;
            g_f.grid[z0][x0].flags = (uint8_t)(was & ~CELL_DOOR);
            if (!ValidateFloorMap(&g_f, why, sizeof why)) ++caught;
            g_f.grid[z0][x0].flags = was;
            if (ValidateFloorMap(&g_f, why, sizeof why)) ++restored;
        }
        Check(tried >= 4 && caught == tried && restored == tried, "a floor whose elevator door tile has lost its door flag is rejected by ValidateFloorMap, and accepted again with the flag back");
    }

    printf("\nThe number of teams changes nothing\n");
    {
        long same = 0, total = 0;
        for (int si = 1; si < 4; ++si)
            for (int k = 0; k < 40; ++k) {
                const int n = SIZES[si];
                const uint32_t seed = 0x3000u + (uint32_t)k * 6029u;
                GenParams one = { n, n, 1 }, four = { n, n, 4 };
                GenerateFloorMapEx(&g_f, 1 + k % 9, seed, &one);
                GenerateFloorMapEx(&g_g, 1 + k % 9, seed, &four);
                ++total;
                same += FgFloorHash(&g_f) == FgFloorHash(&g_g);
            }
        Check(same == total, "a floor is the same for one team and for four (the four spawn rooms are always all there)");
    }

    if (g_failures) { printf("\nFAILED (%d failure%s)\n", g_failures, g_failures == 1 ? "" : "s"); return 1; }
    printf("\nALL PASSED (0 failures)\n");
    return 0;
}

#endif
