// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/testing.md, section "net_spider_test.c", and docs/enemies.md, "net_spiders.h and net_spiders.c"
// ============================================================================
// The Aracnids in a session (src/net/net_spiders.c over spider.c and spider_ai.c): whom they hunt and bite among several players, shots and blows
// (lag compensation), death, what the snapshot says, and the copies each screen moves. The floor's ghouls and worm swarm are put out first.
// Build and run from the project root (tests/gvex_check.sh builds it; the raylib sources are only read for their headers):
//   cc -O1 -std=c99 -DNET_SPIDER_HEADLESS_TEST -DTOWER_GVEX=1 -Isrc -Iraylib/src -Ithird_party/flecs tests/net_spider_test.c src/net/net_wire.c src/net/net_proto.c src/net/net_loopback.c src/net/net_move_sim.c src/net/net_server.c src/floor/floor_places.c src/net/net_floor.c src/floor/floor_game.c src/floor/floor_run.c src/floor/floor_config.c src/core/timers.c src/core/fixed_step.c src/sim/sim_events.c src/net/net_swarm.c src/net/net_spiders.c src/enemies/spider.c src/enemies/spider_ai.c src/swarm/swarm.c src/swarm/swarm_config.c src/inventory/torch_rules.c src/inventory/bag_rules.c src/inventory/inventory.c src/inventory/item_types.c src/inventory/item_load.c src/net/net_modes.c src/weapons/weapons.c src/net/net_vitals.c src/net/net_gear.c src/weapons/pickups.c src/net/net_vitals_load.c src/config/game_config.c src/config/config_baked.c src/config/mdix_doc.c src/config/mdix_web.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/flashlight/flashlight.c src/net/net_history.c src/net/net_client.c src/net/net_shoot.c src/net/net_shot.c src/weapons/gunfire_plan.c src/dungeon/dungeon_raycast.c src/gvex/gvex_world.c src/enemies/monsters_config.c third_party/flecs/tob_flecs.c src/player/player_controller.c src/dungeon/staircase.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -lpthread -o net_spider_test
#ifdef NET_SPIDER_HEADLESS_TEST
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "config/game_config.h"
#include "dungeon/dungeon_raycast.h"
#include "enemies/enemy_plan.h"
#include "enemies/monsters_config.h"
#include "gvex/gvex_world.h"
#include "inventory/item_types.h"
#include "net/net_client.h"
#include "net/net_gear.h"
#include "net/net_loopback.h"
#include "net/net_server.h"
#include "net/net_spiders.h"
#include "net/net_swarm.h"
#include "projectiles/projectile_config.h"

void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCylinderEx(Vector3 a, Vector3 b, float r0, float r1, int sides, Color c) { (void)a; (void)b; (void)r0; (void)r1; (void)sides; (void)c; }
void DrawSphereEx(Vector3 c, float r, int rings, int slices, Color k) { (void)c; (void)r; (void)rings; (void)slices; (void)k; }
double GetTime(void) { return 0.0; }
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
static NetSpidersView g_view[2];
static bool        g_views;

static NetCmd Idle(void *user, uint32_t tick) { (void)tick; return NetCmd_Make(0, 0, *(float *)user, 0, 0); }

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
        NetSpiderSeen seen[NET_SPIDERS_SENT];
        const int n = NetClient_SpidersSeen(&g_cl[k], g_now, seen, NET_SPIDERS_SENT);
        NetSpidersView_Update(&g_view[k], &g_cl[k].map, seen, n, dt);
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

// A server and two clients, both players in the game, the ghouls and the worm swarm put out.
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
    for (int i = 0; i < NET_MAX_MONSTERS; ++i) GvexWorld_Damage(g_s.gvex, i, 1000000.0f);
    NetSwarm_Destroy(g_s.swarm); g_s.swarm = NULL;
    Run(1200.0);
}
static void Finish(void) { NetServer_Free(&g_s); }

// ---- driving the server by hand: one tick with a command of our own for each player ------------------------------------------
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
static bool Open(float x, float z) { return !EnemyWalk_Blocked(&g_s.map, x, z, 0.8f); }
static bool Sight(Vector3 a, Vector3 b) { return EnemyWalk_LineOfSight(&g_s.map, (Vector3){ a.x, 0, a.z }, (Vector3){ b.x, 0, b.z }); }
static Vector3 Start(void) { return g_s.c[0].player.position; }
static bool SpotFrom(Vector3 from, float dist, Vector3 *out)       // open floor about `dist` metres from `from`, in sight of it
{
    for (float d = dist; d > dist - 1.5f; d -= 0.25f)
        for (int k = 0; k < 24; ++k) {
            const float a = (float)k * 6.2831853f / 24.0f, x = from.x + sinf(a) * d, z = from.z + cosf(a) * d;
            if (Open(x, z) && Sight(from, (Vector3){ x, 0, z })) { *out = (Vector3){ x, 0.0f, z }; return true; }
        }
    return false;
}
static void Place(int slot, Vector3 at)
{
    PlayerController *p = &g_s.c[slot].player;
    p->position.x = at.x; p->position.z = at.z; p->position.y = 0.0f;
    p->velocityY = 0.0f; p->moveVel = (Vector3){ 0, 0, 0 }; p->knock = (Vector3){ 0, 0, 0 };
}
static void Away(int slot) { g_s.c[slot].started = false; g_s.c[slot].startTick = 0; }
static Spider *Sp(void) { return &g_s.spiders->pack.s[0]; }
// The one spider, on the floor at `at`, facing `toward`.
static void SpiderAt(Vector3 at, Vector3 toward)
{
    SpiderPack_Clear(&g_s.spiders->pack);
    SpiderPack_Place(&g_s.spiders->pack, &g_s.map, 0, (Vector3){ at.x, 0.0f, at.z }, (Vector3){ 0, 1, 0 }, (Vector3){ toward.x - at.x, 0.0f, toward.z - at.z }, FLOOR);
}
static float Flat(Vector3 a, Vector3 b) { return hypotf(a.x - b.x, a.z - b.z); }
static float Total(int slot) { return g_s.c[slot].vit.hp + g_s.c[slot].vit.extra; }
static void Heal(int slot) { g_s.c[slot].vit.hp = 100.0f; g_s.c[slot].vit.extra = 0.0f; }
static void Aim(int slot, Vector3 at, float *yaw, float *pitch)
{
    const Vector3 eye = NetSim_ShotEye(&g_s.c[slot].player);
    const float dx = at.x - eye.x, dz = at.z - eye.z;
    *yaw = atan2f(dx, dz); *pitch = atan2f(at.y - eye.y, sqrtf(dx * dx + dz * dz));
}
static void Pistol(void)
{
    Arsenal_Give(&g_s.c[0].arsenal, WEAPON_PISTOL); Arsenal_Fill(&g_s.c[0].arsenal, WEAPON_PISTOL, 12);
    g_s.c[0].arsenal.current = WEAPON_PISTOL;
    for (int i = 0; i < 10; ++i) Tick();
}
// The spider held still where it is for the length of a shot (its body where it was put), so a check aims at a thing that does not walk off.
static Spider g_held;
static void Hold(void) { const float hp = Sp()->health.hp; const bool on = Sp()->active; *Sp() = g_held; Sp()->health.hp = hp; Sp()->active = on; Sp()->health.isAlive = on; }
static float Shoot(Vector3 at, uint8_t viewLag)
{
    const float before = Sp()->health.hp;
    float yaw, pitch;
    Aim(0, at, &yaw, &pitch);
    NetCmd c = Look(yaw, pitch, NET_BTN_FIRE);
    c.viewLag = viewLag;
    TickWith(c, Look(0, 0, 0));
    for (int i = 0; i < 12; ++i) { Hold(); TickWith(Look(yaw, pitch, 0), Look(0, 0, 0)); }
    return before - (Sp()->active ? Sp()->health.hp : 0.0f);
}
static Vector3 Body(void) { Vector3 c[3]; float r[3]; Spider_BodySpheres(Sp(), c, r); return c[1]; }

int main(void)
{
    Items_Register();
    GameConfig_LoadBaked();
    const MonstersConfig *mc = MonstersConfig_Get();
    Vector3 spot;

    printf("the server's Aracnids\n");
    {
        World(0, 0, 0);
        static SpiderPack own;
        SpiderPack_Spawn(&own, &g_s.map, FLOOR);
        Check(g_s.spiders != NULL && SpiderPack_Count(&own) >= 1 && SpiderPack_Count(&g_s.spiders->pack) == SpiderPack_Count(&own), "the floor has as many as single play's rule gives");
        Check(Sp()->health.maxHp == mc->spiderHealth + mc->spiderHealthPerTier * (float)FLOOR && own.s[0].health.maxHp == Sp()->health.maxHp, "with the floor's health");
        NetSpiderSeen seen[NET_SPIDERS_SENT];
        const int n = NetClient_SpidersSeen(&g_cl[0], g_now, seen, NET_SPIDERS_SENT);
        Check(n == SpiderPack_Count(&g_s.spiders->pack) && seen[0].id == 0 && Flat((Vector3){ seen[0].x, 0, seen[0].z }, Sp()->pos) < 0.3f && fabsf(seen[0].y - Sp()->pos.y) < 0.3f
              && seen[0].health > 0.99f && fabsf(seen[0].ux - Sp()->up.x) < 0.05f && fabsf(seen[0].uy - Sp()->up.y) < 0.05f && fabsf(seen[0].uz - Sp()->up.z) < 0.05f,
              "a screen is told where each is, how it stands and that it is unhurt");
        Finish();
        Check(g_s.spiders == NULL, "freeing the server gives them up (the sanitizer says whether all of it)");
    }

    printf("hunting\n");
    {
        World(0, 0, 0);
        const Vector3 me = Start();
        Check(SpotFrom(me, 10.0f, &spot), "(set up: open floor 10 m from the start, in sight)");
        SpiderAt(spot, me); Away(1);
        g_s.c[0].cheat = NET_CHEAT_GOD;
        for (int i = 0; i < 150; ++i) { Place(0, me); Tick(); }
        Check(g_s.spiders->pack.after[0] == 0 && Flat(Sp()->pos, me) < 3.0f, "it hunts the player it hears and comes for them");
        g_s.c[0].vit.status = NETV_AUDIENCE;
        Tick();
        Check(g_s.spiders->pack.after[0] == -1, "someone out of the game is not hunted");
        Finish();
    }

    printf("which player\n");
    {
        World(0, 0, 0);
        static SpiderPack p;
        const Vector3 me = Start();
        Vector3 at; Check(SpotFrom(me, 8.0f, &at), "(set up: a place for it)");
        SpiderPack_Clear(&p);
        SpiderPack_Place(&p, &g_s.map, 0, at, (Vector3){ 0, 1, 0 }, (Vector3){ 1, 0, 0 }, FLOOR);
        SpiderPrey prey[2] = { { me, 1.8f, 30.0f, true, false }, { { at.x, 0, at.z }, 1.8f, 30.0f, true, false } };
        prey[1].pos = me;
        SpiderPack_Update(&p, NET_TICK_SECS, &g_s.map, prey, 2);
        const int first = p.after[0];
        SpiderPrey nearer[2] = { { me, 1.8f, 30.0f, true, false }, { me, 1.8f, 30.0f, true, false } };
        nearer[0].pos = me; nearer[1].pos = (Vector3){ p.s[0].pos.x, 0, p.s[0].pos.z };
        SpiderPack_Update(&p, NET_TICK_SECS, &g_s.map, nearer, 2);
        Check(first == 0 && p.after[0] == 1, "the one the fewest steps away: it turns to one who comes much nearer");
        SpiderPrey level[2] = { nearer[1], nearer[1] };
        SpiderPack_Update(&p, NET_TICK_SECS, &g_s.map, level, 2);
        Check(p.after[0] == 1, "and stays with it when another is only as near");
        SpiderPrey downed[2] = { { me, 1.8f, 30.0f, true, false }, nearer[1] };
        downed[1].downed = true;
        SpiderPack_Update(&p, NET_TICK_SECS, &g_s.map, downed, 2);
        Check(p.after[0] == 0, "the standing come before the downed");
        downed[0].present = false;
        SpiderPack_Update(&p, NET_TICK_SECS, &g_s.map, downed, 2);
        Check(p.after[0] == 1, "when only the downed are left it goes for them");
        {   // noise: a player more than 12 steps off is noticed only when loud enough
            SpiderPrey loud = { me, 1.8f, 60.0f, true, false };
            SpiderPack_Place(&p, &g_s.map, 0, at, (Vector3){ 0, 1, 0 }, (Vector3){ 1, 0, 0 }, FLOOR);
            SpiderPack_Update(&p, NET_TICK_SECS, &g_s.map, &loud, 1);
            bool found = false;
            for (int z = 0; z < g_s.map.h && !found; ++z)
                for (int x = 0; x < g_s.map.w && !found; ++x) {
                    const int d = p.nav[0][z * g_s.map.w + x];
                    if (d >= 18 && d <= 30) { SpiderPack_Place(&p, &g_s.map, 0, (Vector3){ (float)x * TILE_SIZE, 0, (float)z * TILE_SIZE }, (Vector3){ 0, 1, 0 }, (Vector3){ 1, 0, 0 }, FLOOR); found = true; }
                }
            loud.noise = 0.0f;
            SpiderPack_Update(&p, NET_TICK_SECS, &g_s.map, &loud, 1);
            const int silent = p.after[0];
            loud.noise = 25.0f;
            SpiderPack_Update(&p, NET_TICK_SECS, &g_s.map, &loud, 1);
            Check(found && silent == -1 && p.after[0] == 0, "18 or more steps off, a silent player is not noticed and a loud one is");
        }

        // the bite: one prey at a time, and turning to another starts the swing again
        SpiderPack_Place(&p, &g_s.map, 0, at, (Vector3){ 0, 1, 0 }, (Vector3){ 1, 0, 0 }, FLOOR);
        SpiderPrey two[2] = { { { at.x, 0, at.z }, 1.8f, 0.0f, true, false }, { { at.x + 40.0f, 0, at.z }, 1.8f, 0.0f, true, false } };
        SpiderBlow b[SPIDER_PREY_MAX];
        int ticks = 0;
        while (ticks < 100) { SpiderPack_Attack(&p, NET_TICK_SECS, two, 2, b); ++ticks; if (b[0].landed || b[1].landed) break; }
        Check(b[0].landed && !b[1].landed && fabsf((float)ticks * NET_TICK_SECS - mc->spiderWindupSecs) <= 2.0f * NET_TICK_SECS && b[0].damage == mc->spiderDamage, "the first bite comes after the wind-up");
        for (int i = 0; i < 33; ++i) SpiderPack_Attack(&p, NET_TICK_SECS, two, 2, b);           // nearly due again
        two[0].pos.x = at.x + 40.0f; two[1].pos.x = at.x;                                        // the one in reach is now the other
        int until = 0;
        while (until < 100) { SpiderPack_Attack(&p, NET_TICK_SECS, two, 2, b); ++until; if (b[0].landed || b[1].landed) break; }
        Check(b[1].landed && !b[0].landed && (float)until * NET_TICK_SECS >= mc->spiderWindupSecs - NET_TICK_SECS, "turned to someone else, it winds up again before it bites");
        two[0].pos.x = at.x; two[1].pos.x = at.x + 0.3f;
        int a0 = 0, a1 = 0;
        for (int i = 0; i < 150; ++i) { SpiderPack_Attack(&p, NET_TICK_SECS, two, 2, b); a0 += b[0].landed; a1 += b[1].landed; }
        Check((a0 == 0) != (a1 == 0) && a0 + a1 >= 3 && a0 + a1 <= 5, "with two in reach it bites one of them, at its own pace");
        Finish();
    }

    printf("bites in a game\n");
    {
        World(0, 0, 0);
        const Vector3 me = Start();
        SpotFrom(me, 5.0f, &spot);
        SpiderAt(spot, me); Away(1);
        int hits = 0; float worst = 0.0f, least = 1000.0f;
        for (int i = 0; i < 240; ++i) {
            Place(0, me); Heal(0);
            Tick();
            const float lost = 100.0f - Total(0);
            if (lost > 0.01f) { ++hits; if (lost > worst) worst = lost; if (lost < least) least = lost; }
        }
        Check(hits >= 3 && fabsf(worst - mc->spiderDamage) < 0.01f && fabsf(least - mc->spiderDamage) < 0.01f, "it reaches a player who stands still and bites for its damage");
        g_s.c[0].cheat = NET_CHEAT_GOD; Heal(0);
        for (int i = 0; i < 120; ++i) { Place(0, me); Tick(); }
        Check(Total(0) > 99.99f, "nothing under god mode");
        g_s.c[0].cheat = 0; g_s.c[0].shieldT = 100.0f;
        for (int i = 0; i < 120; ++i) { Place(0, me); Tick(); }
        Check(Total(0) > 99.99f, "nor under a respawn's protection");
        g_s.c[0].shieldT = 0.0f;
        NetVitals_Damage(&g_s.c[0].vit, VitalsConfig_Get(), 100000.0f);
        const bool down = g_s.c[0].vit.status == NETV_DOWNED;
        const float bled = g_s.c[0].vit.bleed;
        float taken = 0.0f;
        for (int i = 0; i < 90 && g_s.c[0].vit.status == NETV_DOWNED; ++i) { const float h = g_s.c[0].vit.bleed; Place(0, me); Tick(); const float d = h - g_s.c[0].vit.bleed; if (d > taken) taken = d; }
        Check(down && bled > 0.0f && taken > 2.0f * NET_TICK_SECS, "a downed player with nobody standing is bitten too (it takes from the time to bleed out)");
        Finish();
    }

    printf("shots\n");
    {
        World(0, 0, 0);
        const Vector3 me = Start();
        SpotFrom(me, 8.0f, &spot);
        Away(1); g_s.c[0].cheat = NET_CHEAT_GOD; Pistol();
        SpiderAt(spot, me); g_held = *Sp(); Place(0, me);
        const uint8_t marks = g_s.c[0].hitSeq;
        const float lost = Shoot(Body(), 0);
        Check(lost > 0.0f && lost <= Weapon_Def(WEAPON_PISTOL)->damage + 0.01f && g_s.c[0].hitSeq != marks, "a shot into its body hurts it and marks a hit");
        NetSpiderSeen seen[NET_SPIDERS_SENT];
        Check(NetClient_SpidersSeen(&g_cl[0], g_now, seen, NET_SPIDERS_SENT) == 1 && seen[0].health < 0.999f, "and a screen is told it is hurt");
        SpiderAt(spot, me); g_held = *Sp(); Place(0, me);
        Vector3 over = Body(); over.y += 1.5f;
        Check(Shoot(over, 0) == 0.0f, "a shot over it does nothing");

        {   // its whole length can be hit: side on, a shot at the abdomen and one at the head
            const float line = atan2f(spot.x - me.x, spot.z - me.z) + 1.5707963f;
            const Vector3 side = { spot.x + sinf(line), 0, spot.z + cosf(line) };
            Vector3 c[3]; float r[3];
            SpiderAt(spot, side); g_held = *Sp(); Place(0, me);
            Spider_BodySpheres(Sp(), c, r);
            const float tail = Shoot(c[2], 0);
            SpiderAt(spot, side); g_held = *Sp(); Place(0, me);
            const float head = Shoot(c[0], 0);
            Check(tail > 0.0f && head > 0.0f, "side on, a shot at its abdomen lands, and so does one at its head");
        }

        // Lag compensation: it is somewhere else now; a shot at where it was lands only when the shooter's screen was that far back.
        Vector3 other = spot; bool two = false;                       // off the line of fire, so a shot at the first cannot reach it
        const float line = atan2f(spot.x - me.x, spot.z - me.z);
        for (int k = 0; k < 48 && !two; ++k) {
            const float an = line + (k % 2 ? -1.0f : 1.0f) * (0.45f + 0.05f * (float)(k / 2)), d = 8.0f - 0.1f * (float)(k % 5);
            const Vector3 p = { me.x + sinf(an) * d, 0.0f, me.z + cosf(an) * d };
            if (Open(p.x, p.z) && Sight(me, p)) { other = p; two = true; }
        }
        Check(two, "(set up: a second place for it)");
        SpiderAt(spot, me); g_held = *Sp(); Place(0, me);
        for (int i = 0; i < 6; ++i) { Hold(); Tick(); }
        const Vector3 was = Body();
        SpiderAt(other, me); g_held = *Sp(); Place(0, me);
        Check(Shoot(was, 4) > 0.0f, "judged four ticks back, a shot at where it was lands");
        SpiderAt(spot, me); g_held = *Sp(); Place(0, me);
        for (int i = 0; i < 25; ++i) { Hold(); Tick(); }
        SpiderAt(other, me); g_held = *Sp(); Place(0, me);
        Check(Shoot(was, 0) == 0.0f, "judged now, the same shot misses");

        // A wall between: no shot reaches it.
        SpiderAt(spot, me); g_held = *Sp();
        const Vector3 body = Body();
        Vector3 hidden = body; bool hid = false;
        for (float d = 4.0f; d < 16.0f && !hid; d += 0.5f)
            for (int k = 0; k < 48 && !hid; ++k) {
                const float an = (float)k * 6.2831853f / 48.0f, x = body.x + sinf(an) * d, z = body.z + cosf(an) * d;
                if (EnemyWalk_Blocked(&g_s.map, x, z, 0.45f)) continue;
                const Vector3 eye = { x, NetSim_ShotEye(&g_s.c[0].player).y, z };
                const float dx = body.x - eye.x, dy = body.y - eye.y, dz = body.z - eye.z, len = sqrtf(dx * dx + dy * dy + dz * dz);
                DungeonHit h = { 0 };
                if (Dungeon_Raycast(&g_s.map, eye, (Vector3){ dx / len, dy / len, dz / len }, len, &h) && h.hit && h.t < len - 1.5f) { hidden = (Vector3){ x, 0, z }; hid = true; }
            }
        Check(hid, "(set up: a spot with a wall between it and the body)");
        Place(0, hidden);
        Check(Shoot(body, 0) == 0.0f, "a shot does not go through a wall to it");

        // A pellet that passes through several of its three shapes counts the spider once.
        {
            NetShootTarget t[3] = { { 7, { 0, 0.3f, 5.0f }, 0.2f, 0.4f }, { 7, { 0, 0.3f, 6.0f }, 0.2f, 0.4f }, { 8, { 0, 0.3f, 7.0f }, 0.2f, 0.4f } };
            ProjectileConfig pc = *ProjectileConfig_Get(Weapon_Def(WEAPON_PISTOL)->projectile);
            pc.piercing = PIERCE_PIERCER; pc.maxHits = 2;
            static ShotPlan plan; memset(&plan, 0, sizeof plan);
            plan.n = 1; plan.origin = (Vector3){ 0, 0.5f, 0 }; plan.dir[0] = (Vector3){ 0, 0, 1 }; plan.speed[0] = 40.0f;
            NetShootHit out[4];
            const int nh = NetShoot_Judge(NULL, &plan, &pc, 10.0f, t, 3, out, 4);
            Check(nh == 2 && out[0].id == 7 && out[0].pellets == 1 && out[1].id == 8, "a piercing pellet counts a body of several shapes once, and still goes on to the next");
        }
        Finish();
    }

    printf("blows, death and the cheat\n");
    {
        World(0, 0, 0);
        const Vector3 me = Start();
        SpotFrom(me, 1.3f, &spot);
        Away(1); g_s.c[0].cheat = NET_CHEAT_GOD;
        SpiderAt(spot, me); g_held = *Sp(); Place(0, me);
        const float before = Sp()->health.hp;
        for (int i = 0; i < 30; ++i) {
            Hold(); Place(0, me);
            float yaw, pitch; Aim(0, Body(), &yaw, &pitch);
            TickWith(Look(yaw, 0, i == 0 ? NET_BTN_FIRE : 0), Look(0, 0, 0));
        }
        Check(before - Sp()->health.hp > 0.0f && before - Sp()->health.hp <= Weapon_Def(WEAPON_HANDS)->damage + 0.01f, "a punch lands once");

        {   // a blow is judged against where the attacker saw the body
            Vector3 far; SpotFrom(me, 6.0f, &far);
            SpiderAt(spot, me); for (int i = 0; i < 4; ++i) { g_s.spiders->pack.s[0].pos = Sp()->pos; NetSpiders_Remember(g_s.spiders, 900u + (uint32_t)i); }
            const Vector3 eye = { me.x, 0.72f, me.z };
            const float fx = spot.x - me.x, fz = spot.z - me.z, fl = hypotf(fx, fz);
            SpiderAt(far, me);
            int killed = 0;
            const int now = NetSpiders_Melee(g_s.spiders, 0, eye, fx / fl, fz / fl, 1.6f, 60.0f, 5.0f, &killed);
            const int then = NetSpiders_Melee(g_s.spiders, 903u, eye, fx / fl, fz / fl, 1.6f, 60.0f, 5.0f, &killed);
            Check(now == 0 && then == 1 && killed == 0 && Flat(Sp()->pos, far) < 0.01f, "a blow is judged where the attacker's screen had it, and leaves it where it is");
        }

        const uint8_t kills = g_s.c[0].killSeq;
        SpiderAt(spot, me); Pistol(); SpiderAt(spot, me); Sp()->health.hp = 1.0f; g_held = *Sp(); Place(0, me);
        Shoot(Body(), 0);
        Check(!Sp()->active && g_s.c[0].killSeq != kills, "the last of its health kills it, and marks a kill");
        NetSpiderSeen seen[NET_SPIDERS_SENT];
        Check(NetClient_SpidersSeen(&g_cl[0], g_now, seen, NET_SPIDERS_SENT) == 0, "and it is told of no more");
        SpiderAt(spot, me);
        g_s.cheats = true;
        Check(NetServer_Cheat(&g_s, 0, CHEAT_KILL_ALL) && SpiderPack_Count(&g_s.spiders->pack) == 0, "KILL ALL takes them too");
        Finish();
    }

    printf("each screen's copy (100 ms of lag, jitter, loss)\n");
    {
        World(50.0f, 15.0f, 0.03f);
        const Vector3 me = Start();
        SpotFrom(me, 10.0f, &spot);
        SpiderAt(spot, me);
        g_s.c[0].cheat = g_s.c[1].cheat = NET_CHEAT_GOD;
        g_views = true;
        Run(600.0);
        Check(g_view[0].s[0].active && g_view[1].s[0].active && !g_view[0].s[1].active, "each screen has its copy");
        float worst = 0.0f, stretch = 0.0f; int grounded = 0, legs = 0, moved = 0;
        Vector3 last = g_view[0].s[0].pos;
        for (int i = 0; i < 30; ++i) {
            Run(50.0);
            const float g = Flat(g_view[0].s[0].pos, Sp()->pos); if (g > worst) worst = g;
            if (Flat(g_view[0].s[0].pos, last) > 0.05f) ++moved;
            last = g_view[0].s[0].pos;
            for (int l = 0; l < SPIDER_LEGS; ++l) {
                const SpiderLeg *lg = &g_view[0].s[0].legs[l];
                const float dx = lg->foot.x - g_view[0].s[0].pos.x, dy = lg->foot.y - g_view[0].s[0].pos.y, dz = lg->foot.z - g_view[0].s[0].pos.z;
                const float d = sqrtf(dx * dx + dy * dy + dz * dz); if (d > stretch) stretch = d;
                ++legs; if (lg->grounded || lg->swinging) ++grounded;
            }
        }
        printf("    (the copy was never more than %.2f m behind; a foot never further than %.2f m from the body)\n", worst, stretch);
        Check(moved >= 4 && worst < 1.2f, "it walks as the server's does, a little behind");
        Check(stretch < 2.6f && grounded > legs * 9 / 10, "its legs step under it: none left behind, all but a few on a surface or in a step");

        static NetSpidersView late;
        memset(&late, 0, sizeof late);
        NetSpiderSeen seen[NET_SPIDERS_SENT];
        const int n = NetClient_SpidersSeen(&g_cl[0], g_now, seen, NET_SPIDERS_SENT);
        NetSpidersView_Update(&late, &g_cl[0].map, seen, n, 1.0f / 60.0f);
        Check(n == 1 && late.s[0].active && Flat(late.s[0].pos, (Vector3){ seen[0].x, 0, seen[0].z }) < 0.01f, "a copy made late is where the server says, at once");
        NetSpiderSeen jump = seen[0]; jump.x += 6.0f;
        NetSpidersView_Update(&late, &g_cl[0].map, &jump, 1, 1.0f / 60.0f);
        float far = 0.0f;
        for (int l = 0; l < SPIDER_LEGS; ++l) { const float d = Flat(late.s[0].legs[l].foot, late.s[0].pos); if (d > far) far = d; }
        Check(Flat(late.s[0].pos, (Vector3){ jump.x, 0, jump.z }) < 0.01f && far < 2.0f, "moved far at once, it is made again there with its legs under it");
        NetSpidersView_Update(&late, &g_cl[0].map, NULL, 0, 1.0f / 60.0f);
        Check(!late.s[0].active, "told of none, the copy is removed");

        SpiderPack_Damage(&g_s.spiders->pack, 0, 1000000.0f, 0.0f);
        Run(600.0);
        Check(!g_view[0].s[0].active && !g_view[1].s[0].active, "the server's dies: the copies go");
        Finish();
    }

    printf("the wire\n");
    {
        NetMsg m; memset(&m, 0, sizeof m);
        m.kind = NET_MSG_SNAPSHOT; m.u.snap.nSpider = 1;
        m.u.snap.spider[0] = (NetSpiderRec){ 3, NET_SPIDER_HURT, 200, 90, 255, 140, 25599, 450, -3, 127, -127, 0, 5, 6, -7 };
        uint8_t buf[NET_MTU];
        const size_t n = NetProto_Encode(&m, buf, sizeof buf);
        NetMsg back;
        Check(n > 0 && NetProto_Decode(buf, n, &back) && back.u.snap.nSpider == 1 && memcmp(&back.u.snap.spider[0], &m.u.snap.spider[0], sizeof(NetSpiderRec)) == 0, "a record comes back as it went");
        uint8_t bad[NET_MTU];
        const size_t at = n - 32, count = n - 33;          // (the floor's 14 bytes come after the records)
        memcpy(bad, buf, n); bad[at] = 4;
        Check(!NetProto_Decode(bad, n, &back), "a slot that does not exist is refused");
        memcpy(bad, buf, n); bad[at + 1] = 2;
        Check(!NetProto_Decode(bad, n, &back), "so is a flag that means nothing");
        memcpy(bad, buf, n); bad[count] = 5;
        Check(!NetProto_Decode(bad, n, &back) && !NetProto_Decode(buf, n - 1, &back), "and a count of five, or a record cut short");
    }

    printf("\n%s (%d failure%s of %d checks)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s", g_checks);
    return g_failures ? 1 : 0;
}
#endif
