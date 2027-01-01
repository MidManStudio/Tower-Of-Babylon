// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/testing.md, section "net_spawn_headless.c"
// ============================================================================
// Headless test of where a player appears (docs/spawn.md): the floor's start when nobody is close to it, and otherwise the spot on a ring round it that is on clear floor,
// can be walked to and is farthest from the nearest player. Pure: a floor built by hand and the picker (the server's use of it, and the protection after a respawn, are in
// net_gvex_test.c). Build and run from the project root:
//   cc -O2 -std=c99 -DNET_SPAWN_HEADLESS_TEST -Isrc -Iraylib/src tests/net_spawn_headless.c src/net/net_wire.c src/net/net_proto.c src/net/net_loopback.c src/net/net_move_sim.c src/net/net_server.c src/floor/floor_places.c src/net/net_floor.c src/floor/floor_game.c src/floor/floor_run.c src/floor/floor_config.c src/core/timers.c src/core/fixed_step.c src/sim/sim_events.c src/inventory/torch_rules.c src/flashlight/flashlight.c src/inventory/bag_rules.c src/inventory/inventory.c src/inventory/item_types.c src/net/net_modes.c src/weapons/weapons.c src/net/net_vitals.c src/net/net_gear.c src/weapons/pickups.c src/net/net_history.c src/net/net_client.c src/net/net_play.c src/net/net_shot.c src/input/input_latch.c src/player/player_controller.c src/config/game_config.c src/config/config_baked.c src/config/mdix_doc.c src/config/mdix_web.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/dungeon/staircase.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -o net_spawn_headless
#ifdef NET_SPAWN_HEADLESS_TEST
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "dungeon/floor_access.h"
#include "net/net_move_sim.h"

void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCylinderEx(Vector3 a, Vector3 b, float r0, float r1, int sides, Color c) { (void)a; (void)b; (void)r0; (void)r1; (void)sides; (void)c; }
bool CheckObstacleCollision(Vector3 pos, float radius) { (void)pos; (void)radius; return false; }

static int g_failures = 0;
static void Check(int ok, const char *what) { printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }
static int Near(float a, float b, float e) { return fabsf(a - b) <= e; }

static FloorMap g_floor;
static void Open(void)                                            // open floor inside a wall all round
{
    g_floor.w = MAP_WIDTH; g_floor.h = MAP_HEIGHT;
    for (int z = 0; z < MAP_HEIGHT; ++z)
        for (int x = 0; x < MAP_WIDTH; ++x) {
            g_floor.grid[z][x].type = (x == 0 || z == 0 || x == MAP_WIDTH - 1 || z == MAP_HEIGHT - 1) ? TILE_WALL : TILE_FLOOR;
            g_floor.grid[z][x].variant = 0; g_floor.grid[z][x].flags = 0; g_floor.grid[z][x].cover = 0;
        }
}
static void Wall(int tx, int tz) { g_floor.grid[tz][tx].type = TILE_WALL; }
static float Dist(float x, float z, Vector2 o) { return hypotf(o.x - x, o.y - z); }


// ---- an independent picker, written the long way, to check the real one against over many random floors ----------------------------------------------------------
static unsigned g_seed = 12345u;
static unsigned Rnd(void) { g_seed = g_seed * 1664525u + 1013904223u; return g_seed >> 8; }
static float Rf(float lo, float hi) { return lo + (float)(Rnd() % 10000u) / 10000.0f * (hi - lo); }
static int Solid(float x, float z) { return Floor_Solid(&g_floor, 0, Floor_TileOfWorld(x), Floor_TileOfWorld(z)); }
static int BodyClear(float x, float z)
{
    const float off[3] = { -0.6f, 0.0f, 0.6f };
    for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) if (Solid(x + off[a], z + off[b])) return 0;
    return 1;
}
static int WalkClear(float x0, float z0, float x1, float z1)
{
    const float len = hypotf(x1 - x0, z1 - z0);
    const int steps = (int)ceilf(len / 0.4f);
    for (int i = 1; i <= steps; ++i) { const float u = (float)i / (float)steps; if (!BodyClear(x0 + (x1 - x0) * u, z0 + (z1 - z0) * u)) return 0; }
    return 1;
}
static float Nearest(const Vector2 *o, int n, float x, float z)
{
    float best = 1e30f;
    for (int i = 0; i < n; ++i) { const float d = Dist(x, z, o[i]); if (d < best) best = d; }
    return best;
}
// the best score a spot can have by the rules in docs/spawn.md, and whether the start itself is left
static float Brute(float sx, float sz, const Vector2 *o, int n, int *leaves)
{
    float best = Nearest(o, n, sx, sz);
    *leaves = 0;
    if (best >= 3.0f) return best;
    const float start = best;
    const float rings[3] = { 1.5f, 3.0f, 4.5f };
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 8; ++k) {
            const float a = (float)(k * 45 + r * 22.5f) * 3.14159265f / 180.0f;
            const float cx = sx + cosf(a) * rings[r], cz = sz + sinf(a) * rings[r];
            if (!BodyClear(cx, cz) || !WalkClear(sx, sz, cx, cz)) continue;
            const float sc = Nearest(o, n, cx, cz);
            if (sc > best) best = sc;
        }
    if (best > start + 0.01f) *leaves = 1; else best = start;
    return best;
}

int main(void)
{
    const float SX = 40.0f, SZ = 40.0f;
    float x, z;
    Open();

    printf("when nobody is close\n");
    {
        Check(!NetSim_SpawnSpot(&g_floor, SX, SZ, NULL, 0, &x, &z) && x == SX && z == SZ, "alone, the spot is where the floor starts players (and nothing moved)");
        Vector2 far1[1] = { { SX + 3.1f, SZ } };
        Check(!NetSim_SpawnSpot(&g_floor, SX, SZ, far1, 1, &x, &z) && x == SX && z == SZ, "a player 3.1 m off is not in the way");
        Vector2 edge1[1] = { { SX + 3.0f, SZ } };
        Check(!NetSim_SpawnSpot(&g_floor, SX, SZ, edge1, 1, &x, &z), "one at exactly 3 m is not in the way either");
        Vector2 close1[1] = { { SX + 2.9f, SZ } };
        Check(NetSim_SpawnSpot(&g_floor, SX, SZ, close1, 1, &x, &z) && Dist(x, z, close1[0]) > 2.9f + 0.01f, "one 2.9 m off is: the spot moves, to somewhere farther from them");
        Vector2 nanp[2] = { { NAN, 0.0f }, { 0.0f, INFINITY } };
        Check(!NetSim_SpawnSpot(&g_floor, SX, SZ, nanp, 2, &x, &z) && x == SX && z == SZ, "players at a NaN or infinite place are not counted");
        Vector2 mixed[2] = { { NAN, NAN }, { SX + 1.0f, SZ } };
        Check(NetSim_SpawnSpot(&g_floor, SX, SZ, mixed, 2, &x, &z), "(but a real one next to a NaN one still is)");
    }

    printf("the spot that is chosen\n");
    {
        Vector2 on[1] = { { SX, SZ } };                                  // someone standing on the start itself
        Check(NetSim_SpawnSpot(&g_floor, SX, SZ, on, 1, &x, &z) && Near(hypotf(x - SX, z - SZ), 4.5f, 0.001f), "with someone on the start, the spot is on the outer ring (4.5 m: as far as it goes)");
        Vector2 two[2] = { { SX, SZ }, { SX + 4.5f, SZ } };
        Check(NetSim_SpawnSpot(&g_floor, SX, SZ, two, 2, &x, &z), "with two, one is found");
        const float got = fminf(Dist(x, z, two[0]), Dist(x, z, two[1]));
        // the best of all the candidates, worked out here the long way
        float best = 0.0f;
        for (int r = 0; r < 3; ++r) for (int k = 0; k < 8; ++k) {
            static const float ring[3] = { 1.5f, 3.0f, 4.5f };
            const float a = (float)k * 0.78539816f + (float)r * 0.39269908f;
            const float cx = SX + cosf(a) * ring[r], cz = SZ + sinf(a) * ring[r];
            const float sc = fminf(Dist(cx, cz, two[0]), Dist(cx, cz, two[1]));
            if (sc > best) best = sc;
        }
        Check(Near(got, best, 0.02f), "and it is the farthest from the nearer of them of all the spots there are");
        Check(got > fminf(Dist(SX, SZ, two[0]), Dist(SX, SZ, two[1])), "which is better than staying at the start");
        Vector2 e[1] = { { SX + 0.5f, SZ } };
        NetSim_SpawnSpot(&g_floor, SX, SZ, e, 1, &x, &z);
        Check(x < SX - 2.0f, "someone just east of the start sends the new one to the west");
        Vector2 w[1] = { { SX - 0.5f, SZ } };
        NetSim_SpawnSpot(&g_floor, SX, SZ, w, 1, &x, &z);
        Check(x > SX + 2.0f, "and someone to the west, to the east");
        Vector2 n[1] = { { SX, SZ + 0.5f } };
        NetSim_SpawnSpot(&g_floor, SX, SZ, n, 1, &x, &z);
        Check(z < SZ - 2.0f, "south of the start sends them north, in the same way");
        Vector2 s[1] = { { SX, SZ - 0.5f } };
        NetSim_SpawnSpot(&g_floor, SX, SZ, s, 1, &x, &z);
        Check(z > SZ + 2.0f, "and the other way");
    }

    printf("walls\n");
    {
        Open();
        for (int tz = 1; tz < MAP_HEIGHT - 1; ++tz) { Wall(18, tz); Wall(19, tz); Wall(22, tz); Wall(23, tz); }   // walls either side leave a corridor of tiles 20 and 21 (x 39 to 43) running north and south
        // the start is in the middle of it at x = 41
        float sx = 41.0f, sz = 40.0f;
        Vector2 o[1] = { { sx, sz + 0.8f } };
        const int moved = NetSim_SpawnSpot(&g_floor, sx, sz, o, 1, &x, &z);
        Check(moved && Floor_Solid(&g_floor, 0, Floor_TileOfWorld(x), Floor_TileOfWorld(z)) == 0, "in a corridor the spot is on the floor");
        Check(z < sz - 1.0f && fabsf(x - sx) < 1.5f, "and along it, away from the other player");
        Open();
        for (int tz = 1; tz < MAP_HEIGHT - 1; ++tz) Wall(22, tz);                                     // a wall one tile thick, 3 m east of the start (x 43 to 45)
        Vector2 o2[1] = { { SX - 0.5f, SZ } };
        const int mv = NetSim_SpawnSpot(&g_floor, SX, SZ, o2, 1, &x, &z);
        Check(mv && x < 42.0f, "a spot on the far side of a wall is not one: it cannot be walked to, even where the floor beyond is clear");
        Check(Near(hypotf(x - SX, z - SZ), 4.5f, 0.05f) || hypotf(x - SX, z - SZ) > 2.5f, "(the best one on this side is still taken, as far out as it can be)");
        Open();
        Wall(21, 20);                                                                                // a single pillar tile 2 m east of the start (x 41 to 43 wide, z 39 to 41)
        Vector2 o3[1] = { { SX - 0.3f, SZ } };
        NetSim_SpawnSpot(&g_floor, SX, SZ, o3, 1, &x, &z);
        Check(!(x > 40.0f && fabsf(z - SZ) < 1.2f && x < 44.5f), "a spot in or just against a pillar is not one (the body is 0.6 m each way)");
        // nowhere to go: walled in
        Open();
        for (int tz = 18; tz <= 22; ++tz) for (int tx = 18; tx <= 22; ++tx) if (tx == 18 || tx == 22 || tz == 18 || tz == 22) Wall(tx, tz);   // a room of 3 x 3 tiles
        Vector2 o4[1] = { { SX + 0.2f, SZ } };
        NetSim_SpawnSpot(&g_floor, SX, SZ, o4, 1, &x, &z);
        Check(x > 35.0f && x < 45.0f && z > 35.0f && z < 45.0f, "in a small room the spot stays inside it");
    }

    printf("against the long way, on random floors\n");
    {
        int cases = 0, scoreWrong = 0, movedWrong = 0, illegal = 0, left = 0;
        for (int c = 0; c < 400; ++c) {
            Open();
            const int walls = 4 + (int)(Rnd() % 22u);                              // some wall tiles within three tiles of the start, never on or next to the start's own
            for (int w = 0; w < walls; ++w) {
                const int tx = 20 + (int)(Rnd() % 9u) - 4, tz = 20 + (int)(Rnd() % 9u) - 4;
                if (abs(tx - 20) <= 1 && abs(tz - 20) <= 1) continue;
                Wall(tx, tz);
            }
            Vector2 o[3]; const int n = 1 + (int)(Rnd() % 3u);
            for (int i = 0; i < n; ++i) { o[i].x = SX + Rf(-4.5f, 4.5f); o[i].y = SZ + Rf(-4.5f, 4.5f); }
            int leaves = 0;
            const float want = Brute(SX, SZ, o, n, &leaves);
            const int moved = NetSim_SpawnSpot(&g_floor, SX, SZ, o, n, &x, &z);
            ++cases; left += leaves;
            const float got = Nearest(o, n, x, z);
            if (fabsf(got - want) > 0.02f) ++scoreWrong;
            if ((moved != 0) != (leaves != 0)) ++movedWrong;
            if (!BodyClear(x, z) || (moved && !WalkClear(SX, SZ, x, z))) ++illegal;
        }
        Check(scoreWrong == 0, "the spot is as far from the nearest player as the best of all the legal ones, in every one of 400 random layouts");
        Check(movedWrong == 0, "and it says it left the start exactly when a better spot was there");
        Check(illegal == 0, "never in a wall, never across one");
        Check(left > 120 && left < cases, "(the layouts are a fair mix: the start is left in many of them and kept in some)");
    }

    printf("the numbers\n");
    {
        Open();
        Vector2 o[1] = { { SX + 0.3f, SZ } };
        float x1, z1;
        NetSim_SpawnSpot(&g_floor, SX, SZ, o, 1, &x1, &z1);
        Check(hypotf(x1 - SX, z1 - SZ) > 1.4f && hypotf(x1 - SX, z1 - SZ) <= 4.5f + 0.001f, "the spot is on one of the three rings (1.5, 3, 4.5 m)");
        Check(NET_SPAWN_CROWD == 3.0f, "(crowded means within 3 m)");
    }

    printf(g_failures ? "\nFAILED (%d failures)\n" : "\nALL PASSED (%d failures)\n", g_failures);
    return g_failures ? 1 : 0;
}
#endif
