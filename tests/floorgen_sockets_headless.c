// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "floorgen_sockets_headless.c"
// ============================================================================
// What a floor asks for and where the big pieces go (round R3, docs/design/08, sections 5.1, 5.4, 5.5 and 10), checked against oracles
// written in this file from the tiles, the portals and the numbers of floorgen.mdix. (1) The recipe: a boss floor every `boss_every`
// floors and no safe zone or room on it; a safe zone asked for about one floor in `safe_one_in`, from `safe_first_floor`; 0 to the maximum
// of each room size from `mission_first_floor`; the same whatever the size or the attempt; and driven by the numbers (a changed recipe
// gives other boss floors). (2) The safe zone on 2,400 floors (60 seeds, floors 3 to 12, sizes 45, 64, 81 and 128): a normal zone, 13 by
// 13 inside or more, not a cut vertex of the zone graph, exactly two gates, a sentinel marker just inside each gate, CELL_SAFE on its
// tiles and its gates and nowhere else, CELL_NOSPAWN on the 3 tiles round each gate and nowhere else, no start room, console or elevator
// in it, no spawn of the enemy planner on any tile it forbids. (3) Boss floors, 1 to 4 teams, four sizes: two zones, one arena and the
// strip, one start room for every team inside the arena (9 by 9, one door of 3 tiles facing in, apart from each other), one boss marker
// near the middle, a console, cover in the arena, no safe zone, no room, no fallback. (4) Where the rooms go: the first room's zone is
// the one farthest from the sockets already there (distances along the portals, recomputed here), as the plan says. (5) The accessors
// of floor_access.h (Floor_Safe, Floor_NoSpawn, Floor_SafeZone, Floor_SocketCount, Floor_Socket, Floor_MarkerCount, Floor_Marker) agree
// with the tiles and the lists. Inside a macro so mray's build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DFLOORGEN_SOCKETS_HEADLESS_TEST -Isrc -Iraylib/src tests/floorgen_sockets_headless.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -o floorgen_sockets_headless
// Run:
//   ./floorgen_sockets_headless
#ifdef FLOORGEN_SOCKETS_HEADLESS_TEST

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dungeon/dungeon_generator.h"
#include "dungeon/floor_access.h"
#include "enemies/enemy_plan.h"
#include "floorgen/fg_hash.h"

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

static FloorMap g_f;
static const int SIZES[4] = { 45, 64, 81, 128 };

// ---- oracles -----------------------------------------------------------------------------------------------------------------
static int Cx(const Zone *q) { return ((int)q->x0 + (int)q->x1) / 2; }
static int Cz(const Zone *q) { return ((int)q->z0 + (int)q->z1) / 2; }

// Distances between zones along the portals, in tiles between zone centres (Manhattan), by Floyd-Warshall.
static int g_dist[ZONES_MAX][ZONES_MAX];
static void Distances(const FloorMap *f)
{
    const int Z = f->zoneCount;
    for (int i = 0; i < Z; ++i) for (int j = 0; j < Z; ++j) g_dist[i][j] = i == j ? 0 : 1000000;
    for (int p = 0; p < f->portalCount; ++p) {
        const int a = f->portals[p].a, b = f->portals[p].b;
        const int d = abs(Cx(&f->zones[a]) - Cx(&f->zones[b])) + abs(Cz(&f->zones[a]) - Cz(&f->zones[b]));
        if (d < g_dist[a][b]) g_dist[a][b] = g_dist[b][a] = d;
    }
    for (int k = 0; k < Z; ++k) for (int i = 0; i < Z; ++i) for (int j = 0; j < Z; ++j) if (g_dist[i][k] + g_dist[k][j] < g_dist[i][j]) g_dist[i][j] = g_dist[i][k] + g_dist[k][j];
}

// Do the zones other than `skip` still form one piece through the portals?
static int JoinedWithout(const FloorMap *f, int skip)
{
    uint8_t seen[ZONES_MAX]; memset(seen, 0, sizeof seen);
    int stack[ZONES_MAX], sp = 0, first = -1, count = 0, total = 0;
    for (int i = 0; i < f->zoneCount; ++i) if (i != skip) { ++total; if (first < 0) first = i; }
    if (first < 0) return 1;
    seen[first] = 1; stack[sp++] = first;
    while (sp > 0) {
        const int u = stack[--sp]; ++count;
        for (int p = 0; p < f->portalCount; ++p) {
            const int a = f->portals[p].a, b = f->portals[p].b;
            int v = -1;
            if (a == u) v = b; else if (b == u) v = a;
            if (v < 0 || v == skip || seen[v]) continue;
            seen[v] = 1; stack[sp++] = v;
        }
    }
    return count == total;
}

static int Open(const FloorMap *f, int x, int z) { return x >= 0 && z >= 0 && x < f->w && z < f->h && f->grid[z][x].type != TILE_WALL; }

// Is (x, z) a tile of a gate of zone sz, or within `m` tiles of one (Chebyshev)?
static int NearGate(const FloorMap *f, int sz, int x, int z, int m)
{
    for (int p = 0; p < f->portalCount; ++p) {
        const Portal *q = &f->portals[p];
        if (q->a != sz && q->b != sz) continue;
        if (x >= q->x0 - m && x <= q->x1 + m && z >= q->z0 - m && z <= q->z1 + m) return 1;
    }
    return 0;
}
static int InGate(const FloorMap *f, int sz, int x, int z) { return NearGate(f, sz, x, z, 0); }

int main(void)
{
    const FgRecipeData *data = GenerateRecipeData();

    printf("The recipe\n");
    {
        long floors = 0, bossBad = 0, bossNotBoss = 0, safeBad = 0, rangeBad = 0, earlyBad = 0, eligible = 0, safeCount = 0;
        long seenCount[4][5]; memset(seenCount, 0, sizeof seenCount);
        for (unsigned seed = 1; seed <= 300; ++seed)
            for (int fl = 1; fl <= 120; ++fl) {
                FgRecipe r; GenerateRecipeFor(fl, 0x4000u + seed * 104729u, &r);
                ++floors;
                const int isBoss = fl % data->bossEvery == 0;
                if ((r.kind == FLOOR_KIND_BOSS) != isBoss) ++bossNotBoss;
                if (isBoss && (r.safe || r.missionS || r.missionM || r.missionL || r.special)) ++bossBad;
                if (r.safe && (fl < data->safeFirst || isBoss)) ++safeBad;
                if (r.missionS > data->smallMax || r.missionM > data->mediumMax || r.missionL > data->largeMax || r.special > data->specialMax) ++rangeBad;
                if (fl < data->missionFirst && (r.missionS || r.missionM || r.missionL || r.special)) ++earlyBad;
                if (!isBoss && fl >= data->safeFirst) { ++eligible; safeCount += r.safe; }
                if (!isBoss && fl >= data->missionFirst) { ++seenCount[0][r.missionS]; ++seenCount[1][r.missionM]; ++seenCount[2][r.missionL]; ++seenCount[3][r.special]; }
            }
        Check(bossNotBoss == 0, "a floor is a boss floor exactly when its number is a multiple of boss_every");
        Check(bossBad == 0, "a boss floor asks for no safe zone and no room");
        Check(safeBad == 0, "no safe zone is asked for before safe_first_floor or on a boss floor");
        Check(rangeBad == 0 && earlyBad == 0, "no more rooms of a size than its maximum, and none before mission_first_floor");
        const long pct = eligible ? safeCount * 1000 / eligible : 0;
        printf("      safe zone asked on %ld of %ld eligible floors (%ld per mille; 1 in %d is %d)\n", safeCount, eligible, pct, data->safeOneIn, 1000 / data->safeOneIn);
        Check(pct > 1000 / data->safeOneIn - 25 && pct < 1000 / data->safeOneIn + 25, "about one eligible floor in safe_one_in asks for a safe zone");
        int allValues = 1;
        const int maxOf[4] = { data->smallMax, data->mediumMax, data->largeMax, data->specialMax };
        for (int k = 0; k < 4; ++k) for (int v = 0; v <= maxOf[k]; ++v) if (seenCount[k][v] == 0) allValues = 0;
        Check(allValues, "every number of rooms from 0 to the maximum is asked for, of each size");

        // the same floor asks for the same whatever its size
        int sameKind = 1, sameSafe = 1;
        for (unsigned seed = 1; seed <= 20; ++seed)
            for (int fl = 1; fl <= 20; ++fl) {
                FgRecipe r; const uint32_t tower = 0x4000u + seed * 104729u;
                GenerateRecipeFor(fl, tower, &r);
                GenerateFloorMapSized(&g_f, fl, tower, 45, 45);
                const int k45 = g_f.floorKind;
                GenerateFloorMapSized(&g_f, fl, tower, 128, 128);
                if (k45 != r.kind || g_f.floorKind != r.kind) sameKind = 0;
                if (g_f.safeZone != 0 && !r.safe) sameSafe = 0;
            }
        Check(sameKind && sameSafe, "a floor's kind is the recipe's whatever the size, and a floor has a safe zone only when the recipe asked for one");

        // the numbers drive it
        FgRecipeData d2 = *data; d2.bossEvery = 3; d2.safeFirst = 1; d2.safeOneIn = 1; d2.missionFirst = 1; d2.smallMax = d2.mediumMax = d2.largeMax = d2.specialMax = 4;
        GenerateUseRecipe(&d2);
        int bossAt3 = 1, bossNot = 1, safeAlways = 1; long rooms = 0;
        for (int fl = 1; fl <= 30; ++fl) {
            FgRecipe r; GenerateRecipeFor(fl, 0x77u, &r);
            if ((fl % 3 == 0) != (r.kind == FLOOR_KIND_BOSS)) bossAt3 = 0;
            if (fl % 3 != 0 && !r.safe) safeAlways = 0;
            if (fl % 10 == 0 && fl % 3 != 0 && r.kind == FLOOR_KIND_BOSS) bossNot = 0;
            rooms += r.missionS + r.missionM + r.missionL + r.special;
        }
        GenerateFloorMapSized(&g_f, 6, 0x77u, 64, 64);
        const int bossMade = g_f.floorKind == FLOOR_KIND_BOSS && g_f.zoneCount == 2;
        GenerateUseRecipe(NULL);
        Check(bossAt3 && bossNot && safeAlways && rooms > 100, "with boss_every 3, safe_one_in 1 and maxima of 4: boss floors at 3, 6, 9, a safe zone on every other floor, many rooms");
        Check(bossMade, "and floor 6 is built as an arena");
        FgRecipe back; GenerateRecipeFor(10, 0x77u, &back);
        Check(back.kind == FLOOR_KIND_BOSS, "(the baked recipe is back: floor 10 is a boss floor)");
    }

    printf("\nThe safe zone\n");
    {
        long floors = 0, withSafe = 0, asked = 0, bySize[4] = { 0 };
        long badZone = 0, badCut = 0, badGates = 0, badSent = 0, badFlags = 0, badNoSpawn = 0, badSockets = 0, badSpawn = 0, badFallback = 0, badOne = 0, badSize = 0;
        for (int si = 0; si < 4; ++si)
            for (unsigned seed = 1; seed <= 60; ++seed)
                for (int fl = 3; fl <= 12; ++fl) {
                    const uint32_t tower = 0x5000u + seed * 15485863u;
                    GenerateFloorMapSized(&g_f, fl, tower, SIZES[si], SIZES[si]);
                    const FloorMap *f = &g_f;
                    FgRecipe rec; GenerateRecipeFor(fl, tower, &rec);
                    ++floors; asked += rec.safe;
                    const int sz = f->safeZone - 1;
                    if (f->usedFallback && f->safeZone) ++badFallback;
                    int fills = 0;
                    for (int i = 0; i < f->zoneCount; ++i) if (f->zones[i].fill == ZONE_FILL_SAFE) ++fills;
                    if (f->safeZone == 0) {
                        if (fills) ++badOne;
                        for (int z = 0; z < f->h; ++z) for (int x = 0; x < f->w; ++x) if (f->grid[z][x].flags & (CELL_SAFE | CELL_NOSPAWN)) { ++badFlags; z = f->h; break; }
                        continue;
                    }
                    ++withSafe; ++bySize[si];
                    if (fills != 1 || f->zones[sz].fill != ZONE_FILL_SAFE) ++badOne;
                    const Zone *q = &f->zones[sz];
                    if (q->kind != ZONE_NORMAL || q->x1 - q->x0 + 1 < 13 || q->z1 - q->z0 + 1 < 13) ++badZone;
                    if (!JoinedWithout(f, sz)) ++badCut;
                    int gates = 0;
                    for (int p = 0; p < f->portalCount; ++p) if (f->portals[p].a == sz || f->portals[p].b == sz) ++gates;
                    if (gates != 2) ++badGates;
                    // the sentinels: two, on open ground inside the zone, one next to each gate
                    int sentinels = 0, sentOk = 1, safeSock = -1;
                    for (int i = 0; i < f->socketCount; ++i) if (f->sockets[i].kind == SOCKET_SAFE) safeSock = i;
                    for (int i = 0; i < f->markerCount; ++i) if (f->markers[i].kind == MARKER_SENTINEL && f->markers[i].socket == safeSock) {
                        ++sentinels;
                        const int x = f->markers[i].x, z = f->markers[i].z;
                        if (!Open(f, x, z) || x < q->x0 || x > q->x1 || z < q->z0 || z > q->z1 || !NearGate(f, sz, x, z, 1)) sentOk = 0;
                    }
                    for (int p = 0; p < f->portalCount; ++p) {
                        const Portal *g = &f->portals[p];
                        if (g->a != sz && g->b != sz) continue;
                        int here = 0;
                        for (int i = 0; i < f->markerCount; ++i) if (f->markers[i].kind == MARKER_SENTINEL && f->markers[i].socket == safeSock) {
                            const int x = f->markers[i].x, z = f->markers[i].z;
                            if (x >= g->x0 - 1 && x <= g->x1 + 1 && z >= g->z0 - 1 && z <= g->z1 + 1) ++here;
                        }
                        if (here != 1) sentOk = 0;
                    }
                    if (sentinels != 2 || !sentOk || safeSock < 0) ++badSent;
                    // the flags, both ways round
                    int flagsOk = 1, nsOk = 1;
                    for (int z = 0; z < f->h; ++z)
                        for (int x = 0; x < f->w; ++x) {
                            const int inZone = x >= q->x0 && x <= q->x1 && z >= q->z0 && z <= q->z1;
                            const int safeWant = inZone || InGate(f, sz, x, z);
                            const int safeHave = (f->grid[z][x].flags & CELL_SAFE) != 0;
                            if (safeWant != safeHave) flagsOk = 0;
                            const int nsWant = !safeWant && NearGate(f, sz, x, z, 3);
                            const int nsHave = (f->grid[z][x].flags & CELL_NOSPAWN) != 0;
                            if (nsWant != nsHave) nsOk = 0;
                        }
                    if (!flagsOk) ++badFlags;
                    if (!nsOk) ++badNoSpawn;
                    // no start room, console or elevator in it; and the zone is not the stairs'
                    for (int i = 0; i < f->socketCount; ++i) {
                        const Socket *s = &f->sockets[i];
                        if (s->zone == sz && (s->kind == SOCKET_START || s->kind == SOCKET_CONSOLE || s->kind == SOCKET_ELEVATOR || (s->kind >= SOCKET_MISSION_S))) ++badSockets;
                    }
                    if (SIZES[si] < 64 && f->w != SIZES[si]) ++badSize;
                    // the enemy planner puts nothing where Floor_NoSpawn says no
                    EnemySpawn sp[200];
                    const int n = EnemyPlan_Spawns(f, 12, sp, 200);
                    for (int i = 0; i < n; ++i) if (Floor_NoSpawn(f, (int)(sp[i].x / TILE_SIZE + 0.5f), (int)(sp[i].z / TILE_SIZE + 0.5f))) ++badSpawn;
                    for (int z = 0; z < f->h; ++z) for (int x = 0; x < f->w; ++x) if (Floor_NoSpawn(f, x, z) && EnemyPlan_Candidate(f, x, z)) ++badSpawn;
                }
        printf("      %ld floors from floor 3 on; a safe zone asked on %ld, built on %ld (45: %ld, 64: %ld, 81: %ld, 128: %ld); fallbacks with one: %ld\n", floors, asked, withSafe, bySize[0], bySize[1], bySize[2], bySize[3], badFallback);
        Check(withSafe > 0 && bySize[1] > 0 && bySize[2] > 0 && bySize[3] > 0 && bySize[0] > 0, "there are safe zones at every size, 45 included");
        Check(badOne == 0 && badZone == 0, "one zone is filled as the safe zone and it is the safe zone: a normal zone, at least 13 by 13 inside");
        Check(badCut == 0, "it is not a cut vertex: the rest of the floor stays one piece without it");
        Check(badGates == 0, "it has exactly two gates (portals)");
        Check(badSent == 0, "two sentinel markers, on open ground inside it, one at each gate");
        Check(badFlags == 0, "CELL_SAFE is on every tile of it and of its two gates, and on no other tile of any floor");
        Check(badNoSpawn == 0, "CELL_NOSPAWN is on the 3 tiles round each gate that are not safe, and on no other tile");
        Check(badSockets == 0, "no start room, console, elevator or mission room is in it");
        Check(badSpawn == 0, "the enemy planner places no monster on a tile Floor_NoSpawn forbids (45 spawns of tier 12 on each floor, and every candidate tile)");
        Check(badFallback == 0 && badSize == 0, "a fallback floor has no safe zone");
        Check(withSafe <= asked, "and a floor has a safe zone only when the recipe asked for one");
    }

    printf("\nBoss floors\n");
    {
        long floors = 0, fallback = 0, invalid = 0, badZones = 0, badStarts = 0, badBoss = 0, badConsole = 0, badCover = 0, badSockets = 0, notBoss = 0, minOpen = 1000, maxOpen = 0, minCover = 100000;
        long maxAttempts = 0;
        for (int teams = 1; teams <= 4; ++teams)
            for (int si = 0; si < 4; ++si)
                for (unsigned seed = 1; seed <= 25; ++seed) {
                    const int fl = 10 * (1 + (int)(seed % 3));
                    GenParams gp = { SIZES[si], SIZES[si], teams };
                    GenerateFloorMapEx(&g_f, fl, 0x6000u + seed * 7919u, &gp);
                    const FloorMap *f = &g_f;
                    char why[200];
                    ++floors;
                    if (f->floorKind != FLOOR_KIND_BOSS) { ++notBoss; continue; }
                    if (f->usedFallback) ++fallback;
                    if (f->attempts > maxAttempts) maxAttempts = f->attempts;
                    if (!ValidateFloorMap(f, why, sizeof why)) { ++invalid; if (invalid <= 2) printf("      invalid (%d teams, %d tiles, floor %d): %s\n", teams, SIZES[si], fl, why); }
                    if (f->zoneCount != 2 || f->zones[0].fill != ZONE_FILL_ARENA || f->zones[0].kind != ZONE_NORMAL || f->zones[1].kind != ZONE_STRIP || f->safeZone != 0) { ++badZones; continue; }
                    const Zone *arena = &f->zones[0];
                    // the start rooms
                    int starts = 0, slotSeen = 0, startOk = 1;
                    Socket st[4];
                    for (int i = 0; i < f->socketCount; ++i) {
                        const Socket *s = &f->sockets[i];
                        if (s->kind >= SOCKET_SAFE) ++badSockets;
                        if (s->kind != SOCKET_START) continue;
                        if (starts < 4) st[starts] = *s;
                        ++starts;
                        if (s->zone != 0 || s->x1 - s->x0 != 8 || s->z1 - s->z0 != 8 || s->slot > 3 || (slotSeen & (1 << s->slot))) startOk = 0;
                        slotSeen |= 1 << s->slot;
                        if (s->x1 >= f->w || s->z1 >= f->h) { startOk = 0; continue; }
                        // the ring is wall except three open tiles in the middle of the side that faces the arena
                        int openRing = 0, wrongSide = 0, interiorOpen = 1;
                        for (int z = s->z0; z <= s->z1; ++z)
                            for (int x = s->x0; x <= s->x1; ++x) {
                                const int ring = x == s->x0 || x == s->x1 || z == s->z0 || z == s->z1;
                                const int o = Open(f, x, z);
                                if (!ring) { if (!o) interiorOpen = 0; continue; }
                                if (!o) continue;
                                ++openRing;
                                const int mid = s->dir == DIR_EAST ? (x == s->x1 && z >= s->z0 + 3 && z <= s->z0 + 5) : s->dir == DIR_WEST ? (x == s->x0 && z >= s->z0 + 3 && z <= s->z0 + 5)
                                              : s->dir == DIR_SOUTH ? (z == s->z1 && x >= s->x0 + 3 && x <= s->x0 + 5) : (z == s->z0 && x >= s->x0 + 3 && x <= s->x0 + 5);
                                if (!mid) wrongSide = 1;
                            }
                        if (openRing != 3 || wrongSide || !interiorOpen) startOk = 0;
                        if (s->slot == 0 && !(s->x0 == 0 && s->dir == DIR_EAST)) startOk = 0;
                    }
                    for (int a = 0; a < starts && a < 4; ++a)
                        for (int b = a + 1; b < starts && b < 4; ++b)
                            if (st[a].x0 <= st[b].x1 && st[b].x0 <= st[a].x1 && st[a].z0 <= st[b].z1 && st[b].z0 <= st[a].z1) startOk = 0;
                    if (starts != teams || f->startCount != teams || !startOk) ++badStarts;
                    // the boss spot and the console
                    int bossMarks = 0, bossOk = 1;
                    for (int i = 0; i < f->markerCount; ++i) if (f->markers[i].kind == MARKER_BOSS) {
                        ++bossMarks;
                        if (!Open(f, f->markers[i].x, f->markers[i].z) || abs((int)f->markers[i].x - Cx(arena)) > 9 || abs((int)f->markers[i].z - Cz(arena)) > 9) bossOk = 0;
                    }
                    if (bossMarks != 1 || !bossOk || f->markerCount != 1) ++badBoss;
                    int consoles = 0;
                    for (int i = 0; i < f->socketCount; ++i) if (f->sockets[i].kind == SOCKET_CONSOLE) { ++consoles; if (f->sockets[i].zone != 0) consoles += 10; }
                    if (consoles != 1 || !f->consoleSet || !Open(f, (int)(f->consoleX / TILE_SIZE), (int)(f->consoleZ / TILE_SIZE))) ++badConsole;
                    // cover: in the arena, and a lot of it
                    int coverOutside = 0, cover = 0;
                    for (int z = 0; z < f->h; ++z) for (int x = 0; x < f->w; ++x) if (f->grid[z][x].type == TILE_WALL && f->grid[z][x].cover) {
                        ++cover;
                        if (x < arena->x0 || x > arena->x1 || z < arena->z0 || z > arena->z1) coverOutside = 1;
                    }
                    if (cover < 12 || coverOutside || cover != f->coverTiles) ++badCover;
                    if (cover < minCover) minCover = cover;
                    const long openPct = (long)f->openTiles * 1000 / ((f->w - 2) * (f->h - 2));
                    if (openPct < minOpen) minOpen = openPct;
                    if (openPct > maxOpen) maxOpen = openPct;
                }
        printf("      %ld boss floors (1 to 4 teams, four sizes), at most %ld attempts, open space %ld to %ld per mille, at least %ld cover tiles\n", floors, maxAttempts, minOpen, maxOpen, minCover);
        Check(notBoss == 0, "floors 10, 20 and 30 are boss floors");
        Check(fallback == 0 && invalid == 0, "every one is valid and none needed the fallback layout, with one team and with four");
        Check(badZones == 0, "two zones: the arena (filled as one) and the strip, and no safe zone");
        Check(badStarts == 0, "one start room for each team, all in the arena, 9 by 9, apart, the first on the west edge, each with one door of three tiles in the middle of the side that faces the arena");
        Check(badBoss == 0, "one boss marker (the only marker), on open ground within 9 tiles of the middle of the arena");
        Check(badConsole == 0, "a console in the arena, on open ground");
        Check(badCover == 0, "at least 12 cover tiles, all inside the arena, and the report counts them");
        Check(badSockets == 0, "no safe zone socket and no room on a boss floor");
        Check(minOpen > 600, "and the arena is open space: at least 60 percent of the hall is walkable");
    }

    printf("\nWhere the rooms go\n");
    {
        long checked = 0, wrong = 0, floorsWithRooms = 0;
        for (int si = 1; si < 4; ++si)
            for (unsigned seed = 1; seed <= 60; ++seed)
                for (int fl = 2; fl <= 9; ++fl) {
                    const uint32_t tower = 0x7000u + seed * 7919u;
                    GenerateFloorMapSized(&g_f, fl, tower, SIZES[si], SIZES[si]);
                    const FloorMap *f = &g_f;
                    FgRecipe rec; GenerateRecipeFor(fl, tower, &rec);
                    if (f->usedFallback || f->floorKind == FLOOR_KIND_BOSS) continue;
                    // the first room that was handed out is the first kind (large, medium, small, special) the recipe asked for; if every room of
                    // that kind was kept, none was dropped before it, so the sockets it saw are the ones that are on the map before the rooms
                    const int order[4] = { SOCKET_MISSION_L, SOCKET_MISSION_M, SOCKET_MISSION_S, SOCKET_SPECIAL };
                    const int ask[4] = { rec.missionL, rec.missionM, rec.missionS, rec.special };
                    int firstKind = -1;
                    for (int k = 0; k < 4 && firstKind < 0; ++k) if (ask[k] > 0) firstKind = k;
                    if (firstKind < 0) continue;
                    int placed = 0, first = -1;
                    for (int i = 0; i < f->socketCount; ++i) if (f->sockets[i].kind == order[firstKind]) { if (first < 0) first = i; ++placed; }
                    if (placed != ask[firstKind] || first < 0) continue;
                    ++floorsWithRooms;
                    Distances(f);
                    const FgTemplateSet *tpl = GenerateTemplates();
                    int best = -1, bestScore = -1;
                    for (int i = 0; i < f->zoneCount; ++i) {
                        const Zone *q = &f->zones[i];
                        if (q->kind != ZONE_NORMAL || i == f->safeZone - 1) continue;
                        const int zw = q->x1 - q->x0 + 1, zh = q->z1 - q->z0 + 1;
                        if (!FgTemplates_Any(tpl, order[firstKind] - 3, fl, zw, zh)) continue;
                        int busy = 0, score = 1 << 30;
                        for (int k = 0; k < f->socketCount; ++k) {
                            const Socket *s = &f->sockets[k];
                            if (s->kind >= SOCKET_MISSION_S || s->kind == SOCKET_ELEVATOR) continue;
                            if (s->zone == i) { busy = 1; break; }
                            if (g_dist[i][s->zone] < score) score = g_dist[i][s->zone];
                        }
                        if (busy) continue;
                        if (score == (1 << 30)) score = 0;
                        if (score > bestScore) { bestScore = score; best = i; }
                    }
                    ++checked;
                    if (best != f->sockets[first].zone) ++wrong;
                }
        printf("      %ld floors checked of %ld with rooms\n", checked, floorsWithRooms);
        Check(checked > 200, "enough floors with a first room whose kind was kept in full to check");
        Check(wrong == 0, "the first room is in the eligible zone farthest from the console, the starts and the safe zone (distances along the portals; the lowest zone on a tie)");
    }

    printf("\nThe accessors\n");
    {
        long bad = 0, tiles = 0;
        for (int si = 0; si < 4; ++si)
            for (unsigned seed = 1; seed <= 25; ++seed)
                for (int fl = 1; fl <= 12; ++fl) {
                    GenerateFloorMapSized(&g_f, fl, 0x8000u + seed * 7919u, SIZES[si], SIZES[si]);
                    const FloorMap *f = &g_f;
                    for (int z = -1; z <= f->h; ++z)
                        for (int x = -1; x <= f->w; ++x) {
                            ++tiles;
                            const int in = x >= 0 && z >= 0 && x < f->w && z < f->h;
                            const int sf = in && (f->grid[z][x].flags & CELL_SAFE) != 0, ns = in && (f->grid[z][x].flags & (CELL_SAFE | CELL_NOSPAWN)) != 0;
                            if (Floor_Safe(f, 0, x, z) != sf || Floor_NoSpawn(f, x, z) != ns) ++bad;
                        }
                    if (Floor_SafeZone(f) != (f->safeZone > 0 ? f->safeZone - 1 : -1)) ++bad;
                    for (int kind = 1; kind <= SOCKET_SPECIAL + 1; ++kind) {
                        int n = 0;
                        for (int i = 0; i < f->socketCount; ++i) if (f->sockets[i].kind == kind) n++;
                        if (Floor_SocketCount(f, kind) != n) ++bad;
                        int seen = 0;
                        for (int i = 0; i < f->socketCount; ++i) if (f->sockets[i].kind == kind) {
                            Socket s;
                            if (!Floor_Socket(f, kind, seen, &s) || memcmp(&s, &f->sockets[i], sizeof s) != 0) ++bad;
                            ++seen;
                        }
                        Socket none;
                        if (Floor_Socket(f, kind, n, &none) || Floor_Socket(f, kind, -1, &none)) ++bad;
                    }
                    for (int kind = MARKER_SENTINEL; kind <= MARKER_BOSS + 1; ++kind) {
                        int n = 0;
                        for (int i = 0; i < f->markerCount; ++i) if (f->markers[i].kind == kind) n++;
                        if (Floor_MarkerCount(f, kind) != n) ++bad;
                        int seen = 0;
                        for (int i = 0; i < f->markerCount; ++i) if (f->markers[i].kind == kind) {
                            float mx, mz;
                            if (!Floor_Marker(f, kind, seen, &mx, &mz) || mx != (float)f->markers[i].x * TILE_SIZE || mz != (float)f->markers[i].z * TILE_SIZE) ++bad;
                            ++seen;
                        }
                        float ux, uz;
                        if (Floor_Marker(f, kind, n, &ux, &uz)) ++bad;
                    }
                }
        printf("      %ld tiles asked\n", tiles);
        Check(bad == 0, "Floor_Safe, Floor_NoSpawn (also off the floor), Floor_SafeZone, Floor_SocketCount, Floor_Socket, Floor_MarkerCount and Floor_Marker agree with the tiles and the lists, in order, and say no past the end");
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
