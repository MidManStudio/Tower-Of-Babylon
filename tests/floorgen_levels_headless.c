// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "floorgen_levels_headless.c"
// ============================================================================
// Round R4, the stacked zone: the generator makes one (about one floor in six, never on floor 1 or a boss floor, never on a zone with a
// room in it) and every level of it can be reached; the validation notices when it cannot; a player climbs a connector stair, walks a
// deck, falls through a hole and lands on a deck (even at a speed that would step over it); a stair side and a deck edge stop a body that
// cannot step onto them; rays, sight lines and ground creatures see decks and stairs.
//   cc -O2 -std=c99 -DFLOORGEN_LEVELS_HEADLESS_TEST -Isrc -Iraylib/src tests/floorgen_levels_headless.c src/player/player_controller.c src/dungeon/staircase.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c src/dungeon/dungeon_raycast.c -lm -o floorgen_levels_headless
#ifdef FLOORGEN_LEVELS_HEADLESS_TEST

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "dungeon/dungeon_generator.h"
#include "dungeon/dungeon_raycast.h"
#include "dungeon/floor_access.h"
#include "enemies/enemy_plan.h"
#include "floorgen/fg_hash.h"
#include "floorgen/fg_levels.h"
#include "player/player_controller.h"

void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCylinderEx(Vector3 a, Vector3 b, float r0, float r1, int sides, Color c) { (void)a; (void)b; (void)r0; (void)r1; (void)sides; (void)c; }
bool CheckObstacleCollision(Vector3 pos, float radius) { (void)pos; (void)radius; return false; }

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

#define TOWER 12345678u
#define DT (1.0f / 30.0f)
static FloorMap g_f, g_t;        // the floor under test, and a copy to break

// ---- finding floors ----------------------------------------------------------------------------------------------------------------
// The first floor (from `from`) of this size with exactly `levels` levels and `conns` connectors (0: any number).
static int FindStack(int size, int levels, int conns, int from)
{
    for (int n = from; n < from + 4000; ++n) {
        GenerateFloorMapSized(&g_f, n, TOWER, size, size);
        if (g_f.stack.levels == levels && g_f.stack.margin == 0 && (conns == 0 || g_f.stack.connectorCount == conns)) return n;
    }
    return 0;
}

// The first floor (from `from`) of this size whose stack is a mezzanine.
static int FindMezz(int size, int from)
{
    for (int n = from; n < from + 4000; ++n) {
        GenerateFloorMapSized(&g_f, n, TOWER, size, size);
        if (g_f.stack.levels == 2 && g_f.stack.margin == MEZZ_MARGIN_TILES) return n;
    }
    return 0;
}

static float TileW(int t) { return (float)t * TILE_SIZE; }

// The world point of the middle of a stair's foot tile and the way (yaw) up the stair.
static const float YAW[4] = { 1.5707963f, -1.5707963f, 0.0f, 3.1415927f };
static Vector3 FootOf(const Connector *c, int i)
{
    int x, z;
    FgStack_EndTile(c, false, i, &x, &z);
    return (Vector3){ TileW(x), 0.0f, TileW(z) };
}

static PlayerController Place(Vector3 pos, float yaw)
{
    PlayerController p;
    InitPlayerController(&p, pos.x, pos.z);
    TeleportPlayer(&p, pos, yaw);
    return p;
}
static void Walk(PlayerController *p, const FloorMap *f, Vector2 stick, bool sprint, float secs, float *minY, float *maxY)
{
    const int n = (int)(secs / DT);
    for (int i = 0; i < n; ++i) {
        p->wantSprint = sprint;
        PlayerStep(p, stick, DT, f);
        if (minY && p->position.y < *minY) *minY = p->position.y;
        if (maxY && p->position.y > *maxY) *maxY = p->position.y;
    }
}
static const Vector2 FWD = { 0.0f, -1.0f }, BACK = { 0.0f, 1.0f };

static int InZoneXZ(const FloorMap *f, Vector3 p) { return Floor_InStack(f, Floor_TileOfWorld(p.x), Floor_TileOfWorld(p.z)); }

// ---- the generator ----------------------------------------------------------------------------------------------------------------
static void RecipeChecks(void)
{
    printf("The recipe\n");
    int boss = 0, bossStack = 0, one = 0, oneStack = 0, early = 0, asked = 0, bad = 0, sample = 0;
    int lv[5] = { 0 }, holes[5] = { 0 };
    for (uint32_t tower = 0; tower < 400; ++tower)
        for (int n = 1; n <= 60; ++n) {
            FgRecipe r;
            GenerateRecipeFor(n, tower * 2654435761u, &r);
            ++sample;
            if (r.kind == FLOOR_KIND_BOSS) { ++boss; if (r.stackLevels) ++bossStack; }
            if (n == 1) { ++one; if (r.stackLevels) ++oneStack; }
            if (r.stackLevels) { ++asked; ++lv[r.stackLevels < 5 ? r.stackLevels : 0]; ++holes[r.stackHoles < 5 ? r.stackHoles : 0]; }
            if (r.stackLevels && (r.stackLevels < 2 || r.stackLevels > 4 || r.stackHoles < 1 || r.stackHoles > 4)) ++bad;
            if (r.stackLevels && n < GenerateRecipeData()->stackFirst) ++early;
        }
    Check(boss > 100 && bossStack == 0, "a boss floor never asks for a stacked zone");
    Check(one > 100 && oneStack == 0 && early == 0, "nor does floor 1, nor any floor before stack_first_floor");
    Check(bad == 0 && lv[0] == 0 && holes[0] == 0, "what it asks is 2 to 4 levels and 1 to 4 holes");
    printf("    %d of %d floors ask for one; levels 2/3/4: %d/%d/%d, holes 1/2/3/4: %d/%d/%d/%d\n", asked, sample, lv[2], lv[3], lv[4], holes[1], holes[2], holes[3], holes[4]);
    Check(asked * 100 >= sample * 12 && asked * 100 <= sample * 19, "about one floor in six asks for one (counted over the floors that can)");
    Check(lv[2] > lv[3] * 8 && lv[3] > lv[4] && lv[4] >= 1, "most want two levels, a few three, very few four");
    Check(holes[1] > holes[2] && holes[2] > holes[3] && holes[3] > holes[4], "one hole in a deck is the common case, four the rarest");
}

static void GeneratorChecks(void)
{
    printf("The generator\n");
    // Round R5: a whole-zone stack needs a zone with no stair bay, spawn room or elevator, which a floor of 45 or 64 tiles (3 by 3 zones) does not have;
    // those floors get a mezzanine instead (the R5 follow-up), so every size is counted.
    int sizes[4] = { 45, 64, 100, 128 }, counts[4] = { 300, 200, 400, 200 };
    int mezz = 0, mezzBad = 0, mezzOn[4] = { 0 };
    int total = 0, stacked = 0, lv[LEVELS_MAX + 1] = { 0 }, invalid = 0, askedNot = 0, asked = 0, onOne = 0, onBoss = 0, hashBad = 0;
    int pillarBad = 0, stairBad = 0, holeBad = 0, coverBad = 0, withSocket = 0, noFirst = 0, strayStair = 0, atrium = 0;
    for (int s = 0; s < 4; ++s)
        for (int n = 1; n <= counts[s]; ++n) {
            GenerateFloorMapSized(&g_f, n, TOWER, sizes[s], sizes[s]);
            ++total;
            char why[160] = "";
            if (!ValidateFloorMap(&g_f, why, sizeof why)) { ++invalid; printf("      invalid: floor %d size %d: %s\n", n, sizes[s], why); }
            FgRecipe rec;
            GenerateRecipeFor(n, TOWER, &rec);
            const Stack *st = &g_f.stack;
            if (rec.stackLevels) { ++asked; if (!st->levels) ++askedNot; }
            if (st->levels && (!rec.stackLevels || st->levels > rec.stackLevels)) ++noFirst;     // built when the recipe did not ask, or more than it asked
            if (!st->levels) {
                for (int z = 0; z < g_f.h; ++z) for (int x = 0; x < g_f.w; ++x) if (g_f.grid[z][x].flags & CELL_STAIR) ++strayStair;
                continue;
            }
            ++stacked; ++lv[st->levels];
            if (n == 1) ++onOne;
            if (g_f.floorKind == FLOOR_KIND_BOSS) ++onBoss;
            const int m = st->margin ? st->margin : HOLE_MARGIN_TILES;
            if (st->margin) {                                         // a mezzanine: two levels, 7 by 8 to 9 by 10, inside its zone, on nothing that is built
                ++mezz; ++mezzOn[s];
                const int w = st->x1 - st->x0 + 1, h = st->z1 - st->z0 + 1, lo = w < h ? w : h, hi = w < h ? h : w;
                const Zone *q = &g_f.zones[st->zone];
                if (st->margin != MEZZ_MARGIN_TILES || st->levels != 2 || lo < 7 || hi < 8 || lo > 9 || hi > 10 || st->x0 < q->x0 || st->x1 > q->x1 || st->z0 < q->z0 || st->z1 > q->z1) ++mezzBad;
                for (int k = 0; k < g_f.socketCount; ++k) {
                    const Socket *o = &g_f.sockets[k];
                    if (o->zone == st->zone && o->kind != SOCKET_STAIRS && o->kind != SOCKET_SPAWN && o->kind != SOCKET_ELEVATOR) ++mezzBad;     // only fixed places share its zone
                    if (st->x0 <= o->x1 && o->x0 <= st->x1 && st->z0 <= o->z1 && o->z0 <= st->z1) ++mezzBad;                                      // and none under the rectangle
                }
                for (int z = st->z0; z <= st->z1; ++z) for (int x = st->x0; x <= st->x1; ++x) if (g_f.grid[z][x].flags & CELL_PORTAL) ++mezzBad;
                // its stair stands on no lane, no portal ring and no socket; its hole is open ground; the tiles before its first step are open ground
                for (int i = 0; i < st->connectorCount; ++i) {
                    const Connector *cn = &st->conn[i];
                    if (cn->from != 0) continue;
                    int sx0, sz0, sx1, sz1;
                    FgStack_StairTiles(cn, &sx0, &sz0, &sx1, &sz1);
                    for (int zz = sz0; zz <= sz1; ++zz)
                        for (int xx = sx0; xx <= sx1; ++xx) {
                            for (int k = 0; k < g_f.socketCount; ++k) {
                                const Socket *o = &g_f.sockets[k];
                                if (xx >= o->x0 && xx <= o->x1 && zz >= o->z0 && zz <= o->z1) ++mezzBad;
                                if (FgSocket_HasRing(o->kind)) {
                                    int lx0, lz0, lx1, lz1;
                                    FgDoor_Lane(o, &lx0, &lz0, &lx1, &lz1);
                                    if (xx >= lx0 && xx <= lx1 && zz >= lz0 && zz <= lz1) ++mezzBad;
                                }
                            }
                            for (int k = 0; k < g_f.portalCount; ++k) {
                                const Portal *pt = &g_f.portals[k];
                                if (xx >= pt->x0 - 2 && xx <= pt->x1 + 2 && zz >= pt->z0 - 2 && zz <= pt->z1 + 2) ++mezzBad;
                            }
                        }
                    for (int zz = cn->z0; zz <= cn->z1; ++zz) for (int xx = cn->x0; xx <= cn->x1; ++xx) if (g_f.grid[zz][xx].type == TILE_WALL) ++mezzBad;
                    for (int e = 0; e < STAIR_WIDE_TILES; ++e) { int fx, fz; FgStack_EndTile(cn, false, e, &fx, &fz); if (g_f.grid[fz][fx].type == TILE_WALL) ++mezzBad; }
                }
            } else
            for (int k = 0; k < g_f.socketCount; ++k) if (g_f.sockets[k].kind != 0 && g_f.sockets[k].zone == st->zone) ++withSocket;
            if (g_f.zones[st->zone].fill == ZONE_FILL_ATRIUM) ++atrium;
            // every pillar of the decks stands on a pillar of the ground, and the other way round
            for (int z = st->z0; z <= st->z1; ++z)
                for (int x = st->x0; x <= st->x1; ++x) {
                    const int ground = g_f.grid[z][x].type == TILE_WALL && g_f.grid[z][x].variant == WALL_PILLAR;
                    for (int k = 1; k < st->levels; ++k) {
                        const int cell = FgStack_CellAt(st, k, x, z);
                        if ((cell == DECK_PILLAR) != (ground && FgStack_Pillar(st, x, z))) ++pillarBad;
                        if (cell >= DECK_LOW && (x < st->x0 + 3 || x > st->x1 - 3 || z < st->z0 + 3 || z > st->z1 - 3)) ++coverBad;       // (cover keeps the lane from the border on a mezzanine too)
                    }
                }
            // the stair tiles: exactly the ground stairs', marked, open
            int marked = 0, expect = 0;
            for (int z = 0; z < g_f.h; ++z) for (int x = 0; x < g_f.w; ++x) if (g_f.grid[z][x].flags & CELL_STAIR) ++marked;
            for (int i = 0; i < st->connectorCount; ++i) if (st->conn[i].from == 0) expect += STAIR_WIDE_TILES * STAIR_RUN_TILES;
            if (marked != expect) ++stairBad;
            // holes: in the margin, apart, a first connector for each pair
            int joined = 0;
            for (int i = 0; i < st->connectorCount; ++i) {
                const Connector *c = &st->conn[i];
                joined |= 1 << c->from;
                if (c->x0 < st->x0 + m || c->x1 > st->x1 - m || c->z0 < st->z0 + m || c->z1 > st->z1 - m) ++holeBad;
                for (int j = i + 1; j < st->connectorCount; ++j) {
                    const Connector *d = &st->conn[j];
                    if (c->x0 <= d->x1 + 3 && d->x0 <= c->x1 + 3 && c->z0 <= d->z1 + 3 && d->z0 <= c->z1 + 3) ++holeBad;
                }
            }
            if (joined != (1 << (st->levels - 1)) - 1) ++holeBad;
            // the same floor again is the same floor, and a changed deck tile is a different one
            const uint32_t h0 = FgFloorHash(&g_f);
            GenerateFloorMapSized(&g_t, n, TOWER, sizes[s], sizes[s]);
            if (FgFloorHash(&g_t) != h0) ++hashBad;
            for (int z = st->z0; z <= st->z1; ++z) {
                int done = 0;
                for (int x = st->x0; x <= st->x1 && !done; ++x)
                    if (FgStack_CellAt(&g_t.stack, 1, x, z) == DECK_OPEN) {
                        *FgStack_Cell(&g_t.stack, 1, x, z) = DECK_LOW;
                        if (FgFloorHash(&g_t) == h0) ++hashBad;
                        done = 1;
                    }
                if (done) break;
            }
        }
    printf("    %d floors, %d with a stacked zone (2 levels: %d, 3: %d, 4: %d)\n", total, stacked, lv[2], lv[3], lv[4]);
    Check(invalid == 0, "every floor, stacked or not, of 45, 64, 100 and 128 tiles passes ValidateFloorMap");
    Check(stacked * 100 >= total * 9 && stacked * 100 <= total * 22, "between 9 and 22 floors in 100 have one (the recipe says one in six, from floor 2)");
    printf("    %d mezzanines (45: %d, 64: %d, 100: %d, 128: %d)\n", mezz, mezzOn[0], mezzOn[1], mezzOn[2], mezzOn[3]);
    Check(mezz > 0 && mezzBad == 0, "a mezzanine is two levels of 7 by 8 to 9 by 10 tiles inside its zone, in a zone that holds only fixed places, and over none of them");
    Check(mezzOn[0] > 0 && mezzOn[1] > 0 && mezzOn[2] + mezzOn[3] * 4 < mezzOn[0] + mezzOn[1], "the small floors (45, 64) are where the mezzanines are: on 100 and 128 a zone is nearly always free");
    Check(lv[2] > lv[3] && lv[3] >= 1, "two levels are the common case and three levels do happen");
    printf("    the recipe asked for a stack %d times and %d got none\n", asked, askedNot);
    Check(asked > 0 && askedNot * 100 <= asked * 2, "a floor the recipe asks a stack for gets one, of any size (a mezzanine where no zone is free): at least 98 in 100");
    Check(noFirst == 0 && strayStair == 0, "and a floor it did not ask for has none, no more levels than asked, and no stair tile");
    Check(onOne == 0 && onBoss == 0, "never on floor 1 and never on a boss floor");
    Check(withSocket == 0, "a whole-zone stack is never in a zone that holds a start room, a spawn room, a stair bay, the elevator, the generator, the console, a mission site, a special room or the safe zone");
    Check(atrium == stacked, "the stacked zone is the atrium fill, and it is the only one");
    Check(pillarBad == 0, "every deck pillar stands on a pillar of the ground, and every lattice pillar of the ground has one on every deck");
    Check(coverBad == 0, "cover on a deck keeps 3 tiles from the zone's border");
    Check(stairBad == 0, "the ground stairs' tiles are marked CELL_STAIR, exactly those");
    Check(holeBad == 0, "every hole is inside the stack by its margin (3 tiles, 1 on a mezzanine) and 3 from the next hole, and every pair of levels has a connector");
    Check(hashBad == 0, "the same floor made twice has the same hash, and a changed deck tile changes it");
}

// ---- the mezzanine of the small floors ---------------------------------------------------------------------------------------------
static void MezzChecks(void)
{
    printf("\nThe mezzanine of the small floors (a real player on it)\n");
    static const int sizes[2] = { 45, 64 };
    for (int si = 0; si < 2; ++si) {
        const int size = sizes[si];
        const int n = FindMezz(size, 2);
        char what[200];
        snprintf(what, sizeof what, "(a floor of %d tiles with a mezzanine was found)", size);
        Check(n != 0, what);
        if (!n) continue;
        GenerateFloorMapSized(&g_f, n, TOWER, size, size);
        const FloorMap *f = &g_f;
        const Stack *s = &f->stack;
        const Connector *c = &s->conn[0];
        const Vector3 foot = FootOf(c, 1);
        float minY, maxY;
        for (int sprint = 0; sprint < 2; ++sprint) {
            PlayerController p = Place(foot, YAW[c->dir]);
            minY = 0.0f; maxY = 0.0f;
            Walk(&p, f, FWD, sprint, 12.0f, &minY, &maxY);
            snprintf(what, sizeof what, "%d tiles: %s up the mezzanine's stair reaches level 1 (feet at %.2f) and stands on it inside the rectangle", size, sprint ? "sprinting" : "walking", p.position.y);
            Check(fabsf(p.position.y - LEVEL_HEIGHT) < 0.02f && p.isGrounded && InZoneXZ(f, p.position) && Floor_LevelAt(f, p.position.x, p.position.z, p.position.y) == 1 && minY >= -0.001f, what);
        }
        {   // walking about on it for a minute never leaves the rectangle: the border is solid on level 1 even where the ground round it is open
            PlayerController p = Place(foot, YAW[c->dir]);
            Walk(&p, f, FWD, 0, 12.0f, NULL, NULL);
            float low = 99.0f;
            for (int k = 0; k < 10; ++k) { p.yaw += 0.8f; low = fminf(low, p.position.y); Walk(&p, f, FWD, 1, 6.0f, &low, NULL); }
            const float lo = ((float)s->x0 - 0.5f) * TILE_SIZE, hi = ((float)s->x1 + 0.5f) * TILE_SIZE, lz = ((float)s->z0 - 0.5f) * TILE_SIZE, hz = ((float)s->z1 + 0.5f) * TILE_SIZE;
            snprintf(what, sizeof what, "%d tiles: a minute of walking about on it never leaves the rectangle, and the player stays up (lowest feet %.2f)", size, low);
            Check(InZoneXZ(f, p.position) && p.position.x > lo && p.position.x < hi && p.position.z > lz && p.position.z < hz && low > LEVEL_HEIGHT - 0.3f, what);
        }
        {   // through the drop to the ground, and the ceilings
            const bool alongX = c->dir == DIR_EAST || c->dir == DIR_WEST;
            const int off = c->side ? 0 : STAIR_WIDE_TILES;
            const int dx = alongX ? c->x0 + 2 : c->x0 + off, dz = alongX ? c->z0 + off : c->z0 + 2;
            PlayerController p = Place((Vector3){ TileW(dx), LEVEL_HEIGHT, TileW(dz) }, 0.0f);
            p.isGrounded = false;
            Walk(&p, f, (Vector2){ 0, 0 }, 0, 3.0f, NULL, NULL);
            snprintf(what, sizeof what, "%d tiles: over the drop the player falls to the ground and stops on it", size);
            Check(Floor_Deck(f, 1, dx, dz) == DECK_HOLE && p.isGrounded && fabsf(p.position.y) < 0.01f, what);
            int ox = -1, oz = -1;                                      // an open deck tile
            for (int z = s->z0; z <= s->z1 && ox < 0; ++z) for (int x = s->x0; x <= s->x1; ++x) if (FgStack_CellAt(s, 1, x, z) == DECK_OPEN) { ox = x; oz = z; break; }
            const float under = ox >= 0 ? Floor_CeilY(f, TileW(ox), TileW(oz), 0.0f) : 0.0f;
            const float aboveHole = Floor_CeilY(f, TileW(dx), TileW(dz), 0.0f);
            const float outside = Floor_CeilY(f, TileW(s->x0 - 1), TileW(s->z0 + 2), 0.0f);
            snprintf(what, sizeof what, "%d tiles: the ceiling is 5.6 m under the deck, 12 m over the drop, 6 m outside the rectangle (%.2f, %.2f, %.2f)", size, under, aboveHole, outside);
            Check(ox >= 0 && fabsf(under - (LEVEL_HEIGHT - DECK_THICK)) < 0.01f && fabsf(aboveHole - 2.0f * LEVEL_HEIGHT) < 0.01f && fabsf(outside - WALL_HEIGHT) < 0.01f, what);
        }
        {   // a ground player walks straight under the deck's edge: the ring round the rectangle is open ground below
            int openRing = 0, ring = 0;
            for (int x = s->x0 - 1; x <= s->x1 + 1; ++x) for (int z = s->z0 - 1; z <= s->z1 + 1; ++z)
                if (!Floor_InStack(f, x, z)) { ++ring; if (!Floor_Solid(f, 0, x, z)) ++openRing; }
            snprintf(what, sizeof what, "%d tiles: the ring round the rectangle is partly open ground (%d of %d tiles): the loft hangs in an open room", size, openRing, ring);
            Check(openRing > 0, what);
        }
    }
    {   // the validator: what a mezzanine may not be
        const int n = FindMezz(45, 2);
        GenerateFloorMapSized(&g_f, n, TOWER, 45, 45);
        char why[160];
        Check(ValidateFloorMap(&g_f, why, sizeof why), "(the mezzanine floor under test is valid)");
        g_t = g_f; g_t.stack.levels = 3; Check(!ValidateFloorMap(&g_t, why, sizeof why) && strstr(why, "more than two levels"), "a mezzanine with three levels is rejected, for that reason");
        g_t = g_f; g_t.stack.margin = 2; Check(!ValidateFloorMap(&g_t, why, sizeof why) && strstr(why, "unknown margin"), "an unknown margin is rejected, for that reason");
        g_t = g_f; g_t.stack.x0 = (uint8_t)(g_f.zones[g_f.stack.zone].x0 - 1); Check(!ValidateFloorMap(&g_t, why, sizeof why) && strstr(why, "reaches out of its zone"), "a mezzanine reaching out of its zone is rejected, for that reason");
        g_t = g_f; g_t.stack.x1 = (uint8_t)(g_t.stack.x0 + 3); Check(!ValidateFloorMap(&g_t, why, sizeof why) && strstr(why, "too small"), "one too small is rejected, for that reason");
        g_t = g_f; g_t.stack.conn[0].x0 = (uint8_t)(g_t.stack.x0); Check(!ValidateFloorMap(&g_t, why, sizeof why), "a hole outside its margin is rejected");
    }
}

// ---- the validation ---------------------------------------------------------------------------------------------------------------
static int Breaks(void)    // a broken copy of the floor under test in g_t: is it noticed?
{
    char why[160];
    return !ValidateFloorMap(&g_t, why, sizeof why);
}

static void ValidationChecks(void)
{
    printf("\nThe validation notices\n");
    int n = FindStack(100, 3, 0, 2);
    if (!n) n = FindStack(128, 3, 0, 2);
    Check(n != 0, "(a floor with three levels was found to break)");
    if (!n) return;
    GenerateFloorMapSized(&g_f, n, TOWER, g_f.w, g_f.h);
    char why[160];
    Check(ValidateFloorMap(&g_f, why, sizeof why), "it passes as it is");
    const Stack *s = &g_f.stack;

    g_t = g_f; g_t.stack.levels = 0;
    Check(Breaks(), "an atrium with no levels");
    g_t = g_f; g_t.stack.levels = 5;
    Check(Breaks(), "five levels");
    g_t = g_f; g_t.stack.connectorCount = (uint8_t)(s->levels - 2);
    Check(Breaks(), "too few connectors for the levels");
    g_t = g_f;
    { const Connector *c = &s->conn[0]; g_t.grid[c->z0][c->x0].flags |= 0; int x0, z0, x1, z1; FgStack_StairTiles(c, &x0, &z0, &x1, &z1); g_t.grid[z0][x0].flags &= (uint8_t)~CELL_STAIR; }
    Check(Breaks(), "a ground stair tile that is not marked");
    g_t = g_f; g_t.stack.conn[0].x0 = (uint8_t)(g_t.stack.x0 + 1);
    Check(Breaks(), "a hole too near the zone's border");
    g_t = g_f; g_t.stack.conn[1] = g_t.stack.conn[0]; g_t.stack.conn[1].from = 1;
    Check(Breaks(), "two holes on top of each other (a stair on a hole)");
    g_t = g_f; *FgStack_Cell(&g_t.stack, 1, s->conn[0].x0, s->conn[0].z0) = DECK_OPEN;
    Check(Breaks(), "a hole that is not open");
    {   // a deck tile cut off: pillars all round an open one, away from everything
        g_t = g_f; int done = 0;
        for (int z = s->z0 + 3; z <= s->z1 - 3 && !done; ++z)
            for (int x = s->x0 + 3; x <= s->x1 - 3 && !done; ++x) {
                int clear = 1;
                for (int dz = -2; dz <= 2; ++dz) for (int dx = -2; dx <= 2; ++dx) if (FgStack_CellAt(s, 1, x + dx, z + dz) != DECK_OPEN) clear = 0;
                if (!clear) continue;
                *FgStack_Cell(&g_t.stack, 1, x + 1, z) = DECK_PILLAR; *FgStack_Cell(&g_t.stack, 1, x - 1, z) = DECK_PILLAR;
                *FgStack_Cell(&g_t.stack, 1, x, z + 1) = DECK_PILLAR; *FgStack_Cell(&g_t.stack, 1, x, z - 1) = DECK_PILLAR;
                done = 1;
            }
        Check(done, "(an open deck tile with room round it was found)");
        Check(done && Breaks(), "a deck tile walled in on its level, with no way to it");
    }
    {   // a hole nobody owns
        g_t = g_f; int done = 0;
        for (int z = s->z0 + 3; z <= s->z1 - 3 && !done; ++z)
            for (int x = s->x0 + 3; x <= s->x1 - 3 && !done; ++x)
                if (FgStack_CellAt(s, 1, x, z) == DECK_OPEN) { *FgStack_Cell(&g_t.stack, 1, x, z) = DECK_HOLE; done = 1; }
        Check(done && Breaks(), "a hole with no stair in it (no way back up)");
    }
    g_t = g_f; g_t.zones[s->zone].fill = ZONE_FILL_HALL;
    Check(Breaks(), "a stack whose zone is not an atrium");
    g_t = g_f; g_t.floorKind = FLOOR_KIND_BOSS;
    Check(Breaks(), "a boss floor with levels");
    {   // the stair from level 1 to 2 standing on a hole of level 1
        const Connector *up = NULL;
        for (int i = 0; i < s->connectorCount; ++i) if (s->conn[i].from == 1) up = &s->conn[i];
        g_t = g_f;
        if (up) *FgStack_Cell(&g_t.stack, 1, up->x0 + 2, up->z0 + 2) = DECK_HOLE;
        Check(up && Breaks(), "a stair that stands on a hole");
    }
}

// ---- walking, climbing, falling ----------------------------------------------------------------------------------------------------
static void PlayerChecks(void)
{
    printf("\nWalking a stacked floor\n");
    const int n = FindStack(100, 2, 1, 2);
    Check(n != 0, "(a floor with two levels and one connector was found)");
    if (!n) return;
    GenerateFloorMapSized(&g_f, n, TOWER, 100, 100);
    const FloorMap *f = &g_f;
    const Stack *s = &f->stack;
    const Connector *c = &s->conn[0];
    const Vector3 foot = FootOf(c, 1);

    float minY, maxY;
    {   // up the stair at a walk, at a sprint
        for (int sprint = 0; sprint < 2; ++sprint) {
            PlayerController p = Place(foot, YAW[c->dir]);
            minY = 0.0f; maxY = 0.0f;
            Walk(&p, f, FWD, sprint, 12.0f, &minY, &maxY);
            char what[160];
            snprintf(what, sizeof what, "%s up the stair from level 0 reaches level 1 (feet at %.2f), stands on it, and is still in the zone", sprint ? "sprinting" : "walking", p.position.y);
            Check(fabsf(p.position.y - LEVEL_HEIGHT) < 0.02f && p.isGrounded && InZoneXZ(f, p.position) && Floor_LevelAt(f, p.position.x, p.position.z, p.position.y) == 1, what);
            Check(minY >= -0.001f, "and never dipped below the floor on the way");
        }
    }
    {   // double speed (the cheat): a tread is 0.5 m and the body moves 0.5 m a tick
        PlayerController p = Place(foot, YAW[c->dir]);
        for (int i = 0; i < 300; ++i) { p.wantSprint = true; PlayerStep(&p, FWD, DT * 2.0f, f); }
        Check(fabsf(p.position.y - LEVEL_HEIGHT) < 0.02f, "even at twice the sprinting speed the stair is climbed (the step under the body decides, not the one ahead)");
    }
    PlayerController deck = Place((Vector3){ 0, 0, 0 }, 0.0f);
    {   // on the deck: walk about, cannot leave the zone, cannot step into a hole by accident
        PlayerController p = Place(foot, YAW[c->dir]);
        Walk(&p, f, FWD, 0, 12.0f, NULL, NULL);
        deck = p;
        float minDeck = 99.0f;
        const float lo = ((float)s->x0 - 0.5f) * TILE_SIZE, hi = ((float)s->x1 + 0.5f) * TILE_SIZE;
        const float lz = ((float)s->z0 - 0.5f) * TILE_SIZE, hz = ((float)s->z1 + 0.5f) * TILE_SIZE;
        int outside = 0;
        for (int k = 0; k < 8; ++k) {                       // a minute of walking about, half a second at a time; a hole may take the player down, and then it is the ground
            p.yaw += 0.8f;
            for (int sl = 0; sl < 12; ++sl) {
                minDeck = fminf(minDeck, p.position.y);
                Walk(&p, f, FWD, 1, 0.5f, &minDeck, NULL);
                if (p.position.y < LEVEL_HEIGHT - 0.1f) break;
                if (!(InZoneXZ(f, p.position) && p.position.x > lo && p.position.x < hi && p.position.z > lz && p.position.z < hz)) ++outside;
            }
            if (p.position.y < LEVEL_HEIGHT - 0.1f) break;
        }
        Check(outside == 0, "walking about on the deck for a minute never leaves the zone while it is on the deck (the border is solid on level 1; a hole may take it down)");
    }
    {   // fall through the hole's open drop (the two tiles beside the stair)
        const int off = c->side ? 0 : STAIR_WIDE_TILES;           // the drop is on the other side of the stair
        const bool alongX = c->dir == DIR_EAST || c->dir == DIR_WEST;
        const int dx = alongX ? c->x0 + 2 : c->x0 + off, dz = alongX ? c->z0 + off : c->z0 + 2;
        PlayerController p = Place((Vector3){ TileW(dx), LEVEL_HEIGHT, TileW(dz) }, 0.0f);
        Check(Floor_Deck(f, 1, dx, dz) == DECK_HOLE, "(the drop tile is a hole in the deck)");
        minY = 99.0f;
        Walk(&p, f, (Vector2){ 0, 0 }, 0, 0.1f, &minY, NULL);
        p.position.y = LEVEL_HEIGHT; p.isGrounded = false;
        minY = 99.0f;
        Walk(&p, f, (Vector2){ 0, 0 }, 0, 3.0f, &minY, NULL);
        Check(p.isGrounded && fabsf(p.position.y) < 0.01f && minY >= -0.001f && p.alive, "over the drop the player falls to the floor and stops on it, unhurt");
        PlayerController q = Place((Vector3){ TileW(dx), 5.0f, TileW(dz) }, 0.0f);
        Walk(&q, f, (Vector2){ 0, 0 }, 0, 2.0f, NULL, NULL);
        Check(fabsf(q.position.y) < 0.01f, "from half way down it falls the rest");
    }
    {   // how far the feet fell (PlayerController.landedDrop, which the game turns into lost health)
        const bool alongX = c->dir == DIR_EAST || c->dir == DIR_WEST;
        const int off = c->side ? 0 : STAIR_WIDE_TILES;
        const float dx = TileW(alongX ? c->x0 + 2 : c->x0 + off), dz = TileW(alongX ? c->z0 + off : c->z0 + 2);
        PlayerController p = Place((Vector3){ dx, LEVEL_HEIGHT, dz }, 0.0f);
        p.isGrounded = false;
        float seen = 0.0f; int landings = 0;
        for (int i = 0; i < 120; ++i) { PlayerStep(&p, (Vector2){ 0, 0 }, DT, f); if (p.landedDrop > 0.0f) { ++landings; if (p.landedDrop > seen) seen = p.landedDrop; } }
        Check(landings == 1 && fabsf(seen - LEVEL_HEIGHT) < 0.05f, "falling through the drop reports one landing, 6 m down");
        Check(fabsf(PlayerFallDamage(seen) - 28.0f) < 0.5f, "which is 28 health");
        PlayerController j = Place(foot, 0.0f);
        float jumpDrop = 0.0f;
        for (int i = 0; i < 90; ++i) { if (i == 5) PlayerTryJump(&j); PlayerStep(&j, (Vector2){ 0, 0 }, DT, f); if (j.landedDrop > jumpDrop) jumpDrop = j.landedDrop; }
        Check(jumpDrop > 0.5f && jumpDrop < PLAYER_FALL_SAFE_DROP - 0.5f && PlayerFallDamage(jumpDrop) == 0.0f, "a jump lands from about a metre (it peaks at 1.2) and costs nothing: the safe drop is twice that");
        PlayerController t = Place((Vector3){ foot.x, LEVEL_HEIGHT, foot.z }, 0.0f);
        PlayerStep(&t, (Vector2){ 0, 0 }, DT, f);
        float tele = t.landedDrop;
        Check(tele == 0.0f && t.position.y > -0.01f, "being put somewhere (a teleport) is not a fall");
        PlayerController d = Place((Vector3){ dx, 2.4f, dz }, 0.0f);
        d.isGrounded = false;
        float two = 0.0f;
        for (int i = 0; i < 120; ++i) { PlayerStep(&d, (Vector2){ 0, 0 }, DT, f); if (d.landedDrop > two) two = d.landedDrop; }
        Check(fabsf(two - 2.4f) < 0.05f && PlayerFallDamage(two) == 0.0f, "a 2.4 m drop is reported as 2.4 m and costs nothing");
    }
    {   // landing: a slab is thin, and a fast fall must not pass through it
        int ox = 0, oz = 0, found = 0;
        for (int z = s->z0 + 3; z <= s->z1 - 3 && !found; ++z)
            for (int x = s->x0 + 3; x <= s->x1 - 3 && !found; ++x) {
                int open = 1;
                for (int dz = -1; dz <= 1; ++dz) for (int dx = -1; dx <= 1; ++dx) if (FgStack_CellAt(s, 1, x + dx, z + dz) != DECK_OPEN) open = 0;
                if (open) { ox = x; oz = z; found = 1; }
            }
        Check(found, "(an open stretch of deck was found)");
        for (int v = 0; v < 4; ++v) {
            static const float SPEEDS[4] = { 2.0f, 12.0f, 40.0f, 90.0f };
            PlayerController p = Place((Vector3){ TileW(ox), LEVEL_HEIGHT + 1.0f, TileW(oz) }, 0.0f);
            p.isGrounded = false; p.velocityY = -SPEEDS[v];
            minY = 99.0f;
            Walk(&p, f, (Vector2){ 0, 0 }, 0, 1.0f, &minY, NULL);
            char what[120];
            snprintf(what, sizeof what, "falling onto the deck at %.0f m/s lands on it (6.00), not through it", SPEEDS[v]);
            Check(fabsf(p.position.y - LEVEL_HEIGHT) < 0.01f && minY > LEVEL_HEIGHT - 0.05f, what);
        }
    }
    {   // the stair's geometry, step by step: 24 steps of 0.25 m, and the 24th is the deck
        int ok = 1;
        float sx0, sx1, sz0, sz1;
        Floor_StairRect(c, &sx0, &sx1, &sz0, &sz1);
        const float sign = (c->dir == DIR_EAST || c->dir == DIR_SOUTH) ? 1.0f : -1.0f;
        for (int i = 0; i < STAIR_STEPS; ++i) {
            const float u = ((float)i + 0.5f) * 0.5f;
            const int alongX = c->dir == DIR_EAST || c->dir == DIR_WEST;
            const float px = alongX ? (sign > 0 ? sx0 + u : sx1 - u) : (sx0 + sx1) * 0.5f, pz = alongX ? (sz0 + sz1) * 0.5f : (sign > 0 ? sz0 + u : sz1 - u);
            const float want = (float)(i + 1) * 0.25f;
            if (fabsf(Floor_DeckGround(f, px, pz, 100.0f) - want) > 1e-4f || fabsf(Floor_DeckGround(f, px, pz, want - 0.2f) - want) > 1e-4f) ok = 0;
            if (Floor_DeckGround(f, px, pz, want - 0.32f) != 0.0f) ok = 0;      // a body just too far below this step to climb onto it stands on the floor
        }
        Check(ok, "every step is 0.25 m above the last, the first is 0.25 m and the last is 6.0 m: the deck");
    }
    {   // under the deck, on level 0: not stopped by the slab, and the ground is the floor
        PlayerController p = Place(foot, YAW[c->dir] + 3.1415927f);
        const float x0 = p.position.x, z0 = p.position.z;
        Walk(&p, f, FWD, 0, 2.0f, NULL, NULL);
        Check(hypotf(p.position.x - x0, p.position.z - z0) > 3.0f && p.position.y == 0.0f, "on level 0 under the deck the player walks as ever");
    }
    {   // the side of a stair, at a height it cannot step onto: from the drop strip into the stair's flank at step 18 (4.5 m)
        const bool alongX = c->dir == DIR_EAST || c->dir == DIR_WEST;
        const float dirSign = (c->dir == DIR_EAST || c->dir == DIR_SOUTH) ? 1.0f : -1.0f;
        float sx0, sx1, sz0, sz1;
        Floor_StairRect(c, &sx0, &sx1, &sz0, &sz1);
        const float along = 9.0f;                                                  // metres up the stair
        float px, pz, yaw;
        if (alongX) {
            px = dirSign > 0 ? sx0 + along : sx1 - along;
            pz = c->side ? sz0 - 1.0f : sz1 + 1.0f;                                // in the drop strip beside the stair
            yaw = c->side ? 0.0f : 3.1415927f;                                     // facing the stair's flank
        } else {
            pz = dirSign > 0 ? sz0 + along : sz1 - along;
            px = c->side ? sx0 - 1.0f : sx1 + 1.0f;
            yaw = c->side ? 1.5707963f : -1.5707963f;
        }
        PlayerController p = Place((Vector3){ px, 0.0f, pz }, yaw);
        int everInside = 0, everUp = 0;
        for (int i = 0; i < 120; ++i) {                      // four seconds into the flank, a tick at a time
            p.wantSprint = false;
            PlayerStep(&p, FWD, DT, f);
            if (p.position.x > sx0 + 0.01f && p.position.x < sx1 - 0.01f && p.position.z > sz0 + 0.01f && p.position.z < sz1 - 0.01f) everInside = 1;
            if (p.position.y > 0.01f) everUp = 1;
        }
        Check(!everInside && !everUp, "walking into the flank of the stair half way up is stopped: the player never gets into it, and does not rise");
    }
    {   // the deck's edge, from the stair at a height it cannot step onto
        float sx0, sx1, sz0, sz1;
        Floor_StairRect(c, &sx0, &sx1, &sz0, &sz1);
        const bool alongX = c->dir == DIR_EAST || c->dir == DIR_WEST;
        const float dirSign = (c->dir == DIR_EAST || c->dir == DIR_SOUTH) ? 1.0f : -1.0f;
        const float u = 10.2f;                                                     // step 20: 5.25 m
        float px = alongX ? (dirSign > 0 ? sx0 + u : sx1 - u) : (sx0 + sx1) * 0.5f;
        float pz = alongX ? (sz0 + sz1) * 0.5f : (dirSign > 0 ? sz0 + u : sz1 - u);
        // toward the deck beside the stair: the side that is not the drop
        float dx = 0.0f, dz = 0.0f, yaw;
        if (alongX) { dz = c->side ? 1.0f : -1.0f; yaw = dz > 0 ? 0.0f : 3.1415927f; } else { dx = c->side ? 1.0f : -1.0f; yaw = dx > 0 ? 1.5707963f : -1.5707963f; }
        (void)dx; (void)dz;
        PlayerController p = Place((Vector3){ px, 5.25f, pz }, yaw);
        p.isGrounded = true; p.groundY = 5.25f;
        Walk(&p, f, FWD, 0, 2.0f, NULL, NULL);
        const int onDeck = fabsf(p.position.y - LEVEL_HEIGHT) < 0.05f;
        const int stillIn = p.position.x > sx0 - 0.3f && p.position.x < sx1 + 0.3f && p.position.z > sz0 - 0.3f && p.position.z < sz1 + 0.3f;
        Check(!onDeck && stillIn, "from the stair at 5.25 m the deck beside it is a wall: its slab is above the step-up, and the player stays on the stair");
    }
    (void)deck;
}

// ---- rays, sight, ground creatures ---------------------------------------------------------------------------------------------------
static void WorldChecks(void)
{
    printf("\nRays, sight lines and creatures\n");
    // a floor with two levels and one connector that also has an open deck tile away from the hole, in a row whose west border is wall (not a portal)
    int n = 0, ox = 0, oz = 0, found = 0;
    for (int from = 2; from < 3000 && !found; from = n + 1) {
        n = FindStack(100, 2, 1, from);
        if (!n) break;
        GenerateFloorMapSized(&g_f, n, TOWER, 100, 100);
        const FloorMap *f = &g_f;
        const Stack *s = &f->stack;
        for (int z = s->z0 + 3; z <= s->z1 - 3 && !found; ++z) {
            int clearWest = Floor_Solid(f, 0, s->x0 - 1, z);                       // from the zone's west wall to here, nothing on the deck in the way of the ray
            for (int x = s->x0; x <= s->x1 && clearWest; ++x) if (FgStack_CellAt(s, 1, x, z) != DECK_OPEN) { clearWest = x <= s->x0 + 2; }
            for (int x = s->x0 + 3; x <= s->x1 - 3 && !found; ++x) {
                for (int xx = s->x0; xx <= x; ++xx) if (FgStack_CellAt(s, 1, xx, z) != DECK_OPEN) { clearWest = 0; break; }
                if (clearWest && Floor_Solid(f, 0, s->x0 - 1, z) && FgStack_CellAt(s, 1, x, z) == DECK_OPEN && FgStack_CellAt(s, 1, x + 1, z) == DECK_OPEN && FgStack_CellAt(s, 1, x - 1, z) == DECK_OPEN && FgStack_CellAt(s, 1, x, z + 1) == DECK_OPEN && FgStack_CellAt(s, 1, x, z - 1) == DECK_OPEN) { ox = x; oz = z; found = 1; }
            }
        }
    }
    if (!n) { Check(0, "(a floor was found)"); return; }
    GenerateFloorMapSized(&g_f, n, TOWER, 100, 100);
    const FloorMap *f = &g_f;
    const Stack *s = &f->stack;
    const Connector *c = &s->conn[0];
    Check(found, "(an open deck tile was found)");
    const int dropX = c->dir == DIR_EAST || c->dir == DIR_WEST ? c->x0 + 2 : c->x0 + (c->side ? 0 : STAIR_WIDE_TILES);
    const int dropZ = c->dir == DIR_EAST || c->dir == DIR_WEST ? c->z0 + (c->side ? 0 : STAIR_WIDE_TILES) : c->z0 + 2;
    DungeonHit h;

    printf("  rays\n");
    Check(Dungeon_Raycast(f, (Vector3){ TileW(ox), 6.63f, TileW(oz) }, (Vector3){ 0, -1, 0 }, 20.0f, &h) && h.hit && fabsf(h.t - 0.63f) < 0.01f, "from a deck straight down: the deck, 0.63 m below the eye");
    Check(Dungeon_Raycast(f, (Vector3){ TileW(dropX), 6.63f, TileW(dropZ) }, (Vector3){ 0, -1, 0 }, 20.0f, &h) && h.hit && fabsf(h.t - 6.63f) < 0.01f, "straight down through the open drop: the floor of level 0, 6.63 m down");
    Check(Dungeon_Raycast(f, (Vector3){ TileW(ox), 0.63f, TileW(oz) }, (Vector3){ 0, 1, 0 }, 20.0f, &h) && h.hit && fabsf(h.t - (LEVEL_HEIGHT - DECK_THICK - 0.63f)) < 0.01f, "from level 0 straight up under the deck: its underside, 0.4 m below the walking surface");
    Check(Dungeon_Raycast(f, (Vector3){ TileW(dropX), 0.63f, TileW(dropZ) }, (Vector3){ 0, 1, 0 }, 40.0f, &h) && h.hit && fabsf(h.t - (2.0f * LEVEL_HEIGHT - 0.63f)) < 0.01f, "from level 0 up through the open drop: the zone's roof at 12 m");
    Check(Dungeon_Raycast(f, (Vector3){ TileW(ox), 6.63f, TileW(oz) }, (Vector3){ 0, 1, 0 }, 40.0f, &h) && h.hit && fabsf(h.t - (LEVEL_HEIGHT - 0.63f)) < 0.01f, "from a deck straight up: the roof, 5.37 m above the eye");
    {   // along the deck, to the border wall: it stops the ray at the wall's face
        Vector3 o = { TileW(ox), 6.63f, TileW(oz) };
        const int ok = Dungeon_Raycast(f, o, (Vector3){ -1, 0, 0 }, 200.0f, &h) && h.hit && h.point.x > ((float)s->x0 - 1.5f) * TILE_SIZE - 0.01f && h.point.x < ((float)s->x0 - 0.5f) * TILE_SIZE + 0.01f;
        Check(ok, "along the deck to the zone's border: the border wall above 6 m stops it at the zone's edge");
    }
    {   // the portal's lintel: a ray from the deck into a border tile that is open on level 0 is stopped above 6 m
        int bx = -1, bz = -1, dx = 0, dz = 0;
        for (int z = s->z0 - 1; z <= s->z1 + 1 && bx < 0; ++z)
            for (int x = s->x0 - 1; x <= s->x1 + 1 && bx < 0; ++x) {
                if (Floor_InStack(f, x, z) || Floor_Solid(f, 0, x, z)) continue;
                if (Floor_InStack(f, x + 1, z) && FgStack_CellAt(s, 1, x + 1, z) == DECK_OPEN) { bx = x; bz = z; dx = 1; }
                else if (Floor_InStack(f, x - 1, z) && FgStack_CellAt(s, 1, x - 1, z) == DECK_OPEN) { bx = x; bz = z; dx = -1; }
                else if (Floor_InStack(f, x, z + 1) && FgStack_CellAt(s, 1, x, z + 1) == DECK_OPEN) { bx = x; bz = z; dz = 1; }
                else if (Floor_InStack(f, x, z - 1) && FgStack_CellAt(s, 1, x, z - 1) == DECK_OPEN) { bx = x; bz = z; dz = -1; }
            }
        Check(bx >= 0, "(an opening in the zone's border was found)");
        if (bx >= 0) {
            const int ix = bx + dx, iz = bz + dz;
            Vector3 o = { TileW(ix), 6.63f, TileW(iz) };
            const int up = Dungeon_Raycast(f, o, (Vector3){ (float)-dx, 0, (float)-dz }, 8.0f, &h) && h.hit && h.t < 2.5f;
            Vector3 g = { TileW(ix), 0.63f, TileW(iz) };
            const int low = !Dungeon_Raycast(f, g, (Vector3){ (float)-dx, 0, (float)-dz }, 2.0f, &h) || !h.hit;
            Check(up && low, "a ray from the deck toward an opening in the border hits the wall above it, and the same ray on level 0 goes through the opening");
        }
    }
    {   // a stair is solid
        float sx0, sx1, sz0, sz1;
        Floor_StairRect(c, &sx0, &sx1, &sz0, &sz1);
        Vector3 o = { (sx0 + sx1) * 0.5f, 5.0f, (sz0 + sz1) * 0.5f };         // above the stair's middle: its steps there are 3.0 and 3.25 m high
        const int ok = Dungeon_Raycast(f, o, (Vector3){ 0, -1, 0 }, 10.0f, &h) && h.hit && h.t > 1.6f && h.t < 2.1f;
        Check(ok, "a ray down onto the middle of the stair stops on a step (about 3 m up), not on the floor");
    }

    printf("  sight and walking creatures\n");
    {
        Vector3 under = { TileW(ox), 0.0f, TileW(oz) }, above = { TileW(ox) + 0.3f, LEVEL_HEIGHT, TileW(oz) + 0.3f };
        Check(!EnemyWalk_LineOfSight(f, under, above), "a creature under the deck does not see a player standing above it");
        Vector3 holeLow = { TileW(dropX), 0.0f, TileW(dropZ) }, holeHigh = { TileW(dropX) + 0.3f, LEVEL_HEIGHT, TileW(dropZ) + 0.3f };
        Check(EnemyWalk_LineOfSight(f, holeLow, holeHigh), "but one under the open drop sees up through it");
        // ground creatures: not onto the stair
        int x0, z0, x1, z1;
        FgStack_StairTiles(c, &x0, &z0, &x1, &z1);
        Check(EnemyWalk_Blocked(f, TileW((x0 + x1) / 2), TileW((z0 + z1) / 2), 0.5f), "a walking creature may not stand on a connector stair");
        const Vector3 foot = FootOf(c, 1);
        Check(!EnemyWalk_Blocked(f, foot.x, foot.z, 0.5f), "nor is the foot of it, where the stair starts, closed to them");
    }
}

int main(void)
{
    RecipeChecks();
    GeneratorChecks();
    ValidationChecks();
    PlayerChecks();
    WorldChecks();
    MezzChecks();
    printf("\n%s (%d failures)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures);
    return g_failures ? 1 : 0;
}

#endif
