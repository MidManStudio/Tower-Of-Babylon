// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/testing.md, section "tests/gvex_test.c"
// ============================================================================
// Headless test of the server's world of creatures (src/gvex/gvex_world.c, Flecs): the spawns (the same places and looks the single-player game gives
// its cylinder enemies), what a Ghoul senses (sight with a clear line, noise through walls, a few seconds of staying after what it sensed), how it
// walks (at its grade's speed, never into a wall), that two worlds in one process do not touch each other, that the same inputs give the same world,
// and that a creature can be hurt and killed. It needs the Flecs object, so it is built by tests/gvex_check.sh (which exits 77, SKIP, where the
// build is not possible); its name ends in _test, not _headless, so that run_tests.sh does not build it with a plain line:
//   cc -O1 -std=c99 -DGVEX_HEADLESS_TEST -DTOWER_GVEX=1 -Isrc -Iraylib/src -Ithird_party/flecs tests/gvex_test.c src/gvex/gvex_world.c src/enemies/monsters_config.c third_party/flecs/tob_flecs.c src/dungeon/staircase.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -lpthread -o gvex_test
#ifdef GVEX_HEADLESS_TEST
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "dungeon/dungeon_generator.h"
#include "dungeon/floor_access.h"
#include "enemies/enemy_manager.h"
#include "enemies/enemy_plan.h"
#include "enemies/enemy_types.h"
#include "gvex/gvex_world.h"
#include "enemies/monsters_config.h"

// The staircase's drawing calls are never made here: stand-ins, as in the other headless tests.
void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCylinderEx(Vector3 a, Vector3 b, float r0, float r1, int sides, Color c) { (void)a; (void)b; (void)r0; (void)r1; (void)sides; (void)c; }

static int g_failures = 0, g_checks = 0;
static void Check(int ok, const char *what) { ++g_checks; printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }

#define DT (1.0f / 30.0f)
static FloorMap g_map, g_mapB;

// Records compared field by field: a struct's padding bytes are not part of its value (and are not the same on every machine).
static int SameRecords(const GvexRecord *a, const GvexRecord *b, int n)
{
    for (int i = 0; i < n; ++i)
        if (a[i].id != b[i].id || a[i].kind != b[i].kind || a[i].variant != b[i].variant || a[i].state != b[i].state ||
            a[i].x != b[i].x || a[i].y != b[i].y || a[i].z != b[i].z || a[i].yaw != b[i].yaw || a[i].health != b[i].health || a[i].maxHealth != b[i].maxHealth) return 0;
    return 1;
}

static const GvexRecord *ById(const GvexRecord *r, int n, int id) { for (int i = 0; i < n; ++i) if (r[i].id == id) return &r[i]; return NULL; }
static float Dist(const GvexRecord *r, float x, float z) { return hypotf(r->x - x, r->z - z); }
static GvexTarget Target(float x, float z, float noise) { return (GvexTarget){ true, x, 0.0f, z, noise, false }; }

// A floor tile centre at 3 to 11 metres from (x, z), with (clear == true) or without a clear line from it, that nothing blocks a 0.8 m body to stand on.
static bool FindSpotAt(float x, float z, bool clear, float dMin, float dMax, float *ox, float *oz)
{
    for (int tz = 1; tz < g_map.h - 1; ++tz)
        for (int tx = 1; tx < g_map.w - 1; ++tx) {
            const float px = (float)tx * TILE_SIZE, pz = (float)tz * TILE_SIZE;
            const float d = hypotf(px - x, pz - z);
            if (d < dMin || d > dMax) continue;
            if (EnemyWalk_Blocked(&g_map, px, pz, 0.5f)) continue;
            if (EnemyWalk_LineOfSight(&g_map, (Vector3){ x, 0, z }, (Vector3){ px, 0, pz }) != clear) continue;
            *ox = px; *oz = pz;
            return true;
        }
    return false;
}

static bool FindSpot(float x, float z, bool clear, float *ox, float *oz) { return FindSpotAt(x, z, clear, 5.0f, 11.0f, ox, oz); }

// A creature with 3 m of clear floor and clear sight to one side, and which side: (dx, dz) points from the creature to where a player can stand.
static int FindClearSide(int tier, int *outId, float *dx, float *dz)
{
    GvexRecord rec[GVEX_MAX_CREATURES];
    static const float dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    for (int cand = 0; cand < 24; ++cand) {
        GvexWorld *w = GvexWorld_Create(&g_map, tier);
        const int n = GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        const GvexRecord *c = ById(rec, n, cand);
        int found = 0;
        if (c) for (int k = 0; k < 4 && !found; ++k) {
            int clear = 1;
            for (float d = 0.8f; d <= 3.0f; d += 0.2f) {
                const float px = c->x + dirs[k][0] * d, pz = c->z + dirs[k][1] * d;
                if (EnemyWalk_Blocked(&g_map, px, pz, 0.7f) || !EnemyWalk_LineOfSight(&g_map, (Vector3){ c->x, 0, c->z }, (Vector3){ px, 0, pz })) { clear = 0; break; }
            }
            if (clear) { *outId = cand; *dx = dirs[k][0]; *dz = dirs[k][1]; found = 1; }
        }
        GvexWorld_Destroy(w);
        if (found) return 1;
    }
    return 0;
}

// Every ghoul put out but one new one at (x, z); returns its id.
static int OnlyGhoulAt(GvexWorld *w, float x, float z)
{
    GvexRecord rec[GVEX_MAX_CREATURES];
    const int n = GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
    for (int i = 0; i < n; ++i) GvexWorld_Damage(w, rec[i].id, 1000000.0f);
    GvexWorld_SpawnAt(w, x, z, 1, 0x01000007u);
    return GvexWorld_Records(w, rec, 1) == 1 ? rec[0].id : -1;
}

int main(void)
{
    GenerateFloorMap(&g_map, 3, 424242u);
    GenerateFloorMap(&g_mapB, 3, 777u);
    const int tier = 3;
    GvexRecord rec[GVEX_MAX_CREATURES];

    printf("the spawns\n");
    {
        GvexWorld *w = GvexWorld_Create(&g_map, tier);
        Check(w != NULL, "a world is made from a floor");
        EnemySpawn plan[GVEX_MAX_CREATURES];
        const int want = EnemyPlan_Spawns(&g_map, tier, plan, GVEX_MAX_CREATURES);
        const int n = GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        Check(n == want && n == GvexWorld_Count(w) && n == 6 + 2 * tier, "as many creatures as the single-player game would spawn on that floor (6 + 2 * tier)");
        int same = 1, idle = 1, ids = 1;
        for (int i = 0; i < n; ++i) {
            same &= fabsf(rec[i].x - plan[i].x) < 1e-4f && fabsf(rec[i].z - plan[i].z) < 1e-4f;
            idle &= rec[i].state == GVEX_STATE_IDLE;
            ids &= rec[i].id == i && rec[i].kind == GVEX_KIND_GHOUL && rec[i].variant < GVEX_GRADES && rec[i].health > 0.0f && rec[i].health == rec[i].maxHealth;
        }
        Check(same, "at the same places, in the same order");
        Check(idle && ids, "idle at first, numbered from 0, all Ghouls of a known grade with full health");
        Check(rec[0].maxHealth == 40.0f + 20.0f * (float)tier, "their health is the cylinder enemies' for the tier");
        Check(strcmp(Gvex_Designation(GVEX_KIND_GHOUL), "G.V.E.X.-X0-01") == 0 && strcmp(Gvex_Name(GVEX_KIND_GHOUL), "Ghouls") == 0 && strcmp(Gvex_Designation(200), "?") == 0,
              "the designation and name of the dossier, and a question mark for a byte that is no kind");
        Check(GvexWorld_Create(NULL, 1) == NULL, "no floor, no world");
        {   // a high floor: the cap of the solo game (MAX_FLOOR_ENEMIES), not the 32 a snapshot could carry
            static FloorMap high;
            GenerateFloorMap(&high, 20, 99u);
            GvexWorld *wh = GvexWorld_Create(&high, 20);
            Check(wh && GvexWorld_Count(wh) == MAX_FLOOR_ENEMIES && MAX_FLOOR_ENEMIES <= GVEX_MAX_CREATURES, "on floor 20 there are as many as the solo game's cap (24), and no more");
            GvexWorld_Destroy(wh);
        }
        GvexWorld_Destroy(w);
        GvexWorld_Destroy(NULL);
    }

    printf("grades\n");
    {
        int seen[GVEX_GRADES] = { 0, 0, 0 };
        for (uint32_t seed = 1; seed <= 12; ++seed) {
            GenerateFloorMap(&g_mapB, 5, seed * 7919u);
            GvexWorld *w = GvexWorld_Create(&g_mapB, 5);
            const int n = GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
            for (int i = 0; i < n; ++i) ++seen[rec[i].variant];
            GvexWorld_Destroy(w);
        }
        Check(seen[0] > 0 && seen[1] > 0 && seen[2] > 0, "all three mobility grades turn up across floors");
        Check(Gvex_GradeSpeedFactor(0) < Gvex_GradeSpeedFactor(1) && Gvex_GradeSpeedFactor(1) < Gvex_GradeSpeedFactor(2) && Gvex_GradeSpeedFactor(9) == 1.0f,
              "slow < medium < runner, and an unknown grade is medium");
        GenerateFloorMap(&g_mapB, 3, 777u);
    }

    printf("nothing to sense\n");
    {
        GvexWorld *w = GvexWorld_Create(&g_map, tier);
        GvexRecord before[GVEX_MAX_CREATURES];
        const int n = GvexWorld_Records(w, before, GVEX_MAX_CREATURES);
        for (int i = 0; i < 90; ++i) GvexWorld_Step(w, NULL, 0, DT);
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        Check(SameRecords(before, rec, n), "with no player in the game nobody moves or wakes");
        GvexTarget absent = { false, 0, 0, 0, 99.0f, false };
        for (int i = 0; i < 30; ++i) GvexWorld_Step(w, &absent, 1, DT);
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        Check(SameRecords(before, rec, n), "and a player who is not there (not started, or gone) is nobody");
        GvexWorld_Destroy(w);
    }

    printf("sight, hearing and staying\n");
    {
        GvexWorld *w = GvexWorld_Create(&g_map, tier);
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        const GvexRecord g0 = rec[0];
        float sx, sz;
        Check(FindSpot(g0.x, g0.z, true, &sx, &sz), "(a spot in clear view of the first creature, 5 to 11 m away, was found)");
        GvexTarget t = Target(sx, sz, 0.0f);
        GvexWorld_Step(w, &t, 1, DT);
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        const GvexRecord *a = ById(rec, GvexWorld_Count(w), 0);
        const float sightRange = 14.0f;
        Check(a && a->state == GVEX_STATE_CHASE && hypotf(sx - g0.x, sz - g0.z) <= sightRange, "a player in clear view within sight range wakes it: it is chasing at once");
        float d0 = Dist(a, sx, sz);
        GvexWorld_Step(w, &t, 1, DT);
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        Check(Dist(ById(rec, GvexWorld_Count(w), 0), sx, sz) < d0, "and it comes closer");
        GvexWorld_Destroy(w);

        // out of sight and silent: nothing wakes. In earshot but out of sight: it wakes.
        w = GvexWorld_Create(&g_map, tier);
        float hx, hz;
        Check(FindSpot(g0.x, g0.z, false, &hx, &hz), "(a spot with a wall in between, 5 to 11 m away, was found)");
        t = Target(hx, hz, 0.0f);
        for (int i = 0; i < 20; ++i) GvexWorld_Step(w, &t, 1, DT);
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        Check(ById(rec, GvexWorld_Count(w), 0)->state == GVEX_STATE_IDLE, "a player behind a wall, making no noise, is not noticed");
        t = Target(hx, hz, 30.0f);
        GvexWorld_Step(w, &t, 1, DT);
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        Check(ById(rec, GvexWorld_Count(w), 0)->state == GVEX_STATE_CHASE, "the same player making noise that carries 30 m is heard through the wall");
        GvexWorld_Destroy(w);

        // sight has a range: in clear view but beyond it, and silent, nothing wakes
        {
            int farFound = 0, stillIdle = 1;
            for (int id = 0; id < 12 && !farFound; ++id) {
                GvexWorld *wf = GvexWorld_Create(&g_map, tier);
                GvexWorld_Records(wf, rec, GVEX_MAX_CREATURES);
                const GvexRecord gf = rec[id];
                float fx, fz;
                if (FindSpotAt(gf.x, gf.z, true, 15.0f, 40.0f, &fx, &fz)) {
                    farFound = 1;
                    GvexTarget tf = Target(fx, fz, 0.0f);
                    for (int i = 0; i < 20; ++i) GvexWorld_Step(wf, &tf, 1, DT);
                    GvexWorld_Records(wf, rec, GVEX_MAX_CREATURES);
                    stillIdle = ById(rec, GvexWorld_Count(wf), id)->state == GVEX_STATE_IDLE;
                }
                GvexWorld_Destroy(wf);
            }
            Check(farFound && stillIdle, "a silent player in clear view but more than 14 m away is not noticed");
        }

        // two players: the nearer one hides behind a wall and is silent, the farther one is in clear view: it goes for the one it can sense
        {
            // The first creature that has both spots round it (which one does depends on the layout of the floor).
            float ax = 0, az = 0, bx = 0, bz = 0;
            int gid = 0; GvexRecord gp = g0; bool haveA = false, haveB = false;
            {
                GvexWorld *wp = GvexWorld_Create(&g_map, tier);
                GvexWorld_Records(wp, rec, GVEX_MAX_CREATURES);
                for (int id = 0; id < 12 && !(haveA && haveB); ++id) {
                    haveA = FindSpotAt(rec[id].x, rec[id].z, false, 5.0f, 8.0f, &ax, &az);
                    haveB = haveA && FindSpotAt(rec[id].x, rec[id].z, true, 9.0f, 12.0f, &bx, &bz);
                    if (haveA && haveB) { gid = rec[id].id; gp = rec[id]; }
                }
                GvexWorld_Destroy(wp);
            }
            Check(haveA && haveB, "(a hidden spot at 5 to 8 m and a clear one at 9 to 12 m were found)");
            GvexWorld *w2 = GvexWorld_Create(&g_map, tier);
            GvexTarget two[2] = { Target(ax, az, 0.0f), Target(bx, bz, 0.0f) };
            GvexWorld_Step(w2, two, 2, DT);
            GvexWorld_Records(w2, rec, GVEX_MAX_CREATURES);
            const GvexRecord *r = ById(rec, GvexWorld_Count(w2), gid);
            Check(r->state == GVEX_STATE_CHASE && Dist(r, bx, bz) < hypotf(bx - gp.x, bz - gp.z) - 0.01f,
                  "with a hidden player nearer and a visible one farther it goes for the one it can sense");
            GvexWorld_Destroy(w2);
        }

        // staying: it keeps after what it sensed for about three seconds, then gives up
        w = GvexWorld_Create(&g_map, tier);
        t = Target(sx, sz, 0.0f);
        GvexWorld_Step(w, &t, 1, DT);                                         // sensed
        t = Target(g0.x + 200.0f, g0.z + 200.0f, 0.0f);                        // far, silent: nothing is sensed from now on
        for (int i = 0; i < 80; ++i) GvexWorld_Step(w, &t, 1, DT);
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        Check(ById(rec, GvexWorld_Count(w), 0)->state == GVEX_STATE_CHASE, "after losing the player it is still chasing 2.7 s later");
        for (int i = 0; i < 30; ++i) GvexWorld_Step(w, &t, 1, DT);
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        Check(ById(rec, GvexWorld_Count(w), 0)->state == GVEX_STATE_IDLE, "and has given up by 3.7 s");
        GvexWorld_Destroy(w);
    }

    printf("walking\n");
    {
        // the speed of its grade, exactly, along a clear straight line (found by trying the spots round each creature)
        int measured = 0;
        for (int id = 0; id < 12 && !measured; ++id) {
            GvexWorld *w = GvexWorld_Create(&g_map, tier);
            GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
            const GvexRecord g = rec[id];
            float sx, sz;
            if (!FindSpot(g.x, g.z, true, &sx, &sz)) { GvexWorld_Destroy(w); continue; }
            GvexTarget t = Target(sx, sz, 0.0f);
            const float expect = (ENEMY_CHASE_SPEED_BASE + ENEMY_CHASE_SPEED_STEP * (float)(tier % 4)) * Gvex_GradeSpeedFactor(g.variant) * DT;
            float px = g.x, pz = g.z; int exact = 0;
            for (int i = 0; i < 6; ++i) {
                GvexWorld_Step(w, &t, 1, DT);
                GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
                const GvexRecord *r = ById(rec, GvexWorld_Count(w), id);
                if (fabsf(hypotf(r->x - px, r->z - pz) - expect) < 2e-3f) ++exact;
                px = r->x; pz = r->z;
            }
            if (exact == 6) measured = 1;
            GvexWorld_Destroy(w);
        }
        Check(measured, "chasing along a clear line it covers exactly its grade's speed times the step, tick after tick");

        // reaching and attacking: it stops at its reach and does not walk through the player
        GvexWorld *w = GvexWorld_Create(&g_map, tier);
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        const GvexRecord g0 = rec[0];
        GvexTarget t = Target(g0.x + 1.0f, g0.z, 0.0f);
        GvexWorld_Step(w, &t, 1, DT);
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        const GvexRecord *a = ById(rec, GvexWorld_Count(w), 0);
        Check(a->state == GVEX_STATE_ATTACK && fabsf(a->x - g0.x) < 1e-5f && fabsf(a->z - g0.z) < 1e-5f, "within reach it attacks and does not move");
        Check(fabsf(a->yaw - atan2f(1.0f, 0.0f)) < 1e-4f, "and it faces the player (yaw is atan2(dx, dz), like the players')");
        GvexWorld_Destroy(w);

        // the edge of its reach: a player wobbling across the 1.8 m line must not make it flicker between attacking and chasing (the glitch seen on the phones)
        {
            int hid = -1; float hdx = 0.0f, hdz = 0.0f;
            for (int cand = 0; cand < 24 && hid < 0; ++cand) {
                GvexWorld *hw = GvexWorld_Create(&g_map, tier);
                const int hn = GvexWorld_Records(hw, rec, GVEX_MAX_CREATURES);
                const GvexRecord *c = ById(rec, hn, cand);
                if (c) {
                    static const float dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                    for (int k = 0; k < 4 && hid < 0; ++k) {
                        int clear = 1;
                        for (float dd = 0.8f; dd <= 3.0f; dd += 0.2f) {
                            const float px = c->x + dirs[k][0] * dd, pz = c->z + dirs[k][1] * dd;
                            if (EnemyWalk_Blocked(&g_map, px, pz, 0.5f) || !EnemyWalk_LineOfSight(&g_map, (Vector3){ c->x, 0, c->z }, (Vector3){ px, 0, pz })) { clear = 0; break; }
                        }
                        if (clear) { hid = cand; hdx = dirs[k][0]; hdz = dirs[k][1]; }
                    }
                }
                GvexWorld_Destroy(hw);
            }
            Check(hid >= 0, "(set up: a creature with 3 m of clear floor to one side was found)");
            if (hid >= 0) {
                #define HOLD_AT(world, dist) Target(hx + hdx * (dist), hz + hdz * (dist), 0.0f)
                GvexWorld *hw = GvexWorld_Create(&g_map, tier);
                GvexWorld_Records(hw, rec, GVEX_MAX_CREATURES);
                const float hx = ById(rec, GvexWorld_Count(hw), hid)->x, hz = ById(rec, GvexWorld_Count(hw), hid)->z;

                // a player at 2.2 m who never came closer is chased, not attacked
                GvexTarget far2 = HOLD_AT(hw, 2.2f);
                GvexWorld_Step(hw, &far2, 1, DT);
                GvexWorld_Records(hw, rec, GVEX_MAX_CREATURES);
                Check(ById(rec, GvexWorld_Count(hw), hid)->state == GVEX_STATE_CHASE, "a player 2.2 m away who never came closer is chased, not attacked");
                GvexWorld_Destroy(hw);

                // one at 1.7 m, then wobbling between 1.7 and 1.95 m for two seconds: it attacks the whole time
                hw = GvexWorld_Create(&g_map, tier);
                int changes = 0, chased = 0; uint8_t last = 255;
                for (int i = 0; i < 60; ++i) {
                    GvexTarget wob = HOLD_AT(hw, (i & 1) ? 1.95f : 1.7f);
                    GvexWorld_Step(hw, &wob, 1, DT);
                    GvexWorld_Records(hw, rec, GVEX_MAX_CREATURES);
                    const uint8_t st = ById(rec, GvexWorld_Count(hw), hid)->state;
                    if (i > 0 && st != last) ++changes;
                    if (st == GVEX_STATE_CHASE) ++chased;
                    last = st;
                }
                Check(changes == 0 && chased == 0 && last == GVEX_STATE_ATTACK, "a player wobbling across 1.8 m for 60 ticks: the state never changes, it attacks throughout");
                GvexWorld_Destroy(hw);

                // attacking, then the player steps back to 2.2 m: it stays in the attack and closes up to its reach, no nearer than 98% of it
                hw = GvexWorld_Create(&g_map, tier);
                GvexTarget near = HOLD_AT(hw, 1.5f);
                GvexWorld_Step(hw, &near, 1, DT);
                GvexTarget back = HOLD_AT(hw, 2.2f);
                float least = 99.0f; int attackTicks = 0;
                for (int i = 0; i < 12; ++i) {
                    GvexWorld_Step(hw, &back, 1, DT);
                    GvexWorld_Records(hw, rec, GVEX_MAX_CREATURES);
                    const GvexRecord *r = ById(rec, GvexWorld_Count(hw), hid);
                    if (r->state == GVEX_STATE_ATTACK) ++attackTicks;
                    const float dd = Dist(r, back.x, back.z); if (dd < least) least = dd;
                }
                GvexWorld_Records(hw, rec, GVEX_MAX_CREATURES);
                const float endDist = Dist(ById(rec, GvexWorld_Count(hw), hid), back.x, back.z);
                Check(attackTicks == 12, "a player who steps back to 2.2 m is still being attacked (it holds the attack across the band)");
                Check(endDist <= 1.8f + 1e-3f && least >= 1.8f * 0.98f - 1e-3f, "and it closes up to its reach, no nearer than 98% of it: it does not stand swinging at the air, and does not walk through the player");
                GvexWorld_Destroy(hw);

                // far enough (2.6 m, past 1.35 reaches) it gives up the attack and chases
                hw = GvexWorld_Create(&g_map, tier);
                GvexTarget near2 = HOLD_AT(hw, 1.5f);
                GvexWorld_Step(hw, &near2, 1, DT);
                GvexTarget gone = HOLD_AT(hw, 2.6f);
                GvexWorld_Step(hw, &gone, 1, DT);
                GvexWorld_Records(hw, rec, GVEX_MAX_CREATURES);
                Check(ById(rec, GvexWorld_Count(hw), hid)->state == GVEX_STATE_CHASE, "a player who gets away to 2.6 m ends the attack: it chases");
                GvexWorld_Destroy(hw);
                #undef HOLD_AT
            }
        }

        // 800 ticks after a player who walks in circles: nobody is ever inside a wall
        w = GvexWorld_Create(&g_map, tier);
        int inside = 0;
        for (int i = 0; i < 800; ++i) {
            const float a2 = (float)i * 0.01f;
            GvexTarget c = Target(g0.x + 6.0f * cosf(a2), g0.z + 6.0f * sinf(a2), 60.0f);
            GvexWorld_Step(w, &c, 1, DT);
            const int n = GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
            for (int k = 0; k < n; ++k) if (Floor_Solid(&g_map, 0, EnemyTileOf(rec[k].x), EnemyTileOf(rec[k].z))) ++inside;
        }
        Check(inside == 0, "800 ticks of everyone chasing a noisy player round the floor: nobody ever stands in a wall");
        GvexWorld_Destroy(w);

        // two players: it goes for the nearer one
        w = GvexWorld_Create(&g_map, tier);
        GvexRecord g;
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        g = rec[0];
        GvexTarget two[2] = { Target(g.x + 9.0f, g.z, 60.0f), Target(g.x - 5.0f, g.z, 60.0f) };
        GvexWorld_Step(w, two, 2, DT);
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        const GvexRecord *r = ById(rec, GvexWorld_Count(w), 0);
        Check(r->state == GVEX_STATE_CHASE && (r->x - g.x) <= 0.0f, "with two players in earshot it heads for the nearer (the one at -5, not the one at +9)");
        GvexWorld_Destroy(w);
    }

    printf("worlds\n");
    {
        GvexWorld *a = GvexWorld_Create(&g_map, tier), *b = GvexWorld_Create(&g_mapB, tier);
        GvexRecord ra[GVEX_MAX_CREATURES], rb0[GVEX_MAX_CREATURES], rb1[GVEX_MAX_CREATURES];
        const int nb = GvexWorld_Records(b, rb0, GVEX_MAX_CREATURES);
        GvexWorld_Records(a, ra, GVEX_MAX_CREATURES);
        GvexTarget t = Target(ra[0].x + 4.0f, ra[0].z, 60.0f);
        for (int i = 0; i < 60; ++i) GvexWorld_Step(a, &t, 1, DT);
        GvexWorld_Records(b, rb1, GVEX_MAX_CREATURES);
        Check(SameRecords(rb0, rb1, nb), "two worlds in one process: stepping one leaves the other exactly as it was");
        GvexWorld_Destroy(a);
        Check(GvexWorld_Records(b, rb1, GVEX_MAX_CREATURES) == nb, "and destroying one leaves the other whole");
        GvexWorld_Destroy(b);

        GvexWorld *x = GvexWorld_Create(&g_map, tier), *y = GvexWorld_Create(&g_map, tier);
        GvexRecord rx[GVEX_MAX_CREATURES], ry[GVEX_MAX_CREATURES];
        GvexWorld_Records(x, rx, GVEX_MAX_CREATURES);
        int same = 1;
        for (int i = 0; i < 300; ++i) {
            const float a2 = (float)i * 0.02f;
            GvexTarget c[2] = { Target(rx[0].x + 5.0f * cosf(a2), rx[0].z + 5.0f * sinf(a2), (i / 50) % 2 ? 40.0f : 0.0f), Target(rx[3].x, rx[3].z + 3.0f, 10.0f) };
            GvexWorld_Step(x, c, 2, DT); GvexWorld_Step(y, c, 2, DT);
            const int nx = GvexWorld_Records(x, rx, GVEX_MAX_CREATURES), ny = GvexWorld_Records(y, ry, GVEX_MAX_CREATURES);
            same &= nx == ny && SameRecords(rx, ry, nx);
        }
        Check(same, "the same seed and the same inputs give the same creatures, bit for bit, for 300 ticks");
        GvexWorld_Destroy(x); GvexWorld_Destroy(y);
    }

    printf("knocked back\n");
    {
        int kid = -1; float kdx = 0.0f, kdz = 0.0f;                  // a creature with 3 m of clear floor to one side
        for (int cand = 0; cand < 24 && kid < 0; ++cand) {
            GvexWorld *kw = GvexWorld_Create(&g_map, tier);
            const int kn = GvexWorld_Records(kw, rec, GVEX_MAX_CREATURES);
            const GvexRecord *c = ById(rec, kn, cand);
            if (c) {
                static const float dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
                for (int k = 0; k < 4 && kid < 0; ++k) {
                    int clear = 1;
                    for (float dd = 0.4f; dd <= 3.0f; dd += 0.2f)
                        if (EnemyWalk_Blocked(&g_map, c->x + dirs[k][0] * dd, c->z + dirs[k][1] * dd, 0.7f)) { clear = 0; break; }
                    if (clear) { kid = cand; kdx = dirs[k][0]; kdz = dirs[k][1]; }
                }
            }
            GvexWorld_Destroy(kw);
        }
        Check(kid >= 0, "(set up: a creature with clear floor to one side was found)");
        if (kid >= 0) {
            GvexWorld *kw = GvexWorld_Create(&g_map, tier);
            GvexWorld_Records(kw, rec, GVEX_MAX_CREATURES);
            const GvexRecord g0 = *ById(rec, GvexWorld_Count(kw), kid);
            Check(GvexWorld_Knock(kw, kid, g0.x - kdx * 1.0f, g0.z - kdz * 1.0f, 0.4f), "a push from a point one metre behind it moves it");
            GvexWorld_Records(kw, rec, GVEX_MAX_CREATURES);
            const GvexRecord *g1 = ById(rec, GvexWorld_Count(kw), kid);
            Check(fabsf(g1->x - (g0.x + kdx * 0.4f)) < 1e-4f && fabsf(g1->z - (g0.z + kdz * 0.4f)) < 1e-4f && g1->y == g0.y, "by exactly that far, away from the point, along the line");
            Check(!GvexWorld_Knock(kw, kid, g1->x, g1->z, 0.4f), "a push from the very spot it stands on has no direction: nothing");
            Check(!GvexWorld_Knock(kw, kid, g1->x - 1.0f, g1->z, 0.0f) && !GvexWorld_Knock(kw, kid, g1->x - 1.0f, g1->z, -0.5f), "a push of no length, or a negative one, does nothing");
            Check(!GvexWorld_Knock(kw, 99, 0.0f, 0.0f, 0.4f) && !GvexWorld_Knock(kw, -1, 0.0f, 0.0f, 0.4f) && !GvexWorld_Knock(NULL, kid, 0.0f, 0.0f, 0.4f), "an id that never was, or no world, does nothing");
            GvexWorld_Damage(kw, kid, 1000.0f);
            Check(!GvexWorld_Knock(kw, kid, g0.x - kdx, g0.z - kdz, 0.4f), "a dead creature is not pushed");
            GvexWorld_Destroy(kw);
        }
        // from every side, a push of a metre never leaves a creature in a wall
        GvexWorld *kw = GvexWorld_Create(&g_map, tier);
        const int kn = GvexWorld_Records(kw, rec, GVEX_MAX_CREATURES);
        GvexRecord start[GVEX_MAX_CREATURES]; memcpy(start, rec, sizeof(GvexRecord) * (size_t)kn);
        int inWall = 0, tried = 0;
        for (int i = 0; i < kn; ++i)
            for (int a = 0; a < 16; ++a) {
                const float ang = (float)a * 0.392699f;
                GvexWorld_Knock(kw, start[i].id, start[i].x - cosf(ang), start[i].z - sinf(ang), 1.0f);
                GvexRecord now[GVEX_MAX_CREATURES]; GvexWorld_Records(kw, now, GVEX_MAX_CREATURES);
                const GvexRecord *r = ById(now, GvexWorld_Count(kw), start[i].id);
                ++tried;
                if (Floor_Solid(&g_map, 0, EnemyTileOf(r->x), EnemyTileOf(r->z))) ++inWall;
            }
        Check(tried > 100 && inWall == 0, "a metre's push from sixteen directions on every creature, one after another: nobody ever ends up in a wall");
        GvexWorld_Destroy(kw);
    }

    printf("blows on players\n");
    {
        int aid = -1; float adx = 0.0f, adz = 0.0f;
        Check(FindClearSide(tier, &aid, &adx, &adz), "(set up: a creature with clear floor and sight to one side was found)");
        if (aid >= 0) {
            GvexWorld *aw = GvexWorld_Create(&g_map, tier);
            GvexWorld_Records(aw, rec, GVEX_MAX_CREATURES);
            const GvexRecord a0 = *ById(rec, GvexWorld_Count(aw), aid);
            #define AT(dist) Target(a0.x + adx * (dist), a0.z + adz * (dist), 0.0f)
            GvexHit hits[GVEX_MAX_CREATURES];

            // a player one and a bit metres away: the windup, then a blow, then the wait, then the next
            int first = -1, second = -1, total = 0; GvexHit h1 = { 0 };
            for (int t = 1; t <= 120; ++t) {
                GvexTarget p = AT(1.2f);
                GvexWorld_Step(aw, &p, 1, DT);
                const int n = GvexWorld_Hits(aw, hits, GVEX_MAX_CREATURES);
                for (int i = 0; i < n; ++i) {
                    if (hits[i].creature != aid) continue;
                    ++total;
                    if (first < 0) { first = t; h1 = hits[i]; } else if (second < 0) second = t;
                }
            }
            Check(first >= 10 && first <= 16, "a creature in reach of a player winds up for windup_secs (0.35 s) before its first blow lands (tick 10 to 16)");
            Check(h1.creature == aid && h1.target == 0 && h1.damage == 10.0f, "it is this creature's blow, on target 0, for 10 (monsters.mdix, the number single play uses)");
            Check(fabsf(h1.fromX - a0.x) < 0.01f && fabsf(h1.fromZ - a0.z) < 0.01f, "from where the creature stands (for the shove)");
            Check(second - first >= 31 && second - first <= 36, "the next one comes cooldown_secs (1.1 s) after the first, as single play's does (ticks 31 to 36)");
            // the numbers are monsters.mdix's: change them and the ghoul does as the file says (single play's enemy too: enemies_headless.c)
            {
                const MonstersConfig keep = *MonstersConfig_Get();
                MonstersConfig changed = keep;
                changed.damage = 25.0f; changed.windupSecs = 0.8f; changed.cooldownSecs = 2.0f; changed.gradeSpeed[2] = 2.0f;
                MonstersConfig_Set(&changed);
                Check(Gvex_GradeSpeedFactor(2) == 2.0f, "a changed grade speed is what a ghoul of that grade moves at");
                GvexWorld *w2 = GvexWorld_Create(&g_map, tier);
                int f2 = -1, s2 = -1; float dmg2 = 0.0f;
                for (int t = 1; t <= 200; ++t) {
                    GvexTarget p = AT(1.2f);
                    GvexWorld_Step(w2, &p, 1, DT);
                    const int n = GvexWorld_Hits(w2, hits, GVEX_MAX_CREATURES);
                    for (int i = 0; i < n; ++i) if (hits[i].creature == aid) { if (f2 < 0) { f2 = t; dmg2 = hits[i].damage; } else if (s2 < 0) s2 = t; }
                }
                Check(f2 >= 23 && f2 <= 30 && s2 - f2 >= 57 && s2 - f2 <= 64 && dmg2 == 25.0f, "with damage 25, windup 0.8 s and 2 s between blows in the numbers, the ghoul hits for 25, waits 0.8 s for the first and 2 s for the next");
                GvexWorld_Destroy(w2);
                MonstersConfig_Set(&keep);
            }
            Check(total >= 3 && total <= 4, "four seconds of it: three or four blows, one at a time");

            // the list is the last step's: a step with no blow is an empty list
            GvexWorld_Destroy(aw); aw = GvexWorld_Create(&g_map, tier);
            GvexTarget p0 = AT(1.2f);
            GvexWorld_Step(aw, &p0, 1, DT);
            Check(GvexWorld_Hits(aw, hits, GVEX_MAX_CREATURES) == 0 && GvexWorld_Hits(aw, NULL, 4) == 0 && GvexWorld_Hits(NULL, hits, 4) == 0 && GvexWorld_Hits(aw, hits, 0) == 0, "a step with no blow leaves the list empty, and no list, no room or no world is nothing");

            // a player who steps out of reach during the windup is not hit
            GvexWorld_Destroy(aw); aw = GvexWorld_Create(&g_map, tier);
            int firstBlow = -1;
            for (int t = 1; t <= 60; ++t) {
                GvexTarget p = AT(t < 6 ? 1.2f : 2.7f);                              // 1.2 m for five ticks (the windup starts), then 2.7 m, past the hold band
                GvexWorld_Step(aw, &p, 1, DT);
                const int n = GvexWorld_Hits(aw, hits, GVEX_MAX_CREATURES);
                for (int i = 0; i < n; ++i) if (hits[i].creature == aid && firstBlow < 0) firstBlow = t;
            }
            Check(firstBlow == -1 || firstBlow >= 17, "a player who steps back out of the attack to 2.7 m: the swing is off (no blow at the tick, about 11, it would have landed); a blow only comes after it has closed up and begun a new one");

            // far away: never
            GvexWorld_Destroy(aw); aw = GvexWorld_Create(&g_map, tier);
            int hurt = 0;
            for (int t = 1; t <= 60; ++t) {
                GvexTarget p = AT(30.0f); GvexWorld_Step(aw, &p, 1, DT);
                const int n = GvexWorld_Hits(aw, hits, GVEX_MAX_CREATURES);
                for (int i = 0; i < n; ++i) if (hits[i].creature == aid) ++hurt;
            }
            Check(hurt == 0, "a player 30 m away, beyond its sight and making no noise: no blow in two seconds");

            // the index of the target is the index it was given
            GvexWorld_Destroy(aw); aw = GvexWorld_Create(&g_map, tier);
            int idxSeen = -1;
            for (int t = 1; t <= 30 && idxSeen < 0; ++t) {
                GvexTarget two[2] = { { false, 0, 0, 0, 0, false }, AT(1.2f) };
                GvexWorld_Step(aw, two, 2, DT);
                const int n = GvexWorld_Hits(aw, hits, GVEX_MAX_CREATURES);
                for (int i = 0; i < n; ++i) if (hits[i].creature == aid) idxSeen = hits[i].target;
            }
            Check(idxSeen == 1, "with the first slot empty and the player in the second, the blow is on target 1");

            // killed in its windup: no blow
            GvexWorld_Destroy(aw); aw = GvexWorld_Create(&g_map, tier);
            hurt = 0;
            for (int t = 1; t <= 40; ++t) {
                GvexTarget p = AT(1.2f);
                if (t == 8) GvexWorld_Damage(aw, aid, 10000.0f);
                GvexWorld_Step(aw, &p, 1, DT);
                const int n = GvexWorld_Hits(aw, hits, GVEX_MAX_CREATURES);
                for (int i = 0; i < n; ++i) if (hits[i].creature == aid) ++hurt;
            }
            Check(hurt == 0, "a creature killed in its windup lands nothing");

            // downed players are second choice: a standing player far off, a downed one beside it
            GvexWorld_Destroy(aw); aw = GvexWorld_Create(&g_map, tier);
            hurt = 0; int onStanding = 0;
            for (int t = 1; t <= 45; ++t) {
                GvexTarget two[2] = { AT(1.2f), AT(1.2f) };
                two[0].downed = true;                                               // player 0 is down beside it; player 1 is standing, also close
                two[1] = (GvexTarget){ true, a0.x - adx * 9.0f, 0.0f, a0.z - adz * 9.0f, 80.0f, false };    // 9 m the other way, loud
                GvexWorld_Step(aw, two, 2, DT);
                const int n = GvexWorld_Hits(aw, hits, GVEX_MAX_CREATURES);
                for (int i = 0; i < n; ++i) if (hits[i].creature == aid) { if (hits[i].target == 0) ++hurt; else ++onStanding; }
            }
            Check(hurt == 0, "with a downed player beside it and a standing one 9 m off, it never swings at the downed one (it goes for the standing one)");
            GvexWorld_Destroy(aw); aw = GvexWorld_Create(&g_map, tier);
            int finished = 0;
            for (int t = 1; t <= 45; ++t) {
                GvexTarget two[2] = { AT(1.2f), { false, 0, 0, 0, 0, false } };
                two[0].downed = true;
                GvexWorld_Step(aw, two, 2, DT);
                const int n = GvexWorld_Hits(aw, hits, GVEX_MAX_CREATURES);
                for (int i = 0; i < n; ++i) if (hits[i].creature == aid && hits[i].target == 0) ++finished;
            }
            Check(finished >= 1, "and with nobody standing in the game it does finish the downed one");
            (void)onStanding;
            GvexWorld_Destroy(aw);
            #undef AT
        }
    }

    printf("hurting\n");
    {
        GvexWorld *w = GvexWorld_Create(&g_map, tier);
        const int n0 = GvexWorld_Count(w);
        Check(!GvexWorld_Damage(w, 3, 10.0f), "a hit that does not kill says so");
        GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        Check(ById(rec, GvexWorld_Count(w), 3)->health == ById(rec, GvexWorld_Count(w), 3)->maxHealth - 10.0f, "and the creature has lost that much health");
        Check(GvexWorld_Damage(w, 3, 1000.0f) && GvexWorld_Count(w) == n0 - 1, "a hit that kills says so, and the creature is gone");
        const int n = GvexWorld_Records(w, rec, GVEX_MAX_CREATURES);
        Check(n == n0 - 1 && ById(rec, n, 3) == NULL && ById(rec, n, 4) != NULL, "it is no longer in the records and the others keep their ids");
        int ascending = 1;
        for (int i = 1; i < n; ++i) ascending &= rec[i].id > rec[i - 1].id;
        Check(ascending, "and the records are still in id order (the table moves the last creature into the gap; the snapshot does not show it)");
        Check(!GvexWorld_Damage(w, 3, 5.0f) && !GvexWorld_Damage(w, -1, 5.0f) && !GvexWorld_Damage(w, 99, 5.0f), "the dead, and ids that never were, cannot be hurt");
        GvexTarget t = Target(rec[0].x + 4.0f, rec[0].z, 60.0f);
        for (int i = 0; i < 30; ++i) GvexWorld_Step(w, &t, 1, DT);
        Check(GvexWorld_Count(w) == n0 - 1, "the world goes on without it");
        GvexWorld_Destroy(w);
    }

    printf("staggered by a hit, and a lying player behind low cover\n");
    {
        GvexWorld *w = GvexWorld_Create(&g_map, 1);
        int c = 0;
        while (c < CORNERS - 1 && !Floor_StairActive(&g_map, c)) ++c;
        const float x = Bay_WorldX(g_map.w, c, 74.5f), z = Bay_WorldZ(g_map.h, c, 8.0f);
        const int id = OnlyGhoulAt(w, x, z);
        GvexTarget t = { true, x, 0.0f, z + (Bay_WorldZ(g_map.h, c, 13.0f) > z ? 5.0f : -5.0f), 80.0f, false };
        GvexWorld_Step(w, &t, 1, DT);
        GvexWorld_Records(w, rec, 1);
        GvexWorld_Stagger(w, id, 0.24f);
        const float x0 = rec[0].x, z0 = rec[0].z;
        for (int i = 0; i < 6; ++i) GvexWorld_Step(w, &t, 1, DT);            // 0.2 s: still staggered
        GvexWorld_Records(w, rec, 1);
        const float held = hypotf(rec[0].x - x0, rec[0].z - z0);
        for (int i = 0; i < 6; ++i) GvexWorld_Step(w, &t, 1, DT);
        GvexWorld_Records(w, rec, 1);
        Check(held < 1e-4f && hypotf(rec[0].x - x0, rec[0].z - z0) > 0.3f, "a ghoul just hit stands still for that long, then comes on");
        GvexWorld_Destroy(w);

        // find a ghoul and a silent player who sees it over a low wall when standing and not when lying
        float gx = 0.0f, gz = 0.0f, px = 0.0f, pz = 0.0f;
        bool found = false;
        for (int iz = 2; iz < g_map.h - 2 && !found; ++iz)
            for (int ix = 2; ix < g_map.w - 2 && !found; ++ix) {
                const float ax = (float)ix * TILE_SIZE + TILE_SIZE * 0.5f, az = (float)iz * TILE_SIZE + TILE_SIZE * 0.5f;
                if (EnemyWalk_Blocked(&g_map, ax, az, 0.8f)) continue;
                for (int d = 2; d <= 5 && !found; ++d) {
                    const float bx = ax + (float)d * TILE_SIZE;
                    if (bx >= (float)(g_map.w - 2) * TILE_SIZE || EnemyWalk_Blocked(&g_map, bx, az, 0.4f)) continue;
                    const Vector3 eye = { ax, ENEMY_EYE_STAND, az };
                    if (bx - ax <= 10.0f && EnemyWalk_LineOfSightEyes(&g_map, eye, (Vector3){ bx, ENEMY_EYE_STAND, az }) &&
                        !EnemyWalk_LineOfSightEyes(&g_map, eye, (Vector3){ bx, 0.2f, az })) { gx = ax; gz = az; px = bx; pz = az; found = true; }
                }
            }
        Check(found, "(the floor has a low wall to hide behind)");
        const float standing = ENEMY_EYE_STAND, lying = 0.2f;
        const GvexTarget quiet = { true, px, 0.0f, pz, 0.0f, false };
        w = GvexWorld_Create(&g_map, 1);
        OnlyGhoulAt(w, gx, gz);
        GvexWorld_Step(w, NULL, 0, DT);                                 // (a spawned one arrives hunting: with nobody there it calms down)
        GvexWorld_SetEyes(w, &lying, 1);
        GvexWorld_Step(w, &quiet, 1, DT);
        GvexWorld_Records(w, rec, 1);
        const int hidden = rec[0].state;
        GvexWorld_SetEyes(w, &standing, 1);
        GvexWorld_Step(w, &quiet, 1, DT);
        GvexWorld_Records(w, rec, 1);
        Check(hidden == GVEX_STATE_IDLE && rec[0].state != GVEX_STATE_IDLE, "lying behind it the player is not seen; standing up they are");
        GvexWorld_Destroy(w);
    }

    printf("stairs\n");
    {
        // A corner flight of g_map: the ghoul at the foot of its first run, the player on the landing two runs (8 m) up, then the same spot
        // straight above. Then the connector stair of a floor with a stacked zone.
        int c = 0;
        while (c < CORNERS - 1 && !Floor_StairActive(&g_map, c)) ++c;
        const float footX = Bay_WorldX(g_map.w, c, 74.5f), footZ = Bay_WorldZ(g_map.h, c, 8.0f), topZ = Bay_WorldZ(g_map.h, c, 13.5f);
        GvexWorld *w = GvexWorld_Create(&g_map, 1);
        OnlyGhoulAt(w, footX, footZ);
        GvexTarget up = { true, footX, 8.0f, topZ, 80.0f, false };
        int early = 0, hits = 0;
        GvexHit hit[GVEX_MAX_CREATURES];
        for (int i = 0; i < 360; ++i) {
            GvexWorld_Step(w, &up, 1, DT);
            const int n = GvexWorld_Hits(w, hit, GVEX_MAX_CREATURES);
            GvexWorld_Records(w, rec, 1);
            hits += n;
            if (n && rec[0].y < 8.0f - 2.0f) ++early;
        }
        Check(Floor_StairActive(&g_map, c) && rec[0].y > 7.9f && hypotf(rec[0].x - up.x, rec[0].z - up.z) <= 2.2f, "a ghoul at the foot of a flight climbs both runs to a player 8 m up");
        Check(hits > 0 && early == 0, "it lands blows once it is up there, and none from below");
        GvexWorld_Destroy(w);

        w = GvexWorld_Create(&g_map, 1);
        OnlyGhoulAt(w, footX, footZ);
        GvexTarget above = { true, footX + 0.5f, 8.0f, footZ, 80.0f, false };            // half a metre away in the plan, 8 m up
        GvexWorld_Step(w, &above, 1, DT);
        GvexWorld_Records(w, rec, 1);
        const int first = rec[0].state;
        int below = 0;
        for (int i = 0; i < 45; ++i) { GvexWorld_Step(w, &above, 1, DT); below += GvexWorld_Hits(w, hit, GVEX_MAX_CREATURES); }
        Check(first == GVEX_STATE_CHASE && below == 0, "a player straight above is not in reach: it chases, it does not attack through the height");
        GvexWorld_Destroy(w);

        // beside the first run, knocked towards it: the steps stop it as they stop a walker
        w = GvexWorld_Create(&g_map, 1);
        const float sideX = Bay_WorldX(g_map.w, c, 81.0f), sideZ = Bay_WorldZ(g_map.h, c, 10.0f), fromZ = Bay_WorldZ(g_map.h, c, 11.0f);
        const int id = OnlyGhoulAt(w, sideX, sideZ);
        GvexWorld_Knock(w, id, sideX, fromZ, 1.0f);
        GvexWorld_Records(w, rec, 1);
        Check(fabsf(rec[0].z - sideZ) < 1e-4f, "knocked into the side of a flight, it stays on its own side of it");
        GvexWorld_Destroy(w);
    }
    {
        static FloorMap two;
        GenerateFloorMap(&two, 2, 4251u);
        Check(two.stack.levels == 2 && two.stack.connectorCount == 1, "(a floor with a stacked zone and one stair)");
        const Connector *cn = &two.stack.conn[0];
        float fx, fz, tx, tz;
        Floor_StairPoint(cn, -1.5f, &fx, &fz);
        Floor_StairPoint(cn, FLOOR_STAIR_LEN + 1.5f, &tx, &tz);
        GvexWorld *w = GvexWorld_Create(&two, 2);
        OnlyGhoulAt(w, fx, fz);
        GvexTarget t = { true, tx, LEVEL_HEIGHT, tz, 80.0f, false };
        int hits = 0;
        GvexHit hit[GVEX_MAX_CREATURES];
        for (int i = 0; i < 300; ++i) { GvexWorld_Step(w, &t, 1, DT); hits += GvexWorld_Hits(w, hit, GVEX_MAX_CREATURES); }
        GvexWorld_Records(w, rec, 1);
        Check(fabsf(rec[0].y - LEVEL_HEIGHT) < 0.1f && hypotf(rec[0].x - tx, rec[0].z - tz) <= 2.2f && hits > 0, "it climbs the stair of the stacked zone to a player on the deck and hits there");
        t.x = fx; t.y = 0.0f; t.z = fz;                                                  // the player is back at the foot: down it comes
        for (int i = 0; i < 300; ++i) GvexWorld_Step(w, &t, 1, DT);
        GvexWorld_Records(w, rec, 1);
        Check(rec[0].y < 0.6f && hypotf(rec[0].x - fx, rec[0].z - fz) <= 2.2f, "and comes down again when the player does");        // (within reach from the bottom step it stops there)
        // knocked off the deck into the stairwell with nobody left to go after: an idle ghoul still falls
        GvexWorld_Destroy(w);
        w = GvexWorld_Create(&two, 2);
        OnlyGhoulAt(w, fx, fz);
        t.x = tx; t.y = LEVEL_HEIGHT; t.z = tz;
        for (int i = 0; i < 300; ++i) GvexWorld_Step(w, &t, 1, DT);
        GvexWorld_Records(w, rec, 1);
        float x0, x1, z0, z1;
        Floor_StairRect(cn, &x0, &x1, &z0, &z1);
        const float dx = (x0 + x1) * 0.5f - rec[0].x, dz = (z0 + z1) * 0.5f - rec[0].z, d = hypotf(dx, dz);
        const float was = rec[0].y;
        GvexWorld_Knock(w, rec[0].id, rec[0].x - dx / d, rec[0].z - dz / d, d);
        for (int i = 0; i < 30; ++i) GvexWorld_Step(w, NULL, 0, DT);
        GvexWorld_Records(w, rec, 1);
        Check(was > LEVEL_HEIGHT - 0.1f && rec[0].state == GVEX_STATE_IDLE && rec[0].y < LEVEL_HEIGHT - 1.0f, "knocked off the deck with nobody to go after, it falls all the same");
        GvexWorld_Destroy(w);
    }

    printf("\n%s (%d failures of %d checks)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_checks);
    return g_failures ? 1 : 0;
}
#endif
