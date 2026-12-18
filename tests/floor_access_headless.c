// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "floor_access_headless.c"
// ============================================================================
// The accessor layer (src/dungeon/floor_access.h) and the stair shell (FloorShell) against an oracle written in this file straight
// from the storage, on 40 generated floors of five sizes (45 by 45, 64 by 64, 100 by 70, 128 by 128, 45 by 128) and on tiles outside
// them; and a guard that keeps the files that were moved onto the accessors from reading the grid, TILE_WALL, WALL_HEIGHT or the
// 45 by 45 constants (MAP_WIDTH, STAIR_WALL_X, ...) directly again. The guard reads the source files, so run this from the project
// root. The detector is also tried on lines it must catch and lines it must not, so it cannot go quiet unnoticed. Inside a macro so
// mray's build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DFLOOR_ACCESS_HEADLESS_TEST -Isrc -Iraylib/src tests/floor_access_headless.c src/dungeon/dungeon_raycast.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -o floor_access_headless
// Run:
//   ./floor_access_headless
#ifdef FLOOR_ACCESS_HEADLESS_TEST

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dungeon/dungeon_generator.h"
#include "dungeon/dungeon_raycast.h"
#include "dungeon/floor_access.h"
#include "dungeon/floor_elevator.h"

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

static FloorMap g_floor;

// ---- the oracle: the old direct reads, written out here -------------------------------------------------------------------------
static int OracleSolid(const FloorMap *f, int x, int z) { return x < 0 || x >= f->w || z < 0 || z >= f->h || f->grid[z][x].type == TILE_WALL; }
// No ceiling over the open inside of a stair bay that holds a flight (7 by 7 inside its 9 by 9 block), or outside the floor. Written from the
// corner arithmetic of the design, not from Floor_BayInterior.
static int OracleCeiling(const FloorMap *f, int x, int z)
{
    if (x < 0 || x >= f->w || z < 0 || z >= f->h) return 0;
    for (int c = 0; c < CORNERS; ++c) {
        if (!((f->stairMask >> c) & 1)) continue;
        const int x0 = (c & 1) ? f->w - 9 : 0, z0 = (c & 2) ? f->h - 9 : 0;
        if (x > x0 && x < x0 + 8 && z > z0 && z < z0 + 8) return 0;
    }
    return 1;
}

// ---- the migration guard -------------------------------------------------------------------------------------------------------
// The files that were moved onto the accessors (docs/design/08, section 6.3) and onto the floor's own size (round R1). None of them
// may read these again.
static const char *const MOVED[] = {
    "src/dungeon/dungeon_renderer.c", "src/dungeon/dungeon_raycast.c", "src/dungeon/dungeon_probes.c",
    "src/enemies/spider_ai.c", "src/enemies/enemy_manager.c", "src/swarm/swarm.c", "src/weapons/pickups.c", "src/weapons/pickups_solo.c",
    "src/floor/floor_game.c", "src/player/player_controller.c", "src/lighting/lighting.c"
};
static const char *const FORBIDDEN[] = {
    "grid[", "->grid", ".grid", "Tile_IsSolid", "Tile_InBounds", "TILE_WALL", "WALL_HEIGHT",
    "MAP_WIDTH", "MAP_HEIGHT", "STAIR_WALL_X", "ALCOVE_Z", "DOOR_Z", "_PAD_X", "_PAD_Z", "ARRIVE_BELOW_", "ARRIVE_ABOVE_", "APPROACH_X", "APPROACH_Z", "HALL_X", "HALL_Z"
};

// 1 when the code part of the line (the part before "//") holds one of the forbidden tokens.
static int ScanLine(const char *line, const char **found)
{
    char code[1024];
    size_t n = 0;
    const char *comment = strstr(line, "//");
    for (const char *p = line; *p && p != comment && n + 1 < sizeof code; ++p) code[n++] = *p;
    code[n] = 0;
    for (size_t k = 0; k < sizeof FORBIDDEN / sizeof FORBIDDEN[0]; ++k)
        if (strstr(code, FORBIDDEN[k])) { *found = FORBIDDEN[k]; return 1; }
    return 0;
}

// Violations in a file, or -1 when it cannot be read.
static int ScanFile(const char *path)
{
    FILE *fp = fopen(path, "r");
    if (!fp) { printf("      cannot read %s (run from the project root)\n", path); return -1; }
    char line[2048];
    const char *found = NULL;
    int bad = 0, lineNo = 0;
    while (fgets(line, sizeof line, fp)) {
        ++lineNo;
        if (ScanLine(line, &found)) { printf("      %s:%d reads %s directly\n", path, lineNo, found); ++bad; }
    }
    fclose(fp);
    return bad;
}

int main(void)
{
    printf("The four stair bays (round R5)\n");
    {
        int ok = 1;
        for (int sz = 0; sz < 3; ++sz) {
            const int w = sz == 0 ? 45 : (sz == 1 ? 64 : 128), h = w;
            int x0, z0, x1, z1, ax, az;
            Bay_Block(w, h, CORNER_NW, &x0, &z0, &x1, &z1); ok &= x0 == 0 && z0 == 0 && x1 == 8 && z1 == 8;
            Bay_Block(w, h, CORNER_NE, &x0, &z0, &x1, &z1); ok &= x0 == w - 9 && z0 == 0 && x1 == w - 1 && z1 == 8;
            Bay_Block(w, h, CORNER_SW, &x0, &z0, &x1, &z1); ok &= x0 == 0 && z0 == h - 9 && x1 == 8 && z1 == h - 1;
            Bay_Block(w, h, CORNER_SE, &x0, &z0, &x1, &z1); ok &= x0 == w - 9 && z0 == h - 9 && x1 == w - 1 && z1 == h - 1;
            Bay_Approach(w, h, CORNER_NW, &ax, &az); ok &= ax == 9 && az == 4;
            Bay_Approach(w, h, CORNER_NE, &ax, &az); ok &= ax == w - 10 && az == 4;
            Bay_Approach(w, h, CORNER_SW, &ax, &az); ok &= ax == 9 && az == h - 5;
            Bay_Approach(w, h, CORNER_SE, &ax, &az); ok &= ax == w - 10 && az == h - 5;
            for (int c = 0; c < CORNERS; ++c)                          // the base frame (the north east corner of a 45 floor) goes to the corner and back
                for (int t = 0; t < 90; t += 7) {
                    const float xb = (float)t, zb = (float)t * 0.5f;
                    ok &= fabsf(Bay_LocalX(w, c, Bay_WorldX(w, c, xb)) - xb) < 0.001f && fabsf(Bay_LocalZ(h, c, Bay_WorldZ(h, c, zb)) - zb) < 0.001f;
                }
            // The base frame's own tiles: tile 44 of the base (the east border) is the last tile of the east corners and the first of the west ones, in metres too.
            ok &= Bay_TileX(w, CORNER_NE, 44) == w - 1 && Bay_TileX(w, CORNER_NW, 44) == 0 && Bay_TileZ(h, CORNER_SE, 0) == h - 1 && Bay_TileZ(h, CORNER_NE, 8) == 8;
            ok &= fabsf(Bay_WorldX(w, CORNER_NW, 88.0f)) < 0.001f && fabsf(Bay_WorldX(w, CORNER_NE, 88.0f) - (float)(w - 1) * TILE_SIZE) < 0.001f;
        }
        Check(ok, "the bay blocks, their approach tiles and the mirror of the base frame are what the design says, on floors of 45, 64 and 128");
    }

    printf("World to tile\n");
    {
        int ok = 1;
        for (int t = -3; t <= 131; ++t) {
            const float c = (float)t * TILE_SIZE;
            if (Floor_TileOfWorld(c) != t) ok = 0;
            if (Floor_TileOfWorld(c + TILE_SIZE * 0.5f - 0.01f) != t) ok = 0;
            if (Floor_TileOfWorld(c - TILE_SIZE * 0.5f + 0.01f) != t) ok = 0;
            if (Floor_TileOfWorld(c + TILE_SIZE * 0.5f + 0.01f) != t + 1) ok = 0;
            if (Floor_TileOfWorld(c - TILE_SIZE * 0.5f - 0.01f) != t - 1) ok = 0;
        }
        Check(ok, "a tile is centred on t * TILE_SIZE and reaches half a tile each way (negative coordinates included)");
    }

    printf("Floors of five sizes, three tiles beyond every side\n");
    static const int SIZES[5][3] = { { 45, 45, 16 }, { 64, 64, 8 }, { 100, 70, 6 }, { 128, 128, 6 }, { 45, 128, 4 } };   // w, h, how many floors
    long floors = 0, tiles = 0, walls = 0;
    long badSize = 0, badValid = 0, badBounds = 0, bad = 0, badOld = 0, badClass = 0, badTop = 0, badType = 0, badVariant = 0, badFlags = 0, badReserved = 0, lowWalls = 0, midWalls = 0;
    long badCeil = 0, badCeilY = 0, badLevel = 0, badShell = 0, badPads = 0;
    for (int sz = 0; sz < 5; ++sz)
        for (int k = 0; k < SIZES[sz][2]; ++k) {
            const int w = SIZES[sz][0], h = SIZES[sz][1];
            char why[96] = "";
            GenerateFloorMapSized(&g_floor, 1 + (k * 7) % 25, 0x9E3779B1u * (unsigned)(sz * 100 + k + 1), w, h);
            const FloorMap *f = &g_floor;
            ++floors;
            if (f->w != w || f->h != h || Floor_Width(f) != w || Floor_Depth(f) != h) ++badSize;
            if (!ValidateFloorMap(f, why, sizeof why)) { ++badValid; printf("      %dx%d floor %d: %s\n", w, h, k, why); }
            if (!Floor_InBounds(f, 0, 0) || !Floor_InBounds(f, w - 1, h - 1) || Floor_InBounds(f, -1, 0) || Floor_InBounds(f, 0, -1) || Floor_InBounds(f, w, 0) || Floor_InBounds(f, 0, h)) ++badBounds;

            // The bays: 2 to 4 hold a flight (open inside, a door of three tiles); the others are solid all through. Four spawn rooms stand at the middle of
            // the edges; the elevator is on the middle (not on a boss floor) and the spawn point is the first spawn room's middle.
            int active = 0;
            for (int c = 0; c < CORNERS; ++c) {
                int x0, z0, x1, z1;
                Bay_Block(w, h, c, &x0, &z0, &x1, &z1);
                if (Floor_StairActive(f, c)) {
                    ++active;
                    int ax, az;
                    Bay_Approach(w, h, c, &ax, &az);
                    if (Floor_Solid(f, 0, ax, az) || Floor_Solid(f, 0, (x0 + x1) / 2, (z0 + z1) / 2)) ++badPads;
                    const int doorX = Bay_East(c) ? x0 : x1;
                    for (int z = (z0 + z1) / 2 - 1; z <= (z0 + z1) / 2 + 1; ++z) if (Floor_Solid(f, 0, doorX, z)) ++badPads;
                    if (Floor_BayInterior(f, (x0 + x1) / 2, (z0 + z1) / 2) != c || Floor_HasCeiling(f, (x0 + x1) / 2, (z0 + z1) / 2)) ++badPads;
                } else {
                    for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) if (!Floor_Solid(f, 0, x, z)) ++badPads;
                    if (!Floor_HasCeiling(f, (x0 + x1) / 2, (z0 + z1) / 2)) ++badPads;
                }
            }
            if (active < 2 || active > 4 || active != Floor_StairCount(f)) ++badShell;
            for (int r = 0; r < SPAWN_ROOMS; ++r) {
                float rx, rz, ry;
                if (!Floor_SpawnPoint(f, r, &rx, &rz, &ry)) { ++badShell; continue; }
                const int tx = Floor_TileOfWorld(rx), tz = Floor_TileOfWorld(rz);
                if (Floor_Solid(f, 0, tx, tz)) ++badShell;
                if (r == 0 && (fabsf(f->startX - rx) > 0.001f || fabsf(f->startZ - rz) > 0.001f)) ++badPads;           // the old field is spawn room 0
            }
            if (Floor_SpawnRoomFor(f, 0, 1) != ((f->floorNumber - 1) & 3) || Floor_SpawnRoomFor(f, 1, 2) != ((Floor_SpawnRoomFor(f, 0, 2) + 2) & 3)) ++badShell;

            for (int z = -3; z < h + 3; ++z)
                for (int x = -3; x < w + 3; ++x) {
                    ++tiles;
                    const int solid = OracleSolid(f, x, z);
                    walls += solid;
                    if ((int)Floor_Solid(f, 0, x, z) != solid) ++bad;
                    if ((int)Tile_IsSolid(f, x, z) != solid) ++badOld;
                    // Round R2: a wall tile whose cover byte says low or mid is a cover wall, and the class and the top follow it.
                    const int cov = solid && x >= 0 && x < w && z >= 0 && z < h ? f->grid[z][x].cover : 0;
                    const int wantClass = !solid ? WALL_CLASS_OPEN : (cov == COVER_LOW ? WALL_CLASS_LOW : (cov == COVER_MID ? WALL_CLASS_MID : WALL_CLASS_FULL));
                    const float wantTop = !solid ? 0.0f : (cov == COVER_LOW ? WALL_LOW_HEIGHT : (cov == COVER_MID ? WALL_MID_HEIGHT : WALL_HEIGHT));
                    if (Floor_WallClass(f, 0, x, z) != wantClass) ++badClass;
                    if (Floor_WallTopY(f, 0, x, z) != wantTop) ++badTop;
                    if (Floor_LightOpen(f, 0, x, z) != (!solid || cov != 0)) ++badClass;
                    if (cov == COVER_LOW) ++lowWalls; else if (cov == COVER_MID) ++midWalls;
                    const int in = x >= 0 && x < w && z >= 0 && z < h;
                    if (Floor_Type(f, 0, x, z) != (in ? f->grid[z][x].type : TILE_WALL)) ++badType;
                    if (Floor_Variant(f, 0, x, z) != (in ? f->grid[z][x].variant : (uint8_t)WALL_SHELL)) ++badVariant;
                    if (Floor_Flags(f, x, z) != (in ? f->grid[z][x].flags : (uint8_t)0)) ++badFlags;
                    if ((int)Floor_Reserved(f, x, z) != (in && (f->grid[z][x].flags & CELL_RESERVED) != 0)) ++badReserved;
                    const int ceil = OracleCeiling(f, x, z);
                    if ((int)Floor_HasCeiling(f, x, z) != ceil) ++badCeil;
                    // The ceiling over a point: the same answer at the middle of the tile, near each of its corners and at any height.
                    const float cx = (float)x * TILE_SIZE, cz = (float)z * TILE_SIZE, e = TILE_SIZE * 0.5f - 0.01f;
                    const float ys[4] = { -1.0f, 0.0f, 3.0f, 7.0f };
                    const Stack *st = &f->stack;
                    const int interior = st->levels >= 2 && x >= st->x0 && x <= st->x1 && z >= st->z0 && z <= st->z1;
                    for (int yi = 0; yi < 4; ++yi) {
                        float want = ceil ? WALL_HEIGHT : FLOOR_NO_CEILING;
                        if (ceil && interior) {                  // the next deck above the height, or the zone's roof
                            want = (float)st->levels * LEVEL_HEIGHT;
                            for (int k = st->levels - 1; k >= 1; --k)
                                if (st->deck[k - 1][(z - st->z0) * STACK_SIDE_MAX + (x - st->x0)] != DECK_HOLE && (float)k * LEVEL_HEIGHT - DECK_THICK > ys[yi])
                                    want = (float)k * LEVEL_HEIGHT - DECK_THICK;
                        }
                        if (Floor_CeilY(f, cx, cz, ys[yi]) != want || Floor_CeilY(f, cx - e, cz - e, ys[yi]) != want || Floor_CeilY(f, cx + e, cz - e, ys[yi]) != want ||
                            Floor_CeilY(f, cx - e, cz + e, ys[yi]) != want || Floor_CeilY(f, cx + e, cz + e, ys[yi]) != want) ++badCeilY;
                    }
                    // An upper level exists only over the stacked zone: everywhere else it is solid.
                    const int open1 = interior && st->deck[0][(z - st->z0) * STACK_SIDE_MAX + (x - st->x0)] < DECK_PILLAR;
                    if ((int)Floor_Solid(f, 1, x, z) == open1 || (Floor_Type(f, 1, x, z) == TILE_WALL) == open1) ++badLevel;
                }
        }
    Check(floors == 40 && tiles > 0 && walls > 0 && walls < tiles, "the sweep covers 40 floors of five sizes and the ring around them, walls and open ground");
    Check(badSize == 0, "every floor has the size it was asked for, and Floor_Width and Floor_Depth say so");
    Check(badValid == 0, "every floor passes ValidateFloorMap (border intact, bays, spawn rooms and the elevator built, everything reachable, nothing walled in)");
    Check(badBounds == 0, "the first and last tile are in the floor and one step outside on any side is not");
    Check(badShell == 0, "every floor has 2 to 4 flights, four spawn rooms on open ground, and the rotation of the teams: one team by one room a floor, two teams face each other");
    Check(badPads == 0, "and the generator built the bays: open inside with a door of three tiles and no ceiling where a flight is, solid where it is not, spawn point 0 is the first spawn room");
    Check(bad == 0, "Floor_Solid is the old answer on every tile, and a tile outside the floor is solid");
    Check(badOld == 0, "and Tile_IsSolid (kept for the generator and the tests) agrees with it");
    Check(badClass == 0, "the wall class is open, low, mid or full as the cover byte says, full outside the floor, and light passes everything but a full wall");
    Check(badTop == 0, "the top of a wall is 0.45, 0.85 or WALL_HEIGHT as its class says, and 0 where there is no wall");
    Check(lowWalls > 20 && midWalls > 20, "the sweep includes low and mid cover walls, so the two checks above looked at them");
    Check(badType == 0, "Floor_Type is the tile's type (a wall outside the floor)");
    Check(badVariant == 0, "Floor_Variant is the wall style (the shell outside the floor)");
    Check(badFlags == 0 && badReserved == 0, "Floor_Flags and Floor_Reserved are the cell flags (none outside the floor)");
    Check(badCeil == 0, "Floor_HasCeiling is the ceiling rule: none over the inside of a bay that holds a flight, none outside the floor");
    Check(badCeilY == 0, "Floor_CeilY is the next ceiling above the height (a deck in the stacked zone) or FLOOR_NO_CEILING, anywhere in the tile");
    Check(badLevel == 0, "an upper level is open only over the open deck of the stacked zone");

    printf("The roof\n");
    Check(Floor_RoofY(&g_floor) == WALL_HEIGHT, "the roof plane is WALL_HEIGHT high");
    Check(Floor_RoofY(NULL) == WALL_HEIGHT, "and asking without a floor works (the swarm clamps under the roof with no floor at all)");
    Check(FLOOR_NO_CEILING > 100.0f * WALL_HEIGHT, "no ceiling is a height no sphere or ray reaches");

    printf("Sizes are clamped\n");
    {
        GenerateFloorMapSized(&g_floor, 1, 7u, 10, 999);
        Check(g_floor.w == FLOOR_TILES_MIN && g_floor.h == FLOOR_TILES_MAX, "a size below the least is the least and one above the most is the most");
        GenerateFloorMap(&g_floor, 1, 7u);
        Check(g_floor.w == MAP_WIDTH && g_floor.h == MAP_HEIGHT, "GenerateFloorMap is the 45 by 45 floor");
    }

    printf("Spawn rooms, and the elevator's door and its two reaches (what tools/mutate_r5.py found unchecked)\n");
    {
        static const int sizes[3] = { 45, 64, 100 };
        int badRoom = 0, badFace = 0, badDoor = 0, badInside = 0, badButton = 0, lifts = 0;
        for (int si = 0; si < 3; ++si)
            for (int n = 1; n <= 6; ++n) {
                GenerateFloorMapSized(&g_floor, n, 777u + (unsigned)si, sizes[si], sizes[si]);
                float px[4], pz[4], yw[4];
                for (int r = 0; r < 4; ++r) if (!Floor_SpawnPoint(&g_floor, r, &px[r], &pz[r], &yw[r])) ++badRoom;
                const float midX = (float)(g_floor.w - 1) * TILE_SIZE * 0.5f, midZ = (float)(g_floor.h - 1) * TILE_SIZE * 0.5f;
                // room 0 north, 1 east, 2 south, 3 west, each on the middle of its edge
                if (!(pz[0] < midZ && pz[2] > midZ && px[1] > midX && px[3] < midX)) ++badRoom;
                if (fabsf(px[0] - midX) > 1.1f || fabsf(px[2] - midX) > 1.1f || fabsf(pz[1] - midZ) > 1.1f || fabsf(pz[3] - midZ) > 1.1f) ++badRoom;
                // and each looks toward the middle of the floor (the player looks along (sin yaw, cos yaw))
                for (int r = 0; r < 4; ++r) {
                    const float dx = midX - px[r], dz = midZ - pz[r], len = sqrtf(dx * dx + dz * dz);
                    if ((sinf(yw[r]) * dx + cosf(yw[r]) * dz) / len < 0.98f) ++badFace;
                }
                if (Floor_SpawnPoint(&g_floor, 7, &px[0], &pz[0], &yw[0])) ++badRoom;          // there is no room 7
                const Socket *k = Floor_ElevatorSocket(&g_floor);
                if (!k) continue;
                ++lifts;
                int x0, z0, x1, z1, shut = 0, open = 0;
                FgDoor_Tiles(k, &x0, &z0, &x1, &z1);
                Floor_ElevatorDoorSet(&g_floor, false);
                for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) shut += g_floor.grid[z][x].type == TILE_WALL;
                if (Floor_ElevatorDoorIsOpen(&g_floor) || shut != 3 || (z1 - z0 + 1) * (x1 - x0 + 1) != 3) ++badDoor;
                Floor_ElevatorDoorSet(&g_floor, true);
                for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) open += g_floor.grid[z][x].type != TILE_WALL;
                if (!Floor_ElevatorDoorIsOpen(&g_floor) || open != 3) ++badDoor;
                const float cx = ((float)k->x0 + (float)k->x1) * 0.5f * TILE_SIZE, cz = ((float)k->z0 + (float)k->z1) * 0.5f * TILE_SIZE;
                if (!Floor_ElevatorInside(&g_floor, cx, cz, 0.0f) || !Floor_ElevatorInside(&g_floor, cx + 2.5f, cz - 2.5f, 0.0f) || !Floor_ElevatorInside(&g_floor, cx, cz, 1.2f)) ++badInside;
                if (Floor_ElevatorInside(&g_floor, cx + 2.8f, cz, 0.0f) || Floor_ElevatorInside(&g_floor, cx, cz - 4.5f, 0.0f) || Floor_ElevatorInside(&g_floor, cx, cz, 3.0f)) ++badInside;
                float dx, dz;
                Floor_ElevatorDoorPoint(&g_floor, &dx, &dz);
                const float ox = dx - cx, oz = dz - cz, ol = sqrtf(ox * ox + oz * oz), ux = ox / ol, uz = oz / ol;
                if (!Floor_ElevatorNearButton(&g_floor, dx + ux * 3.0f, dz + uz * 3.0f, 0.0f)) ++badButton;               // 3 m in front of the door: in reach
                if (Floor_ElevatorNearButton(&g_floor, dx + ux * 5.0f, dz + uz * 5.0f, 0.0f)) ++badButton;               // 5 m: not
                if (Floor_ElevatorNearButton(&g_floor, dx + ux * 3.0f, dz + uz * 3.0f, 3.0f)) ++badButton;               // 3 m up in the air: not
                if (Floor_ElevatorNearButton(&g_floor, cx, cz, 0.0f)) ++badButton;                                       // from inside the car the outside button is not the one
            }
        Check(badRoom == 0, "on floors of 45, 64 and 100: the four spawn rooms are found by number, on the middles of the north, east, south and west edges, and there is no room 7");
        Check(badFace == 0, "every spawn room looks toward the middle of the floor");
        Check(lifts >= 12, "the sweep includes at least 12 floors with an elevator");
        Check(badDoor == 0, "the elevator's door is three tiles: set shut they are walls, set open they are not, and the door says which");
        Check(badInside == 0, "a point is inside the car only within about 2.6 m of its middle each way and under 1.6 m high");
        Check(badButton == 0, "the button is in reach 3 m in front of the door, not at 5 m, not up in the air, and not from inside the car");
    }

    printf("The migration guard\n");
    {
        const char *found = NULL;
        Check(ScanLine("    if (f->grid[tz][tx].type != TILE_WALL) continue;", &found), "the detector catches a grid read");
        Check(ScanLine("    return Tile_IsSolid(f, x, z);", &found), "the detector catches Tile_IsSolid");
        Check(ScanLine("    const float top = WALL_HEIGHT;", &found), "the detector catches WALL_HEIGHT");
        Check(ScanLine("    if (c->type == TILE_WALL) continue;", &found), "the detector catches TILE_WALL");
        Check(ScanLine("    const MapCell *c = map->grid + 3;", &found), "the detector catches an arrow to the grid");
        Check(ScanLine("    for (int x = 0; x < MAP_WIDTH; ++x) {", &found), "the detector catches MAP_WIDTH");
        Check(ScanLine("    if (x >= STAIR_WALL_X && z <= UP_ALCOVE_Z1) continue;", &found), "the detector catches the old 45 by 45 shell constants");
        Check(ScanLine("    if (!Tile_InBounds(ax, az)) continue;", &found), "the detector catches Tile_InBounds");
        Check(!ScanLine("    return Floor_Solid(f, 0, x, z);   // used to be Tile_IsSolid(f, x, z) and WALL_HEIGHT and MAP_WIDTH", &found), "the detector leaves a comment alone");
        Check(!ScanLine("    const float top = Floor_WallTopY(f, 0, x, z);", &found), "the detector leaves the accessors alone");
        Check(!ScanLine("    const int d = abs(tx - sh.upApproachX) + abs(tz - sh.upApproachZ);", &found), "the detector leaves a shell field alone");
        int total = 0, unreadable = 0;
        for (size_t i = 0; i < sizeof MOVED / sizeof MOVED[0]; ++i) {
            const int n = ScanFile(MOVED[i]);
            if (n < 0) ++unreadable; else total += n;
        }
        Check(unreadable == 0, "every moved file can be read");
        Check(total == 0, "none of the moved files reads the grid, TILE_WALL, Tile_IsSolid, WALL_HEIGHT or the 45 by 45 constants directly");
    }

    if (g_failures) { printf("\nFAILED (%d failure%s)\n", g_failures, g_failures == 1 ? "" : "s"); return 1; }
    printf("\nALL PASSED (0 failures)\n");
    return 0;
}

#endif
