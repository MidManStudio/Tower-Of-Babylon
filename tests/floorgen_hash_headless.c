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
    { 0x00000000u,  1, 0xc2e2b3afu, 1, 0, 21, 20, 52 },
    { 0x00000000u,  2, 0xaf258a03u, 1, 0, 2, 0, 54 },
    { 0x00000000u,  3, 0x8c2368fcu, 3, 0, 11, 5, 54 },
    { 0x00000000u,  4, 0x55ac96fcu, 1, 0, 3, 0, 96 },
    { 0x00000000u,  5, 0x2c8d5da0u, 4, 0, 10, 2, 92 },
    { 0x00000000u,  6, 0x33e1bad5u, 1, 0, 13, 2, 90 },
    { 0x00000000u,  7, 0xccddaf94u, 3, 0, 9, 1, 58 },
    { 0x00000000u,  8, 0xecab946au, 3, 0, 9, 3, 92 },
    { 0x00000000u,  9, 0x768703a8u, 3, 0, 12, 11, 54 },
    { 0x00000000u, 10, 0xc23927bau, 1, 0, 2, 1, 44 },
    { 0x00000001u,  1, 0xae29c6feu, 1, 0, 13, 4, 58 },
    { 0x00000001u,  2, 0xd0a61245u, 1, 0, 9, 10, 92 },
    { 0x00000001u,  3, 0x56ab1fadu, 3, 0, 14, 11, 52 },
    { 0x00000001u,  4, 0xd6a03937u, 1, 0, 17, 12, 80 },
    { 0x00000001u,  5, 0x993ca24cu, 1, 0, 8, 5, 58 },
    { 0x00000001u,  6, 0x4772eb57u, 2, 0, 9, 0, 54 },
    { 0x00000001u,  7, 0xc67bebd5u, 1, 0, 11, 4, 54 },
    { 0x00000001u,  8, 0xd5ba9913u, 1, 0, 8, 0, 56 },
    { 0x00000001u,  9, 0x095bef89u, 1, 0, 11, 1, 54 },
    { 0x00000001u, 10, 0x4962e777u, 1, 0, 3, 0, 44 },
    { 0x12345678u,  1, 0x2f9be42au, 1, 0, 17, 11, 52 },
    { 0x12345678u,  2, 0x95031ab7u, 1, 0, 9, 3, 60 },
    { 0x12345678u,  3, 0x7891af33u, 4, 0, 14, 13, 52 },
    { 0x12345678u,  4, 0x4550435cu, 3, 0, 9, 13, 86 },
    { 0x12345678u,  5, 0xfe87f64du, 2, 0, 7, 2, 100 },
    { 0x12345678u,  6, 0x40518c45u, 2, 0, 14, 12, 52 },
    { 0x12345678u,  7, 0x97d77fe8u, 3, 0, 12, 2, 54 },
    { 0x12345678u,  8, 0x60228d8eu, 1, 0, 9, 0, 54 },
    { 0x12345678u,  9, 0x31850ad4u, 1, 0, 14, 1, 56 },
    { 0x12345678u, 10, 0xfa83f350u, 1, 0, 2, 0, 44 },
    { 0xdeadbeefu,  1, 0x32789135u, 2, 0, 8, 0, 56 },
    { 0xdeadbeefu,  2, 0x540503e5u, 1, 0, 13, 2, 56 },
    { 0xdeadbeefu,  3, 0xb70e8903u, 1, 0, 9, 1, 52 },
    { 0xdeadbeefu,  4, 0x5cbab456u, 1, 0, 16, 6, 88 },
    { 0xdeadbeefu,  5, 0xae41909eu, 2, 0, 9, 0, 54 },
    { 0xdeadbeefu,  6, 0x0b1da2a2u, 1, 0, 8, 1, 58 },
    { 0xdeadbeefu,  7, 0xea96efb9u, 2, 0, 6, 4, 52 },
    { 0xdeadbeefu,  8, 0x49d5a3ceu, 4, 0, 8, 1, 86 },
    { 0xdeadbeefu,  9, 0x39e06dd1u, 2, 0, 12, 13, 54 },
    { 0xdeadbeefu, 10, 0xe0d279b9u, 1, 0, 2, 2, 44 },
};

// Floors of other sizes (round R1). The 45 by 45 floors above never changed when sizes came in; these pin what the sizes give.
typedef struct { uint32_t tower; int floor, w, h; uint32_t hash; int attempts, fallback, partitions, pillars, route; } SizedGolden;
#define SIZED_COUNT 16
static const SizedGolden SIZED[SIZED_COUNT] = {
    { 0x12345678u,  1,  64,  64, 0x352ad3e1u, 2, 0, 10, 0, 117 },
    { 0x12345678u,  2,  64,  64, 0x9b19a01au, 2, 0, 11, 1, 115 },
    { 0xdeadbeefu,  9,  64,  64, 0x73b489ceu, 1, 0, 12, 27, 75 },
    { 0x00000001u,  3,  81,  81, 0xdf9c4c03u, 1, 0, 20, 12, 124 },
    { 0x00000000u,  4, 100,  70, 0xcff392acu, 2, 0, 48, 17, 111 },
    { 0x00000000u,  1, 128, 128, 0xb30eca0bu, 1, 0, 93, 118, 171 },
    { 0xdeadbeefu,  5, 128, 128, 0xeb036c01u, 1, 0, 63, 53, 149 },
    { 0x12345678u, 12, 128, 128, 0x8acd7f4au, 1, 0, 77, 44, 203 },
    { 0x00000001u,  6,  45, 128, 0x11064f45u, 1, 0, 26, 8, 189 },
    { 0x12345678u,  7, 128,  64, 0x4a3c308du, 1, 0, 51, 65, 89 },
    { 0xdeadbeefu,  8,  64,  45, 0xea2bd8b5u, 1, 0, 23, 6, 54 },
    { 0x00000000u, 10,  97,  53, 0x0073019bu, 1, 0, 4, 0, 52 },
    { 0x00000001u,  2, 128, 127, 0xf7d9c1bfu, 1, 0, 63, 77, 238 },
    { 0xdeadbeefu,  1,  47,  45, 0x3a07ecdcu, 6, 0, 23, 4, 58 },
    { 0x12345678u, 20, 110, 110, 0xc259be61u, 1, 0, 14, 1, 109 },
    { 0x00000000u, 25,  90, 120, 0xdf3b8f3fu, 1, 0, 40, 35, 197 },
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

    printf("\nThe envelope of the generator it replaced (450 floors, the boss floors left out)\n");
    {
        double routeSum = 0, openSum = 0, partSum = 0, pilSum = 0;
        int first = 0, fallbacks = 0, n = 0, rangeOk = 1;
        for (int t = 0; t < 10; ++t)
            for (int floor = 1; floor <= 50; ++floor) {
                GenerateFloorMap(&g_a, floor, 0x1000u + (uint32_t)t * 7919u);
                if (g_a.floorKind == FLOOR_KIND_BOSS) continue;         // an arena has no route or walkability target (round R3): the envelope is of the halls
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
        Check(route > 62.8 && route < 67.8, "the mean route to the stairs is within 2.5 of 65.3 (before the rooms and the new zone types: 63.5; before the cover 65.0; before the zone skeleton 59.5)");
        Check(open > 0.862 && open < 0.874, "the mean open space is within 0.006 of 0.868 (before the cover: 0.846; before the skeleton: 0.838)");
        Check(part > 8.0 && part < 11.0, "the mean number of partitions is within 1.5 of 9.5 (before the offices and storage: 13.8; before the cover: 23.4; before the skeleton: 31.3; the zone walls and the typed zones do part of their work)");
        Check(pil > 2.8 && pil < 6.4, "the mean number of pillars is within 1.8 of 4.6 (before the offices and storage: 8.9; before the cover: 17.2; before the skeleton: 29.2)");
        Check(100.0 * first / m > 45.0 && 100.0 * first / m < 66.0, "45 to 66 percent of floors are accepted on the first attempt (54.0 measured; 58.2 before the offices and storage; 65.5 before the cover)");
        Check(fallbacks <= 5, "at most 1 floor in 100 needs the fallback layout (1 in 500 measured; before the skeleton about 1 in 10,000)");
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
