// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "vm_motion.h and vm_motion.c"
// ============================================================================
#ifndef VM_MOTION_H
#define VM_MOTION_H

#include <stdbool.h>

#include "raylib.h"

// What makes the first person weapon feel held: layers of motion on top of the pose, each a damped spring or a phase.
// Recoil (a jump on the shot's own frame, then a spring home), the lag behind a turning view, the bob of walking, breathing
// when still, the dip of a landing, the elbows following the hands late, and which strike of the melee combo this is.
// No drawing and no globals: one VmMotion per pair of hands, stepped once a frame.

// A damped spring: x is how far from rest, v its speed. Solved exactly, so it behaves the same at any frame rate.
typedef struct { float x, v; } VmSpring;
// hz: how fast it swings. damping: 1 comes to rest without passing it, lower passes it once or more.
void VmSpring_Step(VmSpring *s, float target, float hz, float damping, float dt);

typedef enum { VM_KIND_BARE = 0, VM_KIND_MELEE, VM_KIND_PISTOL, VM_KIND_SHOTGUN, VM_KIND_RIFLE } VmKind;

typedef struct {
    float  dt;              // seconds since the last step
    VmKind kind;
    float  flash;           // the muzzle flash, 0..1: its rise is a shot
    float  attackT;         // seconds into a swing or punch, negative when none
    float  walk01;          // 0 still .. 1 running
    float  lookYaw, lookPitch;    // how far the view turned since the last step, radians (right and up positive)
    float  fallSpeed;       // metres a second downward
    float  ads;             // 0 at the hip .. 1 down the sights
    bool   reloading;
    float  reloadFraction;  // 0..1 through the reload, while reloading
} VmMotionIn;

#define VM_COMBO_STRIKES 3
#define VM_COMBO_WINDOW  0.75f     // a swing started within this long of the last one ending carries the combo on

typedef struct {
    VmSpring back, rise, turn, roll, lift;      // recoil: metres back, radians muzzle up, to the side, twisting; metres up
    VmSpring late, lateUp;                      // the recoil as the elbows and shoulders feel it: behind the hands
    VmSpring swayYaw, swayPitch;                // radians the weapon trails a turn of the view
    VmSpring bob;                               // 0..1, how much of the walking bob is on
    VmSpring land;                              // metres
    float slide;                                // metres the pistol's slide is back
    float step;                                 // the walking cycle, radians
    float time;                                 // for breathing
    float lastFlash, lastAttackT, sinceSwing, sinceShot, fallPeak;
    int   shots;                                // fired so far: seeds each shot's sideways kick and flash
    int   run;                                  // shots in the current burst
    int   combo;                                // which strike this swing is: 0, 1, 2
    float reloadAt;                             // where the last reload had got to
} VmMotion;

typedef struct {
    Vector3 shift;          // metres, the view's axes: right, up, forward
    float   pitch, yaw, roll;     // radians: muzzle up, to the right, top to the right
    Vector3 elbow;          // metres the shoulders are off, following the hands late
    float   slide;          // metres the pistol's slide is back
} VmOffset;

void     VmMotion_Reset(VmMotion *m);
void     VmMotion_Step(VmMotion *m, const VmMotionIn *in);
VmOffset VmMotion_Offset(const VmMotion *m, float ads);
// The view's own jolt from firing, radians. For the picture only: the aim does not move with it.
void     VmMotion_CameraKick(const VmMotion *m, float *pitch, float *yaw);
// A repeatable number in -1..1 for a shot, so no two kicks in a row are the same and a test can know them.
float    VmMotion_ShotNoise(int shot, int which);

#endif
