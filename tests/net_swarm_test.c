// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/testing.md, section "net_swarm_test.c", and docs/swarm.md, "In a session"
// ============================================================================
// The worm swarm in a session (src/net/net_swarm.c): the server's rules (waking, hunting, bites, shots, blows, death), what the snapshot says
// of it, and the copy each screen crawls. The floor's ghouls are put out first, so only the swarm acts.
// Build and run from the project root (tests/gvex_check.sh builds it; the raylib sources are only read for their headers):
//   cc -O1 -std=c99 -DNET_SWARM_HEADLESS_TEST -DTOWER_GVEX=1 -Isrc -Iraylib/src -Ithird_party/flecs tests/net_swarm_test.c src/net/net_wire.c src/net/net_proto.c src/net/net_loopback.c src/net/net_move_sim.c src/net/net_server.c src/floor/floor_places.c src/net/net_floor.c src/floor/floor_game.c src/floor/floor_run.c src/floor/floor_config.c src/core/timers.c src/core/fixed_step.c src/sim/sim_events.c src/net/net_swarm.c src/net/net_spiders.c src/enemies/spider.c src/enemies/spider_ai.c src/swarm/swarm.c src/swarm/swarm_config.c src/inventory/torch_rules.c src/inventory/bag_rules.c src/inventory/inventory.c src/inventory/item_types.c src/inventory/item_load.c src/net/net_modes.c src/weapons/weapons.c src/net/net_vitals.c src/net/net_gear.c src/weapons/pickups.c src/net/net_vitals_load.c src/config/game_config.c src/config/config_baked.c src/config/mdix_doc.c src/config/mdix_web.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/flashlight/flashlight.c src/net/net_history.c src/net/net_client.c src/net/net_shoot.c src/net/net_shot.c src/weapons/gunfire_plan.c src/dungeon/dungeon_raycast.c src/gvex/gvex_world.c src/enemies/monsters_config.c third_party/flecs/tob_flecs.c src/player/player_controller.c src/dungeon/staircase.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -lpthread -o net_swarm_test
#ifdef NET_SWARM_HEADLESS_TEST
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "config/game_config.h"
#include "dungeon/dungeon_raycast.h"
#include "enemies/enemy_plan.h"
#include "gvex/gvex_world.h"
#include "inventory/item_types.h"
#include "net/net_client.h"
#include "net/net_gear.h"
#include "net/net_loopback.h"
#include "net/net_server.h"
#include "net/net_swarm.h"
#include "net/net_spiders.h"
#include "swarm/swarm_config.h"

void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCylinderEx(Vector3 a, Vector3 b, float r0, float r1, int sides, Color c) { (void)a; (void)b; (void)r0; (void)r1; (void)sides; (void)c; }
bool CheckObstacleCollision(Vector3 pos, float radius) { (void)pos; (void)radius; return false; }

static int g_failures = 0, g_checks = 0;
static void Check(int ok, const char *what) { ++g_checks; printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }

#define SEED  4242u
#define FLOOR 1
#define TICK_MS (1000.0 / 30.0)

static NetServer   g_s;
static NetLoopback g_lb[2];
static NetClient   g_cl[2];
static double      g_now, g_next;
static float       g_yaw[2];
static NetSwarmView g_view[2];
static bool        g_views;                  // Run also crawls each client's copy, 60 times a second

static NetCmd Idle(void *user, uint32_t tick) { (void)tick; return NetCmd_Make(0, 0, *(float *)user, 0, 0); }

static void KillGhouls(void) { for (int i = 0; i < NET_MAX_MONSTERS; ++i) GvexWorld_Damage(g_s.gvex, i, 1000000.0f); }

static void Step1ms(void)
{
    g_now += 1.0;
    for (int k = 0; k < 2; ++k) NetLoopback_Advance(&g_lb[k], g_now);
    NetServer_Poll(&g_s, g_now);
    for (int k = 0; k < 2; ++k) NetClient_Poll(&g_cl[k], g_now);
    if (g_now >= g_next) { g_next += TICK_MS; NetServer_Tick(&g_s, g_now); }
    for (int k = 0; k < 2; ++k) NetClient_Update(&g_cl[k], g_now, Idle, &g_yaw[k]);
}

static void UpdateViews(float dt)
{
    for (int k = 0; k < 2; ++k) {
        NetSwarmSeen seen;
        const bool there = NetClient_SwarmSeen(&g_cl[k], g_now, &seen);
        SwarmTarget prey;
        bool have = false;
        if (there && seen.target >= 0) {
            Vector3 pos = NetClient_ViewPos(&g_cl[k]); float yaw;
            have = seen.target == g_cl[k].id || NetClient_RemoteView(&g_cl[k], (uint8_t)seen.target, g_now, &pos, &yaw);
            prey = (SwarmTarget){ pos, g_cl[k].player.radius, g_cl[k].player.height, true };
        }
        NetSwarmView_Update(&g_view[k], &g_cl[k].map, g_cl[k].floorNumber, there ? &seen : NULL, have ? &prey : NULL, dt);
    }
}

static void Run(double ms)
{
    const double end = g_now + ms;
    double frame = g_now;
    while (g_now < end) {
        Step1ms();
        if (g_views && g_now >= frame) { frame += 1000.0 / 60.0; UpdateViews(1.0f / 60.0f); }
    }
}

// A server and two clients, both players in the game, the ghouls put out.
static void World(float latency, float jitter, float loss)
{
    g_now = 1000.0; g_next = g_now + TICK_MS; g_views = false;
    memset(g_yaw, 0, sizeof g_yaw);
    memset(g_view, 0, sizeof g_view);
    NetServer_Init(&g_s, SEED, FLOOR);
    for (int k = 0; k < 2; ++k) {
        NetLoopback_Init(&g_lb[k], 31u + (uint32_t)k);
        NetLinkCfg cfg = { latency, jitter, loss, 0.0f };
        NetLoopback_SetBoth(&g_lb[k], cfg);
        NetLoopback_Advance(&g_lb[k], g_now);
        NetServer_AddClient(&g_s, NetLoopback_End(&g_lb[k], 1), g_now);
        NetClient_Init(&g_cl[k], NetLoopback_End(&g_lb[k], 0), k == 0 ? "steve" : "brou", g_now);
    }
    KillGhouls();
    NetSpiders_Destroy(g_s.spiders); g_s.spiders = NULL;       // the Aracnids have their own test (net_spider_test.c)
    Run(1200.0);
}
static void Finish(void) { NetServer_Free(&g_s); }

// ---- driving the server by hand: one tick with a command of our own for each player, no client clock in the way --------------
static void Put(int slot, NetCmd c)
{
    NetServerClient *cl = &g_s.c[slot];
    const uint32_t t = g_s.tick + 1u;
    cl->ring[t % NET_INPUT_RING] = c; cl->ringTick[t % NET_INPUT_RING] = t; cl->ringHave[t % NET_INPUT_RING] = true;
}
static NetCmd Look(float yaw, float pitch, unsigned buttons) { return NetCmd_Make(0, 0, yaw, pitch, (uint16_t)buttons); }
static void TickWith(NetCmd a, NetCmd b)
{
    Put(0, a); Put(1, b);
    g_now += TICK_MS;
    NetServer_Tick(&g_s, g_now);
    for (int k = 0; k < 2; ++k) { NetLoopback_Advance(&g_lb[k], g_now); NetClient_Poll(&g_cl[k], g_now); }
}
static void Tick(void) { TickWith(Look(g_yaw[0], 0, 0), Look(g_yaw[1], 0, 0)); }

// ---- places ----------------------------------------------------------------------------------------------------------------
static bool Clear(Vector3 from, float x, float z)      // a player can stand at (x, z) and sees from there to `from`
{
    return !EnemyWalk_Blocked(&g_s.map, x, z, 0.45f) && EnemyWalk_LineOfSight(&g_s.map, (Vector3){ from.x, 0, from.z }, (Vector3){ x, 0, z });
}
static bool SpotNear(float dist, Vector3 *out)         // a standing spot about `dist` metres from the swarm's box, in sight of it
{
    const Vector3 core = g_s.swarm->s.core;
    for (float d = dist; d > dist - 1.5f; d -= 0.25f)
        for (int k = 0; k < 24; ++k) {
            const float a = (float)k * 6.2831853f / 24.0f, x = core.x + sinf(a) * d, z = core.z + cosf(a) * d;
            if (Clear(core, x, z)) { *out = (Vector3){ x, 0.0f, z }; return true; }
        }
    return false;
}
static void Place(int slot, Vector3 at)
{
    PlayerController *p = &g_s.c[slot].player;
    p->position.x = at.x; p->position.z = at.z; p->position.y = 0.0f;
    p->velocityY = 0.0f; p->moveVel = (Vector3){ 0, 0, 0 }; p->knock = (Vector3){ 0, 0, 0 };
}
static void Away(int slot)                              // out of the swarm's way and out of the game (not a target)
{
    g_s.c[slot].started = false; g_s.c[slot].startTick = 0;      // (a start tick would start them again)
}
static bool Walled(float x, float z, Vector3 to)       // a pellet from a player standing at (x, z) to `to` would hit a wall first (the shot's own raycast)
{
    Vector3 eye = { x, NetSim_ShotEye(&g_s.c[0].player).y, z };
    const float dx = to.x - eye.x, dy = to.y - eye.y, dz = to.z - eye.z, len = sqrtf(dx * dx + dy * dy + dz * dz);
    DungeonHit h = { 0 };
    return Dungeon_Raycast(&g_s.map, eye, (Vector3){ dx / len, dy / len, dz / len }, len, &h) && h.hit && h.t < len - 1.0f;
}
static float Total(int slot) { return g_s.c[slot].vit.hp + g_s.c[slot].vit.extra; }
static void Aim(int slot, Vector3 at, float *yaw, float *pitch)
{
    const Vector3 eye = NetSim_ShotEye(&g_s.c[slot].player);
    const float dx = at.x - eye.x, dz = at.z - eye.z;
    *yaw = atan2f(dx, dz); *pitch = atan2f(at.y - eye.y, sqrtf(dx * dx + dz * dz));
}
static void Pistol(int slot)
{
    Arsenal_Give(&g_s.c[slot].arsenal, WEAPON_PISTOL); Arsenal_Fill(&g_s.c[slot].arsenal, WEAPON_PISTOL, 12);
    g_s.c[slot].arsenal.current = WEAPON_PISTOL;
    for (int i = 0; i < 10; ++i) Tick();                 // (a gun just taken in hand is not up yet)
}
// One pull of the trigger at `at`, judged `viewLag` ticks back; returns the health the swarm lost over it and the half second after.
static float Shoot(Vector3 at, uint8_t viewLag)
{
    const float before = g_s.swarm->s.health;
    float yaw, pitch;
    g_s.c[0].player.yaw = 0.0f;
    Aim(0, at, &yaw, &pitch);
    NetCmd c = Look(yaw, pitch, NET_BTN_FIRE);
    c.viewLag = viewLag;
    TickWith(c, Look(0, 0, 0));
    for (int i = 0; i < 15; ++i) TickWith(Look(yaw, pitch, 0), Look(0, 0, 0));
    return before - g_s.swarm->s.health;
}
static void Shift(float dx, float dz)                   // moves the whole swarm, box and all
{
    Swarm *s = &g_s.swarm->s;
    for (int i = 0; i < s->count; ++i) { s->p[i].x += dx; s->p[i].z += dz; s->q[i].x += dx; s->q[i].z += dz; }
    s->core.x += dx; s->core.z += dz;
}
static float MeanGap(const Swarm *a, const Swarm *b)    // between the middles of two copies, on the floor plane
{
    float ax = 0, az = 0, bx = 0, bz = 0;
    for (int i = 0; i < a->count; ++i) { ax += a->p[i].x; az += a->p[i].z; }
    for (int i = 0; i < b->count; ++i) { bx += b->p[i].x; bz += b->p[i].z; }
    return hypotf(ax / (float)a->count - bx / (float)b->count, az / (float)a->count - bz / (float)b->count);
}

int main(void)
{
    Items_Register();
    GameConfig_LoadBaked();
    const SwarmConfig *cfg = SwarmConfig_Get();
    Vector3 spot;

    printf("the server's swarm\n");
    {
        World(0, 0, 0);
        static Swarm own;
        Check(g_s.swarm != NULL && g_s.swarm->s.state == SWARM_ASLEEP && g_s.swarm->s.health == cfg->coreHealth, "a server's floor has its swarm, asleep and at full health");
        Check(Swarm_SpawnForFloor(&own, cfg, &g_s.map, FLOOR) && MeanGap(&own, &g_s.swarm->s) < 0.6f, "where single play's rule puts it (the floor's own seed)");
        NetSwarm *none = NetSwarm_Create(&g_s.map, cfg->firstFloor - 1);
        Check(none == NULL, "a floor before first_floor has none");
        NetSwarm_Destroy(none);
        NetSwarmSeen seen;
        Check(NetClient_SwarmSeen(&g_cl[0], g_now, &seen) && seen.state == NET_SWARM_ASLEEP && seen.target == -1 && seen.health > 0.999f
              && hypotf(seen.x - g_s.swarm->s.core.x, seen.z - g_s.swarm->s.core.z) < 0.05f && fabsf(seen.y - g_s.swarm->s.core.y) < 0.05f,
              "a screen is told: asleep, unhurt, hunting nobody, its box where the server's is");
        Finish();
        Check(g_s.swarm == NULL, "freeing the server gives the swarm up (the sanitizer says whether all of it)");
    }

    printf("waking and hunting\n");
    {
        World(0, 0, 0);
        const bool found = SpotNear(9.0f, &spot);
        Check(found, "(set up: a spot 9 m from the swarm in sight of it)");
        Place(0, spot); Away(1);
        const float d0 = hypotf(g_s.swarm->s.core.x - spot.x, g_s.swarm->s.core.z - spot.z);
        for (int i = 0; i < 30; ++i) Tick();
        const float d1 = hypotf(g_s.swarm->s.core.x - spot.x, g_s.swarm->s.core.z - spot.z);
        Check(g_s.swarm->s.state == SWARM_HUNTING && g_s.swarm->target == 0 && d1 < d0 - 1.0f, "a player near by wakes it, and it comes for them");
        NetSwarmSeen seen;
        Check(NetClient_SwarmSeen(&g_cl[0], g_now, &seen) && seen.state == NET_SWARM_HUNTING && seen.target == 0, "a screen is told it hunts, and whom");
        NetVitals_Damage(&g_s.c[0].vit, VitalsConfig_Get(), 100000.0f);      // down, the proper way: with the time to bleed out
        for (int i = 0; i < 3; ++i) Tick();
        Check(g_s.swarm->target == -1, "a downed player is not hunted");
        {
            for (int i = 0; i < 30; ++i) Tick();                                 // (the last blow's shove dies away: they lie still)
            const Vector3 me = g_s.c[0].player.position;
            const float rad = g_s.c[0].player.radius + cfg->dotRadius * 0.6f;
            Shift(me.x - g_s.swarm->s.p[5].x, me.z - g_s.swarm->s.p[5].z);    // the heap put on top of them, a dot right where they are
            for (int i = 0; i < 6; ++i) Tick();
            int inside = 0;
            for (int i = 0; i < g_s.swarm->s.count; ++i) if (hypotf(g_s.swarm->s.p[i].x - me.x, g_s.swarm->s.p[i].z - me.z) < rad - cfg->dotRadius) ++inside;
            Check(g_s.c[0].vit.status == NETV_DOWNED, "(set up: still down, not yet bled out)");
            Check(inside == 0, "but the dots are still kept out of their body, as single play keeps them out of a dead player");
            g_s.c[0].vit.status = NETV_AUDIENCE;
            Shift(me.x - g_s.swarm->s.p[5].x, me.z - g_s.swarm->s.p[5].z);
            Tick();
            inside = 0;
            for (int i = 0; i < g_s.swarm->s.count; ++i) if (hypotf(g_s.swarm->s.p[i].x - me.x, g_s.swarm->s.p[i].z - me.z) < rad - cfg->dotRadius) ++inside;
            Check(inside > 0, "and there is no body where someone of the audience was");
        }
        Finish();
    }

    printf("which player\n");
    {
        static NetSwarm w;
        World(0, 0, 0);
        w = *g_s.swarm;
        const Vector3 c = w.s.core;
        SwarmTarget t[NET_MAX_PLAYERS];
        memset(t, 0, sizeof t);
        t[0] = (SwarmTarget){ { c.x + 10.0f, 0, c.z }, 0.4f, 1.8f, true };
        t[1] = (SwarmTarget){ { c.x - 12.0f, 0, c.z }, 0.4f, 1.8f, true };
        NetSwarm_Step(&w, NET_TICK_SECS, NULL, t);
        Check(w.target == 0, "the nearest");
        t[1].pos.x = w.s.core.x - (fabsf(t[0].pos.x - w.s.core.x) - 0.5f * NET_SWARM_HOLD);
        NetSwarm_Step(&w, NET_TICK_SECS, NULL, t);
        Check(w.target == 0, "another who is only a little nearer does not turn it");
        t[1].pos.x = w.s.core.x - (fabsf(t[0].pos.x - w.s.core.x) - 2.0f * NET_SWARM_HOLD);
        NetSwarm_Step(&w, NET_TICK_SECS, NULL, t);
        Check(w.target == 1, "one well nearer does");
        t[1].alive = false;
        NetSwarm_Step(&w, NET_TICK_SECS, NULL, t);
        Check(w.target == 0, "and when that one is gone it takes the other");
        t[0].alive = false;
        NetSwarm_Step(&w, NET_TICK_SECS, NULL, t);
        Check(w.target == -1, "with nobody up it hunts nobody");
        Finish();
    }

    printf("bites\n");
    {
        World(0, 0, 0);
        SpotNear(5.0f, &spot);
        Away(1);
        int hits = 0, gap = 1000, last = -1000; float worst = 0.0f;
        for (int i = 0; i < 300; ++i) {                              // ten seconds, the player held where they stand
            Place(0, spot);
            g_s.c[0].vit.hp = 100.0f; g_s.c[0].vit.extra = 0.0f;
            Tick();
            const float lost = 100.0f - Total(0);
            if (lost > 0.01f) { ++hits; if (i - last < gap) gap = i - last; last = i; if (lost > worst) worst = lost; }
        }
        Check(hits >= 3 && worst <= cfg->biteCap + 0.01f && worst >= cfg->biteDamage - 0.01f, "it reaches a player who stands still and bites, never more than the cap");
        Check(gap >= (int)(PLAYER_HIT_GRACE_SECS * 30.0f), "bites wait for the grace after the last blow, as every blow does");
        Place(0, spot);
        g_s.c[0].cheat = NET_CHEAT_GOD; g_s.c[0].vit.hp = 100.0f;
        for (int i = 0; i < 90; ++i) { Place(0, spot); Tick(); }
        Check(Total(0) > 99.99f, "nothing under god mode");
        g_s.c[0].cheat = 0; g_s.c[0].shieldT = 100.0f;
        for (int i = 0; i < 90; ++i) { Place(0, spot); Tick(); }
        Check(Total(0) > 99.99f, "nor under a respawn's protection");
        g_s.c[0].shieldT = 0.0f;
        g_s.c[1].started = true;                                     // the second player in the same place
        bool a = false, b = false;
        for (int i = 0; i < 120; ++i) {
            Place(0, spot); Place(1, spot);
            g_s.c[0].vit.hp = g_s.c[1].vit.hp = 100.0f;
            Tick();
            a = a || Total(0) < 99.9f; b = b || Total(1) < 99.9f;
        }
        Check(a && b, "both players it is on are bitten, each on their own clock");
        Finish();
    }

    printf("shots\n");
    {
        World(0, 0, 0);
        SpotNear(8.0f, &spot);
        Place(0, spot); Away(1); Pistol(0);
        g_s.c[0].cheat = NET_CHEAT_GOD;
        const uint8_t marks = g_s.c[0].hitSeq;
        const float lost = Shoot(g_s.swarm->s.core, 0);
        Check(lost > 0.0f && lost <= Weapon_Def(WEAPON_PISTOL)->damage + 0.01f && g_s.c[0].hitSeq != marks, "a shot into the box hurts it and marks a hit");
        NetSwarmSeen seen;
        Check(NetClient_SwarmSeen(&g_cl[0], g_now, &seen) && seen.health < 0.999f && seen.health > 0.0f, "and a screen is told it is hurt");
        Vector3 over = g_s.swarm->s.core; over.y += 2.0f;
        Place(0, spot);
        Check(Shoot(over, 0) == 0.0f, "a shot over the box does nothing");

        // Lag compensation: the swarm jumps aside; a shot at where it was lands only when the shooter's screen was that far back.
        SpotNear(8.0f, &spot); Place(0, spot);
        for (int i = 0; i < 40; ++i) Tick();
        const Vector3 was = g_s.swarm->s.core;
        const float side = atan2f(was.x - spot.x, was.z - spot.z) + 1.5708f;
        Shift(sinf(side) * 4.0f, cosf(side) * 4.0f);
        Place(0, spot);
        const float late = Shoot(was, 4);
        Check(late > 0.0f, "judged four ticks back, a shot at where it was lands");
        for (int i = 0; i < 40; ++i) Tick();
        const Vector3 there = g_s.swarm->s.core;
        const float side2 = atan2f(there.x - spot.x, there.z - spot.z) + 1.5708f;
        Shift(sinf(side2) * 4.0f, cosf(side2) * 4.0f);
        Place(0, spot);
        Check(Shoot(there, 0) == 0.0f, "judged now, the same kind of shot misses");

        // A wall between: no shot reaches it.
        const Vector3 core = g_s.swarm->s.core;
        Vector3 hidden = core; bool hid = false;
        for (float d = 4.0f; d < 16.0f && !hid; d += 0.5f)
            for (int k = 0; k < 48 && !hid; ++k) {
                const float an = (float)k * 6.2831853f / 48.0f, x = core.x + sinf(an) * d, z = core.z + cosf(an) * d;
                if (!EnemyWalk_Blocked(&g_s.map, x, z, 0.45f) && Walled(x, z, core)) { hidden = (Vector3){ x, 0, z }; hid = true; }
            }
        Check(hid, "(set up: a spot with a wall between it and the box)");
        Place(0, hidden);
        Check(Shoot(g_s.swarm->s.core, 0) == 0.0f, "a shot does not go through a wall to it");
        Finish();
    }

    printf("blows, death and the cheat\n");
    {
        World(0, 0, 0);
        Away(1);
        g_s.c[0].cheat = NET_CHEAT_GOD;
        const Vector3 c = g_s.swarm->s.core;
        bool stood = false;
        for (int k = 0; k < 16 && !stood; ++k) {
            const float a = (float)k * 6.2831853f / 16.0f;
            if (Clear(c, c.x + sinf(a) * 1.1f, c.z + cosf(a) * 1.1f)) { spot = (Vector3){ c.x + sinf(a) * 1.1f, 0, c.z + cosf(a) * 1.1f }; stood = true; }
        }
        Check(stood, "(set up: a spot at arm's length)");
        const float before = g_s.swarm->s.health;
        for (int i = 0; i < 30; ++i) {
            Place(0, spot);
            float yaw, pitch; Aim(0, g_s.swarm->s.core, &yaw, &pitch);
            TickWith(Look(yaw, 0, i == 0 ? NET_BTN_FIRE : 0), Look(0, 0, 0));
        }
        Check(before - g_s.swarm->s.health > 0.0f && before - g_s.swarm->s.health <= Weapon_Def(WEAPON_HANDS)->damage + 0.01f, "a punch at the box lands once");
        const uint8_t kills = g_s.c[0].killSeq;
        g_s.swarm->s.health = 1.0f;
        Pistol(0);
        SpotNear(6.0f, &spot); Place(0, spot);
        Shoot(g_s.swarm->s.core, 0);
        Check(g_s.swarm->s.state == SWARM_DEAD && g_s.c[0].killSeq != kills, "the last of its health kills it, and marks a kill");
        NetSwarmSeen seen;
        Check(NetClient_SwarmSeen(&g_cl[0], g_now, &seen) && seen.state == NET_SWARM_DEAD && seen.health == 0.0f, "a screen is told it is dead");
        for (int i = 0; i < (int)(cfg->deathSecs * 30.0f) + 10; ++i) Tick();
        Check(g_s.swarm->s.state == SWARM_NONE && !NetClient_SwarmSeen(&g_cl[0], g_now, &seen), "and after death_secs there is nothing more to tell");
        Finish();
        World(0, 0, 0);
        g_s.cheats = true;
        Check(NetServer_Cheat(&g_s, 0, CHEAT_KILL_ALL) && g_s.swarm->s.state == SWARM_DEAD, "KILL ALL takes the swarm too, as in single play");
        Finish();
    }

    printf("each screen's copy (100 ms of lag, jitter, loss)\n");
    {
        World(50.0f, 15.0f, 0.03f);
        const bool found = SpotNear(12.0f, &spot);
        Check(found, "(set up: a spot 12 m from the swarm)");
        g_s.c[0].cheat = g_s.c[1].cheat = NET_CHEAT_GOD;
        g_views = true;
        Run(500.0);
        Check(g_view[0].made && g_view[0].s.state == SWARM_ASLEEP && g_view[1].made && MeanGap(&g_view[0].s, &g_s.swarm->s) < 0.6f, "each screen makes its copy where the server's lies, asleep");
        Place(0, spot); Place(1, spot);
        float worst = 0.0f;
        for (int i = 0; i < 40; ++i) {
            Run(100.0);
            for (int k = 0; k < 2; ++k) { const float g = MeanGap(&g_view[k].s, &g_s.swarm->s); if (g > worst) worst = g; }
        }
        printf("    (the copies were never more than %.2f m from the server's middle)\n", worst);
        Check(g_view[0].s.state == SWARM_HUNTING && g_view[1].s.state == SWARM_HUNTING && worst < 1.2f, "hunting, the copies stay with the server's");
        Check(hypotf(g_view[0].s.core.x - g_s.swarm->s.core.x, g_view[0].s.core.z - g_s.swarm->s.core.z) < 0.8f, "and the box is drawn where the server told");

        static NetSwarmView late;                                   // a screen that starts looking now
        memset(&late, 0, sizeof late);
        NetSwarmSeen seen;
        const bool there = NetClient_SwarmSeen(&g_cl[0], g_now, &seen);
        static Swarm start;
        Swarm_SpawnForFloor(&start, cfg, &g_s.map, FLOOR);
        Check(there && MeanGap(&start, &g_s.swarm->s) > NET_SWARM_SNAP, "(set up: the swarm has gone well past where it began)");
        NetSwarmView_Update(&late, &g_cl[0].map, FLOOR, &seen, NULL, 1.0f / 60.0f);
        Check(late.made && MeanGap(&late.s, &g_s.swarm->s) < 1.5f, "a copy made late is put where the server's is, at once");
        NetSwarmView_Update(&late, &g_cl[0].map, FLOOR, NULL, NULL, 1.0f / 60.0f);
        Check(!late.made && late.s.state == SWARM_NONE, "told of none, the copy is cleared");

        {   // the copy takes its word from the server, not from what is near it
            static NetSwarmView v;
            memset(&v, 0, sizeof v);
            NetSwarmSeen quiet = { NET_SWARM_ASLEEP, -1, 1.0f, start.core.x, start.core.y, start.core.z };
            const SwarmTarget near = { { start.core.x + 1.0f, 0, start.core.z }, 0.35f, 1.8f, true };
            for (int i = 0; i < 30; ++i) NetSwarmView_Update(&v, &g_cl[0].map, FLOOR, &quiet, &near, NET_TICK_SECS);
            Check(v.s.state == SWARM_ASLEEP && MeanGap(&v.s, &start) < 0.5f, "a copy does not wake or crawl while the server says asleep, however near a player is");
            quiet.x += 1.5f;
            NetSwarmView_Update(&v, &g_cl[0].map, FLOOR, &quiet, NULL, NET_TICK_SECS);
            Check(fabsf(v.s.core.x - quiet.x) < 1e-4f && fabsf(v.s.core.z - quiet.z) < 1e-4f, "its box is exactly where the server says");
        }

        NetSwarm_Damage(g_s.swarm, 1000000.0f);
        Run(300.0);
        NetSwarmSeen news;
        Check(NetClient_SwarmSeen(&g_cl[0], g_now, &news) && news.state == NET_SWARM_DEAD, "a screen hears of it within a third of a second, at 100 ms of lag");
        Run(500.0);
        Check(g_view[0].s.state == SWARM_DEAD && g_view[1].s.state == SWARM_DEAD, "the server's dies: the copies go limp");
        Run((double)cfg->deathSecs * 1000.0 + 800.0);
        Check(g_view[0].s.state == SWARM_NONE && g_view[1].s.state == SWARM_NONE, "and are gone");
        Finish();
    }

    printf("the wire\n");
    {
        NetMsg m; memset(&m, 0, sizeof m);
        m.kind = NET_MSG_SNAPSHOT; m.u.snap.nSwarm = 1;
        m.u.snap.swarm = (NetSwarmRec){ NET_SWARM_FLAGS(NET_SWARM_HUNTING, 4), 200, 25599, 45, -3 };
        uint8_t buf[NET_MTU];
        const size_t n = NetProto_Encode(&m, buf, sizeof buf);
        NetMsg back;
        Check(n > 0 && NetProto_Decode(buf, n, &back) && back.u.snap.nSwarm == 1 && back.u.snap.swarm.flags == m.u.snap.swarm.flags && back.u.snap.swarm.health == 200
              && back.u.snap.swarm.px == 25599 && back.u.snap.swarm.py == 45 && back.u.snap.swarm.pz == -3, "the swarm's record comes back as it went");
        uint8_t bad[NET_MTU];
        const size_t flagsAt = n - 23, countAt = n - 24;         // (after it: the Aracnids' count, 0 here, and the floor's 14 bytes)
        memcpy(bad, buf, n); bad[flagsAt] = NET_SWARM_FLAGS(0, 0);
        Check(!NetProto_Decode(bad, n, &back), "a state of none is refused");
        memcpy(bad, buf, n); bad[flagsAt] = NET_SWARM_FLAGS(NET_SWARM_HUNTING, 5);
        Check(!NetProto_Decode(bad, n, &back), "so is a hunted player who cannot exist");
        memcpy(bad, buf, n); bad[flagsAt] |= 0x20;
        Check(!NetProto_Decode(bad, n, &back), "and a bit that means nothing");
        memcpy(bad, buf, n); bad[countAt] = 2;
        Check(!NetProto_Decode(bad, n, &back) && !NetProto_Decode(buf, n - 1, &back), "and a count of two, or a record cut short");
    }

    printf("\n%s (%d failure%s of %d checks)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s", g_checks);
    return g_failures ? 1 : 0;
}
#endif
