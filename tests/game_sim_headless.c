// Headless test of the simulation with no window (src/sim): the event queue, the rules as they report themselves (sounds, messages, effects
// as events), the stair clock and the doors through the whole simulation, death and coming back, the same result at any frame rate, the same
// result on every run, and a scan that the simulation never reaches for a window, a clock, a sound card or the screen. Run from the
// project root:
//   cc -O2 -std=c99 -DGAME_SIM_HEADLESS_TEST -Isrc -Iraylib/src tests/game_sim_headless.c src/sim/game_sim.c src/floor/floor_places.c src/net/net_vitals.c src/net/net_modes.c src/inventory/bag_rules.c src/inventory/torch_rules.c src/sim/sim_events.c src/floor/floor_game.c src/floor/floor_run.c src/floor/floor_config.c src/weapons/weapons.c src/weapons/parts.c src/weapons/pickups.c src/weapons/pickups_solo.c src/weapons/vm_model.c src/weapons/gunfire.c src/weapons/gunfire_plan.c src/projectiles/projectiles.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/projectiles/projectile_simulation.c src/flashlight/flashlight.c src/config/game_config.c src/config/mdix_doc.c src/config/mdix_web.c src/config/config_baked.c src/enemies/enemy_manager.c src/enemies/monsters_config.c src/enemies/spider.c src/enemies/spider_ai.c src/enemies/spider_draw.c src/dungeon/dungeon_raycast.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c src/dungeon/staircase.c src/dungeon/floor_window.c src/player/player_controller.c src/inventory/item_types.c src/inventory/item_load.c src/inventory/inventory.c src/core/timers.c src/core/fixed_step.c src/swarm/swarm.c src/swarm/swarm_config.c src/swarm/swarm_register.c src/obstacles/obstacles.c -lm -o game_sim_headless
#ifdef GAME_SIM_HEADLESS_TEST

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config/game_config.h"
#include "core/fixed_step.h"
#include "dungeon/floor_access.h"
#include "dungeon/floor_elevator.h"
#include "floor/floor_run.h"
#include "dungeon/stair_collision.h"
#include "dungeon/staircase.h"
#include "enemies/enemy_manager.h"
#include "floor/floor_game.h"
#include "inventory/inventory.h"
#include "obstacles/obstacles.h"
#include "projectiles/projectiles.h"
#include "rlgl.h"
#include "net/net_modes.h"
#include "sim/game_sim.h"
#include "swarm/swarm_config.h"
#include "weapons/pickups.h"
#include "weapons/weapons.h"

// ---- stand-ins for what a window would be: drawing does nothing, and the clock COUNTS how often the simulation asks the time ----
static int g_clockCalls = 0;
double GetTime(void) { ++g_clockCalls; return 0.0; }
float GetFrameTime(void) { ++g_clockCalls; return 0.0f; }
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
static int Near(float a, float b, float eps) { return fabsf(a - b) <= eps; }

// ---- running the simulation and keeping what it said ---------------------------------------------------------------
static GameSim sim;
typedef struct {
    int kind[8];
    int snd[24];
    unsigned sndArgs[24];              // bit n set: a sound came with the number n (0..31)
    int toasts;
    char last[SIM_EVENT_TEXT];
    char all[16384];
    int floorArg;
} Tally;
static Tally T;

static void TallyClear(void) { memset(&T, 0, sizeof T); }
static void Drain(void)
{
    SimEvent ev;
    while (GameSim_PopEvent(&sim, &ev)) {
        ++T.kind[ev.kind];
        if (ev.kind == SIMEV_SOUND) { ++T.snd[ev.sound]; T.sndArgs[ev.sound] |= 1u << (ev.arg & 31); }
        if (ev.kind == SIMEV_TOAST) {
            ++T.toasts;
            strcpy(T.last, ev.text);
            if (strlen(T.all) + strlen(ev.text) + 2 < sizeof T.all) { strcat(T.all, ev.text); strcat(T.all, "|"); }
        }
        if (ev.kind == SIMEV_FLOOR) T.floorArg = ev.arg;
    }
}
static int Said(const char *part) { return strstr(T.all, part) != NULL; }

static void Boot(unsigned seed)
{
    GameSim_Init(&sim, seed);
    InitObstaclesSystem();
    InitProjectilesSystem();
    InitEnemiesSystem();
    GameSim_Begin(&sim);
    TallyClear();
    Drain();
}
static void BootSized(unsigned seed, int tiles)
{
    GameSim_InitSized(&sim, seed, tiles);
    InitObstaclesSystem();
    InitProjectilesSystem();
    InitEnemiesSystem();
    GameSim_Begin(&sim);
    TallyClear();
    Drain();
}
static SimCmd None(void) { SimCmd c; memset(&c, 0, sizeof c); return c; }
static void Stp(SimCmd c) { GameSim_Step(&sim, c); Drain(); }
static void Idle(int n) { for (int i = 0; i < n; ++i) Stp(None()); }
static void God(void) { if (sim.player.alive) sim.vit.hp = VitalsConfig_Get()->maxHealth; }
// The player's health is the vitals (docs/vitals.md), one model in single play and in a session. A blow is what the sim itself does for one: the controller's grace and
// effects, and if it lands the vitals take the damage. Slay is the test's own kill that ignores the grace.
static void Hurt(float amount)
{
    if (!PlayerBlow(&sim.player, sim.player.position)) return;
    NetVitals_Damage(&sim.vit, VitalsConfig_Get(), amount);
    if (sim.vit.status == NETV_DOWNED) NetVitals_Kill(&sim.vit);
    sim.player.alive = sim.vit.status == NETV_ALIVE;
}
static void Slay(void) { NetVitals_Kill(&sim.vit); sim.player.alive = false; }
static void GoTo(Vector3 p) { TeleportPlayer(&sim.player, p, 0.0f); sim.prevEye = sim.player.camera.position; }
static Vector3 ConsolePos(void) { float x = 0, z = 0; FloorGame_ConsolePosition(&sim.floorGame, &x, &z); return (Vector3){ x + 0.5f, 0.0f, z }; }

static unsigned Fnv(unsigned h, const void *p, size_t n) { const unsigned char *b = (const unsigned char *)p; while (n--) { h ^= *b++; h *= 16777619u; } return h; }
// Everything that decides what happens next, folded to one number.
static unsigned WorldHash(void)
{
    unsigned h = 2166136261u;
    h = Fnv(h, &sim.player.position, sizeof sim.player.position);
    h = Fnv(h, &sim.vit.hp, sizeof sim.vit.hp);
    h = Fnv(h, &sim.player.stamina, sizeof sim.player.stamina);
    h = Fnv(h, &sim.window.currentFloor, sizeof sim.window.currentFloor);
    h = Fnv(h, &sim.arsenal.ammo, sizeof sim.arsenal.ammo);
    h = Fnv(h, sim.arsenal.mag, sizeof sim.arsenal.mag);
    h = Fnv(h, sim.arsenal.wear, sizeof sim.arsenal.wear);
    h = Fnv(h, &sim.swarm.core, sizeof sim.swarm.core);
    h = Fnv(h, &sim.swarm.health, sizeof sim.swarm.health);
    for (int i = 0; i < sim.swarm.count; ++i) h = Fnv(h, &sim.swarm.p[i], sizeof sim.swarm.p[i]);
    for (int i = 0; i < MAX_FLOOR_ENEMIES; ++i) { const Enemy *e = Enemies_At(i); if (e && e->active) { h = Fnv(h, &e->position, sizeof e->position); h = Fnv(h, &e->health.hp, sizeof e->health.hp); } }
    for (int i = 0; i < INV_SLOTS; ++i) { h = Fnv(h, &sim.inv.slots[i].item, sizeof sim.inv.slots[i].item); h = Fnv(h, &sim.inv.slots[i].count, sizeof sim.inv.slots[i].count); }
    return h;
}

// A scripted player: the command for a step depends on the step's NUMBER and a seed, nothing else.
static SimCmd ScriptCmd(unsigned seed, int step)
{
    unsigned r = (unsigned)step * 2654435761u ^ seed * 40503u;
    r ^= r >> 13; r *= 1274126177u; r ^= r >> 16;
    SimCmd c = None();
    c.move = (Vector2){ ((float)(r & 255) / 255.0f - 0.5f) * 2.0f, ((float)((r >> 8) & 255) / 255.0f - 0.5f) * 2.0f };
    c.sprint = ((r >> 16) & 7) == 0; c.jump = ((r >> 19) & 31) == 0; c.fire = ((r >> 3) & 7) == 0; c.use = ((r >> 24) & 15) == 0; c.slide = ((r >> 20) & 63) == 0; c.reload = ((r >> 27) & 7) == 0;
    return c;
}
static void LoadoutGuns(void)
{
    int given = 0;
    for (int w = WEAPON_HANDS + 1; w < WEAPON_COUNT; ++w) {
        Inventory_Add(&sim.inv, Item_ForWeapon((WeaponId)w), 1);
        const WeaponDef *d = Weapon_Def((WeaponId)w);
        if (d->kind == WEAPON_KIND_GUN) { Inventory_Add(&sim.inv, Item_ForAmmo(d->ammo), 40); Arsenal_Fill(&sim.arsenal, (WeaponId)w, d->magSize); }   // a full magazine and 40 in the bag
        if (given < 2) { Arsenal_Give(&sim.arsenal, (WeaponId)w); ++given; }
    }
}
// Walks the scripted player for n steps, however the frames are paced: a frame takes as many steps as its time is worth.
static unsigned RunScript(unsigned seed, int steps, float fps)
{
    Boot(seed);
    LoadoutGuns();
    FixedStep fs;
    FixedStep_Init(&fs, SIM_STEP_SECS, SIM_MAX_STEPS_PER_FRAME);
    int step = 0;
    while (step < steps) {
        const int n = FixedStep_Advance(&fs, 1.0f / fps);
        for (int i = 0; i < n && step < steps; ++i) Stp(ScriptCmd(seed, step++));
    }
    return WorldHash();
}

// ---- the source scan: the simulation reaches for nothing outside itself -----------------------------------------------
static int FileHas(const char *path, const char *const *words, int n, char *found, size_t foundSize)
{
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(found, foundSize, "(cannot open %s)", path); return 1; }
    char line[2048];
    int bad = 0;
    while (fgets(line, sizeof line, f)) {
        char *cut = strstr(line, "//");           // a comment may name them: only the code counts
        if (cut) *cut = '\0';
        for (int i = 0; i < n; ++i)
            if (strstr(line, words[i])) { snprintf(found, foundSize, "%s: %s", path, words[i]); bad = 1; }
    }
    fclose(f);
    return bad;
}

// Round R5: the top landing of the first staircase that is built, in front of its portal (where the tests stand to be taken through it).
static Vector3 PortalTop(const FloorMap *m)
{
    Vector3 at = { 0.0f, 0.0f, 0.0f };
    float yaw = 0.0f;
    for (int c = 0; c < CORNERS; ++c) if (Floor_StairActive(m, c)) { Staircase_TopPoint(m, c, &at, &yaw); break; }
    return at;
}

// The open ground in front of the first staircase's door (where the player waits out the last seconds of a clock: inside the circle the collapse
// leaves standing, and not in reach of the portal).
static Vector3 ApproachPoint(const FloorMap *m)
{
    Vector3 at = { 0.0f, 0.0f, 0.0f };
    for (int c = 0; c < CORNERS; ++c) if (Floor_StairActive(m, c)) { int x, z; Bay_Approach(m->w, m->h, c, &x, &z); at.x = (float)x * TILE_SIZE; at.z = (float)z * TILE_SIZE; break; }
    return at;
}

// How far a hunting monster gets in half a second towards a player who stands still 8 m away, with open ground between and beside them: the
// open lane nearest to the approach point (the same lane for the same floor). -1 when there is none or no monster can be made.
static float ChaseMetres(void)
{
    static const float WAY[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    const Vector3 near = ApproachPoint(sim.map);
    Vector3 me = near; int dir = -1; float best = 1e9f;
    for (int z = 2; z < sim.map->h - 2; ++z)
        for (int x = 2; x < sim.map->w - 2; ++x) {
            const float px = (float)x * TILE_SIZE, pz = (float)z * TILE_SIZE, far = hypotf(px - near.x, pz - near.z);
            if (far >= best) continue;
            for (int d = 0; d < 4; ++d) {
                int open = 1;
                for (float m = 0.0f; m <= 9.0f && open; m += 0.5f)
                    for (int side = -1; side <= 1; ++side) {
                        const float qx = px + WAY[d][0] * m + WAY[d][1] * (float)side, qz = pz + WAY[d][1] * m + WAY[d][0] * (float)side;
                        const int tx = (int)((qx + TILE_SIZE * 0.5f) / TILE_SIZE), tz = (int)((qz + TILE_SIZE * 0.5f) / TILE_SIZE);
                        if (tx < 1 || tz < 1 || tx >= sim.map->w - 1 || tz >= sim.map->h - 1 || Floor_GroundBlocked(sim.map, tx, tz) || Floor_BayAt(sim.map, tx, tz) >= 0) { open = 0; break; }
                    }
                if (open) { best = far; me = (Vector3){ px, 0.0f, pz }; dir = d; break; }
            }
        }
    if (dir < 0) return -1.0f;
    GameSim_CheatKillAll(&sim);
    God(); GoTo(me); Idle(1);
    const int slot = Enemies_SpawnAt((Vector3){ me.x + WAY[dir][0] * 8.0f, 0.0f, me.z + WAY[dir][1] * 8.0f }, 1, true);
    if (slot < 0) return -1.0f;
    const Vector3 from = Enemies_At(slot)->position;
    for (int i = 0; i < 15; ++i) { God(); GoTo(me); Stp(None()); }
    return hypotf(Enemies_At(slot)->position.x - from.x, Enemies_At(slot)->position.z - from.z);
}

int main(void)
{
    printf("game_sim_headless: the simulation with no window\n");
    FloorGame_Register();
    Swarm_Register();
    Items_Register();
    GameConfig_Init();

    printf("\n-- the event queue\n");
    {
        static SimEventQueue q;
        SimEvent e;
        SimEvents_Clear(&q);
        Check(!SimEvents_Pop(&q, &e), "an empty queue gives nothing");
        SimEvents_PushToast(&q, "ONE"); SimEvents_PushSound(&q, SIMSND_SHOT, 7); SimEvents_Push(&q, SIMEV_FLOOR, 3);
        int ok = SimEvents_Pop(&q, &e) && e.kind == SIMEV_TOAST && !strcmp(e.text, "ONE");
        ok = ok && SimEvents_Pop(&q, &e) && e.kind == SIMEV_SOUND && e.sound == SIMSND_SHOT && e.arg == 7;
        ok = ok && SimEvents_Pop(&q, &e) && e.kind == SIMEV_FLOOR && e.arg == 3;
        Check(ok && !SimEvents_Pop(&q, &e), "events come out oldest first, each with what it carried");
        for (int round = 0; round < 7; ++round) {          // the ring wraps many times
            for (int i = 0; i < 40; ++i) SimEvents_Push(&q, SIMEV_FLOOR, round * 100 + i);
            ok = 1;
            for (int i = 0; i < 40; ++i) ok = ok && SimEvents_Pop(&q, &e) && e.arg == round * 100 + i;
        }
        Check(ok && q.count == 0, "the queue keeps its order while it wraps round its ring");
        SimEvents_Clear(&q);
        for (int i = 0; i < SIM_EVENT_MAX + 25; ++i) SimEvents_Push(&q, SIMEV_FLOOR, i);
        Check(q.count == SIM_EVENT_MAX && q.dropped == 25, "a full queue drops the newest and counts them: it never grows past its size");
        ok = SimEvents_Pop(&q, &e) && e.arg == 0;
        Check(ok, "what is kept is the oldest (nothing already queued is overwritten)");
        char longText[300];
        memset(longText, 'x', sizeof longText - 1); longText[sizeof longText - 1] = '\0';
        SimEvents_Clear(&q);
        SimEvents_PushToast(&q, longText); SimEvents_PushToast(&q, NULL);
        ok = SimEvents_Pop(&q, &e) && strlen(e.text) == SIM_EVENT_TEXT - 1 && SimEvents_Pop(&q, &e) && e.text[0] == '\0';
        Check(ok, "a long message is cut to fit and ends properly; no text at all is an empty message");
    }

    printf("\n-- the start\n");
    Boot(1);
    {
        SimEvent e;
        GameSim_Init(&sim, 1);
        InitObstaclesSystem(); InitProjectilesSystem(); InitEnemiesSystem();
        GameSim_Begin(&sim);
        int floorEv = 0, toastEv = 0, junk = 0;
        while (GameSim_PopEvent(&sim, &e)) {
            if (e.kind == SIMEV_FLOOR && e.arg == 1) ++floorEv;
            else if (e.kind == SIMEV_TOAST && strstr(e.text, "FIND THE CONSOLE")) ++toastEv;
            else ++junk;
        }
        Check(floorEv == 1, "the first floor is announced once (the picture makes its lights for it)");
        Check(toastEv == 1, "the stair clock's first message comes out through the same queue");
        Check(junk == 0, "nothing else is said at the start");
        Check(sim.player.alive && sim.window.currentFloor == 1 && sim.map == FloorWindow_Current(&sim.window), "the player is alive on floor 1, on the floor the window holds");
        Check(sim.seq == SEQ_NONE && sim.steps == 0 && sim.events.count == 0, "no door is moving, no step has run, the queue is empty");
        Check(FloorGame_Phase(&sim.floorGame) == 1, "the clock waits for the console");
    }

    printf("\n-- the spawn room\n");
    {   // 24 towers of 64 by 64 floors: the player starts inside the spawn room that the rotation gives floor 1 (room 0, north), looking straight at its door.
        // The direction is read off the camera the player really has, not worked out again from a formula, so a sign wrong in Floor_SpawnPoint shows here.
        int inside = 0, faces = 0;
        for (unsigned seed = 1; seed <= 24; ++seed) {
            BootSized(seed, 64);
            const FloorMap *fm = sim.map;
            const int room = Floor_SpawnRoomFor(fm, 0, 1);
            for (int i = 0; i < fm->socketCount; ++i) {
                const Socket *k = &fm->sockets[i];
                if (k->kind != SOCKET_SPAWN || k->slot != room) continue;
                const int tx = Floor_TileOfWorld(sim.player.position.x), tz = Floor_TileOfWorld(sim.player.position.z);
                if (tx > k->x0 && tx < k->x1 && tz > k->z0 && tz < k->z1) ++inside;
                const float dx = k->dir == DIR_EAST ? 1.0f : (k->dir == DIR_WEST ? -1.0f : 0.0f), dz = k->dir == DIR_SOUTH ? 1.0f : (k->dir == DIR_NORTH ? -1.0f : 0.0f);
                const float lx = sim.player.camera.target.x - sim.player.camera.position.x, lz = sim.player.camera.target.z - sim.player.camera.position.z;
                const float len = sqrtf(lx * lx + lz * lz);
                if (len > 0.0f && (lx * dx + lz * dz) / len > 0.99f) ++faces;
            }
        }
        Check(inside == 24, "on 24 towers of 64 by 64 floors the player starts inside the spawn room that floor 1 gives (the north one)");
        Check(faces == 24, "and looks straight at its door");
        float rx, rz, ry;
        int seen = 0;
        for (int r = 0; r < SPAWN_ROOMS; ++r) { Boot(1); if (GameSim_CheatToSpawn(&sim, r) && Floor_SpawnPoint(sim.map, r, &rx, &rz, &ry) && hypotf(sim.player.position.x - rx, sim.player.position.z - rz) < 0.5f) ++seen; }
        Check(seen == SPAWN_ROOMS, "the cheat panel's GO TO SPAWN ROOM puts the player in each of the four rooms");
    }

    printf("\n-- the flashlight, which says on and off\n");
    {
        Boot(1);
        Inventory_Add(&sim.inv, ITEM_FLASHLIGHT, 1);
        Flashlight_Give(&sim.torch, 90.0f);
        SimCmd c = None(); c.light = true;
        Stp(c);
        Check(sim.torch.on && T.snd[SIMSND_FLASHLIGHT] == 1 && T.sndArgs[SIMSND_FLASHLIGHT] == (1u << 1), "switched on: one sound, and it says ON");
        Stp(None());
        Stp(c);
        Check(!sim.torch.on && T.snd[SIMSND_FLASHLIGHT] == 2 && T.sndArgs[SIMSND_FLASHLIGHT] == ((1u << 1) | (1u << 0)), "switched off: a second sound, and it says OFF");
        Boot(1);
        c = None(); c.light = true;
        Stp(c);
        Check(!sim.torch.on && T.snd[SIMSND_FLASHLIGHT] == 0, "with no flashlight in the bag the button does nothing and is silent");
        Boot(1);
        Inventory_Add(&sim.inv, ITEM_FLASHLIGHT, 1);
        Flashlight_Give(&sim.torch, 0.2f);
        sim.torch.on = true;
        TallyClear();
        for (int i = 0; i < 120; ++i) GameSim_TorchFrame(&sim, 1.0f / 60.0f);
        Drain();
        Check(Said("FLASHLIGHT DIED") && T.snd[SIMSND_FLASHLIGHT] >= 1 && (T.sndArgs[SIMSND_FLASHLIGHT] & 1u), "a flat battery says so, and the sound says OFF");
        Check(!sim.torch.on, "and the flashlight is off");
    }

    printf("\n-- shots and the magazine\n");
    {
        Boot(1);
        LoadoutGuns();
        const int cur = (int)sim.arsenal.current;
        const WeaponDef *gd = Weapon_Def(sim.arsenal.current);
        Check(gd->kind == WEAPON_KIND_GUN && gd->magSize > 0, "the gun in hand is a gun with a magazine (the test's own set-up)");
        SimCmd c = None(); c.fire = true;
        for (int i = 0; i < 40 && T.snd[SIMSND_SHOT] == 0; ++i) Stp(c);
        Check(T.snd[SIMSND_SHOT] >= 1 && T.sndArgs[SIMSND_SHOT] == (1u << (cur & 31)), "pulling the trigger fires, and the shot's sound carries WHICH weapon");
        Check(Inventory_Count(&sim.inv, Item_ForAmmo(gd->ammo)) == 40, "a shot comes out of the magazine: the bag is untouched");
        for (int i = 0; i < 3000 && T.snd[SIMSND_DRYFIRE] == 0; ++i) Stp(c);
        Check(T.snd[SIMSND_DRYFIRE] >= 1, "keep firing and the magazine runs out: the dry click");
        Check(sim.arsenal.mag[cur] == 0, "and the magazine really is empty");
        Check(sim.arsenal.reloading && (T.sndArgs[SIMSND_RELOAD] & 1u), "the empty gun starts reloading by itself, and says so");
        for (int i = 0; i < 200 && sim.arsenal.reloading; ++i) Stp(None());
        Check(!sim.arsenal.reloading && sim.arsenal.mag[cur] == gd->magSize, "the reload finishes with a full magazine");
        Check(Inventory_Count(&sim.inv, Item_ForAmmo(gd->ammo)) == 40 - gd->magSize, "and the rounds came out of the bag, not out of thin air");
        Check(T.sndArgs[SIMSND_RELOAD] & ((1u << 2) | (1u << 3)), "with the 'loaded' sound");
    }

    printf("\n-- the reload button\n");
    {
        Boot(1);
        const ItemId pistolAmmo = Item_ForAmmo(Weapon_Def(WEAPON_PISTOL)->ammo);
        Inventory_Add(&sim.inv, Item_ForWeapon(WEAPON_PISTOL), 1);
        Arsenal_Give(&sim.arsenal, WEAPON_PISTOL);
        const int mag = Weapon_Def(WEAPON_PISTOL)->magSize;
        Inventory_Add(&sim.inv, pistolAmmo, 20);
        Arsenal_Fill(&sim.arsenal, WEAPON_PISTOL, mag);
        Idle(12);                                                    // the gun is up
        SimCmd r = None(); r.reload = true;
        TallyClear();
        Stp(r);
        Check(!sim.arsenal.reloading && Said("MAGAZINE FULL") && T.snd[SIMSND_RELOAD] == 0, "reload with a full magazine: it says so and does nothing");
        sim.arsenal.mag[WEAPON_PISTOL] = mag - 3;
        TallyClear();
        Stp(r);
        Check(sim.arsenal.reloading && (T.sndArgs[SIMSND_RELOAD] & 1u), "reload with room in the magazine starts one, with its sound");
        Check(Inventory_Count(&sim.inv, pistolAmmo) == 20, "the bag is only charged when the magazine is in");
        for (int i = 0; i < 200 && sim.arsenal.reloading; ++i) Stp(None());
        Check(sim.arsenal.mag[WEAPON_PISTOL] == mag && Inventory_Count(&sim.inv, pistolAmmo) == 17, "it tops the magazine up and takes just the 3 rounds it needed");

        sim.arsenal.mag[WEAPON_PISTOL] = 2;
        Inventory_Remove(&sim.inv, pistolAmmo, Inventory_Count(&sim.inv, pistolAmmo));
        TallyClear();
        Stp(r);
        Check(!sim.arsenal.reloading && Said("NO SPARE AMMO"), "reload with an empty bag: it says there is nothing to load");

        Inventory_Add(&sim.inv, pistolAmmo, 5);
        sim.invOpen = true;
        TallyClear();
        Stp(r);
        Check(!sim.arsenal.reloading, "with the inventory open the button does nothing");
        sim.invOpen = false;
        Stp(r);
        Check(sim.arsenal.reloading, "and with it shut it does");
        Arsenal_Equip(&sim.arsenal, WEAPON_HANDS);
        Check(!sim.arsenal.reloading && sim.arsenal.mag[WEAPON_PISTOL] == 2, "putting the gun away stops the reload, and the rounds in it stay in it");
    }

    printf("\n-- holding fire aims down the sights\n");
    {
        Boot(1);
        LoadoutGuns();
        Check(Arsenal_Replace(&sim.arsenal, WEAPON_RIFLE, WEAPON_PIPE) && sim.arsenal.current == WEAPON_RIFLE, "the rifle in hand (the test's own set-up)");
        const WeaponDef *rd = Weapon_Def(WEAPON_RIFLE);
        Idle(12);
        God();
        Check(sim.player.aimBlend == 0.0f && Near(sim.player.camera.fovy, 60.0f, 0.01f), "at the hip to begin with: the normal view");
        const float hipSpread = GameSim_SpreadDeg(&sim);
        Check(Near(hipSpread, rd->spreadDeg, 0.001f), "and the gun's own cold spread");
        SimCmd h = None(); h.fireHeld = true;                               // holding the trigger, as SimCmd_Take reports it
        h.fire = true;
        Stp(h); Stp(h);
        Check(sim.player.wantAim && sim.player.aimBlend > 0.0f && sim.player.aimBlend < 1.0f, "holding the fire pad with a gun starts aiming");
        for (int i = 0; i < 12; ++i) { God(); Stp(h); }
        Check(sim.player.aimBlend == 1.0f && Near(sim.player.camera.fovy, rd->adsFov, 0.05f), "and a moment later the view is the rifle's own zoom");
        Check(Near(GameSim_SpreadDeg(&sim), Arsenal_SpreadDeg(&sim.arsenal) * rd->adsSpreadMul, 0.01f) && GameSim_SpreadDeg(&sim) < hipSpread * 1.01f + 5.0f, "the shot's cone is the gun's, narrowed to the ADS share");
        Check(sim.prevAim <= sim.player.aimBlend && sim.prevLean == 0.0f, "(the sim keeps the previous blends for the picture to blend from)");
        SimCmd rel = None();
        Stp(rel);
        for (int i = 0; i < 12; ++i) { God(); Stp(rel); }
        Check(sim.player.aimBlend == 0.0f && Near(sim.player.camera.fovy, 60.0f, 0.01f), "let go of fire: the view comes back out");

        // Sprinting and ADS exclude each other: holding fire cancels the sprint, letting go brings it back.
        sim.arsenal.mag[WEAPON_RIFLE] = rd->magSize;
        SimCmd run = None(); run.move = (Vector2){ 0.0f, -1.0f }; run.sprint = true;
        for (int i = 0; i < 20; ++i) { God(); Stp(run); }
        Check(sim.player.sprinting, "(running at the hip)");
        SimCmd runfire = run; runfire.fireHeld = true; runfire.fire = true;
        Stp(runfire);
        Check(!sim.player.sprinting, "holding fire while running ends the sprint");
        for (int i = 0; i < 20; ++i) { God(); Stp(run); }
        Check(sim.player.sprinting, "and lifting the thumb lets the sprint carry on (the stick is still at the rim)");

        // Not for everything in the hand, nor at every moment.
        Arsenal_Equip(&sim.arsenal, WEAPON_HANDS);
        Idle(12);
        for (int i = 0; i < 12; ++i) { God(); Stp(h); }
        Check(sim.player.aimBlend == 0.0f, "fists do not aim down sights: holding fire just punches");
        Arsenal_Equip(&sim.arsenal, WEAPON_RIFLE);
        Idle(12);
        sim.arsenal.mag[WEAPON_RIFLE] = 5;
        SimCmd rl = None(); rl.reload = true; rl.fireHeld = true;
        Stp(rl);
        Stp(h);                                                             // (the reload starts inside the step, so the next one is the first to see it)
        Check(sim.arsenal.reloading && !sim.player.wantAim, "a reload takes you out of the sights, even with fire held");
        for (int i = 0; i < 200 && sim.arsenal.reloading; ++i) Stp(None());
        sim.invOpen = true;
        for (int i = 0; i < 6; ++i) Stp(h);
        Check(sim.player.aimBlend == 0.0f, "with the inventory open there is no aiming");
        sim.invOpen = false;
        sim.player.alive = true;
    }

    // An open stretch of the floor to run in: the first spot with floor all round it, and a 13 by 13 tile square made level round it.
    int openX = -1, openZ = -1;

    printf("\n-- leaning at a corner (automatic)\n");
    {
        Boot(1);
        LoadoutGuns();                                                      // a gun in hand: leaning is for guns
        Idle(12);
        God();
        for (int z = 8; z < MAP_HEIGHT - 8 && openX < 0; ++z) for (int x = 8; x < MAP_WIDTH - 8 && openX < 0; ++x) {
            int open = 1;
            for (int dz = -2; dz <= 2 && open; ++dz) for (int dx = -2; dx <= 2; ++dx)
                if (sim.map->grid[z + dz][x + dx].type != TILE_FLOOR) { open = 0; break; }
            if (open) { openX = x; openZ = z; }
        }
        Check(openX >= 0, "the floor has a spot with open floor all round it (the test's own set-up)");
        if (openX >= 0) {
            for (int dz = -6; dz <= 6; ++dz) for (int dx = -6; dx <= 6; ++dx) sim.map->grid[openZ + dz][openX + dx].type = TILE_FLOOR;
            // A slab of wall three tiles long east of the spot: its face is at x = 2 * openX + 1 and it ends at z = 2 * openZ + 1, with open floor past the end.
            for (int dz = -2; dz <= 0; ++dz) sim.map->grid[openZ + dz][openX + 1].type = TILE_WALL;
            const float cx = (float)openX * TILE_SIZE - 0.2f, cz = (float)openZ * TILE_SIZE + 0.8f;     // 1.2 m from the face, 0.2 m short of the slab's end
            GoTo((Vector3){ cx, 0.0f, cz });
            sim.player.yaw = 1.5708f;                                       // facing +x, the slab; right is +z, toward the opening
            for (int i = 0; i < 3; ++i) { God(); Stp(None()); }
            for (int i = 0; i < 1; ++i) { God(); Stp(None()); }
            Check(sim.player.leanDir == 1 && sim.player.leanBlend > 0.0f && sim.player.leanBlend < 1.0f, "a gun in hand at the corner: after a moment it leans toward the opening, with no button, easing in");
            Check(sim.prevLean > 0.0f && sim.prevLean < sim.player.leanBlend, "(and the sim keeps the previous blend for the picture to blend from)");
            for (int i = 0; i < 12; ++i) { God(); Stp(None()); }
            Check(sim.player.leanBlend == 1.0f && Near(sim.player.camera.position.z, cz + PLAYER_LEAN_SHIFT, 0.02f) && Near(sim.player.camera.position.x, cx, 0.02f), "and it goes to full: the eye is a lean to the right of the body");

            // The gun decides.
            Arsenal_Equip(&sim.arsenal, WEAPON_HANDS);
            for (int i = 0; i < 12; ++i) { God(); Stp(None()); }
            Check(sim.player.leanBlend == 0.0f && sim.player.leanDir == 0, "put the gun away and the lean lets go, with the corner still there");
            Arsenal_Equip(&sim.arsenal, WEAPON_PISTOL);
            Idle(12);
            for (int i = 0; i < 12; ++i) { God(); Stp(None()); }
            Check(sim.player.leanBlend == 1.0f, "a gun back in hand: it leans again");
            sim.player.yaw = 0.0f;                                          // turn to face along the slab
            for (int i = 0; i < 12; ++i) { God(); Stp(None()); }
            Check(sim.player.leanBlend == 0.0f, "turn away from the corner and it lets go");

            // A flat wall, and the open.
            GoTo((Vector3){ cx, 0.0f, (float)openZ * TILE_SIZE - 3.0f });
            sim.player.yaw = 1.5708f;
            for (int i = 0; i < 12; ++i) { God(); Stp(None()); }
            Check(sim.player.leanBlend == 0.0f, "facing the middle of the slab (a flat wall) there is no lean");
            GoTo((Vector3){ (float)openX * TILE_SIZE - 5.0f, 0.0f, cz });
            sim.player.yaw = 1.5708f;
            for (int i = 0; i < 12; ++i) { God(); Stp(None()); }
            Check(sim.player.leanBlend == 0.0f, "and far from the wall there is none either");
        }
    }

    printf("\n-- a slide goes forward only, and the dive\n");
    {
        Boot(1);
        LoadoutGuns();
        Idle(12);
        God();
        Check(openX >= 0, "(the test's own set-up from above)");
        if (openX >= 0) {
            for (int dz = -6; dz <= 6; ++dz) for (int dx = -6; dx <= 6; ++dx) sim.map->grid[openZ + dz][openX + dx].type = TILE_FLOOR;
            const Vector3 start = { (float)openX * TILE_SIZE, 0.0f, (float)openZ * TILE_SIZE - 6.0f };
            SimCmd fwd = None(); fwd.move = (Vector2){ 0.0f, -1.0f }; fwd.sprint = true;
            SimCmd side = None(); side.move = (Vector2){ 1.0f, 0.0f }; side.sprint = true;
            SimCmd back = None(); back.move = (Vector2){ 0.0f, 1.0f }; back.sprint = true;

            GoTo(start);
            for (int i = 0; i < 20; ++i) { God(); Stp(fwd); }
            Check(sim.player.sprinting && GameSim_SlideButtonShown(&sim) && !GameSim_DiveButtonShown(&sim), "running forward: the SLIDE button is there, and no DIVE on the ground");
            SimCmd sl = fwd; sl.slide = true;
            Stp(sl);
            Check(sim.player.sliding, "and a slide starts");
            GoTo(start);
            for (int i = 0; i < 20; ++i) { God(); Stp(side); }
            Check(sim.player.sprinting && !GameSim_SlideButtonShown(&sim), "running sideways: no SLIDE button");
            const float sb = sim.player.stamina;
            SimCmd ss = side; ss.slide = true;
            Stp(ss);
            Check(!sim.player.sliding && sim.player.stamina >= sb - 1.0f, "and a slide asked for anyway does nothing and costs nothing");
            GoTo(start);
            for (int i = 0; i < 20; ++i) { God(); Stp(back); }
            Check(sim.player.sprinting && !GameSim_SlideButtonShown(&sim), "backwards is the same");

            // The DIVE button takes the slide's place on the ground in a sprint to the side or back: no jump needed.
            GoTo(start);
            for (int i = 0; i < 20; ++i) { God(); Stp(side); }
            Check(sim.player.isGrounded && GameSim_DiveButtonShown(&sim) && !GameSim_SlideButtonShown(&sim), "running sideways the DIVE button is there on the ground, in the slide's place, with no jump");
            const float sdb = sim.player.stamina;
            SimCmd gd = side; gd.dive = true;
            Stp(gd);
            Check(sim.player.diving && !sim.player.isGrounded && !GameSim_DiveButtonShown(&sim) && Near(sdb - sim.player.stamina, STAMINA_DIVE_COST, 1.0f), "a tap on it dives straight from the ground, off the floor, and costs the stamina");
            for (int i = 0; i < 4; ++i) { God(); Stp(gd); }
            Check(sim.player.moveVel.x < -4.0f && fabsf(sim.player.moveVel.z) < 0.5f, "to the side the stick was pushed (right is -x here)");
            // The enemies see the player at the height of the player's own eye: the sim hands it over every step (round R2, cover).
            printf("    dive: eye %.3f m above the feet, the enemies see %.3f\n", sim.player.camera.position.y - sim.player.position.y, Enemies_PlayerEye());
            Check(fabsf(Enemies_PlayerEye() - (sim.player.camera.position.y - sim.player.position.y)) < 0.02f, "the enemies are told the player's eye height each step");
            GoTo(start);
            for (int i = 0; i < 20; ++i) { God(); Stp(back); }
            Check(sim.player.isGrounded && GameSim_DiveButtonShown(&sim) && !GameSim_SlideButtonShown(&sim), "running backwards: the same, the DIVE button and no SLIDE");
            GoTo(start);
            for (int i = 0; i < 20; ++i) { God(); Stp(fwd); }
            Check(!GameSim_DiveButtonShown(&sim) && GameSim_SlideButtonShown(&sim), "running forward it is still the SLIDE, and the dive waits for a jump");

            // Run, jump, dive.
            GoTo(start);
            for (int i = 0; i < 24; ++i) { God(); Stp(fwd); }
            SimCmd jmp = fwd; jmp.jump = true;
            Stp(jmp);
            Stp(fwd); Stp(fwd);
            Check(!sim.player.isGrounded && GameSim_DiveButtonShown(&sim) && !GameSim_SlideButtonShown(&sim), "in the air after a sprinting jump the DIVE button is there (in the slide's place)");
            TallyClear();
            const float before = sim.player.stamina;
            SimCmd dv = fwd; dv.dive = true; dv.move = (Vector2){ 1.0f, 0.0f }; dv.fireHeld = true; dv.fire = true;     // the stick to the right, and the thumb on the fire pad
            Stp(dv);
            Check(sim.player.diving && !GameSim_DiveButtonShown(&sim) && Near(before - sim.player.stamina, STAMINA_DIVE_COST, 1.0f), "the tap dives, and costs the stamina");
            for (int i = 0; i < 4; ++i) { God(); Stp(dv); }
            Check(sim.player.moveVel.x < -4.0f && fabsf(sim.player.moveVel.z) < 0.5f, "to the way the stick was pushed at the tap (right is -x here), even though the stick has changed since");
            SimCmd later = dv; later.dive = false; later.move = (Vector2){ 0.0f, 1.0f };
            for (int i = 0; i < 3; ++i) { God(); Stp(later); }
            Check(sim.player.moveVel.x < -4.0f, "and the stick does not steer it");
            Check(sim.player.wantAim && sim.player.aimBlend > 0.3f, "holding fire during the dive aims down the sights (you can ADS in a dive)");
            for (int i = 0; i < 40; ++i) { God(); Stp(None()); }
            Check(!sim.player.diving && !sim.player.rolling, "after the roll it is over");
            Check(sim.player.lying && sim.player.diveBlend > 0.9f && sim.player.moveVel.x * sim.player.moveVel.x + sim.player.moveVel.z * sim.player.moveVel.z < 0.01f, "and the player is lying on the floor, not standing up");
            SimCmd jmp2 = None(); jmp2.jump = true;
            for (int i = 0; i < 30; ++i) { God(); Stp(None()); }
            Stp(jmp2);
            Check(sim.player.lying && sim.player.isGrounded, "a second later, with a jump asked for, still down (the jump is refused while lying)");
            SimCmd push = None(); push.move = (Vector2){ 0.0f, -1.0f };
            for (int i = 0; i < 3; ++i) { God(); Stp(push); }
            Check(!sim.player.lying && PlayerSpeed(&sim.player) > 0.5f, "pushing the stick gets the player up and walking");

            // A walking jump has none, and too tired says so.
            GoTo(start);
            SimCmd walk = None(); walk.move = (Vector2){ 0.0f, -1.0f };
            for (int i = 0; i < 20; ++i) { God(); Stp(walk); }
            SimCmd wj = walk; wj.jump = true;
            Stp(wj); Stp(walk); Stp(walk);
            Check(!sim.player.isGrounded && !GameSim_DiveButtonShown(&sim), "after a walking jump there is no DIVE button");
            GoTo(start);
            for (int i = 0; i < 24; ++i) { God(); Stp(fwd); }
            Stp(jmp); Stp(fwd); Stp(fwd);
            sim.player.stamina = STAMINA_DIVE_COST - 5.0f;
            TallyClear();
            SimCmd dv2 = fwd; dv2.dive = true;
            Stp(dv2);
            Check(!sim.player.diving && Said("TOO TIRED TO DIVE") && GameSim_DiveButtonShown(&sim), "with too little stamina it says TOO TIRED TO DIVE, and the button stays (drawn orange)");
            sim.player.alive = false;
            Stp(dv2);
            Check(!sim.player.diving, "a dead player does not dive");
            sim.player.alive = true;
        }
    }

    printf("\n-- the stim shot\n");
    {
        Boot(1);
        Inventory_Add(&sim.inv, ITEM_STIM, 2);
        Hurt(30.0f);
        sim.player.stamina = 20.0f;
        sim.player.hitGrace = 0.0f;
        const float hp0 = sim.vit.hp;
        int slot = -1;
        for (int i = 0; i < INV_SLOTS; ++i) if (sim.inv.slots[i].item == ITEM_STIM) slot = i;
        TallyClear();
        GameSim_UseSlot(&sim, slot);
        Drain();
        Check(sim.player.stimLeft > Item_EffectSecs(ITEM_STIM) - 0.1f && Inventory_Count(&sim.inv, ITEM_STIM) == 1, "using a stim shot starts it and takes one from the bag");
        Check(T.snd[SIMSND_USEITEM] == 1 && Said("USED STIM SHOT"), "and says what was used, with the sound");
        Check(T.kind[SIMEV_HEAL_FLASH] == 0, "without the medkit's green flash (it heals a little, over time)");
        TallyClear();
        GameSim_UseSlot(&sim, slot);
        Drain();
        Check(Said("STIM SHOT IS STILL WORKING") && Inventory_Count(&sim.inv, ITEM_STIM) == 1, "a second one while it works is refused, and not used up");
        for (int i = 0; i < 30; ++i) Stp(None());                                  // one second
        Check(sim.player.stamina > 20.0f + 0.8f * Item_StaminaRate(ITEM_STIM) && sim.vit.hp > hp0 + 2.0f, "a second later stamina is well up and health is coming back");
        for (int i = 0; i < 120; ++i) Stp(None());                                 // five seconds in all
        Check(sim.player.stimLeft == 0.0f && sim.player.stamina >= PLAYER_STAMINA_MAX - 0.01f, "when its time is up the bar is full");
        Check(sim.vit.hp > hp0 + Item_HealAmount(ITEM_STIM) - 1.0f, "and the health it gives is back");
        TallyClear();
        GameSim_UseSlot(&sim, slot);
        Drain();
        Check(sim.player.stimLeft > 0.0f && !Inventory_Has(&sim.inv, ITEM_STIM), "the next one can be used once it is over");

        // Dropping it leaves a stim shot on the floor.
        Boot(1);
        Inventory_Add(&sim.inv, ITEM_STIM, 3);
        slot = -1;
        for (int i = 0; i < INV_SLOTS; ++i) if (sim.inv.slots[i].item == ITEM_STIM) slot = i;
        int before = 0, after = 0;
        for (int k = 0; k < MAX_PICKUPS; ++k) if (Pickups_Get(k)->active && Pickups_Get(k)->kind == PICKUP_STIM) ++before;
        GameSim_DropSlot(&sim, slot);
        Drain();
        int dropped = 0;
        for (int k = 0; k < MAX_PICKUPS; ++k) if (Pickups_Get(k)->active && Pickups_Get(k)->kind == PICKUP_STIM) { ++after; if (Pickups_Get(k)->count == 3) dropped = 1; }
        Check(after == before + 1 && dropped && !Inventory_Has(&sim.inv, ITEM_STIM), "a dropped stack of stim shots lies on the floor as a stim shot pickup holding the three");

        // The data decides what works over time, not the item's id: give a medkit seconds and it becomes a timed one (the shipped rows go back after).
        {
            static ItemData shipped[ITEM_COUNT], timed[ITEM_COUNT];
            memset(shipped, 0, sizeof shipped);
            for (int i = ITEM_NONE + 1; i < ITEM_COUNT; ++i) {
                snprintf(shipped[i].name, sizeof shipped[i].name, "%s", Item_Name((ItemId)i));
                snprintf(shipped[i].desc, sizeof shipped[i].desc, "%s", Item_Description((ItemId)i));      // already written out: no { in it
                shipped[i].stackMax = Item_StackMax((ItemId)i); shipped[i].heal = Item_HealAmount((ItemId)i);
                shipped[i].effectSecs = Item_EffectSecs((ItemId)i); shipped[i].staminaRate = Item_StaminaRate((ItemId)i);
            }
            memcpy(timed, shipped, sizeof timed);
            timed[ITEM_MEDKIT].effectSecs = 2.0f; timed[ITEM_MEDKIT].heal = 20.0f;
            Check(ItemData_Set(timed), "a medkit row with seconds is accepted");
            Boot(1);
            Inventory_Add(&sim.inv, ITEM_MEDKIT, 2);
            Hurt(30.0f);
            sim.player.hitGrace = 0.0f;
            const float hpT = sim.vit.hp;
            int ms = -1;
            for (int i = 0; i < INV_SLOTS; ++i) if (sim.inv.slots[i].item == ITEM_MEDKIT) ms = i;
            TallyClear();
            GameSim_UseSlot(&sim, ms);
            Drain();
            Check(sim.player.stimLeft > 1.9f && sim.vit.hp == hpT && Inventory_Count(&sim.inv, ITEM_MEDKIT) == 1 && T.kind[SIMEV_HEAL_FLASH] == 0, "it works over time: nothing healed at once, no green flash, one used");
            TallyClear();
            GameSim_UseSlot(&sim, ms);
            Drain();
            Check(Said("MEDKIT IS STILL WORKING") && Inventory_Count(&sim.inv, ITEM_MEDKIT) == 1, "a second one while it works is refused, by the item's own name, and not used up");
            for (int i = 0; i < 90; ++i) Stp(None());
            Check(sim.player.stimLeft == 0.0f && fabsf(sim.vit.hp - (hpT + 20.0f)) < 0.5f, "and in its time it gave exactly its heal");
            Check(ItemData_Set(shipped) && Item_EffectSecs(ITEM_MEDKIT) == 0.0f && Item_HealAmount(ITEM_MEDKIT) == 40.0f, "the shipped rows go back in");
            Boot(1);
            Inventory_Add(&sim.inv, ITEM_MEDKIT, 1);
            Hurt(60.0f);                                                            // down to 40: the health a medkit does not touch
            sim.player.hitGrace = 0.0f;
            const float hpM = sim.vit.hp, extraM = sim.vit.extra;
            ms = -1;
            for (int i = 0; i < INV_SLOTS; ++i) if (sim.inv.slots[i].item == ITEM_MEDKIT) ms = i;
            TallyClear();
            GameSim_UseSlot(&sim, ms);
            Drain();
            Check(sim.vit.extra == extraM + Item_HealAmount(ITEM_MEDKIT) && sim.vit.hp == hpM && sim.player.stimLeft == 0.0f && T.kind[SIMEV_HEAL_FLASH] == 1, "and a medkit gives 40 EXTRA health at once (the health stays) with the green flash again");
        }
    }

    printf("\n-- picking a gun up loads it, dropping it gives the rounds back\n");
    {
        Boot(1);
        Vector3 at = { 0 };
        PickupKind kind = PICKUP_PIPE;
        bool found = false;
        for (int k = 0; k < MAX_PICKUPS && !found; ++k) {
            const Pickup *pk = Pickups_Get(k);
            if (pk->active && !Pickup_IsAmmo(pk->kind) && Weapon_Def(Pickup_Weapon(pk->kind))->kind == WEAPON_KIND_GUN) { at = pk->pos; kind = pk->kind; found = true; }
        }
        Check(found, "floor 1 of seed 1 has a gun on the floor (the test's own set-up)");
        const WeaponId w = Pickup_Weapon(kind);
        const WeaponDef *d = Weapon_Def(w);
        const ItemId ammoItem = Item_ForAmmo(d->ammo);
        at.x += 0.3f; at.y = 0.0f;
        GoTo(at);
        SimCmd use = None(); use.use = true;
        Stp(use);
        const int loaded = d->pickupAmmo < d->magSize ? d->pickupAmmo : d->magSize;
        Check(Arsenal_IsEquipped(&sim.arsenal, w) && sim.arsenal.mag[w] == loaded, "picking a gun up puts its clip into the gun");
        Check(Inventory_Count(&sim.inv, ammoItem) == d->pickupAmmo - loaded, "and whatever the clip holds beyond the magazine goes into the bag");

        sim.arsenal.mag[w] = 7;
        const int bagBefore = Inventory_Count(&sim.inv, ammoItem);
        int slot = -1;
        for (int i = 0; i < INV_SLOTS; ++i) if (sim.inv.slots[i].item == Item_ForWeapon(w)) slot = i;
        Check(slot >= 0, "the gun is in the bag (the test's own set-up)");
        GameSim_DropSlot(&sim, slot);
        Drain();
        Check(!Arsenal_IsEquipped(&sim.arsenal, w) && sim.arsenal.mag[w] == 0, "dropping the gun empties its magazine");
        Check(Inventory_Count(&sim.inv, ammoItem) == bagBefore, "and the 7 rounds that were in it stay with it: the bag is as it was (no ammo made by putting a gun down)");
        int onFloor = -1;
        for (int i = 0; i < MAX_PICKUPS; ++i) { const Pickup *pk = Pickups_Get(i); if (pk && pk->active && pk->kind == Pickup_ForWeapon(w)) onFloor = i; }
        Check(onFloor >= 0 && Pickups_Get(onFloor)->count == 7, "the gun on the floor holds those 7");
        SimCmd useAgain = None(); useAgain.use = true;
        Stp(useAgain);
        Check(Arsenal_IsEquipped(&sim.arsenal, w) && sim.arsenal.mag[w] == 7 && Inventory_Count(&sim.inv, ammoItem) == bagBefore, "picked up again it has the 7 it had (not a fresh clip) and the bag is as it was");
    }

    printf("\n-- the pipe wears out\n");
    {
        Boot(1);
        const WeaponDef *pd = Weapon_Def(WEAPON_PIPE);
        Check(pd->durability > 1, "the pipe wears out after more than one swing (the config's own value)");
        Inventory_Add(&sim.inv, Item_ForWeapon(WEAPON_PIPE), 1);
        Arsenal_Give(&sim.arsenal, WEAPON_PIPE);
        Idle(12);
        SimCmd swing = None(); swing.fire = true;
        Stp(swing);
        Idle(40);
        Check(sim.arsenal.wear[WEAPON_PIPE] == 0, "a swing at nothing does not wear it");
        sim.arsenal.wear[WEAPON_PIPE] = pd->durability - 2;
        TallyClear();
        // Hold the trigger beside the swarm's core, facing it, and put the player back there every step: the swarm wakes at the first hit
        // and shoves the player about, and this test is about the pipe, not about where the swarm goes.
        bool sawOneLeft = false;
        SimCmd held = None(); held.fire = true;
        for (int i = 0; i < 900 && Arsenal_IsEquipped(&sim.arsenal, WEAPON_PIPE); ++i) {
            Vector3 p = sim.swarm.core; p.y = 0.0f; p.x += 0.4f;
            TeleportPlayer(&sim.player, p, -1.5708f); sim.prevEye = sim.player.camera.position;
            God();
            Stp(held);
            if (sim.arsenal.wear[WEAPON_PIPE] == pd->durability - 1) sawOneLeft = true;
        }
        Check(sawOneLeft, "a swing that lands wears it by one");
        Check(!Arsenal_IsEquipped(&sim.arsenal, WEAPON_PIPE) && sim.arsenal.current == WEAPON_HANDS, "the swing that uses it up breaks it: the hands are back");
        Check(!Inventory_Has(&sim.inv, Item_ForWeapon(WEAPON_PIPE)), "it is gone from the bag too");
        Check(Said("BROKE") && T.snd[SIMSND_BREAK] == 1, "with a message and the breaking sound, once");
    }

    printf("\n-- hits and kills of the swarm (the markers)\n");
    {
        Boot(1);
        Idle(2);
        TallyClear();
        const bool hit = Swarm_Hit(&sim.swarm, sim.swarm.core, 0.2f, 1.0f);
        Stp(None());
        Check(hit && T.kind[SIMEV_HIT] == 1 && T.snd[SIMSND_HITMARKER] == 1 && T.sndArgs[SIMSND_HITMARKER] == (1u << 0), "a hit on the swarm gives one hit marker and the hit sound (not the kill sound)");
        Stp(None());
        Check(T.kind[SIMEV_HIT] == 1 && T.snd[SIMSND_HITMARKER] == 1, "and one hit is reported once, not at every step after it");
        Swarm_Hit(&sim.swarm, sim.swarm.core, 0.2f, 100000.0f);
        Stp(None());
        Check(T.kind[SIMEV_KILL] == 1 && (T.sndArgs[SIMSND_HITMARKER] & (1u << 1)), "killing it gives the kill marker and the kill sound");
    }

    printf("\n-- being hurt\n");
    {
        Boot(1);
        const float full = VitalsConfig_Get()->maxHealth;
        Vector3 p = sim.swarm.core; p.y = 0.0f; p.x += 0.4f;
        GoTo(p);
        for (int i = 0; i < 150 && T.snd[SIMSND_HURT] == 0; ++i) Stp(None());
        Check(T.snd[SIMSND_HURT] >= 1 && sim.vit.hp < full, "standing in the swarm: the hurt sound, and the health really goes down");
    }

    printf("\n-- the medkit\n");
    {
        Boot(1);
        Inventory_Add(&sim.inv, ITEM_MEDKIT, 1);
        Hurt(40.0f);
        const float before = sim.vit.extra;
        int slot = -1;
        for (int i = 0; i < INV_SLOTS; ++i) if (sim.inv.slots[i].item == ITEM_MEDKIT) slot = i;
        TallyClear();
        GameSim_UseSlot(&sim, slot);
        Drain();
        Check(sim.vit.extra > before, "using a medkit gives extra health (the one health model of a session)");
        Check(T.kind[SIMEV_HEAL_FLASH] == 1, "and asks for the green flash, once");
        Check(T.snd[SIMSND_USEITEM] == 1 && Said("USED"), "and says what was used, with the sound");
        Check(!Inventory_Has(&sim.inv, ITEM_MEDKIT), "and the medkit is gone from the bag");
    }

    printf("\n-- pickups and the full message\n");
    {
        Boot(1);
        Vector3 box = { 0 };
        bool found = false;
        for (int k = 0; k < MAX_PICKUPS && !found; ++k) { const Pickup *p = Pickups_Get(k); if (p->active && Pickup_IsAmmo(p->kind)) { box = p->pos; found = true; } }
        Check(found, "floor 1 of seed 1 has a box of ammunition (the test's own set-up)");
        box.x += 0.3f; box.y = 0.0f;
        GoTo(box);
        TallyClear();
        Idle(3);
        Check(T.snd[SIMSND_PICKUP] >= 1 && (Said("PICKED UP") || Said("+")), "walking onto a box takes it, with the pickup sound and the message");
        // a second box is not needed: fill the stacks, put a new one down, and stand on it for 20 seconds
        Boot(1);
        for (int w = WEAPON_HANDS + 1; w < WEAPON_COUNT; ++w) { const WeaponDef *d = Weapon_Def((WeaponId)w); if (d->kind == WEAPON_KIND_GUN) { const ItemId it = Item_ForAmmo(d->ammo); while (Inventory_CanAdd(&sim.inv, it, 1)) Inventory_Add(&sim.inv, it, 1); } }
        found = false;
        for (int k = 0; k < MAX_PICKUPS && !found; ++k) { const Pickup *p = Pickups_Get(k); if (p->active && Pickup_IsAmmo(p->kind)) { box = p->pos; found = true; } }
        box.x += 0.3f; box.y = 0.0f;
        GoTo(box);
        TallyClear();
        for (int i = 0; i < 600; ++i) { God(); GoTo(box); Stp(None()); }      // kept on the box: a monster that reaches it must not push the player off
        int fulls = 0;
        for (const char *s = T.all; (s = strstr(s, " FULL")) != NULL; ++s) ++fulls;
        Check(fulls >= 8 && fulls <= 11, "with the stack full the message comes about once every two seconds, not at every step (10 in 20 seconds)");
    }

    printf("\n-- the stair clock, the door and a new floor\n");
    {
        Boot(1);
        GoTo(ConsolePos());
        SimCmd hold = None(); hold.useHeld = true;
        TallyClear();
        for (int i = 0; i < 13 * 30; ++i) { God(); GoTo(ConsolePos()); Stp(hold); }       // pinned there: the monsters the console calls would push a player off it
        Check(T.snd[SIMSND_CONSOLE_START] >= 1, "holding USE at the console: the console starts, with its sound");
        Check(T.snd[SIMSND_UNLOCKED] == 1 && Said("TERMINAL DONE"), "the hold finishes: the unlocked sound and message, once (the portals open with the clock; the elevator needs the power too)");
        Check(FloorGame_Phase(&sim.floorGame) == 2, "the clock is counting down");
        {   // a portal that has not opened takes nobody: stand in front of one for two seconds
            GoTo(PortalTop(sim.map));
            TallyClear();
            for (int i = 0; i < 2 * 30; ++i) { God(); Stp(None()); }
            int lit = 0;
            for (int c = 0; c < CORNERS; ++c) if (sim.portalOpen[c] != 0.0f) ++lit;
            Check(sim.window.currentFloor == 1 && T.snd[SIMSND_DOOR] == 0 && sim.seq == SEQ_NONE && lit == 0, "a portal that has not opened takes nobody through, and none of them shows as open");
            GoTo(ConsolePos());
        }
        for (int i = 0; i < 32 * 30; ++i) {
            if (i == 25 * 30) GoTo(ApproachPoint(sim.map));      // the farthest corner of a big floor is outside the circle the collapse leaves in its first moments
            God(); Stp(None());
        }
        unsigned ticks = T.sndArgs[SIMSND_COUNT_TICK];
        int allTen = 1;
        for (int s = 1; s <= 10; ++s) if (!(ticks & (1u << s))) allTen = 0;
        Check(allTen, "the last ten seconds are counted out loud, each with its number");
        Check(T.snd[SIMSND_COLLAPSE] == 1, "the collapse begins, with its sound, once");
        Check(Said("THE PORTALS ARE OPEN"), "the portals at the top of the staircases open and say so");
        {
            int right = 0;
            for (int c = 0; c < CORNERS; ++c) if (sim.portalOpen[c] == (Floor_StairActive(sim.map, c) ? 1.0f : 0.0f)) ++right;
            Check(right == CORNERS && Floor_StairCount(sim.map) < CORNERS, "and only the corners that have a flight show an open portal (this floor leaves a corner empty)");
        }
        float cx, cz, cr;
        FloorGame_CollapseWave(&sim.floorGame, &cx, &cz, &cr);
        Check(FloorGame_Phase(&sim.floorGame) == 3 && cr >= 0.0f, "the collapse wave is read back from the clock (not pushed to a renderer), and has started");
        // up through a portal: a player who steps into an open one is taken through it
        const Vector3 at = PortalTop(sim.map);
        GoTo(at);
        TallyClear();
        for (int i = 0; i < 4 * 30; ++i) { God(); Stp(None()); }
        Check(T.snd[SIMSND_DOOR] == 1, "stepping into the open portal: the door sound, once");
        Check(sim.window.currentFloor == 2 && T.floorArg == 2 && T.kind[SIMEV_FLOOR] == 1, "the floor changes to 2 and is announced once");
        Check(T.kind[SIMEV_FADE_IN] == 1, "and the screen is asked to fade in, once");
        Check(sim.seq == SEQ_NONE && sim.fadeOut == 0.0f, "the sequence has finished");
        { float sx, sz, sy; Floor_SpawnPoint(sim.map, Floor_SpawnRoomFor(sim.map, 0, 1), &sx, &sz, &sy);
          Check(hypotf(sim.player.position.x - sx, sim.player.position.z - sz) < 1.5f, "and the player stands in the spawn room that floor 2 gives the team (the rotation moved it on one)"); }
        FloorGame_CollapseWave(&sim.floorGame, &cx, &cz, &cr);
        Check(cr < 0.0f && FloorGame_Phase(&sim.floorGame) == 1, "the new floor has no collapse wave and a clock waiting for its console");
    }

    printf("\n-- what the clock asks of the creatures (the clock only says; the simulation does it)\n");
    {
        Boot(1);
        GameSim_JumpToFloor(&sim, 3, TOWER_FLOOR_TILES);
        GameSim_CheatKillAll(&sim);
        Idle(1);
        bool was[MAX_FLOOR_ENEMIES];
        for (int i = 0; i < MAX_FLOOR_ENEMIES; ++i) was[i] = Enemies_At(i)->active && Enemies_At(i)->state != ENEMY_STATE_DEAD;
        SimCmd hold = None(); hold.useHeld = true;
        for (int i = 0; i < 4 * 30; ++i) { God(); GoTo(ConsolePos()); Stp(hold); }
        int called = 0, right = 0;
        for (int i = 0; i < MAX_FLOOR_ENEMIES; ++i) {
            const Enemy *e = Enemies_At(i);
            if (was[i] || !e->active || e->state == ENEMY_STATE_DEAD) continue;
            ++called;
            if (e->alertTimer > 0.0f && e->health.maxHp == 40.0f + 20.0f * 3.0f) ++right;
        }
        Check(called == 3 && right == 3, "the console's monsters are spawned: three, already hunting, at floor 3's tier");
        const uint32_t asked = sim.floorGame.calls;
        sim.vit.hp = 0.0f; sim.vit.status = NETV_DOWNED;
        Idle(4 * 30);
        Check(sim.window.currentFloor == 1 && sim.player.alive && asked > 0 && sim.floorGame.calls == asked, "a run that starts again does not put the clock's next monster back where the first one was");

        Boot(1);
        const float calm = ChaseMetres();
        Boot(1);
        for (int i = 0; i < 13 * 30; ++i) { God(); GoTo(ConsolePos()); Stp(hold); }
        for (int i = 0; i < 31 * 30; ++i) { if (i == 25 * 30) GoTo(ApproachPoint(sim.map)); God(); Stp(None()); }
        Check(FloorGame_Phase(&sim.floorGame) == 3, "(the portals are open and the floor has started to go)");
        const float raged = ChaseMetres();
        printf("    calm %.3f raged %.3f\n", calm, raged);
        Check(calm > 0.5f && raged > calm * 1.25f && raged < calm * 1.45f, "once the portals are open a monster covers about 1.35 times the ground in the same half second");
    }

    printf("\n-- the elevator: unlock, open, step in, shut, ride, and never be shut in\n");
    {
        Boot(1);
        Check(Floor_ElevatorSocket(sim.map) != NULL && FloorGame_ElevatorPhase(&sim.floorGame) == ELEV_LOCKED, "floor 1 has an elevator and it starts locked");
        float dx, dz;
        Floor_ElevatorDoorPoint(sim.map, &dx, &dz);
        const Socket *k = Floor_ElevatorSocket(sim.map);
        const float cx = ((float)k->x0 + (float)k->x1) * 0.5f * TILE_SIZE, cz = ((float)k->z0 + (float)k->z1) * 0.5f * TILE_SIZE;
        const float ol = hypotf(dx - cx, dz - cz), ox = (dx - cx) / ol, oz = (dz - cz) / ol;
        const Vector3 outside = { dx + ox * 2.0f, 0.0f, dz + oz * 2.0f }, inside = { cx, 0.0f, cz };
        SimCmd press = None(); press.use = true;
        // locked: the button does nothing, and the door tiles are shut
        GoTo(outside);
        Stp(press);
        Check(FloorGame_ElevatorPhase(&sim.floorGame) == ELEV_LOCKED && !Floor_ElevatorDoorIsOpen(sim.map), "locked: the button does nothing and the door is a wall");
        // the terminal, then the power: the elevator is ready
        GoTo(ConsolePos());
        SimCmd hold = None(); hold.useHeld = true;
        for (int i = 0; i < 13 * 30; ++i) { God(); GoTo(ConsolePos()); Stp(hold); }
        Check(FloorGame_ElevatorPhase(&sim.floorGame) == ELEV_LOCKED, "the terminal done: still locked, the power is off");
        FloorGame_CheatPowerOn(&sim.floorGame);
        Idle(2);
        Check(FloorGame_ElevatorPhase(&sim.floorGame) == ELEV_SHUT, "power on with the terminal done: ready");
        // open it from outside
        GoTo(outside);
        Stp(press);
        for (int i = 0; i < 2 * 30; ++i) { God(); Stp(None()); }
        Check(FloorGame_ElevatorPhase(&sim.floorGame) == ELEV_OPEN && Floor_ElevatorDoorIsOpen(sim.map), "the button outside opens it, and the door tiles open with it");
        // step in and shut it; the trip takes the door's time and the six seconds
        GoTo(inside);
        Stp(press);
        for (int i = 0; i < 6 * 30; ++i) { God(); Stp(None()); }
        Check(sim.window.currentFloor == 1 && FloorGame_ElevatorPhase(&sim.floorGame) == ELEV_MOVING, "the door shut with a player inside: the car moves for six seconds and the floor is still the first");
        for (int i = 0; i < 4 * 30; ++i) { God(); Stp(None()); }
        Check(sim.window.currentFloor == 2, "and after the trip the next floor is loaded");
        // the arrival: the door is open, and a player who stays in the car is not shut in
        Check(Floor_ElevatorDoorIsOpen(sim.map) && Floor_ElevatorInside(sim.map, sim.player.position.x, sim.player.position.z, sim.player.position.y), "arrived: in the car, and the car's door is open");
        for (int i = 0; i < 20 * 30; ++i) { God(); Stp(None()); }
        Check(Floor_ElevatorDoorIsOpen(sim.map), "twenty seconds later, still in the car: the door is still open (it used to shut after four, with the player inside)");
        // walk out; the door shuts some seconds after they have left
        Floor_ElevatorDoorPoint(sim.map, &dx, &dz);
        k = Floor_ElevatorSocket(sim.map);
        const float cx2 = ((float)k->x0 + (float)k->x1) * 0.5f * TILE_SIZE, cz2 = ((float)k->z0 + (float)k->z1) * 0.5f * TILE_SIZE;
        const float ol2 = hypotf(dx - cx2, dz - cz2), ox2 = (dx - cx2) / ol2, oz2 = (dz - cz2) / ol2;
        GoTo((Vector3){ dx + ox2 * 2.5f, 0.0f, dz + oz2 * 2.5f });
        for (int i = 0; i < 2 * 30; ++i) { God(); Stp(None()); }
        Check(Floor_ElevatorDoorIsOpen(sim.map), "two seconds after walking out it is open");
        for (int i = 0; i < 6 * 30; ++i) { God(); Stp(None()); }
        Check(!Floor_ElevatorDoorIsOpen(sim.map), "and eight seconds after, shut (this floor's elevator is locked until its terminal and power are done)");
        // a cheat teleport into the shut car opens it: nobody is ever shut in
        GoTo((Vector3){ cx2, 0.0f, cz2 });
        for (int i = 0; i < 30; ++i) { God(); Stp(None()); }
        Check(Floor_ElevatorDoorIsOpen(sim.map), "a player put inside the shut car by a teleport gets the door opened");
    }

    printf("\n-- death, and coming back\n");
    {
        Boot(1);
        Slay();
        Check(!sim.player.alive, "the player is dead (the test's own set-up)");
        TallyClear();
        int back = -1;
        for (int i = 0; i < 200; ++i) { Stp(None()); if (sim.player.alive) { back = i + 1; break; } }
        Check(back >= 76 && back <= 80, "the player comes back after DEATH_TOTAL_SECS (2.6 s: 78 steps)");
        Check(T.kind[SIMEV_RESET_AUDIO] == 1 && T.kind[SIMEV_FADE_IN] == 1, "coming back resets the sound system once and fades in once");
        Check(Near(sim.vit.hp, VitalsConfig_Get()->maxHealth, 0.001f) && sim.deathT == 0.0f, "with full health, and the death clock stopped");
        Check(sim.window.currentFloor == 1, "on the same floor");
    }

    printf("\n-- health: the one model of a session (docs/vitals.md), and the SOLO row of modes.mdix\n");
    {
        const VitalsConfig *vc = VitalsConfig_Get();
        Boot(1);
        sim.vit.extra = 20.0f;
        Hurt(30.0f);
        Check(Near(sim.vit.extra, 0.0f, 0.001f) && Near(sim.vit.hp, vc->maxHealth - 10.0f, 0.001f), "extra health takes a blow first, the health what is left of it");
        const float hurt = sim.vit.hp;
        Hurt(30.0f);
        Check(Near(sim.vit.hp, hurt, 0.001f), "a second blow inside the grace period does nothing");
        sim.player.hitGrace = 0.0f;
        for (int i = 0; i < (int)((vc->regenDelay - 1.0f) * 30.0f); ++i) Stp(None());
        Check(Near(sim.vit.hp, hurt, 0.001f), "no health comes back until regen_delay has gone by without a hit");
        for (int i = 0; i < (int)(3.0f * 30.0f); ++i) Stp(None());
        Check(sim.vit.hp > hurt + 1.0f, "and then it does (single play has the regeneration of a session)");
        for (int i = 0; i < 4 * 30; ++i) Stp(None());
        Check(Near(sim.vit.hp, vc->maxHealth, 0.001f), "up to the full health, and no further");

        // The sim's own blows, from the worm swarm: with no downed state the player is out at once.
        Boot(1);
        Vector3 at = sim.swarm.core; at.y = 0.0f; at.x += 0.4f;
        GoTo(at);
        int sawDowned = 0, died = -1, lastDrop = -1000, tooClose = 0, drops = 0;
        float lastHp = sim.vit.hp;
        for (int i = 0; i < 1500; ++i) {
            Stp(None());
            if (sim.vit.status == NETV_DOWNED) sawDowned = 1;
            if (sim.vit.hp < lastHp - 0.001f) { if (i - lastDrop < (int)(PLAYER_HIT_GRACE_SECS * 30.0f) - 1) tooClose = 1; lastDrop = i; ++drops; }
            lastHp = sim.vit.hp;
            if (!sim.player.alive) { died = i; break; }
        }
        Check(drops >= 2 && !tooClose, "the sim's own blows keep to the grace period: no two of them within PLAYER_HIT_GRACE_SECS");
        Check(died >= 0 && !sawDowned && sim.vit.status == NETV_AUDIENCE && sim.vit.hp == 0.0f, "standing in the swarm to the end: the player is out at once at 0 health, never downed (the SOLO row has downed 0)");

        // The time to come back is the respawn_secs of the SOLO row.
        NetMode rows[NET_MODE_MAX]; const int nRows = NetModes_Count();
        for (int i = 0; i < nRows; ++i) rows[i] = *NetModes_Get(i);
        const int solo = NetModes_Find("solo");
        Check(solo >= 0 && !rows[solo].downed && rows[solo].respawnSecs == DEATH_TOTAL_SECS, "(set up: the table has a SOLO row, no downed state, the respawn time of the fade)");
        rows[solo].respawnSecs = 1.0f;
        NetModes_Set(rows, nRows);
        Boot(1); Slay();
        int back = -1;
        for (int i = 0; i < 200; ++i) { Stp(None()); if (sim.player.alive) { back = i + 1; break; } }
        Check(back >= 28 && back <= 32, "with the row set to 1 s the player comes back after about 30 steps, not 78: the time is the row's");
        rows[solo].respawnSecs = DEATH_TOTAL_SECS;
        NetModes_Set(rows, nRows);

        // Dying starts the match again: floor one, a new run.
        Boot(1);
        GameSim_JumpToFloor(&sim, 3, 45);
        Inventory_Add(&sim.inv, ITEM_MEDKIT, 2);
        sim.cheat |= SIMCHEAT_AMMO;
        const unsigned long stepsBefore = sim.steps;
        Check(sim.window.currentFloor == 3 && Inventory_Count(&sim.inv, ITEM_MEDKIT) == 2, "(set up: on floor 3 with two medkits)");
        Drain(); TallyClear();                              // (what the jump to floor 3 queued is not the restart's)
        Slay();
        for (int i = 0; i < 90; ++i) Stp(None());
        Check(sim.player.alive && sim.window.currentFloor == 1 && sim.map == FloorWindow_Current(&sim.window), "after the death the player is alive on floor ONE (the match restarted, not the floor)");
        Check(Inventory_Count(&sim.inv, ITEM_MEDKIT) == 0 && sim.arsenal.current == WEAPON_HANDS && Near(sim.vit.hp, VitalsConfig_Get()->maxHealth, 0.001f) && sim.vit.status == NETV_ALIVE, "a new run: an empty bag, the fists in hand, full health");
        Check((sim.cheat & SIMCHEAT_AMMO) != 0 && sim.steps == stepsBefore + 90 && sim.deathT == 0.0f, "what was switched on for testing stays on, and the count of steps goes on");
        Check(T.kind[SIMEV_FLOOR] == 1 && T.kind[SIMEV_FADE_IN] == 1 && T.kind[SIMEV_RESET_AUDIO] == 1, "the screen is told once: the floor, the fade in, the sound reset");
    }

    printf("\n-- the queue does not fill up when nobody takes from it\n");
    {
        Boot(1);
        LoadoutGuns();
        for (int i = 0; i < 400; ++i) { SimCmd c = ScriptCmd(3, i); c.fire = true; GameSim_Step(&sim, c); }      // nobody pops
        Check(sim.events.count <= SIM_EVENT_MAX && sim.events.count > 0, "400 steps with no one listening: the queue holds at most its size");
        Check(sim.steps == 400, "and every step still ran");
    }

    printf("\n-- the same every time, at any frame rate\n");
    {
        const int N = 900;
        const unsigned a = RunScript(7, N, 30.0f);
        const unsigned b = RunScript(7, N, 30.0f);
        Check(a == b, "the same seed and the same commands give the same world, run twice");
        const unsigned c = RunScript(8, N, 30.0f);
        Check(a != c, "another seed gives another world (the number is not a constant)");
        const unsigned f60 = RunScript(7, N, 60.0f), f144 = RunScript(7, N, 144.0f), f37 = RunScript(7, N, 37.0f), f20 = RunScript(7, N, 20.0f);
        Check(f60 == a && f144 == a, "60 and 144 frames a second give the same world as 30");
        Check(f37 == a && f20 == a, "an uneven 37 and a slow 20 frames a second give the same world too (a frame takes 0 to 2 steps)");
        Check(sim.steps == (unsigned long)N, "each run took exactly the steps that were asked for");
    }

    printf("\n-- other floor sizes\n");
    {
        static const int SIZES[4] = { 45, 64, 100, 128 };
        int mapOk = 1, frameOk = 1, pickupsOk = 1, consoleOk = 1, enemiesOk = 1, wallsOk = 1, finiteOk = 1;
        unsigned hashes[2][4];
        for (int rep = 0; rep < 2; ++rep)
            for (int si = 0; si < 4; ++si) {
                const int n = SIZES[si];
                BootSized(5, n);
                LoadoutGuns();
                int loadedSlots = 0;
                for (int k = 0; k < 3; ++k) if (sim.window.loaded[k]) { ++loadedSlots; if (sim.window.floors[k].w != n || sim.window.floors[k].h != n) mapOk = 0; }
                if (loadedSlots < 1) mapOk = 0;
                if (sim.map->w != n || sim.map->h != n) mapOk = 0;
                if (Floor_StairCount(sim.map) < 2 || Floor_StairCount(sim.map) > 4) frameOk = 0;       // the stairs follow the floor: 2 to 4 flights in the corners of this size
                if (Pickups_Count() < 6) pickupsOk = 0;
                float cx = 0, cz = 0;
                if (!FloorGame_ConsolePosition(&sim.floorGame, &cx, &cz)) consoleOk = 0;
                else {
                    const int tx = Floor_TileOfWorld(cx), tz = Floor_TileOfWorld(cz);
                    if (Floor_Solid(sim.map, 0, tx, tz) || Floor_BayAt(sim.map, tx, tz) >= 0) consoleOk = 0;
                }
                int enemies = 0;
                for (int i = 0; i < MAX_FLOOR_ENEMIES; ++i) { const Enemy *e = Enemies_At(i); if (e && e->active) ++enemies; }
                if (enemies < 1) enemiesOk = 0;
                for (int step = 0; step < 600; ++step) {
                    God();
                    Stp(ScriptCmd(5, step));
                    const Vector3 p = sim.player.position;
                    if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(p.z)) finiteOk = 0;
                    else if (Floor_Solid(sim.map, 0, Floor_TileOfWorld(p.x), Floor_TileOfWorld(p.z))) wallsOk = 0;
                }
                hashes[rep][si] = WorldHash();
            }
        Check(mapOk, "every loaded floor of the window and the floor in play are the size that was asked for: 45, 64, 100, 128");
        Check(frameOk, "the stair code was told the size");
        Check(pickupsOk && consoleOk, "the pickups are placed and the console stands on open floor outside the alcoves, on every size");
        Check(enemiesOk, "the floor's enemies are placed on every size");
        Check(finiteOk, "600 scripted steps on each size: every position stays a number");
        Check(wallsOk, "and the player is never inside a wall");
        Check(hashes[0][0] == hashes[1][0] && hashes[0][1] == hashes[1][1] && hashes[0][2] == hashes[1][2] && hashes[0][3] == hashes[1][3], "the same walk gives the same world on a second run, on every size");
        Check(hashes[0][0] != hashes[0][1] && hashes[0][1] != hashes[0][2] && hashes[0][2] != hashes[0][3], "and the sizes give different worlds");

        // The climb of "the stair clock through the whole simulation", on floors of three sizes: hold USE at the console, wait out the
        // clock, go through the top door, and arrive in the down alcove of the next floor, which is as big as this one.
        int climbOk = 1, arriveOk = 1, nextSizeOk = 1;
        for (int si = 0; si < 3; ++si) {
            const int n = si == 0 ? 45 : (si == 1 ? 64 : 128);
            BootSized(1, n);
            GoTo(ConsolePos());
            SimCmd hold = None(); hold.useHeld = true;
            for (int i = 0; i < 13 * 30; ++i) { God(); GoTo(ConsolePos()); Stp(hold); }
            // The console can stand 300 m from the door on a floor of 128 (the layout puts it far from the stairs), and the collapse wave
            // comes in from the far edge: a player who waits at the console is gone when the door opens. A player walks to the door during
            // the countdown, so the test does the same (it puts the player at the door as the hold ends) and waits the clock out there.
            const Vector3 at = PortalTop(sim.map);
            GoTo(at);
            for (int i = 0; i < 32 * 30; ++i) { God(); Stp(None()); }
            if (FloorGame_Phase(&sim.floorGame) != 3 && sim.window.currentFloor != 2) climbOk = 0;      // the player is at the portal as it opens: it may take them through at once
            if (sim.window.currentFloor != 2) { GoTo(at); for (int i = 0; i < 4 * 30; ++i) { God(); Stp(None()); } }
            if (sim.window.currentFloor != 2) climbOk = 0;
            if (sim.map->w != n || sim.map->h != n || sim.map->floorNumber != 2) nextSizeOk = 0;
            float sx, sz, sy;
            if (!Floor_SpawnPoint(sim.map, Floor_SpawnRoomFor(sim.map, 0, 1), &sx, &sz, &sy) || hypotf(sim.player.position.x - sx, sim.player.position.z - sz) > 1.5f) arriveOk = 0;
        }
        Check(climbOk, "on 45, 64 and 128: the console unlocks, the clock runs out, and a portal takes the player to floor 2");
        Check(nextSizeOk, "the floor 2 that comes in is the same size");
        Check(arriveOk, "and the player arrives in the spawn room that floor gives the team");
        GameSim_Init(&sim, 1);                                                                  // leave the stair code on the default size
    }

    printf("\n-- no window\n");
    {
        Check(g_clockCalls == 0, "the whole run, thousands of steps, never asked what time it is");
        static const char *const banned[] = { "GetTime", "GetFrameTime", "GetRandomValue", "SetRandomSeed", "BeginDrawing", "EndDrawing", "Draw", "Hud_", "AudioEvents_", "Audio_", "Lighting_",
                                              "IsKey", "GetTouch", "GetMouse", "IsMouse", "InitWindow", "rlgl", "rlBegin", "rlEnd", "rlVertex", "rlColor", "rlEnable", "rlDisable" };
        char found[200] = "";
        const int simBad = FileHas("src/sim/game_sim.c", banned, (int)(sizeof banned / sizeof banned[0]), found, sizeof found);
        Check(!simBad, simBad ? found : "game_sim.c names no window, clock, drawing, sound, HUD, lighting or input call in its code");
        const int evBad = FileHas("src/sim/sim_events.c", banned, (int)(sizeof banned / sizeof banned[0]), found, sizeof found);
        Check(!evBad, evBad ? found : "sim_events.c names none of them either");
        static const char *const clockBanned[] = { "AudioEvents_", "Hud_Toast", "DrawFloorMapCollapse" };
        const int fgBad = FileHas("src/floor/floor_game.c", clockBanned, 3, found, sizeof found);
        Check(!fgBad, fgBad ? found : "the stair clock talks to the outside only through the sinks (no sound, HUD or renderer call)");
    }

    printf("\nQuick use: a button for a medkit and for a stim shot (docs/quick_use.md)\n");
    {
        Boot(1);
        Inventory_Add(&sim.inv, ITEM_MEDKIT, 2);
        Inventory_Add(&sim.inv, ITEM_STIM, 2);
        sim.vit.extra = 10.0f;
        TallyClear();
        SimCmd c = None(); c.useItem = ITEM_MEDKIT;
        Stp(c);
        Check(Inventory_Count(&sim.inv, ITEM_MEDKIT) == 1 && fabsf(sim.vit.extra - (10.0f + Item_HealAmount(ITEM_MEDKIT))) < 0.5f, "the heal button's command with the medkit selected uses one medkit from the bag, and its extra health comes back");
        Check(T.kind[SIMEV_HEAL_FLASH] == 1 && T.snd[SIMSND_USEITEM] == 1, "with the green flash and the sound, as from the inventory");
        TallyClear();
        Stp(None());
        Check(Inventory_Count(&sim.inv, ITEM_MEDKIT) == 1, "and a command is one use: a step with no press uses nothing");
        sim.vit.extra = VitalsConfig_Get()->maxExtra;
        TallyClear();
        c = None(); c.useItem = ITEM_MEDKIT;
        Stp(c);
        Check(Inventory_Count(&sim.inv, ITEM_MEDKIT) == 1, "a medkit with the extra health full is kept (the inventory's rule: the button does not waste it)");
        TallyClear();
        c = None(); c.useItem = ITEM_STIM;
        Stp(c);
        Check(Inventory_Count(&sim.inv, ITEM_STIM) == 1 && sim.player.stimLeft > Item_EffectSecs(ITEM_STIM) - 0.2f, "the same command with the stim shot selected uses one stim shot and it starts");
        TallyClear();
        c = None(); c.useItem = ITEM_STIM;
        Stp(c);
        Check(Inventory_Count(&sim.inv, ITEM_STIM) == 1 && Said("STIM SHOT IS STILL WORKING"), "a second press while it works is refused and the item is kept");
        sim.vit.extra = 0.0f;
        c = None(); c.useItem = ITEM_MEDKIT;
        Stp(c);
        Check(Inventory_Count(&sim.inv, ITEM_MEDKIT) == 0, "the last medkit goes with one press, while a stim shot is working");
        TallyClear();
        c = None(); c.useItem = ITEM_MEDKIT;
        Stp(c);
        Check(Inventory_Count(&sim.inv, ITEM_MEDKIT) == 0 && !GameSim_UseItem(&sim, ITEM_MEDKIT), "with none carried a press does nothing, and the function says so");
        // not while the inventory is open, not while a door opens, not when dead
        Boot(1);
        Inventory_Add(&sim.inv, ITEM_MEDKIT, 1);
        sim.vit.extra = 0.0f;
        sim.invOpen = true;
        c = None(); c.useItem = ITEM_MEDKIT;
        Stp(c);
        Check(Inventory_Count(&sim.inv, ITEM_MEDKIT) == 1 && sim.vit.extra <= 1.0f, "with the inventory open the button's command does nothing (only walking is live)");
        sim.invOpen = false;
        Check(GameSim_UseItem(&sim, ITEM_MEDKIT) && Inventory_Count(&sim.inv, ITEM_MEDKIT) == 0, "GameSim_UseItem finds the item in whatever slot it is in");
        Boot(1);
        Inventory_Add(&sim.inv, ITEM_MEDKIT, 1);
        Slay();
        Check(!GameSim_UseItem(&sim, ITEM_MEDKIT) && Inventory_Count(&sim.inv, ITEM_MEDKIT) == 1, "a player who is dead uses nothing");
        Boot(1);
        Inventory_Add(&sim.inv, ITEM_MEDKIT, 1);
        sim.seq = SEQ_FADING;
        Check(!GameSim_UseItem(&sim, ITEM_MEDKIT), "and nothing is used while a floor changes");
        Boot(1);
        Check(!GameSim_UseItem(&sim, ITEM_STIM), "no item, nothing used");
    }

    printf("\nThe weapon wheel's command (docs/quick_use.md)\n");
    {
        Boot(1);
        Arsenal_Give(&sim.arsenal, WEAPON_PISTOL);
        Arsenal_Give(&sim.arsenal, WEAPON_SHOTGUN);
        Check(sim.arsenal.owned[WEAPON_PISTOL] && sim.arsenal.owned[WEAPON_SHOTGUN], "(set up: a pistol and a shotgun are held)");
        SimCmd c = None(); c.equip = WEAPON_SHOTGUN + 1;
        Stp(c);
        Check(sim.arsenal.current == WEAPON_SHOTGUN, "the wheel's pick takes that weapon in hand, whichever it is (not just the next one)");
        c = None(); c.equip = WEAPON_HANDS + 1;
        Stp(c);
        Check(sim.arsenal.current == WEAPON_HANDS, "the fists are an entry too");
        c = None(); c.equip = WEAPON_PISTOL + 1;
        Stp(c);
        Check(sim.arsenal.current == WEAPON_PISTOL, "and the other weapon");
        c = None(); c.equip = WEAPON_RIFLE + 1;
        Stp(c);
        Check(sim.arsenal.current == WEAPON_PISTOL, "a weapon that is not held is not taken (a command is not trusted)");
        c = None(); c.equip = 200;
        Stp(c);
        Check(sim.arsenal.current == WEAPON_PISTOL, "nor an id that does not exist");
        c = None(); c.equip = 0;
        Stp(c);
        Check(sim.arsenal.current == WEAPON_PISTOL, "no pick, no change");
        c = None(); c.swap = true;
        Stp(c);
        Check(sim.arsenal.current != WEAPON_PISTOL, "the quick tap is still the old swap");
        sim.invOpen = true;
        c = None(); c.equip = WEAPON_HANDS + 1;
        const WeaponId before = sim.arsenal.current;
        Stp(c);
        Check(sim.arsenal.current == before, "with the inventory open the pick does nothing");
        sim.invOpen = false;
        sim.player.alive = false;
        c = None(); c.equip = WEAPON_HANDS + 1;
        Stp(c);
        Check(sim.arsenal.current == before, "and a player who is dead takes nothing in hand");
    }

    printf("\n%s (%d failure%s of %d checks)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s", g_checks);
    return g_failures ? 1 : 0;
}
#endif
