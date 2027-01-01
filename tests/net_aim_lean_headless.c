// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/testing.md, section "net_aim_lean_headless.c"
// ============================================================================
// Headless test of aiming down the sights and leaning in a session (docs/aim_lean.md): the rules the single-player game and the server share
// (when a gun is ready to be aimed, the spread it has aimed), the movement step with a gun in hand (the sights ease in and out, slow the walk and stop
// the sprint; the lean at a corner and the shot's eye that follows it), the state the owner is told and the gap that makes the screen correct itself,
// the fire pad's button on the wire, and, end to end on a real (loopback) link, that the screen's prediction and the server run the same sights.
// Build and run from the project root (the raylib sources are only read for their headers):
//   cc -O2 -std=c99 -DNET_AIM_LEAN_HEADLESS_TEST -Isrc -Iraylib/src tests/net_aim_lean_headless.c src/net/net_wire.c src/net/net_proto.c src/net/net_loopback.c src/net/net_move_sim.c src/net/net_server.c src/floor/floor_places.c src/net/net_floor.c src/floor/floor_game.c src/floor/floor_run.c src/floor/floor_config.c src/core/timers.c src/core/fixed_step.c src/sim/sim_events.c src/inventory/torch_rules.c src/flashlight/flashlight.c src/inventory/bag_rules.c src/inventory/inventory.c src/inventory/item_types.c src/net/net_modes.c src/weapons/weapons.c src/net/net_vitals.c src/net/net_gear.c src/weapons/pickups.c src/net/net_history.c src/net/net_client.c src/net/net_play.c src/net/net_shot.c src/input/input_latch.c src/player/player_controller.c src/config/game_config.c src/config/config_baked.c src/config/mdix_doc.c src/config/mdix_web.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/dungeon/staircase.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -o net_aim_lean_headless
#ifdef NET_AIM_LEAN_HEADLESS_TEST
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "config/game_config.h"
#include "input/input_latch.h"
#include "net/net_client.h"
#include "net/net_loopback.h"
#include "net/net_move_sim.h"
#include "net/net_play.h"
#include "net/net_server.h"
#include "weapons/weapons.h"

void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCylinderEx(Vector3 a, Vector3 b, float r0, float r1, int sides, Color c) { (void)a; (void)b; (void)r0; (void)r1; (void)sides; (void)c; }
bool CheckObstacleCollision(Vector3 pos, float radius) { (void)pos; (void)radius; return false; }

static int g_failures = 0;
static void Check(int ok, const char *what) { printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }
static int Near(float a, float b, float e) { return fabsf(a - b) <= e; }

#define TICK_MS (1000.0 / 30.0)

// ---- a floor built by hand: open ground inside walls, with a slab of wall (x 23 to 25, z 19 to 39) the leaning tests stand beside --------------------------
static FloorMap g_floor;
static void Floor(bool slab)
{
    g_floor.w = MAP_WIDTH; g_floor.h = MAP_HEIGHT;
    for (int z = 0; z < MAP_HEIGHT; ++z)
        for (int x = 0; x < MAP_WIDTH; ++x) {
            g_floor.grid[z][x].type = (x == 0 || z == 0 || x == MAP_WIDTH - 1 || z == MAP_HEIGHT - 1) ? TILE_WALL : TILE_FLOOR;
            g_floor.grid[z][x].variant = 0; g_floor.grid[z][x].flags = 0; g_floor.grid[z][x].cover = 0;
        }
    if (slab) for (int tz = 10; tz <= 19; ++tz) g_floor.grid[tz][12].type = TILE_WALL;
}

static const float YAW_E = 1.5708f;

static PlayerController Place(float x, float z, float yaw)
{
    PlayerController p;
    NetSim_Spawn(&p, x, z);
    TeleportPlayer(&p, (Vector3){ x, 0.0f, z }, yaw);
    return p;
}

// n ticks of one command: the stick (x, y; y is forward), the buttons, looking along `yaw`
static void Ticks(PlayerController *p, int n, float mx, float my, uint16_t buttons, float yaw)
{
    for (int i = 0; i < n; ++i) {
        const NetCmd c = NetCmd_Make(mx, my, yaw, 0.0f, buttons);
        NetSim_Step(p, &c, &g_floor);
    }
}

// ---- end to end: a server, one client on a loopback link ------------------------------------------------------------------------------------------------
static NetServer g_srv;
static NetLoopback g_lb;
static NetClient g_cl;
static NetPlay g_play;
static int g_slot;
static double g_now, g_nextTick;
static uint16_t g_buttons;                                    // what the client's fingers hold
static float g_yaw;                                           // and where it looks

static NetCmd Fingers(void *user, uint32_t tick) { (void)user; (void)tick; return NetCmd_Make(0.0f, 0.0f, g_yaw, 0.0f, g_buttons); }

static void World(void)
{
    g_now = 1000.0; g_nextTick = g_now + TICK_MS; g_buttons = 0; g_yaw = 0.0f;
    NetServer_Init(&g_srv, 777u, 1);
    NetLoopback_Init(&g_lb, 90u);
    NetLoopback_Advance(&g_lb, g_now);
    g_slot = NetServer_AddClient(&g_srv, NetLoopback_End(&g_lb, 1), g_now);
    NetClient_Init(&g_cl, NetLoopback_End(&g_lb, 0), "steve", g_now);
    NetPlay_Init(&g_play, 0.0f);
}

static void Step1ms(void)
{
    g_now += 1.0;
    NetLoopback_Advance(&g_lb, g_now);
    NetServer_Poll(&g_srv, g_now);
    NetClient_Poll(&g_cl, g_now);
    if (g_now >= g_nextTick) { g_nextTick += TICK_MS; NetServer_Tick(&g_srv, g_now); }
    NetClient_Update(&g_cl, g_now, Fingers, NULL);
}
static void RunTicks(int n) { const uint32_t end = g_srv.tick + (uint32_t)n; while (g_srv.tick < end) Step1ms(); }

static PlayerController *Mine(void) { return &g_srv.c[g_slot].player; }
static Arsenal *Hands(void) { return &g_srv.c[g_slot].arsenal; }

int main(void)
{
    GameConfig_LoadBaked();
    const WeaponDef *pistol = Weapon_Def(WEAPON_PISTOL), *shotgun = Weapon_Def(WEAPON_SHOTGUN);

    printf("the rules the single-player game and the server share\n");
    {
        Check(Near(Weapon_AimedSpreadDeg(shotgun, 4.0f, 0.0f), 4.0f, 1e-5f), "at the hip the spread is the hip spread");
        Check(Near(Weapon_AimedSpreadDeg(shotgun, 4.0f, 1.0f), 4.0f * shotgun->adsSpreadMul, 1e-5f), "fully aimed it is what the gun's ads_spread leaves");
        Check(Near(Weapon_AimedSpreadDeg(shotgun, 4.0f, 0.5f), 4.0f * (1.0f + (shotgun->adsSpreadMul - 1.0f) * 0.5f), 1e-5f), "half way in it is half way between");
        Check(Near(Weapon_AimedSpreadDeg(pistol, 1.0f, 1.0f), pistol->adsSpreadMul, 1e-5f) && pistol->adsSpreadMul != shotgun->adsSpreadMul, "each gun has its own number (the pistol's 0.5, the shotgun's 0.75)");
        Check(Near(Weapon_AimedSpreadDeg(shotgun, 4.0f, 7.0f), 4.0f * shotgun->adsSpreadMul, 1e-5f), "a blend past 1 is held to fully aimed");
        Check(Near(Weapon_AimedSpreadDeg(shotgun, 4.0f, -3.0f), 4.0f, 1e-5f), "and one below 0 to the hip");
        Check(Near(Weapon_AimedSpreadDeg(shotgun, 4.0f, NAN), 4.0f, 1e-5f), "and a NaN is the hip, not a NaN spread");
        Check(Near(Weapon_AimedSpreadDeg(Weapon_Def(WEAPON_HANDS), 3.0f, 1.0f), 3.0f, 1e-5f), "something that is not a gun has no sights: its spread stays");

        Arsenal a; Arsenal_Init(&a);
        Check(!Arsenal_AimReady(&a), "hands are not aimed");
        Arsenal_Give(&a, WEAPON_PISTOL);
        a.equipT = 0.6f; a.reloading = false;
        Check(Arsenal_AimReady(&a), "a gun brought up 0.6 of the way is ready (the number is written out here, so a change to it is a change someone meant)");
        a.equipT = 0.59f;
        Check(!Arsenal_AimReady(&a), "one that is a little short of that is not");
        a.equipT = 1.0f; a.reloading = true;
        Check(!Arsenal_AimReady(&a), "and one that is being reloaded is not");
        a.reloading = false;
        Check(Arsenal_AimReady(&a), "(the same gun once the reload is over is)");
        Arsenal_Give(&a, WEAPON_PIPE); a.equipT = 1.0f;
        Check(!Arsenal_AimReady(&a), "a pipe in hand is not a gun");
    }

    printf("the fire pad on the wire\n");
    {
        SimCmd s; SimCmd_Init(&s);
        s.fire = true; s.fireHeld = false;
        Check((NetPlay_Buttons(&s) & NET_BTN_FIRE) && !(NetPlay_Buttons(&s) & NET_BTN_AIM), "a tap of the fire pad is a shot and not the sights");
        s.fireHeld = true;
        Check((NetPlay_Buttons(&s) & NET_BTN_FIRE) && (NetPlay_Buttons(&s) & NET_BTN_AIM), "holding it is both");
        s.fire = false;
        Check(!(NetPlay_Buttons(&s) & NET_BTN_FIRE) && (NetPlay_Buttons(&s) & NET_BTN_AIM), "(the sights alone, with the fire latch gone)");
        SimCmd t; SimCmd_Init(&t);
        Check(NetPlay_Buttons(&t) == 0, "and nothing held is no button at all");
        Check(NET_BTN_AIM != NET_BTN_DROP && NET_BTN_AIM != NET_BTN_RELOAD && NET_BTN_AIM > NET_BTN_DROP, "the bit is a new one");
    }

    printf("the movement step with a gun in hand\n");
    {
        Floor(false);
        PlayerController none = Place(40.0f, 40.0f, 0.0f);
        Ticks(&none, 20, 0, 0, NET_BTN_AIM, 0.0f);
        Check(none.aimBlend == 0.0f && !none.wantAim, "with no gun set the sights do nothing, whatever is held (what every test before this one relied on)");

        PlayerController p = Place(40.0f, 40.0f, 0.0f);
        NetSim_SetGun(&p, WEAPON_PISTOL, true);
        Check(p.leanAllowed, "a pistol in hand on a player who is up allows the lean");
        const int toFull = (int)ceilf(pistol->adsSecs * (float)NET_TICK_RATE);
        Ticks(&p, 1, 0, 0, NET_BTN_AIM, 0.0f);
        Check(p.wantAim && p.aimBlend > 0.0f && p.aimBlend < 1.0f, "holding the pad starts the sights easing in");
        Check(p.adsFov == pistol->adsFov && p.adsSecs == pistol->adsSecs && p.adsMoveMul == pistol->adsMoveMul, "with the pistol's three numbers");
        Ticks(&p, toFull - 2, 0, 0, NET_BTN_AIM, 0.0f);
        Check(p.aimBlend < 1.0f, "it is not there a tick early");
        Ticks(&p, 2, 0, 0, NET_BTN_AIM, 0.0f);
        Check(p.aimBlend == 1.0f, "and is fully aimed in adsSecs");
        Ticks(&p, 60, 0, 0, 0, 0.0f);
        Check(p.aimBlend == 0.0f && !p.wantAim, "letting go eases it out to the hip");

        // slower, and no sprint
        PlayerController hip = Place(40.0f, 20.0f, 0.0f), aim = Place(60.0f, 20.0f, 0.0f);
        NetSim_SetGun(&hip, WEAPON_PISTOL, true); NetSim_SetGun(&aim, WEAPON_PISTOL, true);
        Ticks(&aim, 20, 0, 0, NET_BTN_AIM, 0.0f);
        Ticks(&hip, 20, 0, 0, 0, 0.0f);
        Ticks(&hip, 45, 0, 1.0f, 0, 0.0f); Ticks(&aim, 45, 0, 1.0f, NET_BTN_AIM, 0.0f);
        const float z0h = 20.0f, dHip = hypotf(hip.position.x - 40.0f, hip.position.z - z0h), dAim = hypotf(aim.position.x - 60.0f, aim.position.z - z0h);
        Check(dHip > 1.0f && dAim > 1.0f, "both walked");
        Check(Near(dAim / dHip, pistol->adsMoveMul, 0.04f), "aimed, the walk is what the pistol's ads_move leaves of the walking speed");
        PlayerController sp = Place(40.0f, 60.0f, 0.0f), sp2 = Place(60.0f, 60.0f, 0.0f);
        NetSim_SetGun(&sp, WEAPON_PISTOL, true); NetSim_SetGun(&sp2, WEAPON_PISTOL, true);
        Ticks(&sp, 20, 0, 1.0f, NET_BTN_SPRINT, 0.0f);
        Ticks(&sp2, 20, 0, 1.0f, NET_BTN_SPRINT | NET_BTN_AIM, 0.0f);
        Check(sp.sprinting && !sp2.sprinting, "aimed, the player cannot sprint (and without the sights, can)");

        // a gun swapped for hands, or a player who is downed, lets the sights go
        PlayerController sw = Place(40.0f, 80.0f, 0.0f);
        NetSim_SetGun(&sw, WEAPON_PISTOL, true); Ticks(&sw, 20, 0, 0, NET_BTN_AIM, 0.0f);
        Check(sw.aimBlend == 1.0f, "(aimed)");
        NetSim_SetGun(&sw, WEAPON_HANDS, true); Ticks(&sw, 20, 0, 0, NET_BTN_AIM, 0.0f);
        Check(sw.aimBlend == 0.0f && !sw.leanAllowed, "put the gun away and the sights go, with the pad still held");
        PlayerController dn = Place(60.0f, 80.0f, 0.0f);
        NetSim_SetGun(&dn, WEAPON_PISTOL, true); Ticks(&dn, 20, 0, 0, NET_BTN_AIM, 0.0f);
        NetSim_SetGun(&dn, WEAPON_PISTOL, false); Ticks(&dn, 20, 0, 0, NET_BTN_AIM, 0.0f);
        Check(dn.aimBlend == 0.0f && !dn.leanAllowed, "a player who is not up has no sights either");
        // swapping guns while aimed cannot jump the view: the new gun's numbers wait until the hip
        PlayerController gs = Place(80.0f, 80.0f, 0.0f);
        NetSim_SetGun(&gs, WEAPON_PISTOL, true); Ticks(&gs, 20, 0, 0, NET_BTN_AIM, 0.0f);
        NetSim_SetGun(&gs, WEAPON_SHOTGUN, true);
        Check(gs.adsFov == pistol->adsFov && gs.adsSecs == pistol->adsSecs, "a gun swapped while aimed keeps the numbers of the one the view is zoomed for");
        Ticks(&gs, 60, 0, 0, 0, 0.0f);
        NetSim_SetGun(&gs, WEAPON_SHOTGUN, true);
        Check(gs.adsFov == shotgun->adsFov && gs.adsSecs == shotgun->adsSecs && gs.adsMoveMul == shotgun->adsMoveMul, "and at the hip the new gun's numbers are taken");
    }

    printf("leaning at a corner, and the eye a shot leaves from\n");
    {
        Floor(true);
        const float standY = 0.0f;
        PlayerController c = Place(21.8f, 38.8f, YAW_E);
        NetSim_SetGun(&c, WEAPON_PISTOL, true);
        const Vector3 eye0 = NetSim_ShotEye(&c);
        Ticks(&c, 1, 0, 0, 0, YAW_E);
        Check(c.leanDir == 0 && c.leanBlend == 0.0f, "the first tick at the corner does nothing (a lean waits a moment)");
        Ticks(&c, (int)ceilf((PLAYER_LEAN_DWELL + 0.05f) * (float)NET_TICK_RATE), 0, 0, 0, YAW_E);
        Check(c.leanDir == 1 && c.leanBlend > 0.0f, "then, with a gun in hand and no button, the player leans toward the opening on the right");
        Ticks(&c, 20, 0, 0, 0, YAW_E);
        Check(c.leanBlend == 1.0f, "and it goes to full");
        const Vector3 eye = NetSim_ShotEye(&c);
        Check(Near(eye.z - eye0.z, PLAYER_LEAN_SHIFT, 0.01f) && Near(eye.x, eye0.x, 0.01f), "the shot's eye is moved sideways by the lean, and not forward or back");
        Check(Near(eye0.y - eye.y, PLAYER_LEAN_DIP, 0.005f), "and down by the dip");
        Check(Near(eye.z, c.camera.position.z, 0.01f) && Near(eye.x, c.camera.position.x, 0.01f), "which is where the screen's camera is sideways");
        Check(Near(c.position.z, 38.8f, 1e-4f) && Near(c.position.x, 21.8f, 1e-4f), "(the body did not move)");
        (void)standY;

        PlayerController l = Place(21.8f, 19.2f, YAW_E);
        NetSim_SetGun(&l, WEAPON_PISTOL, true);
        const Vector3 l0 = NetSim_ShotEye(&l);
        Ticks(&l, 30, 0, 0, 0, YAW_E);
        const Vector3 le = NetSim_ShotEye(&l);
        Check(l.leanDir == -1 && l.leanBlend == -1.0f && Near(l0.z - le.z, PLAYER_LEAN_SHIFT, 0.05f), "at the other end the opening is on the left and so is the eye");

        PlayerController fist = Place(21.8f, 38.8f, YAW_E);
        NetSim_SetGun(&fist, WEAPON_HANDS, true);
        Ticks(&fist, 30, 0, 0, 0, YAW_E);
        Check(fist.leanDir == 0 && fist.leanBlend == 0.0f, "with the hands there is no lean");
        PlayerController dn = Place(21.8f, 38.8f, YAW_E);
        NetSim_SetGun(&dn, WEAPON_PISTOL, false);
        Ticks(&dn, 30, 0, 0, 0, YAW_E);
        Check(dn.leanDir == 0 && dn.leanBlend == 0.0f, "and none for a player who is not up");
        Check(Near(NetSim_ShotEye(&fist).z, 38.8f, 0.001f) && Near(NetSim_ShotEye(&fist).y, NetSim_ShotEye(&dn).y, 1e-4f), "an upright player's eye is the standing eye");
        Check(Near(eye0.y, c.position.y + c.height * 0.4f, 1e-4f) && Near(eye0.x, 21.8f, 1e-4f) && Near(eye0.z, 38.8f, 1e-4f), "upright, the eye is the standing eye: 0.4 of the height up, over the body");
        {   // the room the lean has on each side limits how far the eye goes
            PlayerController q = Place(21.8f, 38.8f, YAW_E);
            q.leanBlend = 1.0f; q.leanRoom[0] = 0.30f; q.leanRoom[1] = 0.10f;
            const Vector3 r = NetSim_ShotEye(&q);
            Check(Near(r.z - 38.8f, 0.10f, 0.002f), "leaning right, the eye goes as far as the room on the right (0.10 m), not the full 0.40");
            q.leanBlend = -1.0f;
            const Vector3 l2 = NetSim_ShotEye(&q);
            Check(Near(38.8f - l2.z, 0.30f, 0.002f), "leaning left, as far as the room on the left (0.30 m)");
            q.leanBlend = 0.5f; q.leanRoom[1] = 1.0f;
            Check(Near(NetSim_ShotEye(&q).z - 38.8f, 0.5f * PLAYER_LEAN_SHIFT, 0.002f), "half a lean is half the distance");
        }
        // the gun put away mid-lean lets it go
        NetSim_SetGun(&c, WEAPON_HANDS, true);
        Ticks(&c, 20, 0, 0, 0, YAW_E);
        Check(c.leanBlend == 0.0f && c.leanDir == 0, "the gun put away mid-lean lets it go");
    }

    printf("the owner's state and the gap that makes the screen correct itself\n");
    {
        Floor(true);
        PlayerController c = Place(21.8f, 38.8f, YAW_E);
        NetSim_SetGun(&c, WEAPON_PISTOL, true);
        Ticks(&c, 30, 0, 0, NET_BTN_AIM, YAW_E);
        Check(c.aimBlend == 1.0f && c.leanDir == 1, "(aimed, and leaning)");
        NetOwnerState o; memset(&o, 0, sizeof o);
        NetSim_Capture(&c, &o);
        Check(o.aimBlend == c.aimBlend && o.leanBlend == c.leanBlend && o.leanDwell == c.leanDwell && o.leanDir == c.leanDir, "the state carries the four numbers");
        PlayerController d = Place(21.8f, 38.8f, YAW_E);
        NetSim_Apply(&d, &o);
        Check(d.aimBlend == c.aimBlend && d.leanBlend == c.leanBlend && d.leanDwell == c.leanDwell && d.leanDir == c.leanDir, "and putting it back restores them");
        Check(NetSim_Error(&c, &o) < 0.01f, "no gap between a player and its own state");
        {   // part way through the wait for a lean, the dwell is what is told
            PlayerController w = Place(21.8f, 38.8f, YAW_E);
            NetSim_SetGun(&w, WEAPON_PISTOL, true);
            Ticks(&w, 2, 0, 0, 0, YAW_E);
            Check(w.leanDwell > 0.0f && w.leanBlend == 0.0f, "(two ticks at the corner: waiting)");
            NetOwnerState wo; memset(&wo, 0, sizeof wo); NetSim_Capture(&w, &wo);
            PlayerController w2 = Place(21.8f, 38.8f, YAW_E);
            NetSim_Apply(&w2, &wo);
            Check(wo.leanDwell == w.leanDwell && w2.leanDwell == w.leanDwell, "the wait so far goes into the state and comes back out");
        }
        NetOwnerState m = o; m.aimBlend = c.aimBlend - 0.06f;
        Check(NetSim_Error(&c, &m) >= 10.0f, "an aim 0.06 off is a gap that slows the walk and moves the eye: the screen corrects");
        m = o; m.aimBlend = c.aimBlend - 0.04f;
        Check(NetSim_Error(&c, &m) < 1.0f, "(0.04 is not worth a correction)");
        m = o; m.leanBlend = c.leanBlend - 0.06f;
        Check(NetSim_Error(&c, &m) >= 10.0f, "a lean 0.06 off is");
        m = o; m.leanBlend = c.leanBlend - 0.04f;
        Check(NetSim_Error(&c, &m) < 1.0f, "(0.04 is not)");
        m = o; m.leanDir = 0;
        Check(NetSim_Error(&c, &m) >= 10.0f, "a lean toward the other side is");
    }

    printf("end to end: the screen's prediction and the server run the same sights\n");
    {
        World();
        RunTicks(40);
        Arsenal *a = Hands();
        Arsenal_Give(a, WEAPON_PISTOL); a->equipT = 1.0f;
        RunTicks(20);                                                      // the screen learns what is in hand
        Check(g_cl.gear.cur == WEAPON_PISTOL, "(the screen knows the pistol is in hand)");
        g_cl.aimReady = false; g_buttons = NET_BTN_AIM;
        RunTicks(30);
        Check(Mine()->aimBlend == 0.0f && g_cl.player.aimBlend == 0.0f, "a screen that says the gun is not ready sends no sights, and neither side aims");
        const unsigned c0 = g_cl.corrections, h0 = g_cl.hardSnaps;
        g_cl.aimReady = true;
        RunTicks(30);
        Check(Mine()->aimBlend == 1.0f, "held on a gun that is ready, the server's player is fully aimed");
        Check(g_cl.player.aimBlend == 1.0f, "and so is the screen's predicted one");
        Check(g_cl.corrections == c0 && g_cl.hardSnaps == h0, "without the server once having to correct the screen: both ran the same sights");
        Camera3D cam; NetPlay_Camera(&g_play, &g_cl, &cam);
        Check(cam.fovy < 60.0f - 1.0f && Near(cam.fovy, pistol->adsFov, 0.2f), "the view is zoomed to the pistol's field of view");

        // a gun that is being brought up cannot be aimed: the server says no, and a held pad is only the sights once the gun is ready
        Check(Mine()->wantAim, "(still aimed)");
        a->equipT = 0.0f;
        RunTicks(1);
        Check(Mine()->aimBlend < 1.0f, "the gun brought up again (equip at 0) lets the server's sights go at once, whatever the screen sent");
        RunTicks(30);
        Check(Mine()->aimBlend == 1.0f, "and they come back once it is up");
        RunTicks(2);
        a->equipT = 0.59f;
        RunTicks(1);
        Check(Mine()->aimBlend < 1.0f, "just short of 0.6 the sights stay out");
        RunTicks(30);
        a->equipT = 0.6f;
        RunTicks(1);
        Check(Mine()->aimBlend == 1.0f, "and at exactly 0.6 they are in");
        a->reloading = true;
        RunTicks(1);
        Check(Mine()->aimBlend < 1.0f, "a reload lets them go too");
        a->reloading = false;
        RunTicks(30);

        // the gun put away on the server: both sides let the sights go
        Arsenal_Equip(a, WEAPON_HANDS);
        RunTicks(30);
        Check(Mine()->aimBlend == 0.0f && g_cl.player.aimBlend == 0.0f && g_cl.gear.cur == WEAPON_HANDS, "hands in hand: no sights on either side, with the pad still held");

        // the look turns less while zoomed in
        g_buttons = 0;
        Arsenal_Equip(a, WEAPON_PISTOL); a->equipT = 1.0f;
        RunTicks(20);
        NetPlay p0, p1; NetPlay_Init(&p0, 0.0f); NetPlay_Init(&p1, 0.0f);
        InputFrame in; memset(&in, 0, sizeof in); in.look = (Vector2){ 100.0f, 0.0f };
        NetPlay_SetSights(&p0, pistol->adsFov, 0.0f);
        NetPlay_Input(&p0, &in, 400.0f);
        NetPlay_SetSights(&p1, pistol->adsFov, 1.0f);
        NetPlay_Input(&p1, &in, 400.0f);
        float d0 = fabsf(p0.look.yaw), d1 = fabsf(p1.look.yaw);
        if (d0 > 3.14159f) d0 = 6.28318f - d0;
        if (d1 > 3.14159f) d1 = 6.28318f - d1;
        Check(d0 > 0.0f && d1 > 0.0f && d1 < d0 * 0.95f, "the same swipe turns the view less when it is zoomed in");
    }

    printf("end to end: the lean at a corner\n");
    {
        World();
        RunTicks(40);
        Floor(true);
        g_srv.map = g_floor; g_cl.map = g_floor;                           // both ends on the hand-built floor with the slab
        Arsenal *a = Hands();
        Arsenal_Give(a, WEAPON_PISTOL); a->equipT = 1.0f;
        TeleportPlayer(Mine(), (Vector3){ 21.8f, 0.0f, 38.8f }, 0.0f);     // at the end of the slab, looking away from it
        RunTicks(60);
        Check(g_cl.gear.cur == WEAPON_PISTOL && Near(g_cl.player.position.x, 21.8f, 0.05f) && Near(g_cl.player.position.z, 38.8f, 0.05f), "(the screen is where the server put the player, with the pistol in hand)");
        Check(Mine()->leanDir == 0 && g_cl.player.leanDir == 0, "looking away from the corner there is no lean on either side");
        g_yaw = YAW_E;                                                     // turn to face the slab: the opening is on the right
        int moved = 0, exact = 0;
        for (int n = 0; n < 20; ++n) {
            const float before = g_cl.player.leanBlend; const unsigned t0 = g_cl.ticksRun;
            while (g_cl.ticksRun == t0) Step1ms();
            if (g_cl.ticksRun != t0 + 1 || !(g_cl.player.leanBlend > before)) continue;
            ++moved; if (g_cl.prevLean == before) ++exact;
        }
        Check(moved >= 3 && exact == moved, "on every tick the lean moved, the blend from before it is kept to draw between");
        RunTicks(20);
        Check(Mine()->leanDir == 1 && Mine()->leanBlend == 1.0f, "facing the slab the server's player leans toward the opening, with no button");
        Check(g_cl.player.leanDir == 1 && g_cl.player.leanBlend == 1.0f, "and so does the screen's predicted one");
        const unsigned c0 = g_cl.corrections;
        RunTicks(30);
        Check(g_cl.corrections == c0 && g_cl.player.leanBlend == 1.0f, "held there, the server never has to correct the screen");
        g_srv.c[g_slot].vit.status = NETV_DOWNED;                          // a player who is down does not lean
        RunTicks(30);
        Check(Mine()->leanBlend == 0.0f && Mine()->leanDir == 0, "a downed player's lean goes on the server (with no teammate to revive them they are soon out: not up either way)");
        Check(g_cl.vit.status != NETV_ALIVE && g_cl.player.leanBlend == 0.0f && g_cl.player.leanDir == 0, "and on the screen, once it has been told");
    }

    printf("the screen keeps the blend from before each tick\n");
    {
        World();
        RunTicks(40);
        Arsenal *a = Hands();
        Arsenal_Give(a, WEAPON_PISTOL); a->equipT = 1.0f;
        RunTicks(20);
        g_cl.aimReady = true; g_buttons = NET_BTN_AIM;
        int moved = 0, exact = 0;
        for (int n = 0; n < 12; ++n) {
            const float before = g_cl.player.aimBlend; const unsigned t0 = g_cl.ticksRun;
            while (g_cl.ticksRun == t0) Step1ms();
            if (g_cl.ticksRun != t0 + 1 || !(g_cl.player.aimBlend > before)) continue;
            ++moved; if (g_cl.prevAim == before) ++exact;
        }
        Check(moved >= 3 && exact == moved, "on every tick the sights moved, the blend from before it is kept to draw between (so the zoom is smooth through its 0.14 s)");
    }

    printf("the view between two ticks\n");
    {
        NetClient c; memset(&c, 0, sizeof c);
        c.prevAim = 0.2f; c.player.aimBlend = 0.6f; c.prevLean = -0.5f; c.player.leanBlend = 0.5f;
        float aim = -1.0f, lean = -1.0f;
        NetClient_BlendsAt(&c, 0.5f, &aim, &lean);
        Check(Near(aim, 0.4f, 1e-5f) && Near(lean, 0.0f, 1e-5f), "half way between the ticks is half way between the blends");
        NetClient_BlendsAt(&c, 0.0f, &aim, &lean);
        Check(Near(aim, 0.2f, 1e-5f) && Near(lean, -0.5f, 1e-5f), "at the start it is the earlier tick's");
        NetClient_BlendsAt(&c, 1.0f, &aim, &lean);
        Check(Near(aim, 0.6f, 1e-5f) && Near(lean, 0.5f, 1e-5f), "at the end the later tick's");
        NetClient_BlendsAt(&c, 3.0f, &aim, &lean);
        Check(Near(aim, 0.6f, 1e-5f) && Near(lean, 0.5f, 1e-5f), "past the end it is held there, not run on");
        NetClient_BlendsAt(&c, -2.0f, &aim, &lean);
        Check(Near(aim, 0.2f, 1e-5f) && Near(lean, -0.5f, 1e-5f), "and before the start held too");
        NetClient_BlendsAt(&c, NAN, &aim, &lean);
        Check(Near(aim, 0.2f, 1e-5f), "a NaN is the start");
        NetClient_BlendsAt(&c, 0.5f, NULL, &lean);
        NetClient_BlendsAt(&c, 0.5f, &aim, NULL);
        Check(1, "(either may be left out)");
    }

    printf("the camera with a lean\n");
    {
        World();
        RunTicks(40);
        g_cl.player.leanBlend = 0.0f; g_cl.prevLean = 0.0f; g_cl.player.leanRoom[0] = g_cl.player.leanRoom[1] = 1.0f;
        Camera3D flat; NetPlay_Camera(&g_play, &g_cl, &flat);
        g_cl.player.leanBlend = 1.0f; g_cl.prevLean = 1.0f;
        Camera3D lean; NetPlay_Camera(&g_play, &g_cl, &lean);
        const float side = hypotf(lean.position.x - flat.position.x, lean.position.z - flat.position.z);
        Check(Near(side, PLAYER_LEAN_SHIFT, 0.02f), "a full lean moves the camera sideways by the lean distance");
        Check(lean.position.y < flat.position.y - PLAYER_LEAN_DIP * 0.8f, "and down by the dip");
        Check(fabsf(lean.up.x) + fabsf(lean.up.z) > 0.1f && fabsf(flat.up.x) + fabsf(flat.up.z) < 0.01f, "and tilts the view; without it the view is upright");
        for (int i = 0; i < 100 && (NetClient_Alpha(&g_cl) < 0.3f || NetClient_Alpha(&g_cl) > 0.7f); ++i) Step1ms();      // a moment part way between two ticks
        g_cl.player.leanBlend = 1.0f; g_cl.prevLean = -1.0f; g_cl.player.leanRoom[0] = g_cl.player.leanRoom[1] = 1.0f;
        const float a = NetClient_Alpha(&g_cl);
        Camera3D flat2; g_cl.player.leanBlend = 0.0f; g_cl.prevLean = 0.0f; NetPlay_Camera(&g_play, &g_cl, &flat2);
        g_cl.player.leanBlend = 1.0f; g_cl.prevLean = -1.0f;
        Camera3D mid; NetPlay_Camera(&g_play, &g_cl, &mid);
        const float want = fabsf(-1.0f + 2.0f * a) * PLAYER_LEAN_SHIFT;
        Check(a >= 0.3f && a <= 0.7f && Near(hypotf(mid.position.x - flat2.position.x, mid.position.z - flat2.position.z), want, 0.02f), "the lean the camera shows is the one between the ticks (from -1 to 1 here), not the latest");
    }

    printf(g_failures ? "\nFAILED (%d failures)\n" : "\nALL PASSED (%d failures)\n", g_failures);
    return g_failures ? 1 : 0;
}
#endif
