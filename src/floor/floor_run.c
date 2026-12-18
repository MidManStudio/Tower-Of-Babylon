// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floor_run.md, section "floor_run.h and floor_run.c"
// ============================================================================
#include "floor_run.h"

#include <math.h>
#include <string.h>

void FloorRun_DefaultConfig(FloorRunConfig *c)
{
    c->holdSecs = 10.0f; c->drainPerSec = 0.15f; c->reach = 2.4f;
    c->monstersOnStart = 3; c->monsterGapSecs = 1.5f;
    c->countdownSecs = 30.0f; c->collapseSecs = 40.0f; c->collapseEase = TWEEN_LINEAR; c->rageSpeed = 1.35f;
    c->genHoldSecs = 6.0f; c->genRunSecs = 40.0f; c->genMonsters = 14; c->elevDoorSecs = 1.5f; c->elevTravelSecs = 6.0f;
}

static void Post(FloorRun *r, RunEventKind kind, float value)
{
    if (r->evCount == RUN_EVENT_CAP) { r->evHead = (r->evHead + 1) % RUN_EVENT_CAP; --r->evCount; }     // full: the oldest goes
    r->ev[(r->evHead + r->evCount) % RUN_EVENT_CAP] = (RunEvent){ kind, value };
    ++r->evCount;
}

bool FloorRun_PopEvent(FloorRun *r, RunEvent *out)
{
    if (r->evCount == 0) return false;
    *out = r->ev[r->evHead];
    r->evHead = (r->evHead + 1) % RUN_EVENT_CAP;
    --r->evCount;
    return true;
}

void FloorRun_Begin(FloorRun *r, const FloorRunConfig *cfg, float consoleX, float consoleZ, float doorX, float doorZ, float maxRadius)
{
    memset(r, 0, sizeof *r);
    if (cfg) r->cfg = *cfg; else FloorRun_DefaultConfig(&r->cfg);
    r->phase = RUN_EXPLORING;
    r->consoleX = consoleX; r->consoleZ = consoleZ; r->doorX = doorX; r->doorZ = doorZ;
    r->maxRadius = maxRadius;
    r->waveRadius = maxRadius;
    r->doorCount = 1; r->doorsX[0] = doorX; r->doorsZ[0] = doorZ;
    r->power = POWER_NONE; r->elev = ELEV_NONE;
    Countdown_Init(&r->countdown, r->cfg.countdownSecs);
}

void FloorRun_SetDoors(FloorRun *r, int count, const float *xs, const float *zs, float maxRadius)
{
    if (count < 1) return;
    if (count > 4) count = 4;
    r->doorCount = count;
    for (int i = 0; i < count; ++i) { r->doorsX[i] = xs[i]; r->doorsZ[i] = zs[i]; }
    r->doorX = xs[0]; r->doorZ = zs[0];
    r->maxRadius = maxRadius;
    r->waveRadius = maxRadius;
}

void FloorRun_SetGenerator(FloorRun *r, float x, float z) { r->genX = x; r->genZ = z; r->power = POWER_OFF; }
void FloorRun_SetElevator(FloorRun *r, float x, float z) { r->elevX = x; r->elevZ = z; r->elev = ELEV_LOCKED; r->elevT = 0.0f; }
bool FloorRun_PowerOn(const FloorRun *r) { return r->power == POWER_NONE || r->power == POWER_ON; }

// The elevator is unlocked by the terminal (the console's hold finishing) and needs power as well, when the floor has a generator.
static void ElevatorCheck(FloorRun *r)
{
    if (r->elev == ELEV_LOCKED && r->terminalDone && FloorRun_PowerOn(r)) { r->elev = ELEV_SHUT; Post(r, RUN_EV_ELEV_READY, 0.0f); }
}

void FloorRun_ForcePower(FloorRun *r)
{
    if (r->power != POWER_OFF && r->power != POWER_RUNNING) return;
    r->power = POWER_ON; r->genRunLeft = 0.0f; r->genMonstersLeft = 0; r->genHolding = false;
    Post(r, RUN_EV_POWER_ON, 0.0f);
    ElevatorCheck(r);
}

void FloorRun_StepPower(FloorRun *r, float dt, bool reachable, bool useHeld)
{
    if (r->power == POWER_OFF) {
        if (reachable && useHeld) {
            if (!r->genHolding) { r->genHolding = true; if (r->genProgress <= 0.0f) Post(r, RUN_EV_GEN_START, 0.0f); }
            r->genProgress += dt / r->cfg.genHoldSecs;
            if (r->genProgress >= 1.0f) {
                r->genProgress = 1.0f; r->genHolding = false;
                r->power = POWER_RUNNING; r->genRunLeft = r->cfg.genRunSecs;
                r->genMonstersLeft = r->cfg.genMonsters; r->genTimer = 0.5f;
            }
        } else {
            if (r->genHolding) { r->genHolding = false; Post(r, RUN_EV_GEN_ABORT, r->genProgress); }
            r->genProgress -= r->cfg.drainPerSec * dt;
            if (r->genProgress < 0.0f) r->genProgress = 0.0f;
        }
    } else if (r->power == POWER_RUNNING) {
        r->genRunLeft -= dt;
        if (r->genMonstersLeft > 0) {                 // it is loud: a monster now and then, spread over the run
            r->genTimer -= dt;
            if (r->genTimer <= 0.0f) {
                --r->genMonstersLeft;
                Post(r, RUN_EV_GEN_MONSTER, (float)r->genMonstersLeft);
                r->genTimer = r->cfg.genMonsters > 0 ? r->cfg.genRunSecs / (float)r->cfg.genMonsters : 1.0f;
            }
        }
        if (r->genRunLeft <= 0.0f) { r->genRunLeft = 0.0f; r->power = POWER_ON; Post(r, RUN_EV_POWER_ON, 0.0f); ElevatorCheck(r); }
    }
}

bool FloorRun_ElevatorPress(FloorRun *r, bool insideCar)
{
    if (r->elev == ELEV_SHUT && !insideCar) { r->elev = ELEV_OPENING; r->elevT = r->cfg.elevDoorSecs; Post(r, RUN_EV_ELEV_OPEN, 0.0f); return true; }
    if (r->elev == ELEV_OPEN && insideCar)  { r->elev = ELEV_CLOSING; r->elevT = r->cfg.elevDoorSecs; Post(r, RUN_EV_ELEV_CLOSE, 0.0f); return true; }
    return false;
}

void FloorRun_StepElevator(FloorRun *r, float dt, int inside)
{
    switch (r->elev) {
        case ELEV_OPENING: r->elevT -= dt; if (r->elevT <= 0.0f) { r->elev = ELEV_OPEN; r->elevT = 0.0f; } break;
        case ELEV_CLOSING:
            if (inside <= 0) { r->elev = ELEV_OPENING; r->elevT = r->cfg.elevDoorSecs - r->elevT; if (r->elevT < 0.0f) r->elevT = 0.0f; Post(r, RUN_EV_ELEV_OPEN, 0.0f); break; }   // nobody in the car: it will not go
            r->elevT -= dt;
            if (r->elevT <= 0.0f) { r->elev = ELEV_MOVING; r->elevT = r->cfg.elevTravelSecs; Post(r, RUN_EV_ELEV_MOVE, r->cfg.elevTravelSecs); }
            break;
        case ELEV_MOVING:
            r->elevT -= dt;
            if (r->elevT <= 0.0f) { r->elev = ELEV_ARRIVED; r->elevT = 0.0f; Post(r, RUN_EV_ELEV_ARRIVE, 0.0f); }
            break;
        case ELEV_LOCKED:
            // Arrived by elevator: the door stays open while anyone is in the car and a while after the last one has left. A player in a car with its
            // door shut (a teleport, a cheat, anything) gets it opened: nobody is ever shut in.
            if (inside > 0) r->elevT = FLOOR_RUN_ARRIVE_OPEN_SECS;
            else if (r->elevT > 0.0f) { r->elevT -= dt; if (r->elevT < 0.0f) r->elevT = 0.0f; }
            break;
        default: break;
    }
}

void FloorRun_ArriveByElevator(FloorRun *r) { if (r->elev == ELEV_LOCKED) r->elevT = FLOOR_RUN_ARRIVE_OPEN_SECS; }

float FloorRun_ElevatorOpen01(const FloorRun *r)
{
    const float d = r->cfg.elevDoorSecs > 0.01f ? r->cfg.elevDoorSecs : 0.01f;
    switch (r->elev) {
        case ELEV_OPEN: return 1.0f;
        case ELEV_OPENING: return 1.0f - r->elevT / d;
        case ELEV_CLOSING: return r->elevT / d;
        case ELEV_LOCKED:  return r->elevT > 0.0f ? 1.0f : 0.0f;
        default: return 0.0f;
    }
}

void FloorRun_Step(FloorRun *r, float dt, bool reachable, bool useHeld)
{
    if (r->phase == RUN_EXPLORING) {
        if (reachable && useHeld) {
            if (!r->holding) {
                r->holding = true;
                if (r->progress <= 0.0f) Post(r, RUN_EV_CONSOLE_START, 0.0f);
            }
            if (!r->called) { r->called = true; r->monstersLeft = r->cfg.monstersOnStart; r->monsterTimer = 0.5f; }
            r->progress += dt / r->cfg.holdSecs;
            if (r->progress >= 1.0f) {
                r->progress = 1.0f;
                r->holding = false;
                r->phase = RUN_COUNTDOWN;
                Countdown_Start(&r->countdown);
                r->lastWhole = (int)ceilf(r->cfg.countdownSecs) + 1;
                Post(r, RUN_EV_UNLOCKED, r->cfg.countdownSecs);
                r->terminalDone = true;
                ElevatorCheck(r);
            }
        } else {
            if (r->holding) { r->holding = false; Post(r, RUN_EV_CONSOLE_ABORT, r->progress); }
            r->progress -= r->cfg.drainPerSec * dt;
            if (r->progress < 0.0f) r->progress = 0.0f;
        }
        if (r->monstersLeft > 0) {                      // the console's calls carry on even if the player has walked away
            r->monsterTimer -= dt;
            if (r->monsterTimer <= 0.0f) { --r->monstersLeft; Post(r, RUN_EV_MONSTER, (float)r->monstersLeft); r->monsterTimer = r->cfg.monsterGapSecs; }
        }
    } else if (r->phase == RUN_COUNTDOWN) {
        const bool done = Countdown_Tick(&r->countdown, dt);
        const int whole = (int)ceilf(r->countdown.time);
        if (!done && whole <= 10 && whole < r->lastWhole) Post(r, RUN_EV_COUNT, (float)whole);
        r->lastWhole = whole;
        if (done) {
            r->phase = RUN_COLLAPSING;
            Post(r, RUN_EV_DOOR_OPEN, 0.0f);
            Post(r, RUN_EV_COLLAPSE_BEGIN, r->cfg.collapseSecs);
            Tween_Start(&r->wave, r->maxRadius, 0.0f, r->cfg.collapseSecs, r->cfg.collapseEase);
            r->waveRadius = r->maxRadius;
        }
    } else {
        Tween_Tick(&r->wave, dt);
        r->waveRadius = Tween_Value(&r->wave);
    }
}

bool FloorRun_DoorOpen(const FloorRun *r) { return r->phase == RUN_COLLAPSING; }

bool FloorRun_Gone(const FloorRun *r, float x, float z)
{
    if (r->phase != RUN_COLLAPSING) return false;
    for (int i = 0; i < r->doorCount; ++i) if (hypotf(x - r->doorsX[i], z - r->doorsZ[i]) <= r->waveRadius) return false;     // a floor is held up by the nearest portal
    return true;
}

float FloorRun_CountdownLeft(const FloorRun *r)
{
    if (r->phase == RUN_EXPLORING) return r->cfg.countdownSecs;
    return r->phase == RUN_COUNTDOWN ? r->countdown.time : 0.0f;
}
