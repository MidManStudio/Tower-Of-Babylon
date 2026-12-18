// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floor_run.md, section "floor_game.h and floor_game.c"
// ============================================================================
#include "floor_game.h"

#include <math.h>
#include <stdint.h>

#include "../config/game_config.h"
#include "../core/fixed_step.h"
#include "../dungeon/dungeon_probes.h"
#include "../dungeon/floor_access.h"
#include "../dungeon/stair_collision.h"
#include "../dungeon/staircase.h"
#include "../dungeon/floor_elevator.h"
#include "../enemies/enemy_manager.h"
#include "../sim/sim_events.h"
#include "floor_config.h"
#include "floor_run.h"

extern const MdixBaked g_bakedFloor;                 // config_baked.c, written by tools/mdix_bake.mjs

#define RUN_TICK_SECS (1.0f / 30.0f)                 // the clock's rules run 30 times a second, whatever the frame rate
#define RUN_MAX_STEPS_PER_FRAME 5

static FloorRun  g_run;
static FixedStep g_step;
static bool      g_cleared = true;
static uint32_t  g_calls = 1;
static float     g_doorX = 73.0f, g_doorZ = 13.5f;
static int       g_doorN = 1;
static float     g_doorsX[4], g_doorsZ[4];                               // the plan position of every portal that is built (round R5)
static bool      g_elevArrived = false;
static float     g_liftDoorX = 0.0f, g_liftDoorZ = 0.0f, g_liftOutX = 0.0f, g_liftOutZ = 0.0f;   // the elevator door and the way out of it (for the lamp and the button)
static float     g_waveX = 73.0f, g_waveZ = 13.5f, g_waveR = -1.0f;      // the collapse wave, for whoever draws the floor (FloorGame_CollapseWave)

void FloorGame_Register(void) { GameConfig_RegisterExtra("assets/config/floor.mdix", &g_bakedFloor, FloorConfig_LoadFrom); }

// A cylinder of radius r at (x, z) fits on open ground when none of the four corners of its bounding square is in a solid tile
// (the same test the enemies walk by).
static int TileOf(float world) { return (int)floorf((world + TILE_SIZE * 0.5f) / TILE_SIZE); }
static bool Blocked(const FloorMap *map, float x, float z, float r)
{
    return Floor_GroundBlocked(map, TileOf(x - r), TileOf(z - r)) || Floor_GroundBlocked(map, TileOf(x + r), TileOf(z - r)) ||
           Floor_GroundBlocked(map, TileOf(x - r), TileOf(z + r)) || Floor_GroundBlocked(map, TileOf(x + r), TileOf(z + r));
}

static uint32_t Mix(uint32_t h) { h ^= h >> 16; h *= 0x7feb352dU; h ^= h >> 15; h *= 0x846ca68bU; h ^= h >> 16; return h; }

// The console stands where the generator put its socket (round R5: every generated floor has one). A floor built by hand has none: then it goes
// on the first open ground tile of a lattice that is clear of walls, chosen from the floor's own seed, so the same floor always has it in the same place.
static void PlaceConsole(const FloorMap *map, int floorNumber, float *outX, float *outZ)
{
    if (Floor_ConsolePoint(map, outX, outZ)) return;
    static int cand[MAP_MAX * MAP_MAX];
    const int W = map->w, H = map->h;
    for (int pass = 0; pass < 2; ++pass) {
        int n = 0;
        for (int z = 1; z < H - 1; ++z)
            for (int x = 1; x < W - 1; ++x) {
                if (Floor_GroundBlocked(map, x, z)) continue;
                if (Floor_BayAt(map, x, z) >= 0) continue;
                if (pass < 1 && Blocked(map, (float)x * TILE_SIZE, (float)z * TILE_SIZE, 1.0f)) continue;
                cand[n++] = z * W + x;
            }
        if (n > 0) {
            const int pick = cand[Mix(map->seed ^ (uint32_t)(floorNumber * 7919)) % (uint32_t)n];
            *outX = (float)(pick % W) * TILE_SIZE;
            *outZ = (float)(pick / W) * TILE_SIZE;
            return;
        }
    }
    *outX = 44.0f; *outZ = 44.0f;
}

void FloorGame_NewFloor(const FloorMap *map, int floorNumber, bool cleared, bool viaElevator)
{
    g_cleared = cleared;
    g_elevArrived = false;
    FixedStep_Init(&g_step, RUN_TICK_SECS, RUN_MAX_STEPS_PER_FRAME);
    Enemies_SetRage(1.0f);
    g_waveX = g_waveZ = 0.0f; g_waveR = -1.0f;
    g_doorN = 0;
    for (int c = 0; c < CORNERS; ++c) {                       // one portal per staircase that is built
        if (!Floor_StairActive(map, c)) continue;
        float px, py, pz, yaw;
        Stair_PortalPoint(map, c, &px, &py, &pz, &yaw);
        g_doorsX[g_doorN] = px; g_doorsZ[g_doorN] = pz; ++g_doorN;
    }
    if (g_doorN == 0) { g_doorsX[0] = 0.0f; g_doorsZ[0] = 0.0f; g_doorN = 1; }
    g_doorX = g_doorsX[0]; g_doorZ = g_doorsZ[0];
    if (cleared) return;
    float cx, cz;
    PlaceConsole(map, floorNumber, &cx, &cz);
    float far = 0.0f;                                         // how far the farthest bit of floor is from its nearest portal
    for (int z = 0; z < map->h; ++z)
        for (int x = 0; x < map->w; ++x) {
            if (Floor_GroundBlocked(map, x, z)) continue;
            float near = 1e9f;
            for (int i = 0; i < g_doorN; ++i) {
                const float d = hypotf((float)x * TILE_SIZE - g_doorsX[i], (float)z * TILE_SIZE - g_doorsZ[i]);
                if (d < near) near = d;
            }
            if (near > far) far = near;
        }
    FloorRun_Begin(&g_run, FloorConfig_Get(), cx, cz, g_doorX, g_doorZ, far + 6.0f);
    FloorRun_SetDoors(&g_run, g_doorN, g_doorsX, g_doorsZ, far + 6.0f);       // the front starts a little beyond the farthest floor, so the first seconds are safe anywhere
    float gx, gz;
    if (Floor_PowerPoint(map, &gx, &gz)) FloorRun_SetGenerator(&g_run, gx, gz);
    if (Floor_ElevatorSocket(map)) {
        const Socket *k = Floor_ElevatorSocket(map);
        Floor_ElevatorDoorPoint(map, &g_liftDoorX, &g_liftDoorZ);
        g_liftOutX = k->dir == DIR_EAST ? 1.0f : (k->dir == DIR_WEST ? -1.0f : 0.0f);
        g_liftOutZ = k->dir == DIR_SOUTH ? 1.0f : (k->dir == DIR_NORTH ? -1.0f : 0.0f);
        FloorRun_SetElevator(&g_run, map->elevatorX, map->elevatorZ);
        if (viaElevator) FloorRun_ArriveByElevator(&g_run);   // arrived by elevator: the door stays open while anyone is in the car
    }
    SimOut_Toast("FIND THE CONSOLE. HOLD USE THERE TO UNLOCK THE STAIRS AND THE ELEVATOR");
}

bool FloorGame_NearConsole(Vector3 p)
{
    if (g_cleared || g_run.phase != RUN_EXPLORING) return false;
    return p.y < 1.5f && hypotf(p.x - g_run.consoleX, p.z - g_run.consoleZ) <= g_run.cfg.reach;
}

bool FloorGame_ConsolePosition(float *x, float *z)
{
    if (g_cleared) return false;
    *x = g_run.consoleX; *z = g_run.consoleZ;
    return true;
}

// One monster, called by the console: on open ground 7 to 11 m from it, already hunting.
static void CallMonster(const FloorMap *map, int floorNumber, float centreX, float centreZ)
{
    for (int tries = 0; tries < 12; ++tries) {
        const uint32_t h = Mix(g_calls++ * 2654435761u + map->seed);
        const float ang = (float)(h % 628) * 0.01f, dist = 7.0f + (float)((h >> 10) % 40) * 0.1f;
        const float x = centreX + cosf(ang) * dist, z = centreZ + sinf(ang) * dist;
        if (x < 2.0f || z < 2.0f || x > (float)(map->w - 2) * TILE_SIZE || z > (float)(map->h - 2) * TILE_SIZE) continue;
        if (Blocked(map, x, z, 0.8f)) continue;
        Enemies_SpawnAt((Vector3){ x, 0.0f, z }, floorNumber, true);
        return;
    }
}

// What follows a step (or a frame with no step): do what the rules asked for, lock or open the door, let the floor fall, see who is on it.
static void Settle(const FloorGameIn *in, FloorGameOut *out)
{
    RunEvent ev;
    while (FloorRun_PopEvent(&g_run, &ev)) {
        switch (ev.kind) {
            case RUN_EV_CONSOLE_START: SimOut_Sound(SIMSND_CONSOLE_START, 0); break;
            case RUN_EV_MONSTER:       CallMonster(in->map, in->floorNumber, g_run.consoleX, g_run.consoleZ); break;
            case RUN_EV_UNLOCKED:      SimOut_Sound(SIMSND_UNLOCKED, 0); SimOut_Toast(g_run.elev != ELEV_NONE ? "TERMINAL DONE. THE PORTALS OPEN WHEN THE CLOCK ENDS. THE ELEVATOR NEEDS POWER" : "STAIRS UNLOCKED. THE PORTALS OPEN WHEN THE CLOCK ENDS"); break;
            case RUN_EV_COUNT:         SimOut_Sound(SIMSND_COUNT_TICK, (int)ev.value); break;
            case RUN_EV_DOOR_OPEN:     Enemies_SetRage(g_run.cfg.rageSpeed); SimOut_Toast("THE PORTALS ARE OPEN. GET OUT"); break;
            case RUN_EV_GEN_START:     SimOut_Sound(SIMSND_CONSOLE_START, 0); SimOut_Toast("THE GENERATOR IS STARTING. IT IS LOUD"); break;
            case RUN_EV_GEN_MONSTER:   CallMonster(in->map, in->floorNumber, g_run.genX, g_run.genZ); break;
            case RUN_EV_POWER_ON:      SimOut_Sound(SIMSND_UNLOCKED, 0); SimOut_Toast("THE POWER IS ON"); break;
            case RUN_EV_ELEV_READY:    SimOut_Sound(SIMSND_UNLOCKED, 0); SimOut_Toast("THE ELEVATOR IS READY"); break;
            case RUN_EV_ELEV_OPEN:     SimOut_Sound(SIMSND_DOOR, 0); break;
            case RUN_EV_ELEV_CLOSE:    SimOut_Sound(SIMSND_DOOR, 0); break;
            case RUN_EV_ELEV_MOVE:     SimOut_Sound(SIMSND_COLLAPSE, 0); SimOut_Toast("THE ELEVATOR MOVES"); break;
            case RUN_EV_ELEV_ARRIVE:   g_elevArrived = true; break;
            case RUN_EV_COLLAPSE_BEGIN: SimOut_Sound(SIMSND_COLLAPSE, 0); break;
            default: break;
        }
    }

    g_waveX = g_doorX; g_waveZ = g_doorZ; g_waveR = g_run.phase == RUN_COLLAPSING ? g_run.waveRadius : -1.0f;
    if (in->alive && FloorRun_Gone(&g_run, in->player.x, in->player.z)) out->killPlayer = true;
    out->elevatorArrived = g_elevArrived;
    g_elevArrived = false;
}

// The generator and the elevator for one step (round R5).
static void StepSites(const FloorGameIn *in, float dt)
{
    const bool nearGen = in->alive && FloorGame_NearGenerator(in->player);
    FloorRun_StepPower(&g_run, dt, nearGen, in->useHeldAny && nearGen);
    const bool inside = in->alive && Floor_ElevatorInside(in->map, in->player.x, in->player.z, in->player.y);
    if (in->usePressed && in->alive && g_run.elev != ELEV_NONE && (inside || Floor_ElevatorNearButton(in->map, in->player.x, in->player.z, in->player.y)))
        FloorRun_ElevatorPress(&g_run, inside);
    FloorRun_StepElevator(&g_run, dt, inside ? 1 : 0);
}

void FloorGame_CheatPowerOn(void) { if (!g_cleared) FloorRun_ForcePower(&g_run); }
bool FloorGame_PortalOpen(void) { return g_cleared || FloorRun_DoorOpen(&g_run); }
bool FloorGame_NearGenerator(Vector3 p)
{
    if (g_cleared || g_run.power != POWER_OFF) return false;
    return p.y < 1.5f && hypotf(p.x - g_run.genX, p.z - g_run.genZ) <= g_run.cfg.reach;
}
bool  FloorGame_GeneratorPosition(float *x, float *z) { if (g_cleared || g_run.power == POWER_NONE) return false; *x = g_run.genX; *z = g_run.genZ; return true; }
int   FloorGame_PowerPhase(void) { return g_cleared ? 0 : (int)g_run.power; }
float FloorGame_GeneratorProgress(void) { return g_cleared ? 0.0f : g_run.genProgress; }
float FloorGame_PowerLeft(void) { return g_cleared || g_run.power != POWER_RUNNING ? 0.0f : g_run.genRunLeft; }
int   FloorGame_ElevatorPhase(void) { return g_cleared ? 0 : (int)g_run.elev; }
float FloorGame_ElevatorOpen01(void) { return g_cleared ? 0.0f : FloorRun_ElevatorOpen01(&g_run); }
bool  FloorGame_ElevatorPassable(void) { return FloorGame_ElevatorOpen01() > 0.3f; }
int   FloorGame_CollapseCentres(float *cx, float *cz) { for (int i = 0; i < g_doorN; ++i) { cx[i] = g_doorsX[i]; cz[i] = g_doorsZ[i]; } return g_doorN; }

// One step of the clock, for a game that already runs its rules on fixed steps (src/sim): in->dt is not used, the step is
// always RUN_TICK_SECS, which is the game's own step.
void FloorGame_Tick(const FloorGameIn *in, FloorGameOut *out)
{
    out->killPlayer = false; out->elevatorArrived = false;
    if (g_cleared) return;
    const bool reach = in->alive && FloorGame_NearConsole(in->player);
    FloorRun_Step(&g_run, RUN_TICK_SECS, reach, in->useHeld && reach);
    StepSites(in, RUN_TICK_SECS);
    Settle(in, out);
}

// The same from frame time: the clock keeps its own accumulator and takes as many steps as the time is worth.
void FloorGame_Frame(const FloorGameIn *in, FloorGameOut *out)
{
    out->killPlayer = false; out->elevatorArrived = false;
    if (g_cleared) return;
    const bool reach = in->alive && FloorGame_NearConsole(in->player);
    const int steps = FixedStep_Advance(&g_step, in->dt);
    for (int i = 0; i < steps; ++i) { FloorRun_Step(&g_run, g_step.step, reach, in->useHeld && reach); StepSites(in, g_step.step); }
    Settle(in, out);
}

// The collapse wave as the last step left it: centre and radius (a negative radius is no wave). The caller hands it to the renderer.
void FloorGame_CollapseWave(float *cx, float *cz, float *radius) { *cx = g_waveX; *cz = g_waveZ; *radius = g_waveR; }

// ---- drawing the console ------------------------------------------------------------------------------------
static void DrawSites(Vector3 viewer, float time);
void FloorGame_Draw(Vector3 viewer, float time)
{
    if (g_cleared) return;
    DrawSites(viewer, time);
    const float cx = g_run.consoleX, cz = g_run.consoleZ;
    if (hypotf(viewer.x - cx, viewer.z - cz) > 45.0f) return;

    const bool done = g_run.phase != RUN_EXPLORING;
    const float pulse = 0.5f + 0.5f * sinf(time * (g_run.holding ? 9.0f : 3.0f));
    const Color amber = { 230, 150, 30, 255 }, green = { 60, 230, 110, 255 };
    const float k = done ? 1.0f : g_run.progress;
    const Color screen = { (unsigned char)(amber.r + (green.r - amber.r) * k), (unsigned char)(amber.g + (green.g - amber.g) * k),
                           (unsigned char)(amber.b + (green.b - amber.b) * k), 255 };

    DrawCube((Vector3){ cx, 0.55f, cz }, 1.0f, 1.1f, 0.7f, (Color){ 38, 40, 50, 255 });                 // the cabinet
    DrawCube((Vector3){ cx, 1.0f, cz }, 0.8f, 0.4f, 0.72f, Fade(screen, done ? 1.0f : 0.55f + 0.45f * pulse));   // the screen, a hair deeper than the cabinet
    DrawCube((Vector3){ cx, 0.25f + 0.2f * k, cz }, 0.12f, 0.1f + 0.4f * k, 0.72f, green);               // a bar that fills as it is worked
    // A pillar of light so it can be found in the dark.
    DrawCube((Vector3){ cx, 3.0f, cz }, 0.14f, 3.6f, 0.14f, Fade(done ? green : amber, done ? 0.9f : 0.45f + 0.4f * pulse));
}

// The generator and the elevator's lamp, in the 3D view (round R5).
static void DrawSites(Vector3 viewer, float time)
{
    const Color red = { 220, 40, 40, 255 }, amber = { 230, 150, 30, 255 }, green = { 60, 230, 110, 255 }, cyan = { 90, 200, 255, 255 };
    if (g_run.power != POWER_NONE && hypotf(viewer.x - g_run.genX, viewer.z - g_run.genZ) < 45.0f) {
        const float gx = g_run.genX, gz = g_run.genZ;
        const bool running = g_run.power == POWER_RUNNING, on = g_run.power == POWER_ON;
        const float pulse = 0.5f + 0.5f * sinf(time * (running ? 14.0f : (g_run.genHolding ? 9.0f : 2.5f)));
        const Color lamp = on ? green : (running ? amber : red);
        DrawCube((Vector3){ gx, 0.5f, gz }, 1.5f, 1.0f, 1.0f, (Color){ 46, 48, 56, 255 });                               // the engine
        DrawCube((Vector3){ gx, 1.1f, gz }, 1.1f, 0.2f, 0.8f, (Color){ 70, 72, 80, 255 });                               // its cowling
        DrawCube((Vector3){ gx - 0.3f, 1.35f, gz }, 0.1f, 0.5f, 0.1f, (Color){ 60, 60, 66, 255 });                       // an exhaust
        DrawCube((Vector3){ gx, 0.35f + 0.25f * g_run.genProgress, gz + 0.52f }, 0.9f * (on ? 1.0f : g_run.genProgress), 0.12f, 0.06f, green);   // a bar that fills as it is worked
        DrawCube((Vector3){ gx, 3.0f, gz }, 0.14f, 3.6f, 0.14f, Fade(lamp, on ? 0.9f : (0.35f + 0.5f * pulse)));        // a pillar of light so it can be found in the dark
    }
    if (g_run.elev != ELEV_NONE && hypotf(viewer.x - g_liftDoorX, viewer.z - g_liftDoorZ) < 45.0f) {
        Color lamp = red;
        switch (g_run.elev) {
            case ELEV_SHUT: lamp = amber; break;
            case ELEV_OPENING: case ELEV_OPEN: lamp = green; break;
            case ELEV_CLOSING: case ELEV_MOVING: lamp = (sinf(time * 8.0f) > 0.0f) ? cyan : (Color){ 20, 60, 80, 255 }; break;
            case ELEV_LOCKED: lamp = g_run.elevT > 0.0f ? green : red; break;
            default: break;
        }
        const float lx = g_liftDoorX + g_liftOutX * 1.1f, lz = g_liftDoorZ + g_liftOutZ * 1.1f;
        DrawCube((Vector3){ lx, 2.75f, lz }, g_liftOutX != 0.0f ? 0.12f : 0.9f, 0.25f, g_liftOutZ != 0.0f ? 0.12f : 0.9f, lamp);          // the lamp over the door
        const float sx = -g_liftOutZ, sz = g_liftOutX;                                                                                       // the button, on the wall beside the door
        DrawCube((Vector3){ lx + sx * 2.2f, 1.2f, lz + sz * 2.2f }, g_liftOutX != 0.0f ? 0.1f : 0.3f, 0.3f, g_liftOutZ != 0.0f ? 0.1f : 0.3f, lamp);
    }
}

int FloorGame_Phase(void)
{
    if (g_cleared) return 0;
    return g_run.phase == RUN_EXPLORING ? 1 : (g_run.phase == RUN_COUNTDOWN ? 2 : 3);
}
float FloorGame_ConsoleProgress(void) { return g_cleared ? 0.0f : g_run.progress; }
bool  FloorGame_ConsoleHeld(void) { return !g_cleared && g_run.holding; }
float FloorGame_CountdownLeft(void) { return g_cleared ? 0.0f : FloorRun_CountdownLeft(&g_run); }
float FloorGame_CollapseLeft01(void)
{
    if (g_cleared || g_run.phase != RUN_COLLAPSING || g_run.maxRadius <= 0.0f) return 1.0f;
    return g_run.waveRadius / g_run.maxRadius;
}
