// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/testing.md, section "net_floor_test.c", and docs/floor_run.md, "In a session"
// ============================================================================
// The floors of a session (net_server.c "floors", src/net/net_floor.c): the stair clock with several players, who goes up and when the floor
// changes, the elevator, the collapse, the restart when everyone is out, what the snapshot says and what a screen makes of it.
// Build and run from the project root (tests/gvex_check.sh builds it; the raylib sources are only read for their headers):
//   cc -O1 -std=c99 -DNET_FLOOR_HEADLESS_TEST -DTOWER_GVEX=1 -Isrc -Iraylib/src -Ithird_party/flecs tests/net_floor_test.c src/net/net_wire.c src/net/net_proto.c src/net/net_loopback.c src/net/net_move_sim.c src/net/net_server.c src/floor/floor_places.c src/net/net_floor.c src/floor/floor_game.c src/floor/floor_run.c src/floor/floor_config.c src/core/timers.c src/core/fixed_step.c src/sim/sim_events.c src/net/net_swarm.c src/net/net_spiders.c src/enemies/spider.c src/enemies/spider_ai.c src/swarm/swarm.c src/swarm/swarm_config.c src/inventory/torch_rules.c src/inventory/bag_rules.c src/inventory/inventory.c src/inventory/item_types.c src/inventory/item_load.c src/net/net_modes.c src/weapons/weapons.c src/net/net_vitals.c src/net/net_gear.c src/weapons/pickups.c src/net/net_vitals_load.c src/config/game_config.c src/config/config_baked.c src/config/mdix_doc.c src/config/mdix_web.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/flashlight/flashlight.c src/net/net_history.c src/net/net_client.c src/net/net_shoot.c src/net/net_shot.c src/weapons/gunfire_plan.c src/dungeon/dungeon_raycast.c src/gvex/gvex_world.c src/enemies/monsters_config.c third_party/flecs/tob_flecs.c src/player/player_controller.c src/dungeon/staircase.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -lpthread -o net_floor_test
#ifdef NET_FLOOR_HEADLESS_TEST
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "config/game_config.h"
#include "dungeon/dungeon_generator.h"
#include "dungeon/floor_access.h"
#include "dungeon/floor_elevator.h"
#include "dungeon/staircase.h"
#include "floor/floor_game.h"
#include "floor/floor_places.h"
#include "gvex/gvex_world.h"
#include "inventory/item_types.h"
#include "net/net_client.h"
#include "net/net_floor.h"
#include "net/net_loopback.h"
#include "net/net_modes.h"
#include "inventory/bag_rules.h"
#include "net/net_note.h"
#include "net/net_server.h"
#include "net/net_spiders.h"
#include "net/net_swarm.h"

void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCylinderEx(Vector3 a, Vector3 b, float r0, float r1, int sides, Color c) { (void)a; (void)b; (void)r0; (void)r1; (void)sides; (void)c; }
void DrawSphereEx(Vector3 c, float r, int rings, int slices, Color k) { (void)c; (void)r; (void)rings; (void)slices; (void)k; }
double GetTime(void) { return 0.0; }
bool CheckObstacleCollision(Vector3 pos, float radius) { (void)pos; (void)radius; return false; }

static int g_failures = 0, g_checks = 0;
static void Check(int ok, const char *what) { ++g_checks; printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }

#define SEED  4242u
#define TICK_MS (1000.0 / 30.0)

static NetServer   g_s;
static NetLoopback g_lb[3];
static NetClient   g_cl[3];
static int         g_n;                        // clients connected
static double      g_now, g_next;
static float       g_yaw[3];
static NetFloorEvent g_ev[3][256];             // everything each client was told, since World
static int         g_evN[3];

static NetCmd Idle(void *user, uint32_t tick) { (void)tick; return NetCmd_Make(0, 0, *(float *)user, 0, 0); }
static NetCmd Walk(void *user, uint32_t tick) { (void)tick; return NetCmd_Make(0, 127, *(float *)user, 0, 0); }

static void Drain(void)
{
    for (int k = 0; k < g_n; ++k) {
        NetFloorEvent e[16];
        const int n = NetClient_TakeFloorEvents(&g_cl[k], e, 16);
        for (int i = 0; i < n && g_evN[k] < 256; ++i) g_ev[k][g_evN[k]++] = e[i];
    }
}
static void Step1ms(void)
{
    g_now += 1.0;
    for (int k = 0; k < g_n; ++k) NetLoopback_Advance(&g_lb[k], g_now);
    NetServer_Poll(&g_s, g_now);
    for (int k = 0; k < g_n; ++k) NetClient_Poll(&g_cl[k], g_now);
    if (g_now >= g_next) { g_next += TICK_MS; NetServer_Tick(&g_s, g_now); }
    for (int k = 0; k < g_n; ++k) NetClient_Update(&g_cl[k], g_now, Idle, &g_yaw[k]);
    Drain();
}
static void Run(double ms) { const double end = g_now + ms; while (g_now < end) Step1ms(); }

static void Join(int k, const char *name)
{
    NetLoopback_Init(&g_lb[k], 31u + (uint32_t)k);
    NetLinkCfg cfg = { 0.0f, 0.0f, 0.0f, 0.0f };
    NetLoopback_SetBoth(&g_lb[k], cfg);
    NetLoopback_Advance(&g_lb[k], g_now);
    NetServer_AddClient(&g_s, NetLoopback_End(&g_lb[k], 1), g_now);
    NetClient_Init(&g_cl[k], NetLoopback_End(&g_lb[k], 0), name, g_now);
    g_n = k + 1;
}
// Ghouls, worms and Aracnids out: they are not what these checks are about. (A new floor brings new ones.)
static void Quiet(void)
{
    for (int i = 0; i < NET_MAX_MONSTERS; ++i) GvexWorld_Damage(g_s.gvex, i, 1000000.0f);
    NetSwarm_Destroy(g_s.swarm); g_s.swarm = NULL;
    NetSpiders_Destroy(g_s.spiders); g_s.spiders = NULL;
}
static void World(const char *mode)
{
    g_now = 1000.0; g_next = g_now + TICK_MS; g_n = 0;
    memset(g_yaw, 0, sizeof g_yaw); memset(g_evN, 0, sizeof g_evN);
    NetServer_Init(&g_s, SEED, 1);
    for (int i = 0; i < NetModes_Count(); ++i) if (!strcmp(NetModes_Get(i)->id, mode)) NetServer_SetMode(&g_s, i);
    Join(0, "steve"); Join(1, "brou");
    Quiet();
    Run(1200.0);
}
static void Finish(void) { NetServer_Free(&g_s); }

// ---- driving the server by hand -----------------------------------------------------------------------------------------------
static void Put(int slot, NetCmd c)
{
    NetServerClient *cl = &g_s.c[slot];
    const uint32_t t = g_s.tick + 1u;
    cl->ring[t % NET_INPUT_RING] = c; cl->ringTick[t % NET_INPUT_RING] = t; cl->ringHave[t % NET_INPUT_RING] = true;
}
static NetCmd Press(unsigned buttons) { return NetCmd_Make(0, 0, 0.0f, 0, (uint16_t)buttons); }
static void TickWith(NetCmd a, NetCmd b)
{
    Put(0, a); Put(1, b);
    g_now += TICK_MS;
    NetServer_Tick(&g_s, g_now);
    for (int k = 0; k < g_n; ++k) { NetLoopback_Advance(&g_lb[k], g_now); NetClient_Poll(&g_cl[k], g_now); }
    Drain();
}
static void Tick(void) { TickWith(Press(0), Press(0)); }
static void Ticks(int n) { for (int i = 0; i < n; ++i) Tick(); }

// ---- places ----------------------------------------------------------------------------------------------------------------
static void Place(int slot, Vector3 at) { TeleportPlayer(&g_s.c[slot].player, at, 0.0f); }
static int Corner(int n)                       // the n-th staircase that is built
{
    int seen = 0;
    for (int c = 0; c < 4; ++c) if (Floor_StairActive(&g_s.map, c)) { if (seen++ == n) return c; }
    return 0;
}
static Vector3 PortalSpot(void) { Vector3 p; float yaw; Staircase_TopPoint(&g_s.map, Corner(0), &p, &yaw); return p; }
static Vector3 Landing(void) { Vector3 p; float yaw; Staircase_FootPoint(&g_s.map, Corner(0), &p, &yaw); return p; }
static Vector3 Console(void) { Vector3 p = { 0 }; FloorGame_ConsolePosition(&g_s.clock, &p.x, &p.z); return p; }
static Vector3 Car(void)
{
    const Socket *k = Floor_ElevatorSocket(&g_s.map);
    return (Vector3){ ((float)k->x0 + (float)k->x1) * 0.5f * TILE_SIZE, 0.0f, ((float)k->z0 + (float)k->z1) * 0.5f * TILE_SIZE };
}
static Vector3 Button(void)                    // in front of the lift's door, outside the car
{
    const Socket *k = Floor_ElevatorSocket(&g_s.map);
    float x, z; Floor_ElevatorDoorPoint(&g_s.map, &x, &z);
    switch (k->dir) { case DIR_EAST: x += 2.5f; break; case DIR_WEST: x -= 2.5f; break; case DIR_SOUTH: z += 2.5f; break; default: z -= 2.5f; break; }
    return (Vector3){ x, 0.0f, z };
}
// The countdown cut short: the portals open and the floor starts to go, the way the clock itself does it (three ticks pass).
static void OpenPortals(void)
{
    g_s.clock.run.phase = RUN_COUNTDOWN;
    Countdown_Init(&g_s.clock.run.countdown, 0.05f);
    Countdown_Start(&g_s.clock.run.countdown);
    Ticks(3);
}
static float Flat(Vector3 a, Vector3 b) { return hypotf(a.x - b.x, a.z - b.z); }
static bool Told(int k, const char *part) { for (int i = 0; i < g_evN[k]; ++i) if (g_ev[k][i].kind == 0 && strstr(g_ev[k][i].text, part)) return true; return false; }
static bool Rang(int k, SimSound s) { for (int i = 0; i < g_evN[k]; ++i) if (g_ev[k][i].kind == 1 && g_ev[k][i].sound == s) return true; return false; }
// Notes (net_note.h): how often client k was told this one, and the argument of the last.
static int Noted(int k, NetNote note, int *arg)
{
    int n = 0;
    for (int i = 0; i < g_evN[k]; ++i) if (g_ev[k][i].kind == 2 && g_ev[k][i].sound == note) { ++n; if (arg) *arg = g_ev[k][i].arg; }
    return n;
}
static void PressUse(ItemId useItem) { NetCmd c = Press(0); c.useItem = (uint8_t)useItem; TickWith(c, Press(0)); Ticks(2); }
static void Gods(void) { g_s.c[0].cheat = g_s.c[1].cheat = NET_CHEAT_GOD; }
static bool SameTiles(const FloorMap *a, const FloorMap *b)
{
    if (a->w != b->w || a->h != b->h) return false;
    for (int z = 0; z < a->h; ++z) for (int x = 0; x < a->w; ++x) if (a->grid[z][x].type != b->grid[z][x].type) return false;
    return true;
}

int main(void)
{
    Items_Register();
    FloorGame_Register();
    GameConfig_LoadBaked();
    static FloorMap fresh;
    static NetFloorView view;

    printf("a session's floor has its stair clock\n");
    {
        World("team");
        Check(g_s.clock.live && g_s.clock.run.phase == RUN_EXPLORING, "the server's floor has its clock, waiting");
        Check(Floor_ElevatorSocket(&g_s.map) != NULL && !Floor_ElevatorDoorIsOpen(&g_s.map), "and the elevator's door is shut, as in single play");
        Check(g_cl[0].floorNow.floor == 1 && (g_cl[0].floorNow.you & NET_FLOOR_CLOCK) && !NetClient_GoneUp(&g_cl[0]) && SameTiles(&g_cl[0].map, &g_s.map), "a screen is told, and its door is shut too");
        SimEventQueue q; SimEvents_Clear(&q);
        memset(&view, 0, sizeof view);
        const bool made = NetFloorView_Update(&view, &g_cl[0].map, 1, &g_cl[0].floorNow, &q);
        float ax, az, bx, bz;
        Check(made && FloorGame_ConsolePosition(&view.game, &ax, &az) && FloorGame_ConsolePosition(&g_s.clock, &bx, &bz) && ax == bx && az == bz && q.count > 0,
              "the screen's own clock has the console where the server's is, and says what to do");
        Check(!NetFloorView_Update(&view, &g_cl[0].map, 1, &g_cl[0].floorNow, &q), "and is made once a floor");
        HudView hv = { 0 };
        NetFloorView_Prompt(&view, &g_cl[0].map, Console(), true, &hv);
        Check(hv.useShown && !hv.useLocked && !strcmp(hv.useLabel, "HOLD\nUNLOCK"), "at the console USE says HOLD UNLOCK");
        memset(&hv, 0, sizeof hv); NetFloorView_Prompt(&view, &g_cl[0].map, Console(), false, &hv);
        Check(!hv.useShown, "but not to someone who is down");
        memset(&hv, 0, sizeof hv); NetFloorView_Prompt(&view, &g_cl[0].map, PortalSpot(), true, &hv);
        Check(hv.useShown && hv.useLocked && !strcmp(hv.useLabel, "LOCKED"), "at a shut portal it says LOCKED");
        memset(&hv, 0, sizeof hv); hv.useShown = true; hv.useLabel = "PICKUP"; NetFloorView_Prompt(&view, &g_cl[0].map, Console(), true, &hv);
        Check(!strcmp(hv.useLabel, "PICKUP"), "and a pickup or a teammate comes first");
        Finish();
    }

    printf("the console, with two players\n");
    float alone = 0.0f;
    {
        World("team"); Gods();
        const float hold = g_s.clock.run.cfg.holdSecs;
        const int quarter = (int)(hold * 30.0f / 4.0f);
        Place(0, Console()); Place(1, Landing());
        for (int i = 0; i < quarter; ++i) TickWith(Press(NET_BTN_USEHELD), Press(0));
        alone = g_s.clock.run.progress;
        Check(alone > 0.2f && alone < 0.3f, "one player holding USE at the console works it");
        Place(1, Console());
        for (int i = 0; i < quarter; ++i) TickWith(Press(NET_BTN_USEHELD), Press(NET_BTN_USEHELD));
        Check(fabsf((g_s.clock.run.progress - alone) - alone) < 0.03f, "two holding are no faster than one");
        const float half = g_s.clock.run.progress;
        for (int i = 0; i < quarter; ++i) TickWith(Press(0), Press(NET_BTN_USEHELD));       // the other takes over
        Check(g_s.clock.run.progress > half + 0.15f, "and either can do it");
        for (int i = 0; i < 2 * quarter; ++i) TickWith(Press(NET_BTN_USEHELD), Press(0));
        Check(g_s.clock.run.phase == RUN_COUNTDOWN, "held long enough, the countdown starts");
        Ticks(2);
        Check(Rang(0, SIMSND_CONSOLE_START) && Rang(1, SIMSND_CONSOLE_START) && Rang(0, SIMSND_UNLOCKED) && g_evN[0] == g_evN[1], "both players hear and read the same");
        Check(GvexWorld_Count(g_s.gvex) > 0, "and what the console called is in the server's world");
        NetFloorView_Update(&view, &g_cl[1].map, 1, &g_cl[1].floorNow, NULL);
        Check(FloorGame_Phase(&view.game) == FloorGame_Phase(&g_s.clock) && g_s.clock.run.phase == RUN_COUNTDOWN && fabsf(FloorGame_CountdownLeft(&view.game) - FloorRun_CountdownLeft(&g_s.clock.run)) < 0.2f, "a screen counts down with the server");

        printf("the portals\n");
        Quiet();
        Place(0, PortalSpot()); Place(1, Landing());
        Ticks(3);
        Check(!g_s.c[0].up, "during the countdown a portal takes nobody");
        const int rest = (int)(g_s.clock.run.cfg.countdownSecs * 30.0f) + 5;
        Place(0, Landing());
        for (int i = 0; i < rest && g_s.clock.run.phase != RUN_COLLAPSING; ++i) Tick();
        Check(g_s.clock.run.phase == RUN_COLLAPSING && FloorGame_PortalOpen(&g_s.clock), "when it runs out the portals open and the floor starts to go");
        Ticks(2);
        NetFloorView_Update(&view, &g_cl[0].map, 1, &g_cl[0].floorNow, NULL);
        float wx, wz, wr; FloorGame_CollapseWave(&view.game, &wx, &wz, &wr);
        Check(FloorGame_PortalOpen(&view.game) && wr > 0.0f && fabsf(wr - g_s.clock.run.waveRadius) < 3.0f, "a screen sees them open and the floor going");
        HudView hv = { 0 }; NetFloorView_Prompt(&view, &g_cl[0].map, PortalSpot(), true, &hv);
        Check(hv.useShown && !hv.useLocked && !strcmp(hv.useLabel, "PORTAL"), "and USE says PORTAL there");
        Finish();
    }

    printf("one goes up and waits\n");
    {
        World("team");
        OpenPortals();
        g_s.c[1].cheat = NET_CHEAT_GOD;                         // the one who waits must live through this
        Place(0, PortalSpot()); Place(1, Landing());
        const int e1 = g_evN[1];
        Ticks(2);
        Check(g_s.c[0].up && !g_s.c[1].up && g_s.floorNumber == 1, "a player who steps into an open portal has gone up; the floor stays for the other");
        Ticks(1);
        Check(NetClient_GoneUp(&g_cl[0]) && !NetClient_GoneUp(&g_cl[1]) && (NetClient_RemoteFlags(&g_cl[1], 0) & NET_REM_AUDIENCE), "their screen knows, and the other's no longer draws them");
        bool told = false; for (int i = e1; i < g_evN[1]; ++i) told = told || (g_ev[1][i].kind == 0 && strstr(g_ev[1][i].text, "P1 WENT UP"));
        Check(told && !Told(0, "P1 WENT UP"), "the other is told who went");
        const Vector3 at = g_s.c[0].player.position;
        for (int i = 0; i < 20; ++i) TickWith(NetCmd_Make(0, 127, 1.0f, 0, NET_BTN_FIRE), Press(0));
        Check(Flat(at, g_s.c[0].player.position) < 0.05f && g_s.c[0].shotsFired == 0, "who has gone up does not move or fight");
        const float hp = g_s.c[0].vit.hp;
        for (int i = 0; i < 5; ++i) GvexWorld_SpawnAt(g_s.gvex, at.x + 0.3f * (float)i, at.z, 1, 7u + (uint32_t)i);
        Ticks(60);
        Check(g_s.c[0].vit.hp >= hp, "and nothing on the floor hurts them");
        Check(!NetServer_CanHurt(&g_s, 1, 0), "nor the other player");
        Quiet();
        const Vector3 mine = g_cl[0].player.position;
        for (int i = 0; i < 400; ++i) { g_now += 1.0; NetClient_Update(&g_cl[0], g_now, Walk, &g_yaw[0]); }
        Check(Flat(mine, g_cl[0].player.position) < 0.05f, "their screen does not walk them either");

        printf("the other follows: the next floor\n");
        Place(1, PortalSpot());
        Ticks(6);
        Check(g_s.floorNumber == 1, "the floor waits for the screens to fade");
        Ticks(9);
        Check(g_s.floorNumber == 2 && !g_s.c[0].up && !g_s.c[1].up, "with nobody left on it the next floor is built and both are on it");
        GenerateFloorMap(&fresh, 2, SEED); Floor_ElevatorDoorSet(&fresh, false);
        Check(SameTiles(&fresh, &g_s.map) && g_s.clock.live && g_s.clock.run.phase == RUN_EXPLORING, "floor two of the same tower, with its own clock");
        float sx, sz, a; const bool room = Floor_SpawnPoint(&g_s.map, Floor_SpawnRoomFor(&g_s.map, 0, 1), &sx, &sz, &a);
        Check(room && Flat(g_s.c[0].player.position, (Vector3){ sx, 0, sz }) < 6.0f && Flat(g_s.c[1].player.position, (Vector3){ sx, 0, sz }) < 6.0f
              && Flat(g_s.c[0].player.position, g_s.c[1].player.position) > 0.5f && g_s.c[0].player.position.y < 0.5f, "at its spawn room, side by side");
        Check(GvexWorld_Count(g_s.gvex) > 0, "with creatures of its own");
        Gods(); Ticks(3);
        Check(g_cl[0].floorNumber == 2 && g_cl[1].floorNumber == 2 && SameTiles(&g_cl[0].map, &g_s.map) && SameTiles(&g_cl[1].map, &g_s.map), "both screens build it");
        Check(g_cl[0].floorNow.floor == 2 && !NetClient_GoneUp(&g_cl[0]) && Flat(g_cl[0].player.position, g_s.c[0].player.position) < 0.3f, "and stand where the server stands them");
        {   // a late packet of the floor below
            NetMsg m; memset(&m, 0, sizeof m);
            m.kind = NET_MSG_SNAPSHOT; m.u.snap.serverTick = 3; m.u.snap.started = 1; m.u.snap.floor.floor = 1;
            uint8_t buf[NET_MTU]; const size_t n = NetProto_Encode(&m, buf, sizeof buf);
            g_s.c[0].tp.sendDatagram(g_s.c[0].tp.self, buf, n);
            NetLoopback_Advance(&g_lb[0], g_now + 1.0); NetClient_Poll(&g_cl[0], g_now + 1.0);
            Check(n > 0 && g_cl[0].floorNumber == 2, "a late packet of the floor below does not take a screen back");
        }

        printf("someone joins on floor two\n");
        Join(2, "khan");
        Run(1500.0);
        Check(g_cl[2].state == NETC_PLAYING && g_cl[2].floorNumber == 2 && SameTiles(&g_cl[2].map, &g_s.map), "the newcomer is given floor two");
        Check(Flat(g_s.c[2].player.position, (Vector3){ sx, 0, sz }) < 7.0f && Flat(g_s.c[2].player.position, (Vector3){ g_s.map.startX, 0, g_s.map.startZ }) > 20.0f, "and put at its spawn room");

        printf("the downed are left behind\n");
        Quiet(); Gods(); g_s.c[2].cheat = NET_CHEAT_GOD;
        OpenPortals();
        g_s.c[1].cheat = 0;
        NetVitals_Damage(&g_s.c[1].vit, VitalsConfig_Get(), 100000.0f);
        Place(0, PortalSpot()); Place(2, PortalSpot()); Place(1, Landing());
        Ticks(20);
        Check(g_s.floorNumber == 3 && g_s.c[1].vit.status == NETV_AUDIENCE, "the floor changes without one who is down, and they die on it");
        Finish();
    }

    printf("the floor gives way, and everyone out\n");
    {
        World("team");
        g_s.c[0].cheat = NET_CHEAT_GOD;                        // the fall does not care
        Arsenal_Give(&g_s.c[0].arsenal, WEAPON_PISTOL);
        Inventory_Add(&g_s.c[0].inv, ITEM_MEDKIT, 2);
        Place(0, PortalSpot()); Place(1, PortalSpot());
        OpenPortals();
        Ticks(20);
        Quiet();
        Check(g_s.floorNumber == 2, "(set up: both are on floor two)");
        Arsenal_Give(&g_s.c[0].arsenal, WEAPON_PISTOL);
        const Vector3 far = Console();
        Place(0, Landing()); Place(1, Landing()); g_s.c[1].cheat = NET_CHEAT_GOD;
        OpenPortals();
        float near = 1e9f;
        for (int i = 0; i < g_s.clock.run.doorCount; ++i) { const float d = hypotf(far.x - g_s.clock.run.doorsX[i], far.z - g_s.clock.run.doorsZ[i]); if (d < near) near = d; }
        for (int i = 0; i < 2000 && g_s.clock.run.waveRadius > near + 2.0f; ++i) { Place(0, Landing()); Place(1, Landing()); Tick(); }
        g_s.c[0].vit.hp = 100.0f;
        NetVitals_Damage(&g_s.c[1].vit, VitalsConfig_Get(), 100000.0f);                     // the second lies there with time left to bleed
        g_s.c[1].cheat = 0;
        if (g_s.c[1].vit.status != NETV_DOWNED) { g_s.c[1].vit.status = NETV_ALIVE; g_s.c[1].vit.hp = 100.0f; NetVitals_Damage(&g_s.c[1].vit, VitalsConfig_Get(), 100000.0f); }
        Check(g_s.c[0].vit.status == NETV_ALIVE && g_s.c[1].vit.status == NETV_DOWNED, "(set up: one standing, one down, the floor still under them)");
        for (int i = 0; i < 150 && g_s.c[0].vit.status != NETV_AUDIENCE; ++i) { Place(0, far); Place(1, far); Tick(); }
        Ticks(1);
        Check(g_s.c[0].vit.status == NETV_AUDIENCE, "who stands on floor that has gone dies, god mode or not");
        Check(g_s.c[1].vit.status == NETV_AUDIENCE && Told(0, "THE FLOOR GAVE WAY") && Told(1, "THE FLOOR GAVE WAY"), "so does one lying on it, and each is told");
        Ticks((int)(NET_WIPE_SECS * 30.0f) - 6);
        Check(g_s.floorNumber == 2, "(a moment to see it)");
        Ticks(12);
        Check(g_s.floorNumber == 1 && g_s.c[0].vit.status == NETV_ALIVE && g_s.c[1].vit.status == NETV_ALIVE && g_s.clock.run.phase == RUN_EXPLORING, "with everyone out the run starts again at its first floor");
        Check(g_s.c[0].arsenal.current == WEAPON_HANDS && !Arsenal_IsEquipped(&g_s.c[0].arsenal, WEAPON_PISTOL) && !Inventory_Has(&g_s.c[0].inv, ITEM_MEDKIT), "with nothing in hand or in the bag");
        Check(g_s.c[0].cheat == NET_CHEAT_GOD && Told(0, "STARTS AGAIN"), "cheats kept, and they are told");
        Ticks(3);
        Check(g_cl[0].floorNumber == 1 && SameTiles(&g_cl[0].map, &g_s.map) && g_cl[0].vit.status == NETV_ALIVE, "the screens go back with it");
        Finish();
    }
    {
        World("ffa");
        {   // free for all: the other can be shot, until they have gone up
            Ticks(120);                                        // (past the protection a fresh spawn gets)
            const bool before = NetServer_CanHurt(&g_s, 1, 0);
            OpenPortals(); Place(0, PortalSpot()); Place(1, Landing()); Ticks(2);
            Check(before && g_s.c[0].up && !NetServer_CanHurt(&g_s, 1, 0) && !NetServer_CanHurt(&g_s, 0, 1), "one who has gone up cannot be shot, nor shoot");
        }
        Place(1, PortalSpot()); Ticks(20); Quiet();
        NetVitals_Kill(&g_s.c[0].vit); NetVitals_Kill(&g_s.c[1].vit);
        Ticks((int)(NET_WIPE_SECS * 30.0f) + 60);
        Check(g_s.floorNumber == 2 && g_s.c[0].vit.status == NETV_ALIVE, "in a mode where players come back there is no restart");
        Finish();
    }

    printf("the elevator\n");
    {
        World("team"); Gods();
        g_s.clock.run.terminalDone = true;                      // (the elevator wants the console done as well as the power)
        FloorGame_CheatPowerOn(&g_s.clock);
        Place(0, Button()); Place(1, Landing());
        Ticks(3);
        Check(FloorGame_ElevatorPhase(&g_s.clock) == ELEV_SHUT, "(set up: powered, the door shut)");
        NetFloorView_Update(&view, &g_cl[0].map, 1, &g_cl[0].floorNow, NULL);
        HudView hv = { 0 }; NetFloorView_Prompt(&view, &g_cl[0].map, Button(), true, &hv);
        Check(hv.useShown && !strcmp(hv.useLabel, "OPEN\nELEVATOR"), "at its button USE says OPEN");
        TickWith(Press(NET_BTN_USE), Press(0));
        for (int i = 0; i < 200 && FloorGame_ElevatorPhase(&g_s.clock) != ELEV_OPEN; ++i) Tick();
        Ticks(2);
        Check(FloorGame_ElevatorPhase(&g_s.clock) == ELEV_OPEN && Floor_ElevatorDoorIsOpen(&g_s.map) && Floor_ElevatorDoorIsOpen(&g_cl[0].map) && Floor_ElevatorDoorIsOpen(&g_cl[1].map), "a press opens the door, on the server and on every screen");
        Place(0, Car()); Ticks(2);
        TickWith(Press(NET_BTN_USE), Press(0));
        for (int i = 0; i < 1200 && !g_s.c[0].up; ++i) Tick();
        Check(g_s.c[0].up && g_s.c[0].upByLift && !g_s.c[1].up && g_s.floorNumber == 1, "pressed from inside, it takes the rider up; the one outside stays");
        const Vector3 ride = g_s.c[0].player.position;
        OpenPortals();
        Place(1, PortalSpot());
        Ticks(20);
        Check(g_s.floorNumber == 2 && Flat(g_s.c[0].player.position, ride) < 0.1f && Floor_ElevatorInside(&g_s.map, ride.x, ride.z, 0.0f), "on the next floor the rider is still in the car");
        float sx, sz, a; Floor_SpawnPoint(&g_s.map, Floor_SpawnRoomFor(&g_s.map, 0, 1), &sx, &sz, &a);
        Check(Flat(g_s.c[1].player.position, (Vector3){ sx, 0, sz }) < 1.0f, "and the one who climbed is at the spawn room");
        Ticks(2);
        Check(Floor_ElevatorDoorIsOpen(&g_s.map) && Floor_ElevatorDoorIsOpen(&g_cl[0].map) && FloorGame_ElevatorPhase(&g_s.clock) == ELEV_LOCKED, "with the door open to step out");
        Finish();
    }

    printf("a long fall\n");
    {
        World("team");
        Place(0, Landing()); Place(1, Landing()); Ticks(10);
        g_s.c[1].cheat = NET_CHEAT_GOD;
        const float hp0 = g_s.c[0].vit.hp, hp1 = g_s.c[1].vit.hp;
        Vector3 high = Landing(); high.y += 8.0f;
        Place(0, high); Place(1, high); Ticks(60);
        Check(g_s.c[0].player.position.y < high.y - 6.0f && g_s.c[0].vit.hp < hp0 - 1.0f, "falling a long way costs health, as in single play");
        Check(g_s.c[1].vit.hp >= hp1, "but not under god mode");
        const float after = g_s.c[0].vit.hp;
        Vector3 low = Landing(); low.y += 1.0f;
        Place(0, low); Ticks(45);
        Check(g_s.c[0].vit.hp >= after, "and a short drop costs nothing");
        Finish();
    }

    printf("the cheat panel in a session\n");
    {
        World("team");
        Place(0, Landing()); Place(1, Landing()); Ticks(5);
        const Vector3 b0 = g_s.c[0].player.position, b1 = g_s.c[1].player.position;
        g_s.cheats = false;
        Check(!NetServer_CheatArg(&g_s, 0, CHEAT_TO_CONSOLE, 0) && !NetServer_CheatArg(&g_s, 0, CHEAT_GO_FLOOR, CheatFloor_Arg(3, 45)) && g_s.floorNumber == 1 && Flat(g_s.c[0].player.position, b0) < 0.01f,
              "with cheats off the server does none of it");
        g_s.cheats = true;
        Check(NetServer_CheatArg(&g_s, 0, CHEAT_TO_CONSOLE, 0) && Flat(g_s.c[0].player.position, Console()) < 0.01f && Flat(g_s.c[1].player.position, b1) < 0.01f, "a go-to moves the one who asked, and nobody else");
        const int stairs = FloorPlace_Stairs(&g_s.map);
        NetServer_CheatArg(&g_s, 0, CHEAT_TO_BAY, 0); const Vector3 first = g_s.c[0].player.position;
        Check(stairs >= 1 && NetServer_CheatArg(&g_s, 0, CHEAT_TO_BAY, stairs) && Flat(g_s.c[0].player.position, first) < 0.01f, "the count of staircases wraps round, however often it is tapped");
        Check(NetServer_CheatArg(&g_s, 1, CHEAT_POWER_ON, 0), "the power can be put on");
        Ticks(3);
        NetFloorView_Update(&view, &g_cl[0].map, 1, &g_cl[0].floorNow, NULL);
        Check(g_s.clock.run.power == POWER_ON && FloorGame_PowerPhase(&view.game) == (int)POWER_ON, "and it is everyone's floor: the other screen sees it on");

        NetVitals_Damage(&g_s.c[0].vit, VitalsConfig_Get(), 100000.0f);
        Arsenal_Give(&g_s.c[1].arsenal, WEAPON_PISTOL);
        g_s.c[1].vit.hp = 20.0f;
        Check(g_s.c[0].vit.status == NETV_DOWNED, "(set up: one down, the other hurt, with a pistol)");
        Check(NetServer_CheatArg(&g_s, 1, CHEAT_GO_FLOOR, CheatFloor_Arg(5, 64)) && g_s.floorNumber == 5 && g_s.floorTiles == 64 && g_s.map.w == 64, "GO takes the game to the floor and size picked");
        Check(g_s.c[0].vit.status == NETV_ALIVE && g_s.c[0].vit.hp == 100.0f && g_s.c[1].vit.hp == 100.0f && Arsenal_IsEquipped(&g_s.c[1].arsenal, WEAPON_PISTOL), "everyone up, at full health, with what they had");
        float sx, sz, a; Floor_SpawnPoint(&g_s.map, Floor_SpawnRoomFor(&g_s.map, 0, 1), &sx, &sz, &a);
        Check(Flat(g_s.c[0].player.position, (Vector3){ sx, 0, sz }) < 6.0f && Flat(g_s.c[1].player.position, (Vector3){ sx, 0, sz }) < 6.0f, "at its spawn room");
        Gods(); Ticks(3);
        Check(g_cl[0].floorNumber == 5 && g_cl[0].map.w == 64 && SameTiles(&g_cl[0].map, &g_s.map) && SameTiles(&g_cl[1].map, &g_s.map), "both screens build that floor at that size");
        Check(NetFloorView_Update(&view, &g_cl[0].map, 5, &g_cl[0].floorNow, NULL), "and make its clock again");

        OpenPortals(); Place(0, PortalSpot()); Place(1, PortalSpot()); Ticks(20); Quiet(); Gods();
        Check(g_s.floorNumber == 6 && g_s.map.w == 64, "climbing from there keeps the size");
        Ticks(3); NetFloorView_Update(&view, &g_cl[0].map, 6, &g_cl[0].floorNow, NULL);
        NetServer_CheatArg(&g_s, 0, CHEAT_GO_FLOOR, CheatFloor_Arg(6, 45)); Quiet(); Ticks(3);
        Check(NetFloorView_Update(&view, &g_cl[0].map, 6, &g_cl[0].floorNow, NULL), "the same floor at another size is a new floor to the screen's clock");
        Check(g_s.map.w == 45 && g_s.floorTiles == 0 && g_cl[0].map.w == 45, "the same floor can be asked for at the usual size again");
        NetServer_CheatArg(&g_s, 0, CHEAT_GO_FLOOR, CheatFloor_Arg(0, 3)); Quiet();
        const bool low = g_s.floorNumber == 1 && g_s.map.w == FLOOR_TILES_MIN;
        NetServer_CheatArg(&g_s, 0, CHEAT_GO_FLOOR, CheatFloor_Arg(5000, 4000)); Quiet();
        Check(low && g_s.floorNumber == 999 && g_s.map.w == FLOOR_TILES_MAX && g_s.floorTiles == FLOOR_TILES_MAX, "a floor or a size out of range is brought into it");
        OpenPortals(); Place(0, PortalSpot()); Ticks(2);
        Check(g_s.c[0].up && !NetServer_CheatArg(&g_s, 0, CHEAT_TO_CONSOLE, 0), "one who has gone up cannot be moved back onto the floor");
        NetVitals_Kill(&g_s.c[0].vit); NetVitals_Kill(&g_s.c[1].vit); g_s.c[0].up = false;
        Ticks((int)(NET_WIPE_SECS * 30.0f) + 5);
        Check(g_s.floorNumber == 1 && g_s.map.w == 45, "a restart goes back to floor one at the usual size");
        Finish();
    }
    {   // over the wire, the way a tap goes
        World("team"); g_s.cheats = true;
        Check(NetClient_SendCheatArg(&g_cl[1], CHEAT_GO_FLOOR, CheatFloor_Arg(4, 45)), "a screen sends its tap");
        Run(600.0);
        Check(g_s.floorNumber == 4 && g_cl[0].floorNumber == 4 && g_cl[1].floorNumber == 4, "and it happens for both");
        Finish();
    }

    printf("the wire\n");
    {
        NetMsg m; memset(&m, 0, sizeof m);
        m.kind = NET_MSG_SNAPSHOT;
        m.u.snap.floor = (NetFloorRec){ 12, 0x80 | (4 << 4) | (2 << 2) | 2, 200, 40, 255, NET_FLOOR_UP | NET_FLOOR_CLOCK, 2999, 12345, 1, 0 };
        uint8_t buf[NET_MTU];
        const size_t n = NetProto_Encode(&m, buf, sizeof buf);
        NetMsg back;
        Check(n > 0 && NetProto_Decode(buf, n, &back) && back.u.snap.floor.floor == 12 && back.u.snap.floor.flags == m.u.snap.floor.flags && back.u.snap.floor.progress == 200
              && back.u.snap.floor.genProgress == 40 && back.u.snap.floor.lift == 255 && back.u.snap.floor.you == m.u.snap.floor.you && back.u.snap.floor.countdown == 2999
              && back.u.snap.floor.wave == 12345 && back.u.snap.floor.genLeft == 1, "the floor's record comes back as it went");
        uint8_t bad[NET_MTU];
        memcpy(bad, buf, n); bad[n - 12] = 3;
        Check(!NetProto_Decode(bad, n, &back), "a clock phase that does not exist is refused");
        memcpy(bad, buf, n); bad[n - 8] = 4;
        Check(!NetProto_Decode(bad, n, &back) && !NetProto_Decode(buf, n - 1, &back), "so are an unknown flag and a record cut short");
        m.u.snap.floor.tiles = 128; const size_t n2 = NetProto_Encode(&m, buf, sizeof buf);
        const bool big = NetProto_Decode(buf, n2, &back) && back.u.snap.floor.tiles == 128;
        buf[n2 - 1] = 129;
        Check(big && !NetProto_Decode(buf, n2, &back), "the floor's size travels, and one past the largest is refused");

        FloorTold t; NetFloor_Read(&m.u.snap.floor, &t);
        Check(t.live && t.held && t.phase == 2 && t.power == 2 && t.elev == 4 && fabsf(t.countdown - 29.99f) < 0.001f && fabsf(t.wave - 123.45f) < 0.01f && fabsf(t.liftOpen - 1.0f) < 0.001f, "and reads back in the clock's own terms");

        memset(&m, 0, sizeof m);
        m.kind = NET_MSG_FLOOR; m.u.floor.kind = 1; m.u.floor.sound = SIMSND_COUNT_TICK; m.u.floor.arg = -5; snprintf(m.u.floor.text, sizeof m.u.floor.text, "THE POWER IS ON");
        const size_t e = NetProto_Encode(&m, buf, sizeof buf);
        Check(e > 0 && NetProto_Decode(buf, e, &back) && back.kind == NET_MSG_FLOOR && back.u.floor.kind == 1 && back.u.floor.sound == SIMSND_COUNT_TICK && back.u.floor.arg == -5 && !strcmp(back.u.floor.text, "THE POWER IS ON"), "a message of the clock comes back as it went");
        memcpy(bad, buf, e); bad[3] = 3;
        Check(!NetProto_Decode(bad, e, &back) && !NetProto_Decode(buf, e - 1, &back), "an unknown kind or a cut message is refused");
        memset(m.u.floor.text, 'A', sizeof m.u.floor.text);
        Check(NetProto_Encode(&m, buf, sizeof buf) == 0, "and a text with no end is not sent");
    }


    printf("what one player is told (notes)\n");
    {
        char text[NET_FLOOR_TEXT];
        int missing = 0;
        for (int n = NOTE_NONE + 1; n < NOTE_COUNT; ++n) if (!NetNote_Text(n, ITEM_MEDKIT, text, sizeof text)) ++missing;
        Check(missing == 0 && !NetNote_Text(NOTE_COUNT, 0, text, sizeof text) && !NetNote_Text(NOTE_USED, ITEM_COUNT, text, sizeof text), "every note has words; an unknown one, or an unknown item, has none");

        World("ffa");
        NetServerClient *cl = &g_s.c[0];
        int arg = -1;
        Place(0, PortalSpot());
        TickWith(Press(NET_BTN_USE), Press(0)); Ticks(2);
        Check(Noted(0, NOTE_PORTAL_LOCKED, NULL) == 1 && Noted(1, NOTE_PORTAL_LOCKED, NULL) == 0, "USE at a locked portal tells that player, and only that one");

        Place(0, Landing());
        Inventory_Add(&cl->inv, ITEM_MEDKIT, 8);
        PressUse(ITEM_MEDKIT);
        Check(Noted(0, NOTE_USED, &arg) == 1 && arg == ITEM_MEDKIT, "a medkit used: USED, with the item");
        for (int i = 0; i < 7 && !Noted(0, NOTE_EXTRA_FULL, NULL); ++i) PressUse(ITEM_MEDKIT);
        Check(Noted(0, NOTE_EXTRA_FULL, NULL) == 1 && Noted(1, NOTE_USED, NULL) == 0, "one too many: the extra health is full");

        const int slot = BagRules_FirstSlot(&cl->inv, ITEM_MEDKIT);
        NetCmd drop = Press(0); drop.dropSlot = (uint8_t)(slot + 1);
        TickWith(drop, Press(0)); Ticks(2);
        Check(slot >= 0 && Noted(0, NOTE_DROPPED, &arg) == 1 && arg == ITEM_MEDKIT, "DROP: what was put down");

        Inventory_Add(&cl->inv, ITEM_FLASHLIGHT, 1);
        Flashlight_Give(&cl->torch, 100.0f);
        TickWith(Press(NET_BTN_LIGHT), Press(0)); Ticks(2);
        Check(cl->torch.on && Noted(0, NOTE_TORCH_LOW, NULL) == 0, "the light goes on, with nothing to say about it");
        while (cl->torch.on && !Flashlight_IsLow(&cl->torch)) cl->torch.charge -= 1.0f;
        Ticks(5);
        Check(Noted(0, NOTE_TORCH_LOW, NULL) == 1, "running low: told once, not every tick");
        cl->torch.charge = 0.01f;
        Ticks(3);
        Check(!cl->torch.on && Noted(0, NOTE_TORCH_DIED, &arg) == 1 && arg == 0, "it dies, and there is no battery");
        TickWith(Press(NET_BTN_LIGHT), Press(0)); Ticks(2);
        Check(Noted(0, NOTE_TORCH_FLAT, NULL) == 1, "LIGHT on a flat one with no battery: why nothing happened");
        Inventory_Add(&cl->inv, ITEM_BATTERY, 1);
        PressUse(ITEM_BATTERY);
        Check(cl->torch.on && Noted(0, NOTE_BATTERY_LOADED, &arg) == 1 && arg > 0, "a battery goes in: how many seconds");

        // a pipe on its last blow, into the other player
        const Vector3 at = Landing();
        Place(0, at); Place(1, (Vector3){ at.x, at.y, at.z + 1.2f });
        g_s.c[0].shieldT = g_s.c[1].shieldT = 0.0f;
        Arsenal_Give(&cl->arsenal, WEAPON_PIPE);
        Arsenal_Equip(&cl->arsenal, WEAPON_PIPE);
        cl->arsenal.wear[WEAPON_PIPE] = Weapon_Def(WEAPON_PIPE)->durability - 1;
        for (int i = 0; i < 90 && !Noted(0, NOTE_BROKE, NULL); ++i) TickWith(Press((i % 30) == 10 ? NET_BTN_FIRE : 0), Press(0));
        Check(Noted(0, NOTE_BROKE, &arg) == 1 && arg == (int)Item_ForWeapon(WEAPON_PIPE) && !cl->arsenal.owned[WEAPON_PIPE] && Noted(1, NOTE_BROKE, NULL) == 0, "a weapon that breaks: its owner is told which");
        Finish();
    }
    printf("the nearest creature that is awake (the growl)\n");
    {
        World("ffa");
        Gods();
        const Vector3 at = Landing();
        Place(0, at);
        Vector3 where = { 0 };
        float dist = 0.0f;
        Run(600.0);
        Check(!NetClient_NearestAwake(&g_cl[0], g_now, at, 40.0f, &where, &dist), "no creature: no growl");
        GvexWorld_SpawnAt(g_s.gvex, at.x, at.z + 5.0f, 1, 0x01000007u);
        for (int i = 0; i < 12; ++i) TickWith(Press(0), Press(0));
        const bool heard = NetClient_NearestAwake(&g_cl[0], g_now, at, 40.0f, &where, &dist);
        Check(heard && dist < 6.0f && where.y > at.y + 1.0f, "a ghoul after somebody is found on the screen's own copy, with where it is");
        Check(!NetClient_NearestAwake(&g_cl[0], g_now, at, 0.5f, &where, &dist), "and not past the distance asked for");
        g_s.c[0].vit.status = g_s.c[1].vit.status = NETV_AUDIENCE;                 // nobody to be after: it stands idle
        for (int i = 0; i < 12; ++i) TickWith(Press(0), Press(0));
        NetMonsterView views[NET_MAX_MONSTERS];
        Check(NetClient_MonsterViews(&g_cl[0], g_now, views, NET_MAX_MONSTERS) == 1 && !NetClient_NearestAwake(&g_cl[0], g_now, at, 40.0f, &where, &dist), "an idle one is on the screen and makes no growl");
        Finish();
    }
    {   // single play's stagger, through the server: knocked out of reach by a pipe, the ghoul does not walk straight back in
        World("ffa");
        Gods();
        const Vector3 at = Landing();
        Place(0, at); Place(1, (Vector3){ at.x - 3.0f, at.y, at.z - 3.0f });
        NetServerClient *cl = &g_s.c[0];
        Arsenal_Give(&cl->arsenal, WEAPON_PIPE);
        Arsenal_Equip(&cl->arsenal, WEAPON_PIPE);
        g_s.c[1].vit.status = NETV_AUDIENCE;
        GvexWorld_SpawnAt(g_s.gvex, at.x, at.z + 3.0f, 3, 0x01000007u);
        Ticks(45);
        GvexRecord was, rec;
        GvexWorld_Records(g_s.gvex, &was, 1);
        bool hit = false;
        for (int i = 0; i < 60 && !hit; ++i) {
            TickWith(Press(i == 0 ? NET_BTN_FIRE : 0), Press(0));
            GvexWorld_Records(g_s.gvex, &rec, 1);
            hit = rec.health < was.health;
        }
        const GvexRecord struck = rec;
        Ticks(5);
        GvexWorld_Records(g_s.gvex, &rec, 1);
        Check(hit && hypotf(rec.x - struck.x, rec.z - struck.z) < 1e-4f && hypotf(struck.x - was.x, struck.z - was.z) > 0.2f, "a ghoul knocked back by a blow stands for a moment");
        Ticks(30);
        GvexWorld_Records(g_s.gvex, &rec, 1);
        Check(hypotf(rec.x - struck.x, rec.z - struck.z) > 0.1f, "and then comes back in");
        Finish();
    }

    printf("\n%s (%d failure%s of %d checks)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s", g_checks);
    return g_failures ? 1 : 0;
}
#endif
