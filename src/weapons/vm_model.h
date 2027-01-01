// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "vm_model.h and vm_model.c"
// ============================================================================
#ifndef VM_MODEL_H
#define VM_MODEL_H

#include <stdbool.h>

#include "raylib.h"

// The first person arms and guns, baked from the models by tools/vm_bake.py (vm_data.h) and used as they were made.
//
// The arms are a forward kinematics rig: every bone, from the upper arm to each finger joint, has its own rotation relative to
// its parent (VmArmPose.local), and where everything ends up follows from those alone. A pose comes from one of the pack's own
// clips (VmArm_Clip), from inverse kinematics onto a point (VmArm_Reach: the hands on a gun), or both, and can then be blended,
// have single joints turned, or be moved as a whole.

#define VM_ARM_BONES 22     // upper arm, forearm, hand, then the hand's own 19 bones, parents before children

typedef enum { VM_RIGHT = 0, VM_LEFT = 1 } VmSide;
typedef enum { VM_THUMB = 0, VM_INDEX, VM_MIDDLE, VM_RING, VM_LITTLE, VM_FINGERS } VmFinger;
enum { VM_BONE_UPPER = 0, VM_BONE_FOREARM = 1, VM_BONE_HAND = 2 };
// The clips, in the order tools/vm_bake.py writes them.
typedef enum { VM_POSE_GUARD_IDLE = 0, VM_POSE_GUARD_DRAW, VM_POSE_JAB_R, VM_POSE_JAB_L, VM_POSE_KNIFE_IDLE, VM_POSE_KNIFE_DRAW, VM_POSE_SLASH,
               VM_POSE_STAB, VM_POSE_FINGER_GUN, VM_POSE_COUNT } VmClip;

typedef struct { float x, y, z, w; } VmQuat;
typedef struct { Vector3 eye, right, up, forward; } VmView;      // the camera's frame

typedef struct {
    Vector3 shoulder;               // where the upper arm starts, world
    float   scale;                  // of the whole arm (1 is the model's own size)
    VmQuat  local[VM_ARM_BONES];    // bone 0: from the bind pose to the world. Every other: relative to its parent, in the bind axes
} VmArmPose;

typedef struct {
    Vector3 grip;       // the middle of what the hand holds, world
    Vector3 finger;     // the way the fingers point from the wrist, before they curl
    Vector3 across;     // from the index finger's knuckle to the little finger's
    Vector3 pole;       // which way the elbow bends out
} VmReach;

// The bind pose (arms straight out, hands flat) with the shoulder at a point.
void  VmArm_Rest(VmArmPose *pose, Vector3 shoulder, float scale);
// A clip's pose at a time, seen as the pack's own camera saw it (the camera is the view's). loop wraps the time; otherwise it holds the ends.
void  VmArm_Clip(VmArmPose *pose, VmSide side, VmClip clip, float seconds, bool loop, const VmView *view);
float VmClip_Seconds(VmClip clip);
// Toward another pose: 0 stays, 1 becomes it.
void  VmArm_Blend(VmArmPose *pose, const VmArmPose *to, float weight);
// The joints of the fingers in mask (bit f is finger f) toward the clip's, weight 0 to 1. weight 0 to -1 opens them toward the flat hand.
void  VmArm_Fingers(VmArmPose *pose, VmSide side, VmClip clip, float seconds, unsigned mask, float weight);
// Forward kinematics: turns one bone by an angle about an axis given in the bind axes (x the rig's left, y up, z forward).
void  VmArm_Turn(VmArmPose *pose, int bone, Vector3 axis, float radians);
// The whole arm as one stiff piece: turned about an axis through a point, then moved.
void  VmArm_Move(VmArmPose *pose, Vector3 pivot, Vector3 axis, float radians, Vector3 shift);
// Inverse kinematics: upper arm, forearm and wrist, so the posed hand holds r->grip. Set the fingers first: where the middle of
// the grip is depends on them. A target out of reach moves the shoulder toward it (the shoulder is off screen).
void  VmArm_Reach(VmArmPose *pose, VmSide side, const VmReach *r);
// Forward kinematics: where every bone's joint is, world.
void  VmArm_Joints(const VmArmPose *pose, VmSide side, Vector3 joint[VM_ARM_BONES]);
// The middle of what the posed hand holds, world.
Vector3 VmArm_GripPoint(const VmArmPose *pose, VmSide side);
// The bone that is a finger's joint (0 the base).
int   VmArm_FingerBone(VmFinger finger, int joint);

// ---- the guns ----
// Meshes are in gun space: x right, y up, z forward to the muzzle, origin in the middle of the grip, metres.
enum { VM_GUN_AK = 0, VM_GUN_AK_MAG = 1, VM_GUN_DEAGLE = 2, VM_GUN_DEAGLE_SLIDE = 3, VM_GUN_MESHES = 4 };
typedef enum { VM_POINT_MUZZLE = 0, VM_POINT_HAND, VM_POINT_MAG, VM_POINT_SIGHT } VmGunPoint;
Vector3 VmGun_Point(int mesh, VmGunPoint which);   // gun space. HAND is where the other hand goes, SIGHT is the top of the front sight

typedef struct {
    int     mesh;
    Vector3 origin, right, up, forward;           // where gun space sits in the world
} VmGunPlace;

// ---- drawing (immediate mode, in the batch that is running, so it uses the same high precision shader as everything else) ----
// brightness 0 to 1 as for parts.
void VmModel_DrawArm(const VmArmPose *pose, VmSide side, Vector3 lightDir, float brightness);
// eye: triangles facing away from it are not sent at all (about half of a gun).
void VmModel_DrawGun(const VmGunPlace *gun, Vector3 lightDir, float brightness, Vector3 eye);
// A gun on the floor: VM_GUN_AK or VM_GUN_DEAGLE with its magazine or slide in place, upright, the middle of the whole at `centre` and the muzzle
// toward (cos yaw, 0, sin yaw). Nothing for any other mesh.
void VmModel_DrawFloorGun(int mesh, Vector3 centre, float yaw, Vector3 lightDir, float brightness, Vector3 eye);
// The skinned right or left arm's vertices in the world (VmModel_ArmVertexCount of them belong to both arms together; only the
// asked side's are written). For tests.
int  VmModel_ArmVertexCount(void);
void VmModel_Skin(const VmArmPose *pose, VmSide side, Vector3 *out);

#endif
