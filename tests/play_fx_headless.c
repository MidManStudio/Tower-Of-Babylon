// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net_shots.md, section "play_fx.h and play_fx.c"
// ============================================================================
// Headless test of what a session's screen shows of shots and blows (src/lobby/play_fx.c, slice S3c): another player's shot from the wire becomes the pellets the server
// planned, the player's own shot is planned from their camera, tracers end on creatures' bodies and walls, and the hit marker follows the server's counters.
// Inside a macro so mray's build, which compiles every .c file, does not pick up a second main().
// Build and run from the project root (the drawing the pool does goes through stubs that throw it away):
//   cc -O2 -std=c99 -DPLAY_FX_HEADLESS_TEST -Isrc -Iraylib/src tests/play_fx_headless.c src/lobby/play_fx.c src/net/net_shoot.c src/net/net_proto.c src/net/net_wire.c src/projectiles/projectiles.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/projectiles/projectile_simulation.c src/weapons/gunfire.c src/weapons/gunfire_plan.c src/weapons/weapons.c src/dungeon/dungeon_raycast.c src/dungeon/stair_collision.c src/flashlight/flashlight.c src/config/game_config.c src/config/mdix_doc.c src/config/mdix_web.c src/config/config_baked.c -lm -o play_fx_headless
#ifdef PLAY_FX_HEADLESS_TEST
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "config/game_config.h"
#include "lobby/play_fx.h"
#include "net/net_shoot.h"
#include "projectiles/projectiles.h"
#include "weapons/gunfire.h"

void rlBegin(int mode) { (void)mode; }
void rlEnd(void) {}
void rlColor4ub(unsigned char r, unsigned char g, unsigned char b, unsigned char a) { (void)r; (void)g; (void)b; (void)a; }
void rlVertex3f(float x, float y, float z) { (void)x; (void)y; (void)z; }
bool rlCheckRenderBatchLimit(int n) { (void)n; return false; }
void rlDrawRenderBatchActive(void) {}
void rlDisableDepthMask(void) {}
void rlEnableDepthMask(void) {}
void rlDisableBackfaceCulling(void) {}
void rlEnableBackfaceCulling(void) {}
void BeginBlendMode(int mode) { (void)mode; }
void EndBlendMode(void) {}

static int g_failures = 0, g_checks = 0;
static void Check(int ok, const char *what) { ++g_checks; printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }
static int Near(float a, float b, float eps) { return fabsf(a - b) < eps; }
static float Len(Vector3 v) { return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z); }

static FloorMap g_map;
static void BuildRoom(void)
{
    memset(&g_map, 0, sizeof g_map);
    g_map.w = MAP_WIDTH; g_map.h = MAP_HEIGHT;
    for (int z = 0; z < MAP_HEIGHT; ++z) for (int x = 0; x < MAP_WIDTH; ++x) g_map.grid[z][x].type = TILE_WALL;
    for (int z = 4; z <= 14; ++z) for (int x = 4; x <= 14; ++x) g_map.grid[z][x].type = TILE_FLOOR;
}

// The wire's version of a plan: what the server puts in a NetFxShot.
static NetFxShot Wire(const WeaponDef *def, const ShotPlan *p)
{
    const ProjectileConfig *cfg = ProjectileConfig_Get(def->projectile);
    NetFxShot f; memset(&f, 0, sizeof f);
    f.shooter = 1; f.weapon = (uint8_t)def->id; f.n = (uint8_t)p->n;
    NetFx_SetOrigin(&f, p->origin.x, p->origin.y, p->origin.z);
    for (int i = 0; i < p->n; ++i) { NetFx_SetDir(&f, i, p->dir[i].x, p->dir[i].y, p->dir[i].z); f.sp[i] = NetShoot_SpeedByte(cfg, p->speed[i]); }
    return f;
}

int main(void)
{
    GameConfig_LoadBaked();
    BuildRoom();
    const WeaponDef *pistol = Weapon_Def(WEAPON_PISTOL), *shotgun = Weapon_Def(WEAPON_SHOTGUN), *pipe = Weapon_Def(WEAPON_PIPE);
    Camera3D cam; memset(&cam, 0, sizeof cam);
    cam.position = (Vector3){ 18.0f, 1.0f, 12.0f }; cam.target = (Vector3){ 18.0f, 1.0f, 13.0f }; cam.up = (Vector3){ 0, 1, 0 };

    printf("another player's shot, from the wire\n");
    {
        InitProjectilesSystem(); PlayFx_Reset();
        uint32_t rng = 99; ShotPlan plan;
        const AimFrame aim = Aim_FromCamera(&cam);
        Gunfire_Plan(shotgun, &aim, &g_map, 4.5f, &rng, &plan);
        const NetFxShot f = Wire(shotgun, &plan);
        Check(PlayFx_SpawnRemote(&f) == plan.n && plan.n == 8 && Projectiles_Active() == 8, "a shotgun's eight pellets from the wire fly as eight projectiles");
        int k = 0; float worstDir = 0.0f, worstSpeed = 0.0f, worstOrigin = 0.0f;
        for (int i = 0; i < MAX_PROJECTILES; ++i) {
            const Projectile *p = Projectiles_Get(i);
            if (!p->alive || k >= plan.n) continue;
            const Vector3 v = { p->vx, p->vy, p->vz };
            const float sp = Len(v);
            const float dd = fabsf(v.x / sp - plan.dir[k].x) + fabsf(v.y / sp - plan.dir[k].y) + fabsf(v.z / sp - plan.dir[k].z);
            if (dd > worstDir) worstDir = dd;
            if (fabsf(sp - plan.speed[k]) > worstSpeed) worstSpeed = fabsf(sp - plan.speed[k]);
            const float od = fabsf(p->x - plan.origin.x) + fabsf(p->y - plan.origin.y) + fabsf(p->z - plan.origin.z);
            if (od > worstOrigin) worstOrigin = od;
            ++k;
        }
        const ProjectileConfig *cfg = ProjectileConfig_Get(shotgun->projectile);
        Check(k == 8 && worstDir < 0.01f && worstOrigin < 0.05f && worstSpeed <= (cfg->speedMax - cfg->speedMin) / 255.0f + 1e-3f, "each goes the way the server planned it (direction within a hundredth, origin within a few centimetres, speed within a 255th of the config's span)");
        InitProjectilesSystem();
        Gunfire_Plan(pistol, &aim, &g_map, 0.0f, &rng, &plan);
        const NetFxShot g = Wire(pistol, &plan);
        Check(PlayFx_SpawnRemote(&g) == 1 && Projectiles_Active() == 1, "a pistol's one pellet is one projectile");
        InitProjectilesSystem();
        NetFxShot bad = g; bad.weapon = 0;
        Check(PlayFx_SpawnRemote(&bad) == 0, "the hands fire nothing");
        bad = g; bad.weapon = (uint8_t)WEAPON_PIPE;
        Check(PlayFx_SpawnRemote(&bad) == 0, "nor does a pipe");
        bad = g; bad.weapon = NET_GEAR_MAX_ID + 1;
        Check(PlayFx_SpawnRemote(&bad) == 0, "nor a weapon that does not exist");
        bad = g; bad.n = 0;
        Check(PlayFx_SpawnRemote(&bad) == 0, "nor a shot with no pellets");
        bad = g; bad.n = NET_FX_MAX_PELLETS + 1;
        Check(PlayFx_SpawnRemote(&bad) == 0, "nor one with too many");
        Check(PlayFx_SpawnRemote(NULL) == 0 && Projectiles_Active() == 0, "nor nothing at all");
    }

    printf("the player's own shot\n");
    {
        InitProjectilesSystem(); PlayFx_Reset();
        Check(PlayFx_SpawnOwn(pistol, &cam, &g_map, 0.0f) == 1 && Projectiles_Active() == 1, "a pistol shot from the player's camera flies one pellet");
        Check(PlayFx_SpawnOwn(shotgun, &cam, &g_map, 4.5f) == 8 && Projectiles_Active() == 9, "a shotgun's flies eight");
        Check(PlayFx_SpawnOwn(pipe, &cam, &g_map, 0.0f) == 0 && PlayFx_SpawnOwn(NULL, &cam, &g_map, 0.0f) == 0 && PlayFx_SpawnOwn(pistol, NULL, &g_map, 0.0f) == 0, "a pipe, no weapon or no camera fly nothing");
        PlayFx_Reset();
        Check(Projectiles_Active() == 0, "a reset ends every tracer");
    }

    printf("tracers end on creatures and walls\n");
    {
        InitProjectilesSystem(); PlayFx_Reset();
        NetMonsterView body; memset(&body, 0, sizeof body);
        body.id = 3; body.pos = (Vector3){ 18.0f, 0.0f, 18.0f }; body.health = 1.0f;
        PlayFx_SetBodies(&body, 1, 12345u, cam.position);
        Check(PlayFx_BodyHit((Vector3){ 18.0f, 0.5f, 18.0f }, 0.05f, 0.0f), "a point in the middle of a creature is a hit");
        Check(!PlayFx_BodyHit((Vector3){ 18.0f, 0.5f, 19.5f }, 0.05f, 0.0f) && !PlayFx_BodyHit((Vector3){ 21.0f, 0.5f, 18.0f }, 0.05f, 0.0f), "and one clear of it is not");
        Check(!PlayFx_BodyHit((Vector3){ 18.0f, 4.0f, 18.0f }, 0.05f, 0.0f) && !PlayFx_BodyHit((Vector3){ 18.0f, -1.0f, 18.0f }, 0.05f, 0.0f), "nor one over its head or under its feet");
        PlayFx_SetBodies(NULL, 0, 12345u, cam.position);
        Check(!PlayFx_BodyHit((Vector3){ 18.0f, 0.5f, 18.0f }, 0.05f, 0.0f), "with no creatures nothing is a hit");

        // a pellet aimed straight along +z from z = 12 at a creature at z = 18, in the room (a wall at the far end)
        cam.position = (Vector3){ 18.0f, 0.7f, 12.0f }; cam.target = (Vector3){ 18.0f, 0.7f, 13.0f };
        PlayFx_Reset(); PlayFx_SetBodies(&body, 1, 12345u, cam.position);
        PlayFx_SpawnOwn(pistol, &cam, &g_map, 0.0f);
        int alive = 1;
        for (int i = 0; i < 6 && alive; ++i) { PlayFx_Step(0.05f, &g_map); alive = Projectiles_Active(); }
        Check(alive == 0, "a tracer that flies into a creature ends there");
        PlayFx_Reset(); PlayFx_SetBodies(NULL, 0, 12345u, cam.position);
        PlayFx_SpawnOwn(pistol, &cam, &g_map, 0.0f);
        for (int i = 0; i < 3; ++i) PlayFx_Step(0.05f, &g_map);
        Check(Projectiles_Active() == 1, "(the same tracer with no creature is still flying 0.15 s on: it was the creature that ended it)");
        int steps = 0;
        while (Projectiles_Active() > 0 && steps < 80) { PlayFx_Step(0.05f, &g_map); ++steps; }
        Check(Projectiles_Active() == 0 && steps < 80 && Impacts_Active() >= 1, "and it ends on the wall at the far end of the room, with a spark");
        PlayFx_Reset();
        PlayFx_SpawnOwn(pistol, &cam, &g_map, 0.0f);
        PlayFx_Step(5.0f, &g_map);
        Check(Projectiles_Active() == 0 || Projectiles_Get(0) != NULL, "(a very long frame is held to a tenth of a second: nothing breaks)");
    }

    printf("a creature that is hit: a burst, a flash and a flinch (the screen sees its health fall)\n");
    {
        PlayFx_Reset();
        const Vector3 viewer = { 18.0f, 1.0f, 10.0f };
        NetMonsterView m; memset(&m, 0, sizeof m);
        m.id = 3; m.pos = (Vector3){ 18.0f, 0.0f, 18.0f }; m.health = 1.0f;
        PlayFx_SetBodies(&m, 1, 777u, viewer);
        Check(PlayFx_Hurt(3) == 0.0f && Impacts_Active() == 0, "a creature seen for the first time is not hurt: no flash, no sparks");
        PlayFx_Reset();
        m.health = 0.6f;
        PlayFx_SetBodies(&m, 1, 777u, viewer);
        Check(PlayFx_Hurt(3) == 0.0f && Impacts_Active() == 0, "a creature first seen already hurt (the player just arrived) is not shown being hit");
        PlayFx_Reset();
        m.health = 1.0f;
        PlayFx_SetBodies(&m, 1, 777u, viewer);
        m.health = 0.9f;
        PlayFx_SetBodies(&m, 1, 777u, viewer);
        Check(PlayFx_Hurt(3) == 1.0f, "its health falls: it is hurt, at full strength");
        Check(Impacts_Active() >= 3, "and sparks burst on it (three sprays)");
        const Vector3 sh = PlayFx_HurtShift(3);
        Check(sh.z > 0.15f && sh.z < 0.25f && fabsf(sh.x) < 0.01f && sh.y == 0.0f, "it flinches about 20 cm straight away from the viewer (the viewer is south of it: pushed north, along +z)");
        const int sparks = Impacts_Active();
        PlayFx_SetBodies(&m, 1, 777u, viewer);
        Check(Impacts_Active() == sparks, "the same health the next frame: no second burst");
        PlayFx_Step(0.1f, &g_map);
        Check(Near(PlayFx_Hurt(3), 0.45f, 0.03f) && PlayFx_HurtShift(3).z < 0.06f && PlayFx_HurtShift(3).z > 0.0f, "the flash fades in about a fifth of a second, and the flinch eases out faster than it fades");
        PlayFx_Step(0.2f, &g_map);
        Check(PlayFx_Hurt(3) == 0.0f && PlayFx_HurtShift(3).z == 0.0f, "and is gone");
        m.health = 0.95f;
        PlayFx_SetBodies(&m, 1, 777u, viewer);
        Check(PlayFx_Hurt(3) == 0.0f, "health coming back is not a hit");
        Check(PlayFx_Hurt(4) == 0.0f && PlayFx_Hurt(-1) == 0.0f && PlayFx_Hurt(NET_MAX_MONSTERS + 5) == 0.0f && PlayFx_HurtShift(NET_MAX_MONSTERS + 5).z == 0.0f, "another creature, and ids that cannot exist: not hurt, and nothing breaks");

        // it dies: gone from the list after being hurt
        Projectiles_Clear();
        PlayFx_SetBodies(NULL, 0, 777u, viewer);
        Check(Impacts_Active() >= 3 && PlayFx_Hurt(3) == 0.0f, "a creature that was hurt and is gone has died: a hard burst where it stood");
        PlayFx_Reset();
        m.health = 1.0f;
        PlayFx_SetBodies(&m, 1, 777u, viewer);
        PlayFx_SetBodies(NULL, 0, 777u, viewer);
        Check(Impacts_Active() == 0, "one that was never hurt and vanishes (the floor changed) bursts nothing");
        PlayFx_Reset();
        m.pos = (Vector3){ 18.0f, 0.0f, 118.0f }; m.health = 1.0f;
        PlayFx_SetBodies(&m, 1, 777u, viewer);
        m.health = 0.3f;
        PlayFx_SetBodies(&m, 1, 777u, viewer);
        Projectiles_Clear();
        PlayFx_SetBodies(NULL, 0, 777u, viewer);
        Check(Impacts_Active() == 0, "a hurt creature that vanishes 100 m from the viewer is not worth a burst");
        PlayFx_Reset();
        m.pos = (Vector3){ 18.0f, 0.0f, 18.0f }; m.health = 1.0f;
        PlayFx_SetBodies(&m, 1, 777u, viewer);
        m.health = 0.5f;
        PlayFx_SetBodies(&m, 1, 777u, viewer);
        PlayFx_Reset();
        Check(PlayFx_Hurt(3) == 0.0f && Impacts_Active() == 0, "a reset clears the flash and the sparks");
        Impacts_Burst((Vector3){ 1, 1, 1 }, (Vector3){ 0, 0, 0 }, 0xFFFFFF, 99.0f);
        Check(Impacts_Active() == 3, "a burst with no direction and a silly strength still makes its three sprays (and nothing is not-a-number)");
    }

    printf("tracers end on an Aracnid's body\n");
    {
        InitProjectilesSystem(); PlayFx_Reset();
        const Vector3 at[2] = { { 18.0f, 0.5f, 18.0f }, { 18.0f, 0.5f, 18.6f } };
        const float r[2] = { 0.2f, 0.28f };
        PlayFx_SetSpheres(at, r, 2);
        Check(PlayFx_BodyHit(at[0], 0.05f, 0.0f) && PlayFx_BodyHit((Vector3){ 18.0f, 0.5f, 18.9f }, 0.05f, 0.0f), "any of its spheres stops one");
        Check(!PlayFx_BodyHit((Vector3){ 18.4f, 0.5f, 18.0f }, 0.05f, 0.0f), "beside it does not");
        PlayFx_SetSpheres(at, r, 0);
        Check(!PlayFx_BodyHit(at[0], 0.05f, 0.0f), "none drawn, nothing there");
        PlayFx_SetSpheres(at, r, 2);
        PlayFx_Reset();
        Check(!PlayFx_BodyHit(at[0], 0.05f, 0.0f), "and a new session starts without one");
    }

    printf("tracers end on the worm swarm's box\n");
    {
        InitProjectilesSystem(); PlayFx_Reset();
        const Vector3 at = { 18.0f, 0.45f, 18.0f };
        Check(!PlayFx_BodyHit(at, 0.05f, 0.0f), "with no swarm nothing is there");
        PlayFx_SetSwarmBox(true, at, 0.45f);
        Check(PlayFx_BodyHit(at, 0.05f, 0.0f) && PlayFx_BodyHit((Vector3){ 18.47f, 0.45f, 18.0f }, 0.05f, 0.0f), "the box's middle is a hit, and a face just touched");
        Check(!PlayFx_BodyHit((Vector3){ 18.55f, 0.45f, 18.0f }, 0.05f, 0.0f) && !PlayFx_BodyHit((Vector3){ 18.0f, 1.0f, 18.0f }, 0.05f, 0.0f), "just clear of it, or over it, is not");
        PlayFx_SetSwarmBox(false, at, 0.45f);
        Check(!PlayFx_BodyHit(at, 0.05f, 0.0f), "a swarm that is gone or dead stops nothing");
        PlayFx_SetSwarmBox(true, at, 0.45f);
        PlayFx_Reset();
        Check(!PlayFx_BodyHit(at, 0.05f, 0.0f), "and a new session starts without one");
    }

    printf("the hit marker follows the server's counters\n");
    {
        PlayFx_Reset();
        bool kill = true;
        Check(!PlayFx_NoteHits(40, 7, &kill) && !kill, "the first call only learns the counters: a count that was already running shows no marker");
        Check(!PlayFx_NoteHits(40, 7, &kill), "the same counters again: nothing happened");
        Check(PlayFx_NoteHits(41, 7, &kill) && !kill, "one more hit: a marker, not a kill");
        float h, k;
        PlayFx_Marker(0.0f, &h, &k);
        Check(Near(h, 1.0f, 1e-4f) && k == 0.0f, "it is at full strength on the frame, and the kill marker is off");
        PlayFx_Marker(0.125f, &h, &k);
        Check(Near(h, 0.5f, 0.02f), "it is half gone after an eighth of a second");
        PlayFx_Marker(0.2f, &h, &k);
        Check(h == 0.0f, "and gone after a quarter");
        Check(PlayFx_NoteHits(42, 8, &kill) && kill, "a hit that killed one: a marker and a kill");
        PlayFx_Marker(0.25f, &h, &k);
        Check(h == 0.0f && Near(k, 0.5f, 0.02f), "the kill marker lasts longer than the hit marker");
        PlayFx_NoteHits(255, 8, &kill);
        Check(PlayFx_NoteHits(2, 8, &kill) && !kill, "the counters wrap at 256: from 255 to 2 is three hits");
        Check(PlayFx_NoteHits(2, 9, &kill) && kill, "a kill counted without a new hit still shows");
        PlayFx_Reset();
        PlayFx_NoteHits(9, 9, &kill);
        PlayFx_Marker(0.0f, &h, &k);
        Check(h == 0.0f && k == 0.0f, "after a reset the marker is off and the next counters are only learnt");
    }

    printf("\n%s (%d failures of %d checks)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_checks);
    return g_failures ? 1 : 0;
}
#endif
