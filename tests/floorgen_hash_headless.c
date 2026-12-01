// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "floorgen_hash_headless.c"
// ============================================================================
// The floors the generator makes, pinned down. 40 golden floors (4 tower seeds by floors 1 to 10) each keep their hash, attempt
// count, partition and pillar counts and route length; the same floor must come out whatever else was generated before it; the hash
// must see a change to any tile and must not see the things that are not the layout; the generation report must add up; and 500
// floors must stay inside the envelope measured on the generator it replaced (5,000 floors, see docs/design/09, section 5b).
// The golden values were taken with plain scans and checked with fast scans, with -O0 to -O3, with -ffast-math and fused
// multiply-add, under the address and undefined behaviour sanitizers, and in a WebAssembly build: all give the same 40 lines.
// With "dump" as the first argument the program prints those 40 lines and the 16 of other sizes and exits, which tests/floorgen_wasm_check.sh compares
// between builds. Inside a macro so mray's build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DFLOORGEN_HASH_HEADLESS_TEST -Isrc tests/floorgen_hash_headless.c src/dungeon/dungeon_generator.c -lm -o floorgen_hash_headless
// Run:
//   ./floorgen_hash_headless          (or ./floorgen_hash_headless dump)
#ifdef FLOORGEN_HASH_HEADLESS_TEST

#include <stdio.h>
#include <string.h>

#include "dungeon/dungeon_generator.h"
#include "floorgen/fg_hash.h"

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

typedef struct { uint32_t tower; int floor; uint32_t hash; int attempts, fallback, partitions, pillars, route; } Golden;
static const Golden GOLDEN[40] = {
    { 0x00000000u,  1, 0x36908331u, 2, 0, 14, 12, 54 },
    { 0x00000000u,  2, 0x49a37229u, 1, 0, 18, 21, 80 },
    { 0x00000000u,  3, 0xd4783942u, 2, 0, 12, 10, 92 },
    { 0x00000000u,  4, 0x42eac8beu, 4, 0, 16, 6, 52 },
    { 0x00000000u,  5, 0xff13c572u, 2, 0, 14, 10, 54 },
    { 0x00000000u,  6, 0x1e4d642eu, 1, 0, 8, 13, 92 },
    { 0x00000000u,  7, 0x1dd8d94au, 1, 0, 19, 21, 56 },
    { 0x00000000u,  8, 0x22b6af2fu, 1, 0, 14, 10, 74 },
    { 0x00000000u,  9, 0xf6c9b068u, 1, 0, 18, 17, 52 },
    { 0x00000000u, 10, 0xc3e32710u, 1, 0, 15, 9, 54 },
    { 0x00000001u,  1, 0x8f628a74u, 4, 0, 18, 8, 58 },
    { 0x00000001u,  2, 0xfc5bcfe5u, 1, 0, 16, 10, 88 },
    { 0x00000001u,  3, 0xc4d43188u, 1, 0, 14, 4, 92 },
    { 0x00000001u,  4, 0x3c913998u, 1, 0, 12, 21, 56 },
    { 0x00000001u,  5, 0x3337a109u, 1, 0, 18, 14, 56 },
    { 0x00000001u,  6, 0xfe3b6611u, 1, 0, 21, 8, 54 },
    { 0x00000001u,  7, 0xe7653dcdu, 2, 0, 14, 12, 54 },
    { 0x00000001u,  8, 0x44dc731cu, 1, 0, 9, 5, 58 },
    { 0x00000001u,  9, 0xd8a4e75bu, 1, 0, 7, 3, 92 },
    { 0x00000001u, 10, 0xb15f90cau, 2, 0, 11, 1, 88 },
    { 0x12345678u,  1, 0x955a72f0u, 1, 0, 11, 7, 54 },
    { 0x12345678u,  2, 0xfa13adefu, 1, 0, 20, 14, 54 },
    { 0x12345678u,  3, 0x56a9c003u, 1, 0, 2, 0, 52 },
    { 0x12345678u,  4, 0x8ab15cafu, 1, 0, 20, 22, 56 },
    { 0x12345678u,  5, 0xb80caf03u, 2, 0, 18, 4, 92 },
    { 0x12345678u,  6, 0x0d81372fu, 3, 0, 11, 19, 92 },
    { 0x12345678u,  7, 0xcf5986f1u, 1, 0, 15, 11, 52 },
    { 0x12345678u,  8, 0x5c678b48u, 1, 0, 20, 14, 52 },
    { 0x12345678u,  9, 0xa29e4a8du, 1, 0, 15, 1, 58 },
    { 0x12345678u, 10, 0x0af46504u, 1, 0, 15, 6, 56 },
    { 0xdeadbeefu,  1, 0xf701fecdu, 1, 0, 19, 9, 52 },
    { 0xdeadbeefu,  2, 0x3eec97e1u, 3, 0, 10, 3, 52 },
    { 0xdeadbeefu,  3, 0x98f054c5u, 1, 0, 21, 16, 98 },
    { 0xdeadbeefu,  4, 0xc2ef73b2u, 1, 0, 21, 28, 86 },
    { 0xdeadbeefu,  5, 0x2aaea112u, 1, 0, 13, 8, 54 },
    { 0xdeadbeefu,  6, 0x8a86b2b8u, 2, 0, 9, 0, 52 },
    { 0xdeadbeefu,  7, 0x706ae489u, 2, 0, 7, 6, 54 },
    { 0xdeadbeefu,  8, 0x37b790aau, 1, 0, 19, 13, 56 },
    { 0xdeadbeefu,  9, 0xb294dd54u, 2, 0, 9, 10, 54 },
    { 0xdeadbeefu, 10, 0x6f3c9a90u, 1, 0, 15, 13, 94 },
};

// Floors of other sizes (round R1). The 45 by 45 floors above never changed when sizes came in; these pin what the sizes give.
typedef struct { uint32_t tower; int floor, w, h; uint32_t hash; int attempts, fallback, partitions, pillars, route; } SizedGolden;
#define SIZED_COUNT 16
static const SizedGolden SIZED[SIZED_COUNT] = {
    { 0x12345678u,  1,  64,  64, 0xffb6157fu, 2, 0, 32, 21, 103 },
    { 0x12345678u,  2,  64,  64, 0x567cbd43u, 1, 0, 26, 29, 129 },
    { 0xdeadbeefu,  9,  64,  64, 0x64f813f2u, 2, 0, 38, 32, 79 },
    { 0x00000001u,  3,  81,  81, 0x186d09c9u, 1, 0, 43, 40, 122 },
    { 0x00000000u,  4, 100,  70, 0xb362a5e6u, 2, 0, 47, 19, 81 },
    { 0x00000000u,  1, 128, 128, 0xd38d37b7u, 1, 0, 91, 59, 237 },
    { 0xdeadbeefu,  5, 128, 128, 0x6e1db683u, 1, 0, 104, 89, 167 },
    { 0x12345678u, 12, 128, 128, 0xcd68e7fbu, 1, 0, 113, 59, 187 },
    { 0x00000001u,  6,  45, 128, 0x36843500u, 1, 0, 41, 36, 183 },
    { 0x12345678u,  7, 128,  64, 0x3830fdecu, 1, 0, 50, 34, 89 },
    { 0xdeadbeefu,  8,  64,  45, 0xea44818eu, 1, 0, 23, 20, 54 },
    { 0x00000000u, 10,  97,  53, 0xd218a960u, 1, 0, 47, 53, 66 },
    { 0x00000001u,  2, 128, 127, 0x9321581bu, 1, 0, 119, 52, 168 },
    { 0xdeadbeefu,  1,  47,  45, 0x27cd9f99u, 1, 0, 21, 4, 54 },
    { 0x12345678u, 20, 110, 110, 0x80b22749u, 1, 0, 78, 17, 179 },
    { 0x00000000u, 25,  90, 120, 0xcf134357u, 1, 0, 74, 69, 223 },
};

static FloorMap g_a, g_b;

static int CountOpen(const FloorMap *f)
{
    int n = 0;
    for (int z = 0; z < MAP_HEIGHT; ++z) for (int x = 0; x < MAP_WIDTH; ++x) if (f->grid[z][x].type != TILE_WALL) ++n;
    return n;
}

// The same hash with the flags left out: what a hash that forgot a field would give.
static uint32_t HashWithoutFlags(const FloorMap *f)
{
    uint32_t h = 2166136261u;
    h = FgHashByte(h, 'F'); h = FgHashByte(h, 'G'); h = FgHashByte(h, FG_GEN_VERSION);
    h = FgHashByte(h, MAP_WIDTH); h = FgHashByte(h, MAP_HEIGHT);
    h = FgHashU32(h, (uint32_t)f->floorNumber); h = FgHashU32(h, f->seed);
    for (int z = 0; z < MAP_HEIGHT; ++z)
        for (int x = 0; x < MAP_WIDTH; ++x) { h = FgHashByte(h, (uint32_t)f->grid[z][x].type); h = FgHashByte(h, f->grid[z][x].variant); }
    h = FgHashU32(h, (uint32_t)f->partitions); h = FgHashU32(h, (uint32_t)f->pillars); h = FgHashU32(h, (uint32_t)f->pathLength);
    h = FgHashU32(h, (uint32_t)f->attempts); h = FgHashByte(h, f->usedFallback ? 1u : 0u);
    return h;
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "dump") == 0) {
        for (int i = 0; i < 40; ++i) {
            GenerateFloorMap(&g_a, GOLDEN[i].floor, GOLDEN[i].tower);
            printf("%08x %2d %08x att=%d fb=%d part=%d pil=%d route=%d\n", GOLDEN[i].tower, GOLDEN[i].floor, FgFloorHash(&g_a),
                   g_a.attempts, g_a.usedFallback ? 1 : 0, g_a.partitions, g_a.pillars, g_a.pathLength);
        }
        for (int i = 0; i < SIZED_COUNT; ++i) {
            GenerateFloorMapSized(&g_a, SIZED[i].floor, SIZED[i].tower, SIZED[i].w, SIZED[i].h);
            printf("%08x %2d %3dx%-3d %08x att=%d fb=%d part=%d pil=%d route=%d\n", SIZED[i].tower, SIZED[i].floor, SIZED[i].w, SIZED[i].h, FgFloorHash(&g_a),
                   g_a.attempts, g_a.usedFallback ? 1 : 0, g_a.partitions, g_a.pillars, g_a.pathLength);
        }
        return 0;
    }

#ifdef FG_PLAIN_SCANS
    printf("Built with plain scans (-DFG_PLAIN_SCANS): the goldens must come out the same as with the bit scans\n\n");
#endif
    printf("Golden floors\n");
    {
        int hashOk = 1, reportOk = 1;
        for (int i = 0; i < 40; ++i) {
            GenerateFloorMap(&g_a, GOLDEN[i].floor, GOLDEN[i].tower);
            if (FgFloorHash(&g_a) != GOLDEN[i].hash) { hashOk = 0; printf("      floor %d of tower %08x: hash %08x, expected %08x\n", GOLDEN[i].floor, GOLDEN[i].tower, FgFloorHash(&g_a), GOLDEN[i].hash); }
            if (g_a.attempts != GOLDEN[i].attempts || (g_a.usedFallback ? 1 : 0) != GOLDEN[i].fallback || g_a.partitions != GOLDEN[i].partitions ||
                g_a.pillars != GOLDEN[i].pillars || g_a.pathLength != GOLDEN[i].route) reportOk = 0;
        }
        Check(hashOk, "all 40 floors have their golden hash");
        Check(reportOk, "all 40 floors have their golden attempts, partitions, pillars and route length");
    }

    printf("\nGolden floors of other sizes\n");
    {
        int hashOk = 1, reportOk = 1, sizeOk = 1;
        for (int i = 0; i < SIZED_COUNT; ++i) {
            GenerateFloorMapSized(&g_a, SIZED[i].floor, SIZED[i].tower, SIZED[i].w, SIZED[i].h);
            if (g_a.w != SIZED[i].w || g_a.h != SIZED[i].h) sizeOk = 0;
            if (FgFloorHash(&g_a) != SIZED[i].hash) { hashOk = 0; printf("      %dx%d floor %d of tower %08x: hash %08x, expected %08x\n", SIZED[i].w, SIZED[i].h, SIZED[i].floor, SIZED[i].tower, FgFloorHash(&g_a), SIZED[i].hash); }
            if (g_a.attempts != SIZED[i].attempts || (g_a.usedFallback ? 1 : 0) != SIZED[i].fallback || g_a.partitions != SIZED[i].partitions ||
                g_a.pillars != SIZED[i].pillars || g_a.pathLength != SIZED[i].route) reportOk = 0;
        }
        Check(sizeOk, "each floor has the size it was asked for");
        Check(hashOk, "all 16 floors of 47 to 128 tiles have their golden hash");
        Check(reportOk, "and their golden attempts, partitions, pillars and route length");
        int distinct = 1;
        for (int i = 0; i < SIZED_COUNT && distinct; ++i) {
            for (int j = i + 1; j < SIZED_COUNT; ++j) if (SIZED[i].hash == SIZED[j].hash) { distinct = 0; break; }
            for (int j = 0; j < 40 && distinct; ++j) if (SIZED[i].hash == GOLDEN[j].hash) distinct = 0;
        }
        Check(distinct, "all 56 golden floors have different hashes");

        // Another size does not leave anything behind in the generator's statics, and the size is part of the floor.
        GenerateFloorMap(&g_a, GOLDEN[20].floor, GOLDEN[20].tower);
        const uint32_t solo = FgFloorHash(&g_a);
        GenerateFloorMapSized(&g_b, 1, 0x12345678u, 128, 128);
        GenerateFloorMapSized(&g_b, 5, 7u, 64, 100);
        GenerateFloorMap(&g_a, GOLDEN[20].floor, GOLDEN[20].tower);
        Check(FgFloorHash(&g_a) == solo && solo == GOLDEN[20].hash, "a 45 by 45 floor made after 128 and 64 by 100 floors is still its golden floor");
        GenerateFloorMapSized(&g_a, 1, 0x12345678u, 64, 64);
        GenerateFloorMapSized(&g_b, 1, 0x12345678u, 65, 64);
        Check(FgFloorHash(&g_a) != FgFloorHash(&g_b), "the same tower and floor at two sizes are two floors");
    }

    printf("\nThe same floor every time\n");
    {
        GenerateFloorMap(&g_a, 3, 0x12345678u);
        const uint32_t first = FgFloorHash(&g_a);
        GenerateFloorMap(&g_b, 7, 0xDEADBEEFu);                 // another floor in between: nothing may leak through the statics
        GenerateFloorMap(&g_b, 4, 0x12345678u);
        GenerateFloorMap(&g_a, 3, 0x12345678u);
        Check(FgFloorHash(&g_a) == first, "a floor made again after other floors is the same floor");
        int distinct = 1;
        for (int i = 0; i < 40 && distinct; ++i) for (int j = i + 1; j < 40; ++j) if (GOLDEN[i].hash == GOLDEN[j].hash) { distinct = 0; break; }
        Check(distinct, "the 40 golden floors all have different hashes");
        Check(GOLDEN[0].hash != GOLDEN[10].hash && GOLDEN[0].hash != GOLDEN[1].hash, "neighbouring floors and neighbouring towers differ");
    }

    printf("\nWhat the hash sees and what it does not\n");
    {
        GenerateFloorMap(&g_a, 5, 0x12345678u);
        const uint32_t base = FgFloorHash(&g_a);
        g_b = g_a; g_b.grid[10][10].type = g_b.grid[10][10].type == TILE_WALL ? TILE_FLOOR : TILE_WALL;
        Check(FgFloorHash(&g_b) != base, "a changed tile type changes the hash");
        g_b = g_a; g_b.grid[20][5].variant ^= 1;
        Check(FgFloorHash(&g_b) != base, "a changed wall variant changes the hash");
        g_b = g_a; g_b.grid[30][30].flags ^= CELL_RESERVED;
        Check(FgFloorHash(&g_b) != base, "a changed flag changes the hash");
        {   // round R2: the cover class of a wall and the fill of a zone are in the hash
            int cx = -1, cz = -1;
            for (int z = 0; z < MAP_HEIGHT && cx < 0; ++z) for (int x = 0; x < MAP_WIDTH; ++x) if (g_a.grid[z][x].cover) { cx = x; cz = z; break; }
            Check(cx >= 0, "(the floor used for the hash checks has a cover wall)");
            g_b = g_a; if (cx >= 0) g_b.grid[cz][cx].cover = g_b.grid[cz][cx].cover == COVER_LOW ? COVER_MID : COVER_LOW;
            Check(FgFloorHash(&g_b) != base, "a changed cover class changes the hash");
            g_b = g_a; g_b.zones[0].fill ^= 1;
            Check(FgFloorHash(&g_b) != base, "a changed zone fill changes the hash");
        }
        g_b = g_a; g_b.floorNumber += 1;
        Check(FgFloorHash(&g_b) != base, "the floor number is in the hash");
        g_b = g_a; g_b.seed ^= 1u;
        Check(FgFloorHash(&g_b) != base, "the seed is in the hash");
        g_b = g_a; g_b.pillars += 1;
        Check(FgFloorHash(&g_b) != base, "the pillar count is in the hash");
        g_b = g_a;
        for (int z = 0; z < MAP_HEIGHT; ++z) for (int x = 0; x < MAP_WIDTH; ++x) g_b.grid[z][x].discovered = true;
        g_b.genMicros += 1000; g_b.stageMicros[GEN_STAGE_PILLARS] += 77; g_b.walkableFraction += 0.25f; g_b.openTiles += 5;
        Check(FgFloorHash(&g_b) == base, "the discovered bit, the timings, the display fraction and the open count are not in the hash");
        int caught = 0;
        for (int i = 0; i < 40; ++i) {
            GenerateFloorMap(&g_a, GOLDEN[i].floor, GOLDEN[i].tower);
            if (HashWithoutFlags(&g_a) != GOLDEN[i].hash) { caught = 1; break; }
        }
        Check(caught, "broken on purpose: a hash that forgets the flags no longer matches the goldens");
        int caughtCover = 0;
        for (int i = 0; i < 40 && !caughtCover; ++i) {
            GenerateFloorMap(&g_a, GOLDEN[i].floor, GOLDEN[i].tower);
            for (int z = 0; z < MAP_HEIGHT; ++z) for (int x = 0; x < MAP_WIDTH; ++x) g_a.grid[z][x].cover = 0;
            for (int q = 0; q < g_a.zoneCount; ++q) g_a.zones[q].fill = 0;
            if (FgFloorHash(&g_a) != GOLDEN[i].hash) caughtCover = 1;
        }
        Check(caughtCover, "broken on purpose: a hash that forgets the cover classes and zone fills no longer matches the goldens");
    }

    printf("\nThe generation report\n");
    {
        int addsUp = 1, attemptsOk = 1, openOk = 1, namesOk = 1, shellOk = 1;
        for (int i = 0; i < 200; ++i) {
            GenerateFloorMap(&g_a, 1 + i % 50, 0x2000u + (uint32_t)i * 31u);
            uint32_t sum = 0;
            for (int s = 0; s < GEN_STAGE_COUNT; ++s) sum += g_a.stageMicros[s];
            if (sum > g_a.genMicros) addsUp = 0;
            if (g_a.attempts < 1 || g_a.attempts > 8) attemptsOk = 0;
            if (CountOpen(&g_a) != g_a.openTiles) openOk = 0;
            const float want = (float)g_a.openTiles / 1849.0f;
            if (g_a.walkableFraction < want - 0.0001f || g_a.walkableFraction > want + 0.0001f) openOk = 0;
            if (g_a.pathLength < 1) shellOk = 0;
        }
        for (int s = 0; s < GEN_STAGE_COUNT; ++s) if (strcmp(GenStageName(s), "?") == 0 || GenStageName(s)[0] == 0) namesOk = 0;
        Check(addsUp, "the microseconds of the stages never add up to more than the whole call (200 floors)");
        Check(attemptsOk, "the number of attempts is between 1 and 8");
        Check(openOk, "openTiles is the count of tiles that are not walls, and the display fraction is that over the hall area");
        Check(shellOk, "every floor has a route to the stairs");
        Check(namesOk && strcmp(GenStageName(-1), "?") == 0 && strcmp(GenStageName(GEN_STAGE_COUNT), "?") == 0, "every stage has a name, and an out of range stage is a question mark");
    }

    printf("\nThe envelope of the generator it replaced (500 floors)\n");
    {
        double routeSum = 0, openSum = 0, partSum = 0, pilSum = 0;
        int first = 0, fallbacks = 0, n = 0, rangeOk = 1;
        for (int t = 0; t < 10; ++t)
            for (int floor = 1; floor <= 50; ++floor) {
                GenerateFloorMap(&g_a, floor, 0x1000u + (uint32_t)t * 7919u);
                ++n;
                if (g_a.usedFallback) { ++fallbacks; continue; }
                if (g_a.attempts == 1) ++first;
                routeSum += g_a.pathLength; openSum += g_a.walkableFraction; partSum += g_a.partitions; pilSum += g_a.pillars;
                if (g_a.pathLength < 52 || g_a.pathLength > 260) rangeOk = 0;
                if (g_a.openTiles * 100 < 55 * 1849 || g_a.openTiles * 100 > 90 * 1849) rangeOk = 0;
            }
        const int m = n - fallbacks;
        const double route = routeSum / m, open = openSum / m, part = partSum / m, pil = pilSum / m;
        printf("      (route %.2f, open %.3f, partitions %.2f, pillars %.2f, first attempt %.1f%%, fallbacks %d of %d)\n", route, open, part, pil, 100.0 * first / m, fallbacks, n);
        Check(rangeOk, "every floor that is not the fallback layout meets the targets: a route of 52 to 260 steps and 55 to 90 percent open");
        Check(route > 61.0 && route < 66.0, "the mean route to the stairs is within 2.5 of 63.5 (before the cover: 65.0; before the zone skeleton: 59.5)");
        Check(open > 0.862 && open < 0.874, "the mean open space is within 0.006 of 0.868 (before the cover: 0.846; before the skeleton: 0.838)");
        Check(part > 12.3 && part < 15.3, "the mean number of partitions is within 1.5 of 13.8 (before the cover: 23.4; before the skeleton: 31.3; the zone walls and the cubicle and lounge zones do part of their work)");
        Check(pil > 7.1 && pil < 10.7, "the mean number of pillars is within 1.8 of 8.9 (before the cover: 17.2; before the skeleton: 29.2)");
        Check(100.0 * first / m > 50.0 && 100.0 * first / m < 68.0, "50 to 68 percent of floors are accepted on the first attempt (58.2 measured; before the cover 65.5)");
        Check(fallbacks <= 5, "at most 1 floor in 100 needs the fallback layout (1 in 500 measured; before the skeleton about 1 in 10,000)");
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
