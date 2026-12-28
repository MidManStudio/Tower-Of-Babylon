// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "vm_model.h and vm_model.c"
// ============================================================================
#ifndef VM_MODEL_H
#define VM_MODEL_H

#include "raylib.h"

// The first person arms and guns, baked from the models by tools/vm_bake.py (vm_data.h).
//
// The arms are a forward kinematics rig: every bone, from the upper arm to each finger joint, has its own rotation relative to
// its parent (VmArmPose.local), and where everything ends up follows from those alone. Nothing is played back from a clip.
// On top of that, two helpers write rotations into a pose: VmArm_Curl closes finger joints, and VmArm_Reach (inverse
// kinematics) turns the upper arm, forearm and wrist so that the hand holds a given point the way it is told to.

#define VM_ARM_BONES 22     // upper arm, forearm, hand, then the hand's own 19 bones, parents before children

typedef enum { VM_RIGHT = 0, VM_LEFT = 1 } VmSide;
typedef enum { VM_THUMB = 0, VM_INDEX, VM_MIDDLE, VM_RING, VM_LITTLE, VM_FINGERS } VmFinger;
enum { VM_BONE_UPPER = 0, VM_BONE_FOREARM = 1, VM_BONE_HAND = 2 };

typedef struct { float x, y, z, w; } VmQuat;

typedef struct {
    Vector3 shoulder;               // where the upper arm starts, world
    float   scale;                  // of the whole arm (1 is the model's own size)
    VmQuat  local[VM_ARM_BONES];    // bone 0: from the bind pose to the world. Every other: relative to its parent, in the bind axes
} VmArmPose;

// curl[finger][joint], base to tip: 0 the flat hand of the bind pose, 1 the closed fist. A new way of holding something is a
// new set of these numbers.
typedef struct { float curl[VM_FINGERS][3]; } VmFingers;

typedef struct {
    Vector3 grip;       // the middle of what the hand holds, world
    Vector3 finger;     // the way the fingers point from the wrist, before they curl
    Vector3 across;     // from the index finger's knuckle to the little finger's
    Vector3 pole;       // which way the elbow bends out
} VmReach;

// The bind pose (arms straight out, hands flat) with the shoulder at a point.
void VmArm_Rest(VmArmPose *pose, Vector3 shoulder, float scale);
// Forward kinematics: turns one bone by an angle about an axis given in the bind axes (x the rig's left, y up, z forward),
// on top of what it has. For anything the helpers below do not cover.
void VmArm_Turn(VmArmPose *pose, int bone, Vector3 axis, float radians);
// The finger joints (and the palm bones under them) closed by the given amounts.
void VmArm_Curl(VmArmPose *pose, VmSide side, const VmFingers *fingers);
// Inverse kinematics: upper arm, forearm and wrist, so the posed hand holds r->grip. Curl the fingers first: where the middle of
// the grip is depends on them. A target out of reach moves the shoulder toward it (the shoulder is off screen).
void VmArm_Reach(VmArmPose *pose, VmSide side, const VmReach *r);
// Forward kinematics: where every bone's joint is, world.
void VmArm_Joints(const VmArmPose *pose, VmSide side, Vector3 joint[VM_ARM_BONES]);
// The middle of what the posed hand holds, world.
Vector3 VmArm_GripPoint(const VmArmPose *pose, VmSide side);
// The bone that is a finger's joint (0 the base).
int VmArm_FingerBone(VmFinger finger, int joint);

// ---- the guns ----
// Meshes are in gun space: x right, y up, z forward to the muzzle, origin in the middle of the grip, metres.
enum { VM_GUN_AK = 0, VM_GUN_AK_MAG = 1, VM_GUN_DEAGLE = 2, VM_GUN_MESHES = 3 };
typedef enum { VM_POINT_MUZZLE = 0, VM_POINT_HAND, VM_POINT_MAG, VM_POINT_SIGHT } VmGunPoint;
Vector3 VmGun_Point(int mesh, VmGunPoint which);   // gun space. HAND is where the other hand goes, SIGHT is the top of the front sight

typedef struct {
    int     mesh;
    Vector3 origin, right, up, forward;           // where gun space sits in the world
} VmGunPlace;

// ---- drawing (immediate mode, in the batch that is running, so it uses the same high precision shader as everything else) ----
// brightness 0 to 1 as for parts. sleeve: the colour the upper arm and most of the forearm are covered in.
void VmModel_DrawArm(const VmArmPose *pose, VmSide side, Vector3 lightDir, float brightness, Color sleeve);
// eye: triangles facing away from it are not sent at all (about half of a gun).
void VmModel_DrawGun(const VmGunPlace *gun, Vector3 lightDir, float brightness, Vector3 eye);
// The skinned right or left arm's vertices in the world (VmModel_ArmVertexCount of them belong to both arms together; only the
// asked side's are written). For tests.
int  VmModel_ArmVertexCount(void);
void VmModel_Skin(const VmArmPose *pose, VmSide side, Vector3 *out);

#endif
