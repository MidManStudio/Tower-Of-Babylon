// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "vm_holds.h"
// ============================================================================
#ifndef VM_HOLDS_H
#define VM_HOLDS_H

#include "vm_model.h"
#include "weapons.h"

// How each thing is held. A new weapon needs one row here (and its mesh or parts): no animation.
// grip: the middle of what the hand holds, in metres, x right, y up, z forward. finger: the way the hand's fingers point from the
// wrist before they curl. across: from the index knuckle to the little finger's. fingers: thumb, index, middle, ring, little,
// each joint base to tip, 0 flat to 1 a closed fist.
// For a gun grip is measured from the middle of the gun's own grip (gun space). For the bare hands and the pipe it is a point in
// the view (the hands' own space: the camera at the origin), written for the right hand and mirrored for a left fist.
typedef struct { Vector3 grip, finger, across; VmFingers fingers; } VmHold;
typedef struct { VmHold right, left; } VmWeaponHold;

#define VM_F(a, b, c) { a, b, c }
#define VM_ALL(a)     { { VM_F(a, a, a), VM_F(a, a, a), VM_F(a, a, a), VM_F(a, a, a), VM_F(a, a, a) } }
// a hand round a gun's grip: the index on the trigger, the rest closed
#define VM_TRIGGER    { { VM_F(0.45f, 0.55f, 0.55f), VM_F(0.30f, 0.50f, 0.40f), VM_F(0.80f, 0.90f, 0.85f), VM_F(0.85f, 0.95f, 0.85f), VM_F(0.90f, 0.95f, 0.85f) } }

static const VmWeaponHold VM_HOLD[WEAPON_COUNT] = {
    [WEAPON_HANDS] = {
        .right = { {  0.200f, -0.225f, 0.475f }, {  0.00f, 0.50f, 1.00f }, {  0.75f, -0.66f,  0.00f }, VM_ALL(1.0f) },
        .left  = { {  0.200f, -0.225f, 0.475f }, {  0.00f, 0.50f, 1.00f }, {  0.75f, -0.66f,  0.00f }, VM_ALL(1.0f) },
    },
    [WEAPON_PIPE] = {
        // the right hand round the taped grip (its axis is the pipe's: across runs down it), the left a loose fist at the side
        .right = { {  0.208f, -0.235f, 0.476f }, { -0.20f, -0.10f, 1.00f }, { -0.09f, -0.89f, -0.45f }, VM_ALL(0.90f) },
        .left  = { {  0.205f, -0.270f, 0.450f }, {  0.00f,  0.15f, 1.00f }, {  0.75f, -0.66f,  0.00f }, VM_ALL(0.85f) },
    },
    [WEAPON_PISTOL] = {
        .right = { {  0.004f, -0.008f, 0.000f }, { -0.22f, 0.02f, 1.00f }, { 0.00f, -1.00f, -0.28f }, VM_TRIGGER },
        // the other hand cupped round the first from the left
        .left  = { { -0.012f, -0.036f, 0.008f }, {  0.50f, 0.12f, 0.86f }, { 0.10f, -1.00f, -0.20f }, VM_ALL(0.66f) },
    },
    [WEAPON_SHOTGUN] = {
        .right = { {  0.004f, -0.004f, 0.000f }, { -0.22f, 0.05f, 1.00f }, { 0.00f, -1.00f, -0.28f }, VM_TRIGGER },
        // under the pump, palm up, fingers round the far side
        .left  = { { -0.006f,  0.045f, 0.375f }, {  0.80f, 0.20f, 0.55f }, { 0.15f, -0.05f, -1.00f }, VM_ALL(0.62f) },
    },
    [WEAPON_RIFLE] = {
        .right = { {  0.004f, -0.004f, 0.000f }, { -0.22f, 0.05f, 1.00f }, { 0.00f, -1.00f, -0.28f }, VM_TRIGGER },
        // under the wooden handguard (its height and distance come from the model: VmGun_Point(VM_GUN_AK, VM_POINT_HAND))
        .left  = { { -0.006f, -0.012f, 0.000f }, {  0.80f, 0.20f, 0.55f }, { 0.15f, -0.05f, -1.00f }, VM_ALL(0.60f) },
    },
};

#endif
