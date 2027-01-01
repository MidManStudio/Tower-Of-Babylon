// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/testing.md, section "sim_diff_headless.c", and docs/merge_scope.md, section "WP0"
// ============================================================================
// The STANDING DIFFERENTIAL TEST of the merge (docs/merge_scope.md, WP0): the same scripted commands are played through single play (GameSim) and
// through a one-player local session (a server and a client over the in-process loopback, src/net/local_session.h), each from the same floor and
// the same start (the whole player, the arsenal and the bag are copied from one to the other), and the observables are compared tick by tick:
// where the player is, the stamina, the body's flags, the speed, the health, the rounds in the gun, in the bag, the medkits, the sights and the lean.
//
// It is a report AND a guard. KNOWN_GAPS below lists every (script, observable) that differs TODAY and why. A pair that differs and is not listed
// FAILS (single play and a session have moved apart: a rule changed in one place). A listed pair that no longer differs FAILS too (a gap closed:
// take it off the list, so the list stays the true size of what the merge still has to do). The test stays until GameSim is deleted (WP8): it is
// the proof that single play did not change.
// Build and run from the project root (the raylib sources are only read for their headers):
//   cc -O2 -std=c99 -DSIM_DIFF_HEADLESS_TEST -Isrc -Iraylib/src tests/sim_diff_headless.c src/net/local_session.c src/net/net_wire.c src/net/net_proto.c src/net/net_loopback.c src/net/net_move_sim.c src/net/net_server.c src/floor/floor_places.c src/net/net_floor.c src/net/net_modes.c src/net/net_vitals.c src/net/net_gear.c src/net/net_history.c src/net/net_client.c src/sim/game_sim.c src/input/input_latch.c src/inventory/bag_rules.c src/inventory/torch_rules.c src/sim/sim_events.c src/floor/floor_game.c src/floor/floor_run.c src/floor/floor_config.c src/weapons/weapons.c src/weapons/parts.c src/weapons/pickups.c src/weapons/pickups_solo.c src/weapons/vm_model.c src/weapons/gunfire.c src/weapons/gunfire_plan.c src/projectiles/projectiles.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/projectiles/projectile_simulation.c src/flashlight/flashlight.c src/config/game_config.c src/config/mdix_doc.c src/config/mdix_web.c src/config/config_baked.c src/enemies/enemy_manager.c src/enemies/monsters_config.c src/enemies/spider.c src/enemies/spider_ai.c src/enemies/spider_draw.c src/dungeon/dungeon_raycast.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c src/dungeon/staircase.c src/dungeon/floor_window.c src/player/player_controller.c src/inventory/item_types.c src/inventory/item_load.c src/inventory/inventory.c src/core/timers.c src/core/fixed_step.c src/swarm/swarm.c src/swarm/swarm_config.c src/swarm/swarm_register.c src/obstacles/obstacles.c -lm -o sim_diff_headless
#ifdef SIM_DIFF_HEADLESS_TEST
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "config/game_config.h"
#include "dungeon/floor_access.h"
#include "enemies/enemy_manager.h"
#include "enemies/enemy_plan.h"
#include "floor/floor_game.h"
#include "inventory/inventory.h"
#include "net/local_session.h"
#ifdef TOWER_GVEX
#include "gvex/gvex_world.h"
#include "net/net_swarm.h"
#include "net/net_spiders.h"
#endif
#include "net/net_proto.h"
#include "obstacles/obstacles.h"
#include "projectiles/projectiles.h"
#include "rlgl.h"
#include "dungeon/floor_elevator.h"
#include "enemies/spider.h"
#include "sim/game_sim.h"
#include "swarm/swarm_config.h"
#include "weapons/weapons.h"

// ---- stand-ins for what a window would be: drawing does nothing, the clock is never read ----
double GetTime(void) { return 0.0; }
float GetFrameTime(void) { return 0.0f; }
void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCubeWires(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCylinderEx(Vector3 a, Vector3 b, float r0, float r1, int sides, Color c) { (void)a; (void)b; (void)r0; (void)r1; (void)sides; (void)c; }
void DrawCylinder(Vector3 p, float rt, float rb, float h, int s, Color c) { (void)p; (void)rt; (void)rb; (void)h; (void)s; (void)c; }
void DrawCylinderWires(Vector3 p, float rt, float rb, float h, int s, Color c) { (void)p; (void)rt; (void)rb; (void)h; (void)s; (void)c; }
void DrawSphereEx(Vector3 p, float r, int a, int b, Color c) { (void)p; (void)r; (void)a; (void)b; (void)c; }
Color Fade(Color c, float a) { (void)a; return c; }
const char *TextFormat(const char *fmt, ...) { static char b[8][512]; static int i = 0; char *o = b[i++ & 7]; va_list ap; va_start(ap, fmt); vsnprintf(o, 512, fmt, ap); va_end(ap); return o; }
void BeginBlendMode(int m) { (void)m; }
void EndBlendMode(void) {}
void rlBegin(int m) { (void)m; }
void rlEnd(void) {}
void rlColor4ub(unsigned char r, unsigned char g, unsigned char b, unsigned char a) { (void)r; (void)g; (void)b; (void)a; }
void rlVertex3f(float x, float y, float z) { (void)x; (void)y; (void)z; }
bool rlCheckRenderBatchLimit(int n) { (void)n; return false; }
void rlDrawRenderBatchActive(void) {}
void rlSetTexture(unsigned int id) { (void)id; }
void rlTexCoord2f(float x, float y) { (void)x; (void)y; }
Texture2D LoadTexture(const char *path) { (void)path; return (Texture2D){ 0 }; }
void rlDisableBackfaceCulling(void) {}
void rlEnableBackfaceCulling(void) {}
void rlDisableDepthMask(void) {}
void rlEnableDepthMask(void) {}

static int g_failures = 0, g_checks = 0;
static void Check(int ok, const char *what) { ++g_checks; printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }

#define SEED 4251u
#define MAX_TICKS 1800

// ---- what is compared ------------------------------------------------------------------------------------------------
enum { O_X, O_Y, O_Z, O_STAMINA, O_FLAGS, O_SPEED, O_HP, O_EXTRA, O_MAG, O_RESERVE, O_MEDKITS, O_AIM, O_LEAN, O_HELD, O_SWARM_X, O_SWARM_Z, O_SWARM_HP, O_SPIDER_X, O_SPIDER_Y, O_SPIDER_Z, O_SPIDER_HP,
       O_FLOOR, O_CLOCK, O_PROGRESS, O_COUNTDOWN, O_POWER, O_LIFT, O_SIZE, O_GHOUL_X, O_GHOUL_Y, O_GHOUL_Z, O_COUNT };
static const char *const OBS_NAME[O_COUNT] = { "x", "y", "z", "stamina", "flags", "speed", "health", "extra health", "magazine", "reserve rounds", "medkits", "sights", "lean", "weapon in hand", "swarm x", "swarm z", "swarm health", "spider x", "spider y", "spider z", "spider health", "floor number", "clock phase", "console progress", "countdown", "generator", "elevator", "floor size", "ghoul x", "ghoul y", "ghoul z" };
static const float OBS_TOL[O_COUNT] = { 0.002f, 0.002f, 0.002f, 0.05f, 0.5f, 0.01f, 0.01f, 0.01f, 0.5f, 0.5f, 0.5f, 0.01f, 0.01f, 0.5f, 0.002f, 0.002f, 0.01f, 0.002f, 0.002f, 0.002f, 0.01f, 0.5f, 0.5f, 0.002f, 0.02f, 0.5f, 0.5f, 0.5f, 0.002f, 0.002f, 0.002f };
typedef struct { float v[O_COUNT]; } Obs;

static float Flags(const PlayerController *p)
{
    return (float)((p->sprinting ? 1 : 0) | (p->sliding ? 2 : 0) | (p->diving ? 4 : 0) | (p->rolling ? 8 : 0) | (p->lying ? 16 : 0) | (p->isGrounded ? 32 : 0));
}
static void Fill(Obs *o, const PlayerController *p, float hp, float extra, const Arsenal *a, const Inventory *inv)
{
    o->v[O_X] = p->position.x; o->v[O_Y] = p->position.y; o->v[O_Z] = p->position.z;
    o->v[O_STAMINA] = p->stamina; o->v[O_FLAGS] = Flags(p);
    o->v[O_SPEED] = hypotf(p->moveVel.x, p->moveVel.z);
    o->v[O_HP] = hp; o->v[O_EXTRA] = extra;
    o->v[O_MAG] = (float)a->mag[WEAPON_PISTOL];
    o->v[O_RESERVE] = (float)Inventory_Count(inv, Item_ForAmmo(AMMO_PISTOL));
    o->v[O_MEDKITS] = (float)Inventory_Count(inv, ITEM_MEDKIT);
    o->v[O_AIM] = p->aimBlend; o->v[O_LEAN] = p->leanBlend;
    o->v[O_HELD] = (float)a->current;
    o->v[O_SWARM_X] = o->v[O_SWARM_Z] = o->v[O_SWARM_HP] = 0.0f;         // filled in the swarm script only (FillSwarm)
    o->v[O_SPIDER_X] = o->v[O_SPIDER_Y] = o->v[O_SPIDER_Z] = o->v[O_SPIDER_HP] = 0.0f;      // and in the spider script (FillSpider)
}
static void FillSpider(Obs *o, const Spider *s)
{
    o->v[O_SPIDER_X] = s->pos.x; o->v[O_SPIDER_Y] = s->pos.y; o->v[O_SPIDER_Z] = s->pos.z; o->v[O_SPIDER_HP] = s->active ? s->health.hp : 0.0f;
}
static void FillFloor(Obs *o, int floorNumber, int size, const FloorGame *f)
{
    o->v[O_SIZE] = (float)size;
    o->v[O_FLOOR] = (float)floorNumber; o->v[O_CLOCK] = (float)FloorGame_Phase(f); o->v[O_PROGRESS] = FloorGame_ConsoleProgress(f);
    o->v[O_COUNTDOWN] = FloorGame_CountdownLeft(f); o->v[O_POWER] = (float)FloorGame_PowerPhase(f); o->v[O_LIFT] = (float)FloorGame_ElevatorPhase(f);
}
static void FillSwarm(Obs *o, const Swarm *s) { o->v[O_SWARM_X] = s->core.x; o->v[O_SWARM_Z] = s->core.z; o->v[O_SWARM_HP] = s->health; }

// ---- the scripts: one NetCmd per tick (the wire's own rounding; GameSim is given the same rounded numbers) ---------------------
// A step of a floor script: before the command of that tick runs, both players are put at a place of the floor (tick -1 ends the list).
enum { TO_CONSOLE, TO_PORTAL, TO_GENERATOR, TO_LIFT_DOOR, TO_LIFT_CAR,      // single play's player is put there, the session's copied to the same spot
       C_CONSOLE, C_BAY, C_PORTAL, C_GENERATOR, C_LIFT, C_SPAWN, C_POWER, C_JUMP };     // a cheat panel button, tapped in each program
typedef struct { int tick, to; } Act;
typedef struct { const char *name; int ticks; void (*cmd)(int i, NetCmd *c); int prep; const Act *acts; } Script;
enum { PREP_NONE = 0, PREP_HURT = 1, PREP_CREATURE = 2, PREP_SWARM = 3, PREP_SPIDER = 4, PREP_FLOOR = 5, PREP_CLIMB = 6 };   // PREP_FLOOR: the stair clock's scripts, with god mode on both sides (what the clock calls must not matter)   // PREP_SWARM, PREP_SPIDER: that creature is put 5 m from the start on both sides (the run with creatures only)   // PREP_HURT: health 40 on both sides before the first tick (the medkit script); PREP_CREATURE: the player stands beside single play's first creature (the others
                                     // PREP_CLIMB: one ghoul at the foot of a corner flight, the player two runs up it (god mode: the walk is what is compared)
                                                            // scripts run with single play's creatures put out: the session of this build has none, and where the plan puts them depends on the floor generator)

static NetCmd Cmd(float mx, float my, float yaw, float pitch, unsigned buttons) { return NetCmd_Make(mx, my, yaw, pitch, (uint16_t)buttons); }
static void S_stand(int i, NetCmd *c)   { (void)i; *c = Cmd(0, 0, 0.5f, 0, 0); }
// Up by the stairs: the console is held until it unlocks, the countdown runs out, and the portal is stepped into.
static void S_stairs(int i, NetCmd *c)  { *c = Cmd(0, 0, 0.5f, 0, i >= 6 && i < 330 ? NET_BTN_USEHELD : 0); }
static const Act A_stairs[] = { { 5, TO_CONSOLE }, { 1260, TO_PORTAL }, { -1, 0 } };
// Up by the elevator: the generator is started, the console worked while it runs, then the lift is opened, entered and sent.
static void S_lift(int i, NetCmd *c)
{
    const unsigned held = (i >= 6 && i < 200) || (i >= 212 && i < 540) ? NET_BTN_USEHELD : 0;
    *c = Cmd(0, 0, 0.5f, 0, held | (i == 1425 || i == 1490 ? NET_BTN_USE : 0));
}
static const Act A_lift[] = { { 5, TO_GENERATOR }, { 210, TO_CONSOLE }, { 1420, TO_LIFT_DOOR }, { 1485, TO_LIFT_CAR }, { -1, 0 } };
// The one cheat panel: each place, the power, and a jump to floor three at another size.
static const Act A_panel[] = { { 5, C_CONSOLE }, { 20, C_BAY }, { 35, C_PORTAL }, { 50, C_GENERATOR }, { 65, C_LIFT }, { 80, C_SPAWN }, { 95, C_POWER }, { 110, C_JUMP },
                               { 150, C_CONSOLE }, { -1, 0 } };
static void S_walk(int i, NetCmd *c)    { (void)i; *c = Cmd(0, -1, 0.5f, 0, 0); }
static void S_turn(int i, NetCmd *c)    { *c = Cmd(0, -1, 0.5f + 0.03f * (float)i, 0.1f * sinf(0.1f * (float)i), 0); }
static void S_strafe(int i, NetCmd *c)  { *c = Cmd(i < 45 ? 1.0f : -1.0f, 0, 0.5f, 0, 0); }
static void S_sprint(int i, NetCmd *c)  { (void)i; *c = Cmd(0, -1, 0.5f, 0, NET_BTN_SPRINT); }
static void S_slide(int i, NetCmd *c)   { *c = Cmd(0, -1, 0.5f, 0, NET_BTN_SPRINT | (i == 40 ? NET_BTN_SLIDE : 0)); }
static void S_dive(int i, NetCmd *c)    { *c = Cmd(i < 80 ? 1.0f : 0.0f, 0, 0.5f, 0, (i < 80 ? NET_BTN_SPRINT : 0) | (i == 30 ? NET_BTN_DIVE : 0)); }
static void S_jump(int i, NetCmd *c)    { *c = Cmd(0, -1, 0.5f, 0, NET_BTN_SPRINT | (i == 30 ? NET_BTN_JUMP : 0)); }
static void S_tire(int i, NetCmd *c)    { *c = Cmd(0.7f, -0.7f, 0.5f + 0.01f * (float)i, 0, i < 200 ? NET_BTN_SPRINT : 0); }
static void S_fire(int i, NetCmd *c)    { *c = Cmd(0, 0, 0.5f, 0, (i >= 20 && i % 12 == 0 && i < 100) ? NET_BTN_FIRE : (i == 110 ? NET_BTN_RELOAD : 0)); }
static void S_medkit(int i, NetCmd *c)  { *c = Cmd(0, 0, 0.5f, 0, 0); if (i == 10) c->useItem = (uint8_t)ITEM_MEDKIT; }
static void S_equip(int i, NetCmd *c)   { *c = Cmd(0, 0, 0.5f, 0, 0); if (i == 10) c->equip = (uint8_t)(WEAPON_HANDS + 1); if (i == 50) c->equip = (uint8_t)(WEAPON_PISTOL + 1); }

static const Script SCRIPTS[] = {
    { "stand still",           60, S_stand,  PREP_NONE },
    { "walk forward",          90, S_walk,   PREP_NONE },
    { "walk and turn",        120, S_turn,   PREP_NONE },
    { "strafe",                90, S_strafe, PREP_NONE },
    { "sprint forward",        90, S_sprint, PREP_NONE },
    { "sprint then slide",    120, S_slide,  PREP_NONE },
    { "sprint sideways, dive", 150, S_dive,  PREP_NONE },
    { "sprint and jump",      120, S_jump,   PREP_NONE },
    { "sprint until tired",   240, S_tire,   PREP_NONE },
    { "fire and reload",      220, S_fire,   PREP_NONE },
    { "use a medkit when hurt", 90, S_medkit, PREP_HURT },
    { "put the gun away and back", 90, S_equip, PREP_NONE },
    { "stand beside a creature", 150, S_stand, PREP_CREATURE },
    { "up a floor by the stairs",   1330, S_stairs, PREP_FLOOR, A_stairs },
    { "up a floor by the elevator", 1780, S_lift,   PREP_FLOOR, A_lift },
    { "the cheat panel",             200, S_stand,  PREP_FLOOR, A_panel },
#ifdef TOWER_GVEX
    { "stand by the swarm",     240, S_stand,  PREP_SWARM },     // it wakes, crawls over, bites until the player falls (single play starts the run again 2.6 s later: not in the script)
    { "stand by the spider",    240, S_stand,  PREP_SPIDER },    // it comes over and bites until the player falls
    { "a ghoul follows up the stairs", 300, S_stand, PREP_CLIMB },  // enemy_walk.h: one walk for both
#endif
};
#define N_SCRIPTS ((int)(sizeof SCRIPTS / sizeof SCRIPTS[0]))

static SimCmd ToSim(const NetCmd *c, GameSim *s)
{
    SimCmd o; SimCmd_Init(&o);
    float mx, my; NetCmd_Move(c, &mx, &my);
    o.move = (Vector2){ mx, my };
    const unsigned b = c->buttons;
    o.sprint = (b & NET_BTN_SPRINT) != 0; o.useHeld = (b & NET_BTN_USEHELD) != 0;
    o.jump = (b & NET_BTN_JUMP) != 0; o.fire = (b & NET_BTN_FIRE) != 0; o.use = (b & NET_BTN_USE) != 0; o.swap = (b & NET_BTN_SWAP) != 0;
    o.light = (b & NET_BTN_LIGHT) != 0; o.slide = (b & NET_BTN_SLIDE) != 0; o.reload = (b & NET_BTN_RELOAD) != 0; o.dive = (b & NET_BTN_DIVE) != 0;
    o.drop = (b & NET_BTN_DROP) != 0; o.fireHeld = (b & NET_BTN_AIM) != 0;
    o.equip = c->equip; o.useItem = c->useItem; o.dropSlot = c->dropSlot;
    s->player.yaw = NetCmd_Yaw(c); s->player.pitch = NetCmd_Pitch(c);      // the host turns the view before the step (main.c); the session's step does it from the command
    PlayerSyncCamera(&s->player);
    return o;
}

// ---- the two programs ------------------------------------------------------------------------------------------------
static GameSim g_sim;
static LocalSession g_ls;
static Obs g_a[MAX_TICKS], g_b[MAX_TICKS];       // single play, the session
static Vector3 g_foe;                             // the creature beside the player in the creature script (single play's first)
static int g_simEvents;                           // events single play posted over the script (the session posts none: WP7)
static Vector3 g_swarmAt;                         // where the swarm script puts the swarm, on both sides
#ifdef TOWER_GVEX
static Vector3 g_ghoulAt;                         // where the climbing script puts its ghoul, the foot of a flight
static uint32_t g_ghoulHash;                      // a hash that gives the session's ghoul single play's one's body, and the medium grade (times 1)
static int g_ghoulSlot;

static void FillGhoul(Obs *o, Vector3 p) { o->v[O_GHOUL_X] = p.x; o->v[O_GHOUL_Y] = p.y; o->v[O_GHOUL_Z] = p.z; }

static void SetUpClimb(GameSim *s)
{
    int c = 0;
    while (c < CORNERS - 1 && !Floor_StairActive(s->map, c)) ++c;
    const int w = s->map->w, h = s->map->h;
    TeleportPlayer(&s->player, (Vector3){ Bay_WorldX(w, c, 74.5f), 8.0f, Bay_WorldZ(h, c, 13.5f) }, 0.0f);      // the landing two runs up (stair_layout.h)
    s->prevEye = s->player.camera.position;
    g_ghoulAt = (Vector3){ Bay_WorldX(w, c, 74.5f), 0.0f, Bay_WorldZ(h, c, 8.0f) };                            // the foot of the first run
    g_ghoulSlot = Enemies_SpawnAt(g_ghoulAt, 1, true);
    const Enemy *e = Enemies_At(g_ghoulSlot);
    bool found = false;
    for (uint32_t k = 0; e && k < 4000000u && !found; ++k) {
        float height, radius; Color tint;
        g_ghoulHash = (1u << 24) + k;
        EnemyLook(g_ghoulHash, &height, &radius, &tint);
        found = height == e->height && radius == e->radius;
    }
    Check(found, "(set up: a ghoul for each side, with the same body)");
}
#endif

typedef struct { PlayerController player; Arsenal arsenal; Inventory inv; Flashlight torch; float hp; } Start;
static Start g_start;                             // single play's state at the start of a script: the session is given the same

static void Loadout(GameSim *s)                   // a pistol in hand with a full magazine, 40 rounds and two medkits in the bag
{
    Arsenal_Give(&s->arsenal, WEAPON_PISTOL);
    Arsenal_Fill(&s->arsenal, WEAPON_PISTOL, 12);
    Inventory_Add(&s->inv, Item_ForAmmo(AMMO_PISTOL), 40);
    Inventory_Add(&s->inv, ITEM_MEDKIT, 2);
}

static Vector3 g_to[16];                           // where each step of the running floor script put single play's player
static void Climb(GameSim *s, int to)
{
    bool ok = true;
    if (to == TO_CONSOLE) ok = GameSim_CheatToConsole(s);
    else if (to == TO_PORTAL) ok = GameSim_CheatToPortal(s, 0);
    else if (to == TO_GENERATOR) ok = GameSim_CheatToGenerator(s);
    else if (to == C_CONSOLE) ok = GameSim_CheatToConsole(s);
    else if (to == C_BAY) ok = GameSim_CheatToBay(s, 0);
    else if (to == C_PORTAL) ok = GameSim_CheatToPortal(s, 0);
    else if (to == C_GENERATOR) ok = GameSim_CheatToGenerator(s);
    else if (to == C_LIFT) ok = GameSim_CheatToElevator(s);
    else if (to == C_SPAWN) ok = GameSim_CheatToSpawn(s, 0);
    else if (to == C_POWER) GameSim_CheatPowerOn(s);
    else if (to == C_JUMP) GameSim_JumpToFloor(s, 3, 64);
    else if (to == TO_LIFT_DOOR) {                                    // at the button (GameSim_CheatToElevator stops just out of its reach)
        const Socket *k = Floor_ElevatorSocket(s->map);
        float x = 0.0f, z = 0.0f;
        ok = k != NULL && Floor_ElevatorDoorPoint(s->map, &x, &z);
        if (ok) {
            x += k->dir == DIR_EAST ? 2.5f : (k->dir == DIR_WEST ? -2.5f : 0.0f);
            z += k->dir == DIR_SOUTH ? 2.5f : (k->dir == DIR_EAST || k->dir == DIR_WEST ? 0.0f : -2.5f);
            TeleportPlayer(&s->player, (Vector3){ x, 0.0f, z }, s->player.yaw);
        }
    }
    else {
        const Socket *k = Floor_ElevatorSocket(s->map);
        ok = k != NULL;
        if (k) TeleportPlayer(&s->player, (Vector3){ ((float)k->x0 + (float)k->x1) * 0.5f * TILE_SIZE, 0.0f, ((float)k->z0 + (float)k->z1) * 0.5f * TILE_SIZE }, s->player.yaw);
    }
    if (!ok) Check(0, "(set up: a floor script can put single play's player where it asks)");
}

static void RunSingle(const Script *sc)
{
    GameSim_Init(&g_sim, SEED);
    InitObstaclesSystem();
    InitProjectilesSystem();
    InitEnemiesSystem();
    GameSim_Begin(&g_sim);
    Loadout(&g_sim);
    if (sc->prep == PREP_HURT) g_sim.vit.hp = 40.0f;
    if (sc->prep == PREP_CREATURE) {
        for (int e = 0; e < MAX_FLOOR_ENEMIES; ++e) {
            const Enemy *en = Enemies_At(e);
            if (!en || !en->active) continue;
            static const float off[4][2] = { { 1.4f, 0 }, { -1.4f, 0 }, { 0, 1.4f }, { 0, -1.4f } };
            Vector3 at = en->position;
            for (int k = 0; k < 4; ++k) if (!EnemyWalk_Blocked(g_sim.map, en->position.x + off[k][0], en->position.z + off[k][1], 0.5f)) { at.x += off[k][0]; at.z += off[k][1]; break; }
            TeleportPlayer(&g_sim.player, at, 0.0f);
            g_sim.prevEye = g_sim.player.camera.position;
            g_foe = en->position;                                  // the one the script is about: every other creature is put out, here and in the session
            for (int o = 0; o < MAX_FLOOR_ENEMIES; ++o) {
                const Enemy *other = Enemies_At(o);
                if (o != e && other && other->active) CheckAndHandleEnemyDamage((Vector3){ other->position.x, other->position.y + 0.8f, other->position.z }, 0.25f, 100000.0f);
            }
            break;
        }
    } else GameSim_CheatKillAll(&g_sim);
#ifdef TOWER_GVEX
    if (sc->prep == PREP_CLIMB) SetUpClimb(&g_sim);
#endif
    Swarm_Clear(&g_sim.swarm);                                     // the worm swarm is only in its own script
    SpiderPack_Clear(Spiders_Pack());                              // and so are the Aracnids
    if (sc->prep == PREP_SPIDER) {
        const Vector3 p = g_sim.player.position;
        bool found = false;
        for (int k = 0; k < 16 && !found; ++k) {
            const float an = (float)k * 6.2831853f / 16.0f, x = p.x + sinf(an) * 5.0f, z = p.z + cosf(an) * 5.0f;
            if (!EnemyWalk_Blocked(g_sim.map, x, z, 0.8f) && EnemyWalk_LineOfSight(g_sim.map, (Vector3){ p.x, 0, p.z }, (Vector3){ x, 0, z })) { g_swarmAt = (Vector3){ x, 0, z }; found = true; }
        }
        Check(found, "(set up: the spider is put 5 m from the start, in sight)");
        SpiderPack_Place(Spiders_Pack(), g_sim.map, 0, g_swarmAt, (Vector3){ 0, 1, 0 }, (Vector3){ p.x - g_swarmAt.x, 0, p.z - g_swarmAt.z }, 1);
    }
    if (sc->prep == PREP_SWARM) {
        const Vector3 p = g_sim.player.position;
        bool found = false;
        for (int k = 0; k < 16 && !found; ++k) {
            const float an = (float)k * 6.2831853f / 16.0f, x = p.x + sinf(an) * 5.0f, z = p.z + cosf(an) * 5.0f;
            if (!EnemyWalk_Blocked(g_sim.map, x, z, 0.6f) && EnemyWalk_LineOfSight(g_sim.map, (Vector3){ p.x, 0, p.z }, (Vector3){ x, 0, z })) { g_swarmAt = (Vector3){ x, 0, z }; found = true; }
        }
        Check(found && Swarm_SpawnAt(&g_sim.swarm, SwarmConfig_Get(), g_swarmAt.x, g_swarmAt.z, 7u), "(set up: the swarm is put 5 m from the start, in sight)");
    }
    g_start.player = g_sim.player; g_start.arsenal = g_sim.arsenal; g_start.inv = g_sim.inv; g_start.torch = g_sim.torch; g_start.hp = g_sim.vit.hp;
    SimEvent ev;
    while (GameSim_PopEvent(&g_sim, &ev)) {}
    g_simEvents = 0;
    if (sc->prep == PREP_FLOOR || sc->prep == PREP_CLIMB) g_sim.cheat |= SIMCHEAT_GOD;
    for (int i = 0; i < sc->ticks; ++i) {
        NetCmd c; sc->cmd(i, &c);
        for (int k = 0; sc->acts && sc->acts[k].tick >= 0; ++k) if (sc->acts[k].tick == i) { Climb(&g_sim, sc->acts[k].to); g_to[k] = g_sim.player.position; }
        GameSim_Step(&g_sim, ToSim(&c, &g_sim));
        while (GameSim_PopEvent(&g_sim, &ev)) ++g_simEvents;
        Fill(&g_a[i], &g_sim.player, g_sim.vit.hp, g_sim.vit.extra, &g_sim.arsenal, &g_sim.inv);
        FillFloor(&g_a[i], g_sim.window.currentFloor, g_sim.window.tiles, &g_sim.floorGame);
        if (sc->prep == PREP_SWARM) FillSwarm(&g_a[i], &g_sim.swarm);
        if (sc->prep == PREP_SPIDER) FillSpider(&g_a[i], &Spiders_Pack()->s[0]);
#ifdef TOWER_GVEX
        if (sc->prep == PREP_CLIMB) { const Enemy *e = Enemies_At(g_ghoulSlot); if (e) FillGhoul(&g_a[i], e->position); }
#endif
    }
}

typedef struct { const Script *sc; bool armed; uint32_t base; } Feed;
static NetCmd FeedCmd(void *user, uint32_t tick)
{
    Feed *f = (Feed *)user;
    const NetCmd idle = Cmd(0, 0, 0.5f, 0, 0);
    if (!f->armed || tick < f->base) return idle;
    const int i = (int)(tick - f->base);
    if (i >= f->sc->ticks) return idle;
    NetCmd c; f->sc->cmd(i, &c);
    return c;
}

static float g_startGap = -1.0f;                           // how far the session's own spawn spot is from single play's start (m)
static int g_tilesDiffer = -1;                     // door tiles that are not the same type in single play's floor 1 and the session's (-1: not measured)
static int g_tilesOther = 0;                       // and tiles that are not doors and differ (the floors must be the same floor: 0)
static int g_late;                                 // commands that reached the server late or not at all (the feed must be clean for the comparison to mean anything)

static bool RunSession(const Script *sc)
{
    InitObstaclesSystem();                         // a session has no props (single play only): clear the ones single play made, the process has one set
    LocalSession_Init(&g_ls, SEED, 1, "steve");
    Feed feed = { sc, false, 0 };
    for (int guard = 0; guard < 400 && !LocalSession_InGame(&g_ls); ++guard) LocalSession_NextTick(&g_ls, FeedCmd, &feed);
    if (!LocalSession_InGame(&g_ls)) { LocalSession_Free(&g_ls); return false; }
    feed.base = g_ls.client.tick; feed.armed = true;                                         // the script starts with the next command the client makes
    // The server counts a tick BEFORE it runs it (NetServer_Tick: T = ++tick, then command T): after the tick with number base - 1 has run, the next one runs
    // the first command of the script. That is the moment the session is given single play's start.
    if (g_ls.server.tick + 1u > feed.base) { LocalSession_Free(&g_ls); return false; }       // the client is not ahead of the server: nothing to align to
    while (g_ls.server.tick + 1u < feed.base) LocalSession_NextTick(&g_ls, FeedCmd, &feed);   // the commands already sent are idle ones: let them run
    NetServerClient *cl = &g_ls.server.c[g_ls.slot];
    {
        int diff = 0, other = 0;
        const FloorMap *a = g_sim.map, *b = &g_ls.server.map;
        if (a->w != b->w || a->h != b->h) other = -2;
        else for (int z = 0; z < a->h; ++z) for (int x = 0; x < a->w; ++x)
            if (Floor_Type(a, 0, x, z) != Floor_Type(b, 0, x, z)) { if (Floor_Flags(a, x, z) & CELL_DOOR) ++diff; else ++other; }
        if (g_tilesDiffer < 0) { g_tilesDiffer = diff; g_tilesOther = other; }
    }
    if (sc->prep != PREP_CREATURE && g_startGap < 0.0f) g_startGap = hypotf(cl->player.position.x - g_start.player.position.x, cl->player.position.z - g_start.player.position.z);   // (the first ordinary start; the creature script teleports single play's player)
    cl->player = g_start.player; cl->arsenal = g_start.arsenal; cl->inv = g_start.inv; cl->torch = g_start.torch;       // the same start, by copy
    cl->vit.hp = g_start.hp; cl->vit.extra = 0.0f; cl->vit.sinceHit = 0.0f;
#ifdef TOWER_GVEX
    {   // the session's creatures: put out like single play's, all but the one beside the player in the creature script
        GvexRecord rec[GVEX_MAX_CREATURES];
        const int n = GvexWorld_Records(g_ls.server.gvex, rec, GVEX_MAX_CREATURES);
        int keep = -1;
        float best = 1e9f;
        if (sc->prep == PREP_CREATURE) for (int k = 0; k < n; ++k) { const float d = hypotf(rec[k].x - g_foe.x, rec[k].z - g_foe.z); if (d < best) { best = d; keep = k; } }
        for (int k = 0; k < n; ++k) if (k != keep) GvexWorld_Damage(g_ls.server.gvex, rec[k].id, 100000.0f);
        if (sc->prep == PREP_CLIMB && !GvexWorld_SpawnAt(g_ls.server.gvex, g_ghoulAt.x, g_ghoulAt.z, 1, g_ghoulHash)) Check(0, "(set up: the session's ghoul was spawned)");
    }
    NetSwarm *sw = g_ls.server.swarm;                       // and its swarm, the same way: none, or the same one in the same place
    if (sw) {
        Swarm_Clear(&sw->s);
        sw->target = sw->last = -1;
        if (sc->prep == PREP_SWARM) {
            Swarm_SpawnAt(&sw->s, SwarmConfig_Get(), g_swarmAt.x, g_swarmAt.z, 7u);
            for (int k = 0; k < NET_MAX_PLAYERS; ++k) sw->bite[k] = sw->s.cfg.biteWindup;
        }
    }
    if (sc->prep == PREP_SWARM && !sw) { LocalSession_Free(&g_ls); return false; }
    NetSpiders *sp = g_ls.server.spiders;                   // and its Aracnids
    if (sc->prep == PREP_SPIDER && !sp) { LocalSession_Free(&g_ls); return false; }
    if (sp) {
        SpiderPack_Clear(&sp->pack);
        if (sc->prep == PREP_SPIDER) {
            const Vector3 p = g_ls.client.player.position;
            SpiderPack_Place(&sp->pack, &g_ls.server.map, 0, g_swarmAt, (Vector3){ 0, 1, 0 }, (Vector3){ p.x - g_swarmAt.x, 0, p.z - g_swarmAt.z }, 1);
        }
    }
#endif
    for (int i = 0; i < sc->ticks; ++i) {
        const uint32_t want = feed.base + (uint32_t)i;                                         // the tick that ran command i of the script
        if (sc->prep == PREP_FLOOR || sc->prep == PREP_CLIMB) cl->cheat = NET_CHEAT_GOD;
        for (int k = 0; sc->acts && sc->acts[k].tick >= 0; ++k) {
            if (sc->acts[k].tick != i) continue;
            const int to = sc->acts[k].to;
            if (to < C_CONSOLE) { TeleportPlayer(&cl->player, g_to[k], cl->player.yaw); continue; }
            static const CheatOp OP[8] = { CHEAT_TO_CONSOLE, CHEAT_TO_BAY, CHEAT_TO_PORTAL, CHEAT_TO_GENERATOR, CHEAT_TO_ELEVATOR, CHEAT_TO_SPAWN, CHEAT_POWER_ON, CHEAT_GO_FLOOR };
            g_ls.server.cheats = true;
            const bool ok = NetServer_CheatArg(&g_ls.server, (int)(cl - g_ls.server.c), OP[to - C_CONSOLE], to == C_JUMP ? CheatFloor_Arg(3, 64) : 0);
            if (!ok) Check(0, "(the session's server took the same button)");
        }
        for (int guard = 0; guard < 4 && g_ls.server.tick < want; ++guard) LocalSession_NextTick(&g_ls, FeedCmd, &feed);
        if (g_ls.server.tick != want) { LocalSession_Free(&g_ls); return false; }
        Fill(&g_b[i], &cl->player, cl->vit.hp, cl->vit.extra, &cl->arsenal, &cl->inv);
        FillFloor(&g_b[i], g_ls.server.floorNumber, g_ls.server.floorTiles ? g_ls.server.floorTiles : MAP_WIDTH, &g_ls.server.clock);
#ifdef TOWER_GVEX
        if (sc->prep == PREP_SWARM) FillSwarm(&g_b[i], &g_ls.server.swarm->s);
        if (sc->prep == PREP_SPIDER) FillSpider(&g_b[i], &g_ls.server.spiders->pack.s[0]);
        if (sc->prep == PREP_CLIMB) {
            GvexRecord r;
            if (GvexWorld_Records(g_ls.server.gvex, &r, 1) == 1) FillGhoul(&g_b[i], (Vector3){ r.x, r.y, r.z });
        }
#endif
    }
    g_late = (int)(cl->cmdsLate + cl->ticksRepeated + cl->ticksNeutral);
    LocalSession_Free(&g_ls);
    return true;
}

// ---- the gaps that exist today (the starting point of the merge) --------------------------------------------------------
// {script, observable, why}. Filled from the first run of this test; see docs/merge_scope.md, WP0, for the reading of each.
typedef struct { const char *script; int obs; const char *why; } Gap;
static const Gap KNOWN_GAPS[] = {
    // Creatures (merge WP4): the player stands 1.4 m from single play's first creature, which hits for 10 (three blows in the 5 s; the blows push the player several metres);
    // the session of this build has no creature there, and its own creatures (gvex_world, Flecs) are a different system with different numbers again.
    { "stand beside a creature", O_X, "the creature's blows push the player (WP4)" },
    { "stand beside a creature", O_HP, "single play's creature hits for 10 a blow (WP4)" },
    { "stand beside a creature", O_LEAN, "follows from the push: the player ends 3 m from where the session's stands, and whether the corner lean finds an opening there depends on the floor (it showed when the generator changed to version 8) (WP4)" },
    { NULL, 0, NULL }
};
static bool IsKnownGap(const char *script, int obs)
{
    for (int i = 0; KNOWN_GAPS[i].script; ++i) if (!strcmp(KNOWN_GAPS[i].script, script) && KNOWN_GAPS[i].obs == obs) return true;
    return false;
}

int main(void)
{
    printf("sim_diff_headless: single play and a one-player session, the same scripts\n");
    FloorGame_Register();
    Swarm_Register();
    Items_Register();
    GameConfig_Init();

    int gaps = 0, unexpected = 0, closed = 0;
    for (int s = 0; s < N_SCRIPTS; ++s) {
        const Script *sc = &SCRIPTS[s];
        printf("\n-- %s (%d ticks)\n", sc->name, sc->ticks);
        memset(g_a, 0, sizeof g_a); memset(g_b, 0, sizeof g_b);
        RunSingle(sc);
        const bool ran = RunSession(sc);
        Check(ran, "(set up: the session ran every tick of the script)");
        if (!ran) continue;
        Check(g_late == 0, "(set up: every command reached the server on time: none late, none repeated, none dropped)");
        for (int o = 0; o < O_COUNT; ++o) {
            float worst = 0.0f; int first = -1;
            for (int i = 0; i < sc->ticks; ++i) {
                const float d = fabsf(g_a[i].v[o] - g_b[i].v[o]);
                if (d > OBS_TOL[o]) { if (first < 0) first = i; }
                if (d > worst) worst = d;
            }
            const bool differs = first >= 0, known = IsKnownGap(sc->name, o);
            if (differs) ++gaps;
            if (differs && !known) { ++unexpected; printf("  [FAIL] %s: DIFFERS from tick %d, by up to %.3f (single %.3f, session %.3f at the end): not in KNOWN_GAPS\n", OBS_NAME[o], first, worst, g_a[sc->ticks - 1].v[o], g_b[sc->ticks - 1].v[o]); ++g_failures; ++g_checks; }
            else if (!differs && known) { ++closed; printf("  [FAIL] %s: no longer differs, take it off KNOWN_GAPS\n", OBS_NAME[o]); ++g_failures; ++g_checks; }
            else if (differs) printf("  [gap ] %s: from tick %d, by up to %.3f (single %.3f, session %.3f at the end)\n", OBS_NAME[o], first, worst, g_a[sc->ticks - 1].v[o], g_b[sc->ticks - 1].v[o]);
            else { ++g_checks; }
        }
        if (sc->prep == PREP_FLOOR) {
            Check(g_a[sc->ticks - 1].v[O_FLOOR] > 1.0f && g_b[sc->ticks - 1].v[O_FLOOR] > 1.0f, "(both did leave floor one: the script compares a climb)");
        }
        if (sc->prep == PREP_CLIMB) Check(g_a[sc->ticks - 1].v[O_GHOUL_Y] > 7.9f && g_b[sc->ticks - 1].v[O_GHOUL_Y] > 7.9f, "(both ghouls did get up the two runs: the script compares a climb)");
        if (sc->prep == PREP_SWARM || sc->prep == PREP_SPIDER) {
            float least = 1000.0f;
            for (int i = 0; i < sc->ticks; ++i) if (g_a[i].v[O_HP] < least) least = g_a[i].v[O_HP];
            Check(least < 99.0f, "(it did reach the player and bite: the script compares something)");
            bool again = false;
            for (int i = 1; i < sc->ticks; ++i) if (g_a[i].v[O_HP] > g_a[i - 1].v[O_HP] + 50.0f) again = true;
            Check(!again, "(set up: single play did not start the run again inside the script; a shorter script if the bites got stronger)");
        }
        printf("  events: single play posted %d, of them a session sends its screens the stair clock's; the rest it derives there (WP7)\n", g_simEvents);
    }
    printf("\n-- the start\n");
    Check(g_tilesOther == 0, "the same seed makes the same floor 1 in single play and in a session (every tile that is not a door has the same type)");
    Check(g_tilesDiffer == 0, "the elevator door is shut when the floor begins, in a session as in single play");
    Check(g_startGap >= 0.0f && g_startGap < 0.01f, "a lone player in a session starts where single play's player does (the spawn spot spreading moves nobody when nobody is close)");
    printf("\n%d observable(s) differ across %d scripts; %d not listed, %d listed but gone\n", gaps, N_SCRIPTS, unexpected, closed);
    printf("\n%s (%d failure%s of %d checks)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s", g_checks);
    return g_failures ? 1 : 0;
}
#endif
