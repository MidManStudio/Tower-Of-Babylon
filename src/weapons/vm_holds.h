// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "vm_holds.h"
// ============================================================================
#ifndef VM_HOLDS_H
#define VM_HOLDS_H

#include "vm_model.h"
#include "weapons.h"

// How each gun is carried and held. A new gun needs one row here (and its mesh in tools/vm_bake.py): no animation.
// Positions are metres, x right, y up, z forward. hip: where the middle of the gun's grip is at the hip, from the eye.
// A hold: grip is in gun space (from the middle of the gun's own grip), finger the way the fingers point from the wrist before
// they curl, across from the index knuckle to the little finger's, and the fingers themselves are taken from one of the
// pack's clips (the right hand's from the knife clip, a closed handle grip), opened by 0 (as the clip) to 1 (flat).
typedef struct { Vector3 grip, finger, across; VmClip clip; float open; } VmHold;
typedef struct {
    Vector3 hip; float yaw, roll;     // radians: muzzle to the right, top to the right
    float   adsGrip;                  // aimed: how far ahead of the eye the grip is (the sights are then put on the centre)
    float   fov;                      // the hands' own vertical field of view, degrees
    Vector3 shoulderL;                // the other arm's shoulder (a long gun's handguard is far: it comes from further forward)
    VmHold  right, left;
} VmWeaponHold;

static const VmWeaponHold VM_HOLD[WEAPON_COUNT] = {
    [WEAPON_PISTOL] = {
        .hip = { 0.135f, -0.150f, 0.420f }, .yaw = -0.05f, .roll = 0.03f, .adsGrip = 0.400f, .fov = 62.0f, .shoulderL = { -0.200f, -0.360f, 0.020f },
        .right = { {  0.004f, -0.008f, 0.000f }, { -0.22f, 0.02f, 1.00f }, { 0.00f, -1.00f, -0.28f }, VM_POSE_KNIFE_IDLE, 0.00f },
        // the other hand cupped round the first from the left
        .left  = { { -0.012f, -0.036f, 0.008f }, {  0.50f, 0.12f, 0.86f }, { 0.10f, -1.00f, -0.20f }, VM_POSE_GUARD_IDLE, 0.20f },
    },
    [WEAPON_SHOTGUN] = {
        .hip = { 0.155f, -0.180f, 0.345f }, .yaw = -0.09f, .roll = 0.05f, .adsGrip = 0.300f, .fov = 62.0f, .shoulderL = { -0.150f, -0.390f, 0.150f },
        .right = { {  0.004f, -0.004f, 0.000f }, { -0.22f, 0.05f, 1.00f }, { 0.00f, -1.00f, -0.28f }, VM_POSE_KNIFE_IDLE, 0.00f },
        // under the pump, palm up, fingers round the far side
        .left  = { { -0.006f,  0.045f, 0.375f }, {  0.48f, 0.34f, 0.81f }, { 0.60f, -0.05f, -0.80f }, VM_POSE_GUARD_IDLE, 0.35f },
    },
    [WEAPON_RIFLE] = {
        .hip = { 0.150f, -0.168f, 0.385f }, .yaw = -0.09f, .roll = 0.05f, .adsGrip = 0.310f, .fov = 62.0f, .shoulderL = { -0.150f, -0.390f, 0.150f },
        .right = { {  0.004f, -0.004f, 0.000f }, { -0.22f, 0.05f, 1.00f }, { 0.00f, -1.00f, -0.28f }, VM_POSE_KNIFE_IDLE, 0.00f },
        // under the wooden handguard (its height and distance come from the model: VmGun_Point(VM_GUN_AK, VM_POINT_HAND))
        .left  = { { -0.006f, -0.012f, 0.000f }, {  0.48f, 0.34f, 0.81f }, { 0.60f, -0.05f, -0.80f }, VM_POSE_GUARD_IDLE, 0.35f },
    },
};

#endif
