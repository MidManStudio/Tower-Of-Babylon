// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floor_run.md, section "floor_game.h and floor_game.c"
// ============================================================================
// What the stair clock looks like (FloorGame_Draw). Apart from floor_game.c so that a program with no window, the server among them, links
// the clock's rules without a renderer.
#include "floor_game.h"

#include <math.h>

// ---- drawing the console ------------------------------------------------------------------------------------
static void DrawSites(const FloorGame *f, Vector3 viewer, float time);
void FloorGame_Draw(const FloorGame *f, Vector3 viewer, float time)
{
    if (!f->live) return;
    DrawSites(f, viewer, time);
    const float cx = f->run.consoleX, cz = f->run.consoleZ;
    if (hypotf(viewer.x - cx, viewer.z - cz) > 45.0f) return;

    const bool done = f->run.phase != RUN_EXPLORING;
    const float pulse = 0.5f + 0.5f * sinf(time * (f->run.holding ? 9.0f : 3.0f));
    const Color amber = { 230, 150, 30, 255 }, green = { 60, 230, 110, 255 };
    const float k = done ? 1.0f : f->run.progress;
    const Color screen = { (unsigned char)(amber.r + (green.r - amber.r) * k), (unsigned char)(amber.g + (green.g - amber.g) * k),
                           (unsigned char)(amber.b + (green.b - amber.b) * k), 255 };

    DrawCube((Vector3){ cx, 0.55f, cz }, 1.0f, 1.1f, 0.7f, (Color){ 38, 40, 50, 255 });                 // the cabinet
    DrawCube((Vector3){ cx, 1.0f, cz }, 0.8f, 0.4f, 0.72f, Fade(screen, done ? 1.0f : 0.55f + 0.45f * pulse));   // the screen, a hair deeper than the cabinet
    DrawCube((Vector3){ cx, 0.25f + 0.2f * k, cz }, 0.12f, 0.1f + 0.4f * k, 0.72f, green);               // a bar that fills as it is worked
    // A pillar of light so it can be found in the dark.
    DrawCube((Vector3){ cx, 3.0f, cz }, 0.14f, 3.6f, 0.14f, Fade(done ? green : amber, done ? 0.9f : 0.45f + 0.4f * pulse));
}

// The generator and the elevator's lamp, in the 3D view (round R5).
static void DrawSites(const FloorGame *f, Vector3 viewer, float time)
{
    const Color red = { 220, 40, 40, 255 }, amber = { 230, 150, 30, 255 }, green = { 60, 230, 110, 255 }, cyan = { 90, 200, 255, 255 };
    if (f->run.power != POWER_NONE && hypotf(viewer.x - f->run.genX, viewer.z - f->run.genZ) < 45.0f) {
        const float gx = f->run.genX, gz = f->run.genZ;
        const bool running = f->run.power == POWER_RUNNING, on = f->run.power == POWER_ON;
        const float pulse = 0.5f + 0.5f * sinf(time * (running ? 14.0f : (f->run.genHolding ? 9.0f : 2.5f)));
        const Color lamp = on ? green : (running ? amber : red);
        DrawCube((Vector3){ gx, 0.5f, gz }, 1.5f, 1.0f, 1.0f, (Color){ 46, 48, 56, 255 });                               // the engine
        DrawCube((Vector3){ gx, 1.1f, gz }, 1.1f, 0.2f, 0.8f, (Color){ 70, 72, 80, 255 });                               // its cowling
        DrawCube((Vector3){ gx - 0.3f, 1.35f, gz }, 0.1f, 0.5f, 0.1f, (Color){ 60, 60, 66, 255 });                       // an exhaust
        DrawCube((Vector3){ gx, 0.35f + 0.25f * f->run.genProgress, gz + 0.52f }, 0.9f * (on ? 1.0f : f->run.genProgress), 0.12f, 0.06f, green);   // a bar that fills as it is worked
        DrawCube((Vector3){ gx, 3.0f, gz }, 0.14f, 3.6f, 0.14f, Fade(lamp, on ? 0.9f : (0.35f + 0.5f * pulse)));        // a pillar of light so it can be found in the dark
    }
    if (f->run.elev != ELEV_NONE && hypotf(viewer.x - f->liftDoorX, viewer.z - f->liftDoorZ) < 45.0f) {
        Color lamp = red;
        switch (f->run.elev) {
            case ELEV_SHUT: lamp = amber; break;
            case ELEV_OPENING: case ELEV_OPEN: lamp = green; break;
            case ELEV_CLOSING: case ELEV_MOVING: lamp = (sinf(time * 8.0f) > 0.0f) ? cyan : (Color){ 20, 60, 80, 255 }; break;
            case ELEV_LOCKED: lamp = f->run.elevT > 0.0f ? green : red; break;
            default: break;
        }
        const float lx = f->liftDoorX + f->liftOutX * 1.1f, lz = f->liftDoorZ + f->liftOutZ * 1.1f;
        DrawCube((Vector3){ lx, 2.75f, lz }, f->liftOutX != 0.0f ? 0.12f : 0.9f, 0.25f, f->liftOutZ != 0.0f ? 0.12f : 0.9f, lamp);          // the lamp over the door
        const float sx = -f->liftOutZ, sz = f->liftOutX;                                                                                       // the button, on the wall beside the door
        DrawCube((Vector3){ lx + sx * 2.2f, 1.2f, lz + sz * 2.2f }, f->liftOutX != 0.0f ? 0.1f : 0.3f, 0.3f, f->liftOutZ != 0.0f ? 0.1f : 0.3f, lamp);
    }
}
