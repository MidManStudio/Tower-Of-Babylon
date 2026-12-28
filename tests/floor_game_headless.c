// Headless test of the stair clock inside the game (src/floor/floor_game.c): where the console is put, the lock on the top door through
// the whole unlock, countdown and collapse, the monsters the console calls, who the collapse kills, and that two clocks in one process never see
// each other (merge WP1). The clock hands its monsters and its speed back to the host, and posts its sounds and messages to a queue: this test is
// that host (the renderer is not touched at all: the wave is read back). Run from the project root:
//   cc -O2 -std=c99 -DFLOOR_GAME_HEADLESS_TEST -Isrc -Iraylib/src tests/floor_game_headless.c src/floor/floor_game.c src/floor/floor_run.c src/floor/floor_config.c src/core/timers.c src/core/fixed_step.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c src/dungeon/stair_collision.c src/sim/sim_events.c src/config/mdix_doc.c src/config/mdix_web.c src/config/config_baked.c -lm -o floor_game_headless
#ifdef FLOOR_GAME_HEADLESS_TEST

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "config/game_config.h"
#include "dungeon/floor_elevator.h"
#include "dungeon/dungeon_generator.h"
#include "dungeon/floor_access.h"
#include "dungeon/stair_collision.h"
#include "dungeon/staircase.h"
#include "floor/floor_game.h"
#include "sim/sim_events.h"

// ---- the host: what the simulation does with what the clock hands back ------------------------------------------
static FloorGame g_game;                     // zeroed: a clock with no floor yet
static SimEventQueue g_q;
static int g_sndStart, g_sndUnlocked, g_sndCount, g_sndCollapse, g_toasts;
static float g_rage = 1.0f;
static int g_spawned; static Vector3 g_spawnAt[16];
bool GameConfig_RegisterExtra(const char *path, const MdixBaked *baked, ConfigBuildFn build) { (void)path; (void)baked; (void)build; return true; }
void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
Color Fade(Color c, float a) { (void)a; return c; }

static void Drain(void)
{
    SimEvent e;
    while (SimEvents_Pop(&g_q, &e)) {
        if (e.kind == SIMEV_TOAST) ++g_toasts;
        if (e.kind != SIMEV_SOUND) continue;
        if (e.sound == SIMSND_CONSOLE_START) ++g_sndStart; else if (e.sound == SIMSND_UNLOCKED) ++g_sndUnlocked; else if (e.sound == SIMSND_COUNT_TICK) ++g_sndCount; else if (e.sound == SIMSND_COLLAPSE) ++g_sndCollapse;
    }
}
static void NewFloor(int floorNumber, bool cleared, bool viaElevator);
static void Frame(FloorGameIn in, FloorGameOut *out);

#define g_upLocked (!FloorGame_PortalOpen(&g_game))    // the portals at the top of the staircases are shut until the clock has ended

static float WaveR(void) { float x, z, r; FloorGame_CollapseWave(&g_game, &x, &z, &r); return r; }      // the collapse wave as the renderer would be given it

static FloorMap g_floor;
static int g_failures = 0;
static void Check(int ok, const char *what) { printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }

static void NewFloor(int floorNumber, bool cleared, bool viaElevator)
{
    FloorGame_NewFloor(&g_game, &g_floor, floorNumber, cleared, viaElevator, &g_q);
    g_rage = FloorGame_Rage(&g_game);
    Drain();
}
static void Frame(FloorGameIn in, FloorGameOut *out)
{
    in.events = &g_q;
    FloorGame_Frame(&g_game, &in, out);
    for (int i = 0; i < out->monsterCount; ++i, ++g_spawned) if (g_spawned < 16) g_spawnAt[g_spawned] = out->monsters[i];
    g_rage = FloorGame_Rage(&g_game);
    Drain();
}

// The open tile that is farthest from every portal of the floor, and the first portal's top landing: where a player is killed first and last by the collapse.
static void Places(Vector3 *farOut, Vector3 *doorOut)
{
    float cx[4], cz[4];
    const int n = FloorGame_CollapseCentres(&g_game, cx, cz);
    float best = -1.0f;
    for (int z = 1; z < g_floor.h - 1; ++z)
        for (int x = 1; x < g_floor.w - 1; ++x) {
            if (Floor_GroundBlocked(&g_floor, x, z) || Floor_BayAt(&g_floor, x, z) >= 0) continue;
            float near = 1e9f;
            for (int i = 0; i < n; ++i) { const float d = hypotf((float)x * TILE_SIZE - cx[i], (float)z * TILE_SIZE - cz[i]); if (d < near) near = d; }
            if (near > best) { best = near; *farOut = (Vector3){ (float)x * TILE_SIZE, 0.0f, (float)z * TILE_SIZE }; }
        }
    *doorOut = (Vector3){ cx[0] + 1.2f, 8.0f, cz[0] };         // a player in the plan of the first portal (the collapse only reads x and z)
}

static bool FindConsole(Vector3 *out)
{
    float x, z;
    if (!FloorGame_ConsolePosition(&g_game, &x, &z)) return false;
    *out = (Vector3){ x, 0.0f, z };
    return true;
}

static void Frames(float secs, float fps, Vector3 player, bool held, int floorNumber, FloorGameOut *last)
{
    const float dt = 1.0f / fps;
    for (float t = 0.0f; t < secs - 0.00001f; t += dt) {
        FloorGameIn in = { dt, &g_floor, player, true, held, floorNumber };
        Frame(in, last);
    }
}

// ---- two worlds in one process ----------------------------------------------------------------------------------
// A world here is a floor, its clock and its queue. The same script is run for each alone and then for both turn about; everything the clock
// says or hands back goes into a hash. A clock that kept anything outside its struct would give the second run another hash.
typedef struct { FloorMap map; FloorGame game; SimEventQueue q; int floorNumber; uint32_t hash; int monsters, arrivals, kills, sounds; Vector3 at; } World;
static World g_a, g_b;

static void Mixin(World *w, const void *p, size_t n) { const unsigned char *b = p; for (size_t i = 0; i < n; ++i) w->hash = (w->hash ^ b[i]) * 16777619u; }

static void WorldBegin(World *w, int floorNumber, uint32_t seed, int tiles)
{
    memset(w, 0, sizeof *w);
    w->floorNumber = floorNumber; w->hash = 2166136261u;
    GenerateFloorMapSized(&w->map, floorNumber, seed, tiles, tiles);
    FloorGame_NewFloor(&w->game, &w->map, floorNumber, false, false, &w->q);
}

// Tick by tick: the terminal, then the generator, then (the power on) the elevator from outside and from inside, then wait for the fall.
static void WorldStep(World *w, int t)
{
    const Socket *k = Floor_ElevatorSocket(&w->map);
    Vector3 car = { ((float)k->x0 + (float)k->x1) * 0.5f * TILE_SIZE, 0.0f, ((float)k->z0 + (float)k->z1) * 0.5f * TILE_SIZE };
    float dx, dz; Floor_ElevatorDoorPoint(&w->map, &dx, &dz);
    const float ol = hypotf(dx - car.x, dz - car.z);
    float x = 0.0f, z = 0.0f;
    bool use = false, press = false;
    if (t < 330)        { FloorGame_ConsolePosition(&w->game, &x, &z); w->at = (Vector3){ x, 0.0f, z }; use = true; }
    else if (t < 560)   { FloorGame_GeneratorPosition(&w->game, &x, &z); w->at = (Vector3){ x, 0.0f, z }; use = true; }
    else if (t == 1800) { w->at = (Vector3){ dx + (dx - car.x) / ol * 2.0f, 0.0f, dz + (dz - car.z) / ol * 2.0f }; press = true; }
    else if (t == 1900) { w->at = car; press = true; }
    Floor_ElevatorDoorSet(&w->map, FloorGame_ElevatorPassable(&w->game));
    FloorGameIn in = { 0.0f, &w->map, w->at, true, use, w->floorNumber, press, use, &w->q };
    FloorGameOut out;
    FloorGame_Tick(&w->game, &in, &out);
    w->monsters += out.monsterCount; w->arrivals += out.elevatorArrived; w->kills += out.killPlayer;
    Mixin(w, out.monsters, (size_t)out.monsterCount * sizeof out.monsters[0]);
    const float v[10] = { (float)FloorGame_Phase(&w->game), FloorGame_ConsoleProgress(&w->game), FloorGame_CountdownLeft(&w->game), FloorGame_CollapseLeft01(&w->game),
                          (float)FloorGame_PowerPhase(&w->game), FloorGame_GeneratorProgress(&w->game), (float)FloorGame_ElevatorPhase(&w->game), FloorGame_ElevatorOpen01(&w->game),
                          FloorGame_Rage(&w->game), (float)(out.killPlayer * 2 + out.elevatorArrived) };
    Mixin(w, v, sizeof v);
    SimEvent e;
    while (SimEvents_Pop(&w->q, &e)) { if (e.kind == SIMEV_SOUND) { ++w->sounds; Mixin(w, &e.sound, 1); Mixin(w, &e.arg, sizeof e.arg); } else Mixin(w, e.text, strlen(e.text)); }
}

#define WORLD_TICKS 2600

static void TwoWorlds(void)
{
    printf("Two worlds in one process\n");
    FloorGame none = { 0 };
    FloorGameIn idle = { 1.0f, &g_a.map, (Vector3){ 5, 0, 5 }, true, true, 1 }; FloorGameOut o; float x, z, r;
    FloorGame_Tick(&none, &idle, &o);
    FloorGame_CollapseWave(&none, &x, &z, &r);
    Check(FloorGame_Phase(&none) == 0 && FloorGame_PortalOpen(&none) && !FloorGame_NearConsole(&none, idle.player) && FloorGame_Rage(&none) == 1.0f && r < 0.0f && !o.killPlayer && o.monsterCount == 0,
          "a zeroed clock is a floor with no clock: nothing runs, nothing falls, nothing is asked for");

    WorldBegin(&g_a, 3, 424242u, 45);
    for (int t = 0; t < WORLD_TICKS; ++t) WorldStep(&g_a, t);
    const uint32_t aloneA = g_a.hash; const int monstersA = g_a.monsters, arrivedA = g_a.arrivals, killsA = g_a.kills, soundsA = g_a.sounds;
    WorldBegin(&g_b, 2, 31337u, 128);
    for (int t = 0; t < WORLD_TICKS; ++t) WorldStep(&g_b, t);
    const uint32_t aloneB = g_b.hash; const int monstersB = g_b.monsters, arrivedB = g_b.arrivals;
    Check(aloneA != aloneB && monstersA > 3 && monstersB > 3 && arrivedA == 1 && arrivedB == 1 && soundsA > 10 && killsA > 0,
          "the script exercises both: monsters from the console and the generator, the elevator ride, the collapse");

    WorldBegin(&g_a, 3, 424242u, 45);
    WorldBegin(&g_b, 2, 31337u, 128);
    for (int t = 0; t < WORLD_TICKS; ++t) { WorldStep(&g_a, t); WorldStep(&g_b, t); }
    Check(g_a.hash == aloneA && g_a.monsters == monstersA, "run turn about with another world, the first does everything exactly as it did alone");
    Check(g_b.hash == aloneB && g_b.monsters == monstersB, "and so does the second");
}

int main(void)
{
    printf("Where the console goes\n");
    {
        int placed = 0, farEnough = 0, open = 0, notAlcove = 0, same = 0, differs = 0;
        float firstX = 0, firstZ = 0;
        for (uint32_t seed = 1; seed <= 60; ++seed) {
            GenerateFloorMap(&g_floor, 1 + (int)(seed % 7), seed * 7919u);
            NewFloor(1 + (int)(seed % 7), false, false);
            Vector3 c;
            if (!FindConsole(&c)) continue;
            ++placed;
            const int tx = (int)(c.x / TILE_SIZE + 0.5f), tz = (int)(c.z / TILE_SIZE + 0.5f);
            if (g_floor.grid[tz][tx].type != TILE_WALL && FloorGame_NearConsole(&g_game, c)) ++open;
            if (Floor_BayAt(&g_floor, tx, tz) < 0) ++notAlcove;
            if (Floor_ArrivalDist(&g_floor, c.x, c.z) >= 10.0f) ++farEnough;
            if (seed == 1) { firstX = c.x; firstZ = c.z; }
        }
        GenerateFloorMap(&g_floor, 2, 7919u); NewFloor(2, false, false);
        Vector3 again; if (FindConsole(&again)) { (void)again; }
        GenerateFloorMap(&g_floor, 2, 7919u); NewFloor(2, false, false);
        Vector3 third; FindConsole(&third);
        same = (again.x == third.x && again.z == third.z);
        GenerateFloorMap(&g_floor, 2, 99991u); NewFloor(2, false, false);
        Vector3 other; FindConsole(&other); differs = (other.x != third.x || other.z != third.z);
        Check(placed == 60, "every one of 60 floors has a console, and USE works standing on it");
        Check(open == placed && notAlcove == placed, "each on open ground and outside the four stair bays");
        Check(farEnough == placed, "each at least 10 m from the middle of every spawn room, so the player has to go out and come back");
        Check(same && differs, "the same floor always has it in the same place; another floor has it somewhere else");
        (void)firstX; (void)firstZ;
    }

    printf("Arriving by elevator\n");
    {
        GenerateFloorMap(&g_floor, 2, 7919u);
        NewFloor(2, false, false);
        Check(Floor_ElevatorSocket(&g_floor) != NULL && FloorGame_ElevatorOpen01(&g_game) == 0.0f, "a floor reached by a portal: its elevator is locked and its door shut");
        NewFloor(2, false, true);
        Check(FloorGame_ElevatorOpen01(&g_game) == 1.0f && FloorGame_ElevatorPassable(&g_game), "a floor reached by the elevator: the car's door is open from the first moment, before anyone has taken a step");
    }

    printf("The whole sequence, through the glue\n");
    Vector3 far = { 10.0f, 0.0f, 80.0f }, atDoor = { 74.5f, 8.0f, 13.5f };
    {
        GenerateFloorMap(&g_floor, 3, 424242u);
        NewFloor(3, false, false);
        Vector3 c; FindConsole(&c);
        Places(&far, &atDoor);
        Check(g_upLocked && FloorGame_Phase(&g_game) == 1 && g_rage == 1.0f && WaveR() < 0.0f, "a new floor: the portals are locked, the clock is waiting for the console, nothing has fallen");
        Check(g_toasts >= 1, "and the player is told to find it");
        FloorGameOut out = { 0 };
        Frames(3.0f, 60.0f, c, false, 3, &out);
        Check(FloorGame_Phase(&g_game) == 1 && FloorGame_ConsoleProgress(&g_game) == 0.0f, "standing at it without USE does nothing");
        Frames(5.0f, 60.0f, c, true, 3, &out);
        Check(FloorGame_ConsoleHeld(&g_game) && FloorGame_ConsoleProgress(&g_game) > 0.45f && FloorGame_ConsoleProgress(&g_game) < 0.55f && g_sndStart == 1, "5 s of USE: about half, the start sound played once");
        Check(g_spawned == 3, "the console has asked for three monsters");
        int okSpots = 1;
        for (int i = 0; i < g_spawned && i < 16; ++i) {
            const float d = hypotf(g_spawnAt[i].x - c.x, g_spawnAt[i].z - c.z);
            const int tx = (int)(g_spawnAt[i].x / TILE_SIZE + 0.5f), tz = (int)(g_spawnAt[i].z / TILE_SIZE + 0.5f);
            if (d < 5.0f || d > 12.5f || g_floor.grid[tz][tx].type == TILE_WALL) okSpots = 0;
        }
        Check(okSpots, "each 5 to 12 m from the console, on open ground");
        Frames(5.2f, 60.0f, c, true, 3, &out);
        Check(FloorGame_Phase(&g_game) == 2 && g_sndUnlocked == 1 && g_upLocked, "10 s in: unlocked, the countdown runs, and the top door is still shut");
        Check(!FloorGame_NearConsole(&g_game, c), "the console cannot be worked again");
        const float left0 = FloorGame_CountdownLeft(&g_game);
        Check(left0 > 28.5f && left0 <= 30.0f, "the countdown shows its 30 s");
        Frames(10.0f, 60.0f, far, false, 3, &out);
        Check(FloorGame_Phase(&g_game) == 2 && g_upLocked && !out.killPlayer && g_sndCount == 0, "10 s on: still counting, the door still shut, the player fine anywhere, and no ticks yet (they are the last ten seconds)");
        Frames(11.0f, 60.0f, far, false, 3, &out);
        Check(g_sndCount >= 1 && g_sndCount <= 3 && FloorGame_CountdownLeft(&g_game) < 9.5f, "21 s on: the ticks have started");
        Frames(8.0f, 60.0f, far, false, 3, &out);
        Check(FloorGame_Phase(&g_game) == 2 && FloorGame_CountdownLeft(&g_game) < 1.5f && g_sndCount >= 8 && g_sndCount <= 11, "29 s on: about a second left, and the last ten seconds have ticked about ten times");
        Frames(2.5f, 60.0f, far, false, 3, &out);
        Check(FloorGame_Phase(&g_game) == 3 && !g_upLocked && g_rage > 1.0f && g_sndCollapse == 1, "the countdown ends: the door unlocks, the monsters speed up, the collapse sound plays once");
        Check(WaveR() > 0.0f && FloorGame_CollapseLeft01(&g_game) < 1.0f && FloorGame_CollapseLeft01(&g_game) > 0.9f, "the floor has started to go: the front is moving in from the far edge");
        Check(!out.killPlayer, "the player at the far edge is not killed on the first frames: the front starts beyond the farthest floor");
        int killedAt = -1;
        for (float t = 0.0f; t < 45.0f; t += 1.0f / 60.0f) { FloorGameIn in = { 1.0f / 60.0f, &g_floor, far, true, false, 3 }; Frame(in, &out); if (out.killPlayer) { killedAt = (int)t; break; } }
        Check(killedAt >= 0 && killedAt < 30, "a player who stays at the far side of the floor is killed when the front reaches them, well before it has all gone");
        FloorGameIn dead = { 1.0f / 60.0f, &g_floor, far, false, false, 3 }; FloorGameOut o3 = { 0 };
        Frame(dead, &o3);
        Check(!o3.killPlayer, "someone already dead is not killed again");
    }
    {
        // From the start of a collapse: how long the player at the door has.
        GenerateFloorMap(&g_floor, 3, 424242u);
        NewFloor(3, false, false);
        Vector3 c; FindConsole(&c); FloorGameOut out = { 0 };
        Places(&far, &atDoor);
        Frames(10.3f, 60.0f, c, true, 3, &out);
        Frames(30.3f, 60.0f, far, false, 3, &out);
        Check(FloorGame_Phase(&g_game) == 3, "(a second floor, the same sequence, 10.3 + 30.3 s in: the collapse has just begun)");
        Frames(30.0f, 60.0f, atDoor, false, 3, &out);
        Check(!out.killPlayer && FloorGame_CollapseLeft01(&g_game) > 0.2f, "a player at the top door is safe 30 s into the collapse, which has 40 s");
        Frames(10.0f, 60.0f, atDoor, false, 3, &out);
        Check(FloorGame_CollapseLeft01(&g_game) == 0.0f && out.killPlayer, "and when all of it has gone, the door's floor goes too");
    }

    printf("Frame rate does not matter\n");
    {
        double secs[3] = { 0 }; const float fps[3] = { 30.0f, 60.0f, 144.0f };
        for (int k = 0; k < 3; ++k) {
            GenerateFloorMap(&g_floor, 2, 31337u);
            NewFloor(2, false, false);
            Vector3 c; FindConsole(&c);
            FloorGameOut out;
            float t = 0.0f; const float dt = 1.0f / fps[k];
            while (FloorGame_Phase(&g_game) == 1 && t < 30.0f) { FloorGameIn in = { dt, &g_floor, c, true, true, 2 }; Frame(in, &out); t += dt; }
            secs[k] = t;
        }
        Check(fabs(secs[0] - 10.0) < 0.12 && fabs(secs[1] - 10.0) < 0.12 && fabs(secs[2] - 10.0) < 0.12, "the unlock takes 10 s at 30, 60 and 144 frames a second");
        GenerateFloorMap(&g_floor, 2, 31337u); NewFloor(2, false, false);
        Vector3 c; FindConsole(&c); FloorGameOut out;
        FloorGameIn stall = { 2.0f, &g_floor, c, true, true, 2 };            // a 2 s stall with USE held
        Frame(stall, &out);
        Check(FloorGame_ConsoleProgress(&g_game) < 0.2f, "a 2 s stall counts for at most a handful of ticks, not 2 s of the unlock (the extra is dropped)");
    }

    printf("A floor with no clock, and a new life\n");
    {
        GenerateFloorMap(&g_floor, 2, 5u);
        NewFloor(2, true, false);
        FloorGameOut out = { 0 }; FloorGameIn in = { 1.0f, &g_floor, (Vector3){ 5, 0, 5 }, true, true, 2 };
        for (int i = 0; i < 100; ++i) Frame(in, &out);
        Vector3 c;
        Check(FloorGame_Phase(&g_game) == 0 && !g_upLocked && !FindConsole(&c) && !out.killPlayer && WaveR() < 0.0f, "a floor the player came down into: no clock, no console, the top door open, nothing falls");
        g_spawned = 0;
        NewFloor(2, false, false);
        Check(FloorGame_Phase(&g_game) == 1 && g_upLocked && FloorGame_ConsoleProgress(&g_game) == 0.0f && g_rage == 1.0f, "a new life on a floor that had a clock starts it afresh: locked, no progress, monsters at their normal speed");
    }

    TwoWorlds();

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
