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
#include "floor_config.h"

extern const MdixBaked g_bakedFloor;                 // config_baked.c, written by tools/mdix_bake.mjs

#define RUN_TICK_SECS (1.0f / 30.0f)                 // the clock's rules run 30 times a second, whatever the frame rate
#define RUN_MAX_STEPS_PER_FRAME 5

static void Say(SimEventQueue *q, const char *text) { if (q) SimEvents_PushToast(q, text); }
static void Chime(SimEventQueue *q, SimSound sound, int arg) { if (q) SimEvents_PushSound(q, sound, arg); }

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
    static int cand[MAP_MAX * MAP_MAX];              // scratch only (64 KB, not for the stack): nothing in it outlives the call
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

void FloorGame_NewFloor(FloorGame *f, const FloorMap *map, int floorNumber, bool cleared, bool viaElevator, SimEventQueue *events)
{
    f->live = !cleared;
    FixedStep_Init(&f->step, RUN_TICK_SECS, RUN_MAX_STEPS_PER_FRAME);
    f->waveX = f->waveZ = 0.0f; f->waveR = -1.0f;
    f->doorCount = 0;
    for (int c = 0; c < CORNERS; ++c) {                       // one portal per staircase that is built
        if (!Floor_StairActive(map, c)) continue;
        float px, py, pz, yaw;
        Stair_PortalPoint(map, c, &px, &py, &pz, &yaw);
        f->doorsX[f->doorCount] = px; f->doorsZ[f->doorCount] = pz; ++f->doorCount;
    }
    if (f->doorCount == 0) { f->doorsX[0] = 0.0f; f->doorsZ[0] = 0.0f; f->doorCount = 1; }
    if (cleared) return;
    float cx, cz;
    PlaceConsole(map, floorNumber, &cx, &cz);
    float far = 0.0f;                                         // how far the farthest bit of floor is from its nearest portal
    for (int z = 0; z < map->h; ++z)
        for (int x = 0; x < map->w; ++x) {
            if (Floor_GroundBlocked(map, x, z)) continue;
            float near = 1e9f;
            for (int i = 0; i < f->doorCount; ++i) {
                const float d = hypotf((float)x * TILE_SIZE - f->doorsX[i], (float)z * TILE_SIZE - f->doorsZ[i]);
                if (d < near) near = d;
            }
            if (near > far) far = near;
        }
    FloorRun_Begin(&f->run, FloorConfig_Get(), cx, cz, f->doorsX[0], f->doorsZ[0], far + 6.0f);
    FloorRun_SetDoors(&f->run, f->doorCount, f->doorsX, f->doorsZ, far + 6.0f);       // the front starts a little beyond the farthest floor, so the first seconds are safe anywhere
    float gx, gz;
    if (Floor_PowerPoint(map, &gx, &gz)) FloorRun_SetGenerator(&f->run, gx, gz);
    if (Floor_ElevatorSocket(map)) {
        const Socket *k = Floor_ElevatorSocket(map);
        Floor_ElevatorDoorPoint(map, &f->liftDoorX, &f->liftDoorZ);
        f->liftOutX = k->dir == DIR_EAST ? 1.0f : (k->dir == DIR_WEST ? -1.0f : 0.0f);
        f->liftOutZ = k->dir == DIR_SOUTH ? 1.0f : (k->dir == DIR_NORTH ? -1.0f : 0.0f);
        FloorRun_SetElevator(&f->run, map->elevatorX, map->elevatorZ);
        if (viaElevator) FloorRun_ArriveByElevator(&f->run);   // arrived by elevator: the door stays open while anyone is in the car
    }
    Say(events, "FIND THE CONSOLE. HOLD USE THERE TO UNLOCK THE STAIRS AND THE ELEVATOR");
}

float FloorGame_Rage(const FloorGame *f) { return f->live && FloorRun_DoorOpen(&f->run) ? f->run.cfg.rageSpeed : 1.0f; }

bool FloorGame_NearConsole(const FloorGame *f, Vector3 p)
{
    if (!f->live || f->run.phase != RUN_EXPLORING) return false;
    return p.y < 1.5f && hypotf(p.x - f->run.consoleX, p.z - f->run.consoleZ) <= f->run.cfg.reach;
}

bool FloorGame_ConsolePosition(const FloorGame *f, float *x, float *z)
{
    if (!f->live) return false;
    *x = f->run.consoleX; *z = f->run.consoleZ;
    return true;
}

// One monster, called by the console or the generator: on open ground 7 to 11 m from it. The host spawns it, already hunting.
static void CallMonster(FloorGame *f, const FloorMap *map, float centreX, float centreZ, FloorGameOut *out)
{
    for (int tries = 0; tries < 12; ++tries) {
        const uint32_t h = Mix(++f->calls * 2654435761u + map->seed);
        const float ang = (float)(h % 628) * 0.01f, dist = 7.0f + (float)((h >> 10) % 40) * 0.1f;
        const float x = centreX + cosf(ang) * dist, z = centreZ + sinf(ang) * dist;
        if (x < 2.0f || z < 2.0f || x > (float)(map->w - 2) * TILE_SIZE || z > (float)(map->h - 2) * TILE_SIZE) continue;
        if (Blocked(map, x, z, 0.8f)) continue;
        if (out->monsterCount < RUN_EVENT_CAP) out->monsters[out->monsterCount++] = (Vector3){ x, 0.0f, z };
        return;
    }
}

// What follows a step (or a frame with no step): do what the rules asked for, let the floor fall, see who is on it.
static void Settle(FloorGame *f, const FloorMap *map, SimEventQueue *q, FloorGameOut *out)
{
    RunEvent ev;
    while (FloorRun_PopEvent(&f->run, &ev)) {
        switch (ev.kind) {
            case RUN_EV_CONSOLE_START: Chime(q, SIMSND_CONSOLE_START, 0); break;
            case RUN_EV_MONSTER:       CallMonster(f, map, f->run.consoleX, f->run.consoleZ, out); break;
            case RUN_EV_UNLOCKED:      Chime(q, SIMSND_UNLOCKED, 0); Say(q, f->run.elev != ELEV_NONE ? "TERMINAL DONE. THE PORTALS OPEN WHEN THE CLOCK ENDS. THE ELEVATOR NEEDS POWER" : "STAIRS UNLOCKED. THE PORTALS OPEN WHEN THE CLOCK ENDS"); break;
            case RUN_EV_COUNT:         Chime(q, SIMSND_COUNT_TICK, (int)ev.value); break;
            case RUN_EV_DOOR_OPEN:     Say(q, "THE PORTALS ARE OPEN. GET OUT"); break;       // the monsters speed up: FloorGame_Rage
            case RUN_EV_GEN_START:     Chime(q, SIMSND_CONSOLE_START, 0); Say(q, "THE GENERATOR IS STARTING. IT IS LOUD"); break;
            case RUN_EV_GEN_MONSTER:   CallMonster(f, map, f->run.genX, f->run.genZ, out); break;
            case RUN_EV_POWER_ON:      Chime(q, SIMSND_UNLOCKED, 0); Say(q, "THE POWER IS ON"); break;
            case RUN_EV_ELEV_READY:    Chime(q, SIMSND_UNLOCKED, 0); Say(q, "THE ELEVATOR IS READY"); break;
            case RUN_EV_ELEV_OPEN:     Chime(q, SIMSND_DOOR, 0); break;
            case RUN_EV_ELEV_CLOSE:    Chime(q, SIMSND_DOOR, 0); break;
            case RUN_EV_ELEV_MOVE:     Chime(q, SIMSND_COLLAPSE, 0); Say(q, "THE ELEVATOR MOVES"); break;
            case RUN_EV_ELEV_ARRIVE:   out->elevatorArrived = true; break;
            case RUN_EV_COLLAPSE_BEGIN: Chime(q, SIMSND_COLLAPSE, 0); break;
            default: break;
        }
    }

    f->waveX = f->doorsX[0]; f->waveZ = f->doorsZ[0]; f->waveR = f->run.phase == RUN_COLLAPSING ? f->run.waveRadius : -1.0f;
}

// The console, the generator and the elevator for one step, with whoever is there.
static void StepOnce(FloorGame *f, const FloorMap *map, const FloorPlayer *pl, int n, float dt)
{
    bool reach = false, held = false, nearGen = false, genHeld = false;
    for (int i = 0; i < n; ++i) {
        if (!pl[i].alive) continue;
        if (FloorGame_NearConsole(f, pl[i].pos)) { reach = true; held = held || pl[i].useHeld; }
    }
    FloorRun_Step(&f->run, dt, reach, held);
    for (int i = 0; i < n; ++i) {
        if (!pl[i].alive) continue;
        if (FloorGame_NearGenerator(f, pl[i].pos)) { nearGen = true; genHeld = genHeld || pl[i].useHeldAny; }
    }
    FloorRun_StepPower(&f->run, dt, nearGen, genHeld);
    int inside = 0;
    bool pressed = false;
    for (int i = 0; i < n; ++i) {
        if (!pl[i].alive) continue;
        const bool in = Floor_ElevatorInside(map, pl[i].pos.x, pl[i].pos.z, pl[i].pos.y);
        inside += in ? 1 : 0;
        if (!pressed && pl[i].usePressed && f->run.elev != ELEV_NONE && (in || Floor_ElevatorNearButton(map, pl[i].pos.x, pl[i].pos.z, pl[i].pos.y)))
            pressed = FloorRun_ElevatorPress(&f->run, in);
    }
    FloorRun_StepElevator(&f->run, dt, inside);
}

static uint32_t Fallen(const FloorGame *f, const FloorPlayer *pl, int n)
{
    uint32_t bits = 0;
    for (int i = 0; i < n && i < 32; ++i) if (pl[i].alive && FloorRun_Gone(&f->run, pl[i].pos.x, pl[i].pos.z)) bits |= 1u << i;
    return bits;
}

void FloorGame_CheatPowerOn(FloorGame *f) { if (f->live) FloorRun_ForcePower(&f->run); }
bool FloorGame_PortalOpen(const FloorGame *f) { return !f->live || FloorRun_DoorOpen(&f->run); }
bool FloorGame_NearGenerator(const FloorGame *f, Vector3 p)
{
    if (!f->live || f->run.power != POWER_OFF) return false;
    return p.y < 1.5f && hypotf(p.x - f->run.genX, p.z - f->run.genZ) <= f->run.cfg.reach;
}
bool  FloorGame_GeneratorPosition(const FloorGame *f, float *x, float *z) { if (!f->live || f->run.power == POWER_NONE) return false; *x = f->run.genX; *z = f->run.genZ; return true; }
int   FloorGame_PowerPhase(const FloorGame *f) { return f->live ? (int)f->run.power : 0; }
float FloorGame_GeneratorProgress(const FloorGame *f) { return f->live ? f->run.genProgress : 0.0f; }
float FloorGame_PowerLeft(const FloorGame *f) { return f->live && f->run.power == POWER_RUNNING ? f->run.genRunLeft : 0.0f; }
int   FloorGame_ElevatorPhase(const FloorGame *f) { return f->live ? (int)f->run.elev : 0; }
float FloorGame_ElevatorOpen01(const FloorGame *f) { return f->live ? FloorRun_ElevatorOpen01(&f->run) : 0.0f; }
bool  FloorGame_ElevatorPassable(const FloorGame *f) { return FloorGame_ElevatorOpen01(f) > 0.3f; }
int   FloorGame_CollapseCentres(const FloorGame *f, float *cx, float *cz) { for (int i = 0; i < f->doorCount; ++i) { cx[i] = f->doorsX[i]; cz[i] = f->doorsZ[i]; } return f->doorCount; }

static void ClearOut(FloorGameOut *out) { out->killPlayer = false; out->elevatorArrived = false; out->monsterCount = 0; }

// One step of the clock, for a game that already runs its rules on fixed steps: the step is always RUN_TICK_SECS, the game's own.
void FloorGame_TickPlayers(FloorGame *f, const FloorMap *map, const FloorPlayer *players, int n, SimEventQueue *events, FloorGameOut *out, uint32_t *fallen)
{
    ClearOut(out);
    if (fallen) *fallen = 0;
    if (!f->live) return;
    StepOnce(f, map, players, n, RUN_TICK_SECS);
    Settle(f, map, events, out);
    const uint32_t gone = Fallen(f, players, n);
    out->killPlayer = gone != 0;
    if (fallen) *fallen = gone;
}

static FloorPlayer OnePlayer(const FloorGameIn *in) { return (FloorPlayer){ in->player, in->alive, in->useHeld, in->usePressed, in->useHeldAny }; }

// The same for one player (single play).
void FloorGame_Tick(FloorGame *f, const FloorGameIn *in, FloorGameOut *out)
{
    const FloorPlayer one = OnePlayer(in);
    FloorGame_TickPlayers(f, in->map, &one, 1, in->events, out, NULL);
}

// The same from frame time: the clock keeps its own accumulator and takes as many steps as the time is worth.
void FloorGame_Frame(FloorGame *f, const FloorGameIn *in, FloorGameOut *out)
{
    ClearOut(out);
    if (!f->live) return;
    const FloorPlayer one = OnePlayer(in);
    const int steps = FixedStep_Advance(&f->step, in->dt);
    for (int i = 0; i < steps; ++i) StepOnce(f, in->map, &one, 1, f->step.step);
    Settle(f, in->map, in->events, out);
    out->killPlayer = Fallen(f, &one, 1) != 0;
}

void FloorGame_Sites(const FloorGame *f, const FloorMap *map, Vector3 p, bool *nearGen, int *elev)
{
    *nearGen = FloorGame_NearGenerator(f, p);
    *elev = 0;
    const int ph = FloorGame_ElevatorPhase(f);
    if (ph == 0) return;
    const bool inside = Floor_ElevatorInside(map, p.x, p.z, p.y);
    if (!inside && !Floor_ElevatorNearButton(map, p.x, p.z, p.y)) return;
    if (ph == ELEV_SHUT && !inside) *elev = 1;
    else if (ph == ELEV_OPEN && inside) *elev = 2;
    else if (ph == ELEV_LOCKED) *elev = 3;
}

void FloorGame_Tell(const FloorGame *f, FloorTold *out)
{
    *out = (FloorTold){ 0 };
    out->live = f->live;
    if (!f->live) return;
    out->held = f->run.holding;
    out->phase = (uint8_t)f->run.phase; out->power = (uint8_t)f->run.power; out->elev = (uint8_t)f->run.elev;
    out->progress = f->run.progress; out->genProgress = f->run.genProgress;
    out->countdown = FloorRun_CountdownLeft(&f->run);
    out->wave = f->run.phase == RUN_COLLAPSING ? f->run.waveRadius : 0.0f;
    out->genLeft = f->run.power == POWER_RUNNING ? f->run.genRunLeft : 0.0f;
    out->liftOpen = FloorRun_ElevatorOpen01(&f->run);
}

void FloorGame_Told(FloorGame *f, const FloorTold *t)
{
    f->live = t->live;
    if (!t->live) return;
    FloorRun *r = &f->run;
    r->holding = t->held;
    r->phase = (RunPhase)t->phase; r->power = (PowerPhase)t->power; r->elev = (ElevPhase)t->elev;
    r->progress = t->progress; r->genProgress = t->genProgress;
    r->countdown.time = t->countdown;
    r->waveRadius = t->wave;
    r->genRunLeft = t->genLeft;
    const float d = r->cfg.elevDoorSecs > 0.01f ? r->cfg.elevDoorSecs : 0.01f;      // the door's timer, from how open it is
    r->elevT = r->elev == ELEV_OPENING ? (1.0f - t->liftOpen) * d : (r->elev == ELEV_CLOSING ? t->liftOpen * d : (r->elev == ELEV_LOCKED && t->liftOpen > 0.5f ? 1.0f : 0.0f));
    f->waveX = f->doorsX[0]; f->waveZ = f->doorsZ[0]; f->waveR = r->phase == RUN_COLLAPSING ? r->waveRadius : -1.0f;
}

// The collapse wave as the last step left it: centre and radius (a negative radius is no wave). The caller hands it to the renderer.
void FloorGame_CollapseWave(const FloorGame *f, float *cx, float *cz, float *radius) { *cx = f->waveX; *cz = f->waveZ; *radius = f->live ? f->waveR : -1.0f; }

int FloorGame_Phase(const FloorGame *f)
{
    if (!f->live) return 0;
    return f->run.phase == RUN_EXPLORING ? 1 : (f->run.phase == RUN_COUNTDOWN ? 2 : 3);
}
float FloorGame_ConsoleProgress(const FloorGame *f) { return f->live ? f->run.progress : 0.0f; }
bool  FloorGame_ConsoleHeld(const FloorGame *f) { return f->live && f->run.holding; }
float FloorGame_CountdownLeft(const FloorGame *f) { return f->live ? FloorRun_CountdownLeft(&f->run) : 0.0f; }
float FloorGame_CollapseLeft01(const FloorGame *f)
{
    if (!f->live || f->run.phase != RUN_COLLAPSING || f->run.maxRadius <= 0.0f) return 1.0f;
    return f->run.waveRadius / f->run.maxRadius;
}
