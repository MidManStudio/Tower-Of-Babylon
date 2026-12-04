// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/testing.md, section "net_shoot_headless.c"
// ============================================================================
// Headless test of how a session's server judges a gun's shot (net_shoot.h, slice S3c): the ray against a creature's body (a vertical cylinder), and the
// whole judgement of a planned shot: the nearest body, piercing, the distance falloff, the range, walls, pellets, and the limits of the output.
// Inside a macro so mray's build, which compiles every .c file, does not pick up a second main().
// Build and run from the project root (the raylib sources are only read for their headers):
//   cc -O2 -std=c99 -DNET_SHOOT_HEADLESS_TEST -Isrc -Iraylib/src tests/net_shoot_headless.c src/net/net_shoot.c src/projectiles/projectile_config.c src/dungeon/dungeon_raycast.c src/dungeon/stair_collision.c -lm -o net_shoot_headless
#ifdef NET_SHOOT_HEADLESS_TEST
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/net/net_shoot.h"
#include "../src/dungeon/dungeon_raycast.h"

static int g_failures = 0, g_checks = 0;
static void Check(int ok, const char *what) { ++g_checks; printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }
static int Near(float a, float b, float eps) { return fabsf(a - b) < eps; }

static Vector3 V(float x, float y, float z) { return (Vector3){ x, y, z }; }
static Vector3 Unit(float x, float y, float z) { const float l = sqrtf(x * x + y * y + z * z); return V(x / l, y / l, z / l); }

static ProjectileConfig Cfg(void)
{
    ProjectileConfig c; memset(&c, 0, sizeof c);
    c.speedMin = c.speedMax = 50.0f; c.lifetime = 1.0f; c.maxRange = 50.0f; c.radius = 0.05f;
    c.falloffStart = 10.0f; c.falloffEnd = 30.0f; c.falloffMin = 0.5f;
    c.piercing = PIERCE_NONE; c.maxHits = 1;
    return c;
}
static ShotPlan Plan1(Vector3 origin, Vector3 dir)
{
    ShotPlan p; memset(&p, 0, sizeof p);
    p.origin = origin; p.n = 1; p.dir[0] = dir; p.speed[0] = 50.0f;
    return p;
}
static NetShootTarget Body(uint16_t id, float x, float z) { return (NetShootTarget){ id, V(x, 0.0f, z), 0.5f, 1.8f }; }

static FloorMap g_map;
static void BuildRoom(void)
{
    memset(&g_map, 0, sizeof g_map);
    g_map.w = MAP_WIDTH; g_map.h = MAP_HEIGHT;
    for (int z = 0; z < MAP_HEIGHT; ++z) for (int x = 0; x < MAP_WIDTH; ++x) g_map.grid[z][x].type = TILE_WALL;
    for (int z = 4; z <= 14; ++z) for (int x = 4; x <= 14; ++x) g_map.grid[z][x].type = TILE_FLOOR;
}

int main(void)
{
    printf("a ray against a body: a vertical cylinder\n");
    {
        float t = -1.0f;
        Check(NetShoot_RayCylinder(V(0, 0.9f, 0), V(0, 0, 1), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t) && Near(t, 9.5f, 1e-4f), "straight at the body: it is touched at the near edge of the circle, 9.5 m for a body 10 m away with radius 0.5");
        Check(NetShoot_RayCylinder(V(0.49f, 0.9f, 0), V(0, 0, 1), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t), "a ray 49 cm to the side just clips a body of radius 50 cm");
        Check(!NetShoot_RayCylinder(V(0.51f, 0.9f, 0), V(0, 0, 1), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t), "and one 51 cm to the side passes");
        Check(!NetShoot_RayCylinder(V(0, 0.9f, 0), V(0, 0, -1), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t), "a body behind the shooter is not hit");
        Check(NetShoot_RayCylinder(V(0, 1.79f, 0), V(0, 0, 1), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t) && !NetShoot_RayCylinder(V(0, 1.81f, 0), V(0, 0, 1), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t), "the body is as tall as it is: a ray at 1.79 m hits, one at 1.81 m goes over its head");
        Check(!NetShoot_RayCylinder(V(0, -0.01f, 0), V(0, 0, 1), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t), "and a ray below the feet goes under");
        Check(NetShoot_RayCylinder(V(0, 1.85f, 0), V(0, 0, 1), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.1f, &t) && NetShoot_RayCylinder(V(0.55f, 0.9f, 0), V(0, 0, 1), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.1f, &t), "the pellet's own radius grows the body: 10 cm of it makes the top 10 cm higher and the side 10 cm wider");
        Check(NetShoot_RayCylinder(V(0, -0.05f, 0), V(0, 0, 1), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.1f, &t) && !NetShoot_RayCylinder(V(0, -0.15f, 0), V(0, 0, 1), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.1f, &t), "the pellet's radius lowers the bottom too: a ray 5 cm under the feet hits with 10 cm of it, one 15 cm under does not");
        Check(NetShoot_RayCylinder(V(0, 0.9f, 10), V(0, 0, 1), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t) && Near(t, 0.0f, 1e-6f), "a ray that starts inside the body touches it at 0");
        Check(!NetShoot_RayCylinder(V(0, 0.9f, 0), V(0, 0, 1), 9.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t) && NetShoot_RayCylinder(V(0, 0.9f, 0), V(0, 0, 1), 9.51f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t), "a ray that is too short does not get there (9 m of 9.5), one just long enough does");
        {
            const Vector3 d = Unit(0, -0.35f, 1);
            Check(!NetShoot_RayCylinder(V(0, 3.0f, 0), d, 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t), "a ray coming down that is below the feet by the time it reaches the body misses it");
            const Vector3 d2 = Unit(0, -0.15f, 1);
            Check(NetShoot_RayCylinder(V(0, 3.0f, 0), d2, 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t) && t > 9.0f && t < 10.5f, "and a shallower one hits its side");
        }
        Check(NetShoot_RayCylinder(V(0, 5, 10), V(0, -1, 0), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t) && Near(t, 3.2f, 1e-4f) && !NetShoot_RayCylinder(V(0.8f, 5, 10), V(0, -1, 0), 50.0f, V(0, 0, 10), 0.5f, 1.8f, 0.0f, &t), "straight down onto a body hits its top (3.2 m from 5 m up to 1.8 m); beside it, it does not");
    }

    printf("judging a planned shot\n");
    {
        ProjectileConfig cfg = Cfg();
        NetShootHit hit[8];
        {
            ShotPlan p = Plan1(V(0, 0.9f, 0), V(0, 0, 1));
            NetShootTarget tg[1] = { Body(7, 0, 5) };
            const int n = NetShoot_Judge(NULL, &p, &cfg, 25.0f, tg, 1, hit, 8);
            Check(n == 1 && hit[0].id == 7 && hit[0].pellets == 1 && Near(hit[0].damage, 25.0f, 1e-3f), "one pellet at one body 5 m away: that body is hit for the full damage");
        }
        {
            ShotPlan p = Plan1(V(0, 0.9f, 0), V(0, 0, 1));
            NetShootTarget tg[2] = { Body(2, 0, 8), Body(1, 0, 5) };      // the far one first in the list
            const int n = NetShoot_Judge(NULL, &p, &cfg, 25.0f, tg, 2, hit, 8);
            Check(n == 1 && hit[0].id == 1, "two bodies in line: only the nearer is hit, whatever order they are listed in");
            cfg.piercing = PIERCE_PIERCER; cfg.maxHits = 2;
            const int n2 = NetShoot_Judge(NULL, &p, &cfg, 25.0f, tg, 2, hit, 8);
            Check(n2 == 2 && hit[0].id == 1 && hit[1].id == 2, "with a piercing config that may hit two, both are hit, nearest first");
            cfg.maxHits = 1;
            Check(NetShoot_Judge(NULL, &p, &cfg, 25.0f, tg, 2, hit, 8) == 1, "(and a piercing one that may hit only one hits one)");
            cfg = Cfg();
        }
        {
            ShotPlan p = Plan1(V(0, 0.9f, 0), V(0, 0, 1));
            NetShootTarget tg[1] = { Body(1, 0, 20.5f) };                  // touched at 20 m: halfway through the falloff, 10 to 30
            NetShoot_Judge(NULL, &p, &cfg, 25.0f, tg, 1, hit, 8);
            Check(Near(hit[0].damage, 25.0f * 0.75f, 0.05f), "damage fades with the distance flown: halfway through the falloff it is 75% (the config's falloff, to 50%)");
            NetShootTarget tg2[1] = { Body(1, 0, 9.0f) };
            NetShoot_Judge(NULL, &p, &cfg, 25.0f, tg2, 1, hit, 8);
            Check(Near(hit[0].damage, 25.0f, 1e-3f), "and inside the start of the falloff it is full");
        }
        {
            ShotPlan p = Plan1(V(0, 0.9f, 0), V(0, 0, 1));
            NetShootTarget far1[1] = { Body(1, 0, 60.0f) };
            Check(NetShoot_Judge(NULL, &p, &cfg, 25.0f, far1, 1, hit, 8) == 0, "a body beyond the config's range is not hit");
            ProjectileConfig brief = Cfg(); brief.lifetime = 0.2f;        // 50 m/s for 0.2 s: 10 m
            NetShootTarget farOnly[1] = { Body(1, 0, 12.0f) }, nearOnly[1] = { Body(2, 0, 8.0f) };
            Check(NetShoot_Judge(NULL, &p, &brief, 25.0f, farOnly, 1, hit, 8) == 0 && NetShoot_Judge(NULL, &p, &brief, 25.0f, nearOnly, 1, hit, 8) == 1, "a pellet's reach is what its speed covers in its lifetime when that is shorter than the range (10 m here: a body at 8 m is hit, one at 12 m not)");
            Check(NetShoot_Judge(NULL, &p, &cfg, 25.0f, farOnly, 1, hit, 8) == 1, "(the same body at 12 m is hit by a pellet that lives a second)");
        }
        {
            ShotPlan p; memset(&p, 0, sizeof p);
            p.origin = V(0, 0.9f, 0); p.n = 3;
            for (int i = 0; i < 3; ++i) { p.dir[i] = V(0, 0, 1); p.speed[i] = 50.0f; }
            NetShootTarget tg[1] = { Body(4, 0, 6) };
            const int n = NetShoot_Judge(NULL, &p, &cfg, 10.0f, tg, 1, hit, 8);
            Check(n == 1 && hit[0].pellets == 3 && Near(hit[0].damage, 30.0f, 1e-3f), "three pellets that all reach one body are one hit of three pellets: the damage is summed");
            p.dir[1] = V(1, 0, 0);                                           // one pellet goes off to the side
            const int n2 = NetShoot_Judge(NULL, &p, &cfg, 10.0f, tg, 1, hit, 8);
            Check(n2 == 1 && hit[0].pellets == 2 && Near(hit[0].damage, 20.0f, 1e-3f), "a pellet that misses adds nothing");
            NetShootTarget two[2] = { Body(4, 0, 6), Body(5, 6, 0) };
            const int n3 = NetShoot_Judge(NULL, &p, &cfg, 10.0f, two, 2, hit, 8);
            Check(n3 == 2 && hit[0].id == 4 && hit[0].pellets == 2 && hit[1].id == 5 && hit[1].pellets == 1, "pellets that reach two bodies are told per body, in the order they first hit");
            NetShootHit one[1];
            Check(NetShoot_Judge(NULL, &p, &cfg, 10.0f, two, 2, one, 1) == 1 && one[0].id == 4, "the output has a limit: with room for one, one is told");
        }
        {
            ShotPlan p = Plan1(V(0, 0.9f, 0), V(0, 0, 1));
            NetShootTarget tg[1] = { Body(1, 0, 5) };
            Check(NetShoot_Judge(NULL, NULL, &cfg, 25.0f, tg, 1, hit, 8) == 0 && NetShoot_Judge(NULL, &p, NULL, 25.0f, tg, 1, hit, 8) == 0 && NetShoot_Judge(NULL, &p, &cfg, 25.0f, NULL, 0, hit, 8) == 0 && NetShoot_Judge(NULL, &p, &cfg, 25.0f, tg, 1, hit, 0) == 0, "no plan, no config, no bodies or no room: nothing is hit and nothing breaks");
            ShotPlan none; memset(&none, 0, sizeof none);
            Check(NetShoot_Judge(NULL, &none, &cfg, 25.0f, tg, 1, hit, 8) == 0, "a plan with no pellets hits nothing");
        }
    }

    printf("walls end a pellet\n");
    {
        BuildRoom();
        ProjectileConfig cfg = Cfg();
        NetShootHit hit[4];
        const Vector3 o = V(18.0f, 1.0f, 18.0f), d = V(0, 0, 1);
        DungeonHit wh = { 0 };
        const int found = Dungeon_Raycast(&g_map, o, d, 50.0f, &wh) && wh.hit;
        Check(found && wh.t > 5.0f, "(set up: the wall at the end of the room is a few metres from the middle of it)");
        const float wt = wh.t;
        ShotPlan p = Plan1(o, d);
        NetShootTarget before[1] = { { 1, V(18.0f, 0.0f, 18.0f + wt - 1.5f), 0.5f, 1.8f } };
        NetShootTarget behind[1] = { { 2, V(18.0f, 0.0f, 18.0f + wt + 1.5f), 0.5f, 1.8f } };
        Check(NetShoot_Judge(&g_map, &p, &cfg, 25.0f, before, 1, hit, 4) == 1, "a body in front of the wall is hit");
        Check(NetShoot_Judge(&g_map, &p, &cfg, 25.0f, behind, 1, hit, 4) == 0, "and one behind it is not: a wall ends the pellet");
        Check(NetShoot_Judge(NULL, &p, &cfg, 25.0f, behind, 1, hit, 4) == 1, "(with no floor given the same body is hit: the wall is what stopped it)");
        NetShootTarget both[2] = { behind[0], before[0] };
        Check(NetShoot_Judge(&g_map, &p, &cfg, 25.0f, both, 2, hit, 4) == 1 && hit[0].id == 1, "with one each side of the wall, the one in front is the one hit");
        cfg.piercing = PIERCE_PIERCER; cfg.maxHits = 3;
        Check(NetShoot_Judge(&g_map, &p, &cfg, 25.0f, both, 2, hit, 4) == 1 && hit[0].id == 1, "even a piercing pellet does not go through a wall");
    }

    printf("\n%s (%d failures of %d checks)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_checks);
    return g_failures ? 1 : 0;
}
#endif
