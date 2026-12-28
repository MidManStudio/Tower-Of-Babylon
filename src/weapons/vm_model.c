// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "vm_model.h and vm_model.c"
// ============================================================================
#include "vm_model.h"

#include <math.h>
#include <string.h>

#include "rlgl.h"
#include "vm_data.h"

// A sleeve covers the arm from the shoulder to near the wrist (where is tools/vm_bake.py's SLEEVE) and stands this far off the skin.
#define SLEEVE_PUFF   0.006f
#define UNIT          0.0001f    // the baked positions are in tenths of a millimetre

// does not compile when vm_data.h was baked for another number of arm bones (see VM_ARM_BONES in vm_model.h)
typedef char vm_bones_match[sizeof(((VmArmSide *)0)->parent) == 22 ? 1 : -1];

// ---- vectors, rotations --------------------------------------------------------------------
typedef struct { float m[9]; } M3;     // row major

static Vector3 V(float x, float y, float z) { return (Vector3){ x, y, z }; }
static Vector3 VAdd(Vector3 a, Vector3 b) { return V(a.x + b.x, a.y + b.y, a.z + b.z); }
static Vector3 VSub(Vector3 a, Vector3 b) { return V(a.x - b.x, a.y - b.y, a.z - b.z); }
static Vector3 VMul(Vector3 a, float s) { return V(a.x * s, a.y * s, a.z * s); }
static float   VDot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static float   VLen(Vector3 a) { return sqrtf(VDot(a, a)); }
static Vector3 VCross(Vector3 a, Vector3 b) { return V(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static Vector3 VUnit(Vector3 a, Vector3 fallback) { const float l = VLen(a); return l > 1e-5f ? VMul(a, 1.0f / l) : fallback; }
static Vector3 F3(const float f[3]) { return V(f[0], f[1], f[2]); }

static Vector3 MApply(const M3 *a, Vector3 v)
{
    return V(a->m[0] * v.x + a->m[1] * v.y + a->m[2] * v.z, a->m[3] * v.x + a->m[4] * v.y + a->m[5] * v.z, a->m[6] * v.x + a->m[7] * v.y + a->m[8] * v.z);
}
static M3 MMul(const M3 *a, const M3 *b)
{
    M3 r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r.m[i * 3 + j] = a->m[i * 3] * b->m[j] + a->m[i * 3 + 1] * b->m[3 + j] + a->m[i * 3 + 2] * b->m[6 + j];
    return r;
}
static M3 MTranspose(const M3 *a) { return (M3){ { a->m[0], a->m[3], a->m[6], a->m[1], a->m[4], a->m[7], a->m[2], a->m[5], a->m[8] } }; }

static M3 MFromQuat(VmQuat q)
{
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    return (M3){ { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w),
                   2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
                   2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) } };
}

static VmQuat QuatFromM(const M3 *a)
{
    const float *m = a->m;
    VmQuat q;
    const float t = m[0] + m[4] + m[8];
    if (t > 0.0f)                       { const float s = sqrtf(t + 1.0f) * 2.0f;                  q = (VmQuat){ (m[7] - m[5]) / s, (m[2] - m[6]) / s, (m[3] - m[1]) / s, s * 0.25f }; }
    else if (m[0] > m[4] && m[0] > m[8]) { const float s = sqrtf(1.0f + m[0] - m[4] - m[8]) * 2.0f; q = (VmQuat){ s * 0.25f, (m[1] + m[3]) / s, (m[2] + m[6]) / s, (m[7] - m[5]) / s }; }
    else if (m[4] > m[8])               { const float s = sqrtf(1.0f + m[4] - m[0] - m[8]) * 2.0f; q = (VmQuat){ (m[1] + m[3]) / s, s * 0.25f, (m[5] + m[7]) / s, (m[2] - m[6]) / s }; }
    else                                { const float s = sqrtf(1.0f + m[8] - m[0] - m[4]) * 2.0f; q = (VmQuat){ (m[2] + m[6]) / s, (m[5] + m[7]) / s, s * 0.25f, (m[3] - m[1]) / s }; }
    const float l = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return (VmQuat){ q.x / l, q.y / l, q.z / l, q.w / l };
}

static VmQuat QuatMul(VmQuat a, VmQuat b)
{
    return (VmQuat){ a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                     a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}

// The same turn, t times as far (t may be more than 1, or negative).
static VmQuat QuatPow(VmQuat q, float t)
{
    if (q.w < 0.0f) q = (VmQuat){ -q.x, -q.y, -q.z, -q.w };
    const float half = acosf(q.w > 1.0f ? 1.0f : q.w), sn = sinf(half);
    if (sn < 1e-5f) return (VmQuat){ 0, 0, 0, 1 };
    const float k = sinf(half * t) / sn;
    return (VmQuat){ q.x * k, q.y * k, q.z * k, cosf(half * t) };
}

// The rotation that takes the pair (bindDir, bindRef) onto (dir, ref): dir exactly, ref as near as the two right angles allow.
static M3 Align(Vector3 bindDir, Vector3 bindRef, Vector3 dir, Vector3 ref)
{
    const Vector3 a1 = VUnit(bindDir, V(1, 0, 0)), b1 = VUnit(dir, V(0, 0, 1));
    const Vector3 a2 = VUnit(VSub(bindRef, VMul(a1, VDot(bindRef, a1))), VUnit(VCross(a1, V(0, 1, 0)), V(0, 0, 1)));
    const Vector3 b2 = VUnit(VSub(ref, VMul(b1, VDot(ref, b1))), VUnit(VCross(b1, V(0, 1, 0)), V(1, 0, 0)));
    const Vector3 a3 = VCross(a1, a2), b3 = VCross(b1, b2);
    const M3 from = { { a1.x, a2.x, a3.x, a1.y, a2.y, a3.y, a1.z, a2.z, a3.z } }, to = { { b1.x, b2.x, b3.x, b1.y, b2.y, b3.y, b1.z, b2.z, b3.z } };
    const M3 back = MTranspose(&from);
    return MMul(&to, &back);
}

// ---- the rig -------------------------------------------------------------------------------
static Vector3 Bind(VmSide side, int bone) { return F3(VM_ARM_SIDE[side].pos[bone]); }

int VmArm_FingerBone(VmFinger finger, int joint) { return VM_FINGER_BONE[finger][joint]; }

void VmArm_Rest(VmArmPose *pose, Vector3 shoulder, float scale)
{
    pose->shoulder = shoulder;
    pose->scale = scale;
    for (int i = 0; i < VM_ARM_BONES; ++i) pose->local[i] = (VmQuat){ 0, 0, 0, 1 };
}

void VmArm_Turn(VmArmPose *pose, int bone, Vector3 axis, float radians)
{
    if (bone < 0 || bone >= VM_ARM_BONES) return;
    const Vector3 a = VUnit(axis, V(0, 1, 0));
    const float s = sinf(radians * 0.5f);
    pose->local[bone] = QuatMul(pose->local[bone], (VmQuat){ a.x * s, a.y * s, a.z * s, cosf(radians * 0.5f) });
}

void VmArm_Curl(VmArmPose *pose, VmSide side, const VmFingers *fingers)
{
    float amount[VM_ARM_BONES];
    for (int i = 0; i < VM_ARM_BONES; ++i) amount[i] = 0.0f;
    // the palm bone under a finger takes the finger's base amount; the index and the thumb share one, which takes the index's
    for (int f = VM_LITTLE; f >= VM_INDEX; --f) amount[VM_ARM_SIDE[side].parent[VM_FINGER_BONE[f][0]]] = fingers->curl[f][0];
    for (int f = 0; f < VM_FINGERS; ++f)
        for (int j = 0; j < 3; ++j) amount[VM_FINGER_BONE[f][j]] = fingers->curl[f][j];
    for (int i = VM_BONE_HAND + 1; i < VM_ARM_BONES; ++i) {
        const float *q = VM_FIST_QUAT[side][i - 3];
        pose->local[i] = QuatPow((VmQuat){ q[0], q[1], q[2], q[3] }, amount[i]);
    }
}

// Forward kinematics: each bone's rotation-and-scale from the bind pose to the world, and where its joint is.
static void Chain(const VmArmPose *pose, VmSide side, M3 turn[VM_ARM_BONES], Vector3 joint[VM_ARM_BONES])
{
    const VmArmSide *sd = &VM_ARM_SIDE[side];
    turn[0] = MFromQuat(pose->local[0]);
    for (int k = 0; k < 9; ++k) turn[0].m[k] *= pose->scale;
    joint[0] = pose->shoulder;
    for (int i = 1; i < VM_ARM_BONES; ++i) {
        const int up = sd->parent[i];
        const M3 local = MFromQuat(pose->local[i]);
        turn[i] = MMul(&turn[up], &local);
        joint[i] = VAdd(joint[up], MApply(&turn[up], VSub(Bind(side, i), Bind(side, up))));
    }
}

void VmArm_Joints(const VmArmPose *pose, VmSide side, Vector3 joint[VM_ARM_BONES])
{
    M3 turn[VM_ARM_BONES];
    Chain(pose, side, turn, joint);
}

// The middle of what the hand holds, from the wrist, in the bind axes with the hand not turned.
static Vector3 GripOffset(const VmArmPose *pose, VmSide side)
{
    const VmArmSide *sd = &VM_ARM_SIDE[side];
    M3 turn[VM_ARM_BONES];
    Vector3 joint[VM_ARM_BONES];
    turn[VM_BONE_HAND] = (M3){ { 1, 0, 0, 0, 1, 0, 0, 0, 1 } };
    joint[VM_BONE_HAND] = Bind(side, VM_BONE_HAND);
    for (int i = VM_BONE_HAND + 1; i < VM_ARM_BONES; ++i) {
        const int up = sd->parent[i];
        const M3 local = MFromQuat(pose->local[i]);
        turn[i] = MMul(&turn[up], &local);
        joint[i] = VAdd(joint[up], MApply(&turn[up], VSub(Bind(side, i), Bind(side, up))));
    }
    Vector3 c = VAdd(VAdd(joint[VM_FINGER_BONE[VM_MIDDLE][0]], joint[VM_FINGER_BONE[VM_MIDDLE][1]]),
                     VAdd(joint[VM_FINGER_BONE[VM_MIDDLE][2]], joint[VM_FINGER_BONE[VM_THUMB][1]]));
    return VSub(VMul(c, 0.25f), Bind(side, VM_BONE_HAND));
}

Vector3 VmArm_GripPoint(const VmArmPose *pose, VmSide side)
{
    M3 turn[VM_ARM_BONES];
    Vector3 joint[VM_ARM_BONES];
    Chain(pose, side, turn, joint);
    return VAdd(joint[VM_BONE_HAND], MApply(&turn[VM_BONE_HAND], GripOffset(pose, side)));
}

void VmArm_Reach(VmArmPose *pose, VmSide side, const VmReach *r)
{
    const VmArmSide *sd = &VM_ARM_SIDE[side];
    const float s = pose->scale;
    const M3 hand = Align(F3(sd->finger), F3(sd->across), r->finger, r->across);
    const Vector3 wrist = VSub(r->grip, VMul(MApply(&hand, GripOffset(pose, side)), s));

    const Vector3 upperBind = VSub(Bind(side, VM_BONE_FOREARM), Bind(side, VM_BONE_UPPER));
    const Vector3 foreBind  = VSub(Bind(side, VM_BONE_HAND), Bind(side, VM_BONE_FOREARM));
    const float l1 = VLen(upperBind) * s, l2 = VLen(foreBind) * s;

    Vector3 shoulder = pose->shoulder;
    Vector3 to = VSub(wrist, shoulder);
    float d = VLen(to);
    const Vector3 dir = VUnit(to, V(0, 0, 1));
    const float most = (l1 + l2) * 0.995f, least = fabsf(l1 - l2) + 0.02f;
    if (d > most)  { shoulder = VAdd(shoulder, VMul(dir, d - most)); d = most; }
    if (d < least) { shoulder = VSub(shoulder, VMul(dir, least - d)); d = least; }

    // The elbow: on the circle both bone lengths allow, on the side of the pole.
    const float along = (l1 * l1 - l2 * l2 + d * d) / (2.0f * d);
    const float off = sqrtf(fmaxf(l1 * l1 - along * along, 0.0f));
    const Vector3 pole = VUnit(VSub(r->pole, VMul(dir, VDot(r->pole, dir))), V(0, -1, 0));
    const Vector3 elbow = VAdd(VAdd(shoulder, VMul(dir, along)), VMul(pole, off));

    // In the bind pose (arms out, palms down) the elbow points backward, -z, and the knuckle line runs that way too. The forearm
    // takes half the hand's twist and leaves half to the wrist: all of it in one joint pinches the skin there to a knot.
    const M3 upper = Align(upperBind, V(0, 0, -1), VSub(elbow, shoulder), pole);
    const Vector3 along2 = VUnit(VSub(wrist, elbow), dir);
    const Vector3 fromHand = VUnit(VSub(r->across, VMul(along2, VDot(r->across, along2))), pole);
    const Vector3 fromElbow = VUnit(VSub(pole, VMul(along2, VDot(pole, along2))), fromHand);
    const M3 fore = Align(foreBind, F3(sd->across), along2, VUnit(VAdd(fromHand, fromElbow), fromElbow));

    pose->shoulder = shoulder;
    pose->local[VM_BONE_UPPER] = QuatFromM(&upper);
    const M3 upperBack = MTranspose(&upper), foreBack = MTranspose(&fore);
    const M3 foreLocal = MMul(&upperBack, &fore), handLocal = MMul(&foreBack, &hand);
    pose->local[VM_BONE_FOREARM] = QuatFromM(&foreLocal);
    pose->local[VM_BONE_HAND] = QuatFromM(&handLocal);
}

// ---- skinning ------------------------------------------------------------------------------
int VmModel_ArmVertexCount(void) { return VM_ARM_VERTS; }

void VmModel_Skin(const VmArmPose *pose, VmSide side, Vector3 *out)
{
    M3 turn[VM_ARM_BONES];
    Vector3 joint[VM_ARM_BONES];
    Chain(pose, side, turn, joint);
    for (int i = 0; i < VM_ARM_VERTS; ++i) {
        const VmArmVert *v = &VM_ARM_VERT[i];
        if (v->side != (uint8_t)side) continue;
        const Vector3 p = V((float)v->x * UNIT, (float)v->y * UNIT, (float)v->z * UNIT);
        Vector3 sum = V(0, 0, 0);
        for (int k = 0; k < 4; ++k) {
            if (v->weight[k] == 0) continue;
            const int b = v->bone[k];
            sum = VAdd(sum, VMul(VAdd(joint[b], MApply(&turn[b], VSub(p, Bind(side, b)))), (float)v->weight[k] / 255.0f));
        }
        out[i] = sum;
    }
}

// ---- guns ----------------------------------------------------------------------------------
Vector3 VmGun_Point(int mesh, VmGunPoint which)
{
    static const float AK[4][2]     = { { VM_AK_MUZZLE_Y, VM_AK_MUZZLE_Z }, { VM_AK_HAND_Y, VM_AK_HAND_Z }, { VM_AK_MAG_Y, VM_AK_MAG_Z }, { VM_AK_SIGHT_Y, VM_AK_MUZZLE_Z } };
    static const float DEAGLE[4][2] = { { VM_DEAGLE_MUZZLE_Y, VM_DEAGLE_MUZZLE_Z }, { VM_DEAGLE_HAND_Y, VM_DEAGLE_HAND_Z }, { VM_DEAGLE_MAG_Y, VM_DEAGLE_MAG_Z },
                                        { VM_DEAGLE_SIGHT_Y, VM_DEAGLE_MUZZLE_Z } };
    const float *p = mesh == VM_GUN_DEAGLE ? DEAGLE[which] : AK[which];
    return V(0.0f, p[0], p[1]);
}

// ---- drawing -------------------------------------------------------------------------------
static float Lit(Vector3 n, Vector3 lightDir, float brightness)
{
    const float d = VDot(n, lightDir);
    return (0.60f + 0.50f * (d > 0.0f ? d : 0.0f)) * brightness;
}

static void Colour(const uint8_t rgb[3], float k)
{
    const float r = (float)rgb[0] * k, g = (float)rgb[1] * k, b = (float)rgb[2] * k;
    rlColor4ub((unsigned char)(r > 255.0f ? 255.0f : r), (unsigned char)(g > 255.0f ? 255.0f : g), (unsigned char)(b > 255.0f ? 255.0f : b), 255);
}

// The skin texture, made the first time an arm is drawn (there is no GPU before that). 0 when it could not be made: the corners
// then take their colour from the same pixels.
static unsigned int SkinTexture(void)
{
    static unsigned int id;
    static bool tried;
    static uint8_t rgba[VM_TEX_SIZE * VM_TEX_SIZE * 4];
    if (tried) return id;
    tried = true;
    for (int i = 0; i < VM_TEX_SIZE * VM_TEX_SIZE; ++i) {
        memcpy(&rgba[i * 4], VM_TEX_PALETTE[VM_TEX_PIXELS[i]], 3);
        rgba[i * 4 + 3] = 255;
    }
    id = rlLoadTexture(rgba, VM_TEX_SIZE, VM_TEX_SIZE, RL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1);
    return id;
}

static Vector3 g_skinned[VM_ARM_VERTS], g_normal[VM_ARM_VERTS];

static void ArmPass(int first, int last, bool sleeve, unsigned int texture, const uint8_t cloth[3], Vector3 lightDir, float brightness)
{
    static const uint8_t PLAIN[3] = { 255, 255, 255 };       // the texture gives the colour
    rlDrawRenderBatchActive();
    if (texture) rlSetTexture(texture);
    rlBegin(RL_TRIANGLES);
    if (texture) rlSetTexture(texture);                  // beginning a new kind of shape puts the plain texture back
    for (int i = first; i < last; ++i) {
        const uint16_t *t = VM_ARM_TRI[i];
        if ((VM_ARM_SLEEVE[i] != 0) != sleeve) continue;
        rlCheckRenderBatchLimit(3);                      // sends the batch when it is full and keeps the shape and texture
        for (int c = 0; c < 3; ++c) {
            const VmArmVert *v = &VM_ARM_VERT[t[c]];
            const Vector3 n = g_normal[t[c]];
            const Vector3 p = sleeve ? VAdd(g_skinned[t[c]], VMul(n, SLEEVE_PUFF)) : g_skinned[t[c]];
            const float k = Lit(n, lightDir, brightness);
            if (sleeve) Colour(cloth, k);
            else if (texture) { Colour(PLAIN, k); rlTexCoord2f((float)v->u / 255.0f, (float)v->v / 255.0f); }
            else Colour(VM_TEX_PALETTE[VM_TEX_PIXELS[(v->v * (VM_TEX_SIZE - 1) / 255) * VM_TEX_SIZE + v->u * (VM_TEX_SIZE - 1) / 255]], k);
            rlVertex3f(p.x, p.y, p.z);
        }
    }
    rlEnd();
    rlDrawRenderBatchActive();
    if (texture) rlSetTexture(0);
}

// The end of the sleeve: the strip from the cloth down to the skin, drawn from both sides.
static void Cuff(VmSide side, const uint8_t cloth[3], Vector3 lightDir, float brightness)
{
    rlBegin(RL_TRIANGLES);
    for (int i = 0; i < VM_ARM_CUFF_EDGES; ++i) {
        const int a = VM_ARM_CUFF[i][0], b = VM_ARM_CUFF[i][1];
        if (VM_ARM_VERT[a].side != (uint8_t)side) continue;
        const Vector3 q[4] = { g_skinned[a], g_skinned[b], VAdd(g_skinned[b], VMul(g_normal[b], SLEEVE_PUFF)), VAdd(g_skinned[a], VMul(g_normal[a], SLEEVE_PUFF)) };
        static const int ORDER[12] = { 0, 1, 2,  0, 2, 3,  0, 2, 1,  0, 3, 2 };
        rlCheckRenderBatchLimit(12);
        Colour(cloth, 0.55f * Lit(g_normal[a], lightDir, brightness));
        for (int k = 0; k < 12; ++k) rlVertex3f(q[ORDER[k]].x, q[ORDER[k]].y, q[ORDER[k]].z);
    }
    rlEnd();
}

void VmModel_DrawArm(const VmArmPose *pose, VmSide side, Vector3 lightDir, float brightness, Color sleeve)
{
    const int first = side == VM_RIGHT ? 0 : VM_ARM_RIGHT_TRIS, last = side == VM_RIGHT ? VM_ARM_RIGHT_TRIS : VM_ARM_TRIS;
    VmModel_Skin(pose, side, g_skinned);
    for (int i = first; i < last; ++i)
        for (int c = 0; c < 3; ++c) g_normal[VM_ARM_TRI[i][c]] = V(0, 0, 0);
    for (int i = first; i < last; ++i) {
        const uint16_t *t = VM_ARM_TRI[i];
        const Vector3 n = VCross(VSub(g_skinned[t[1]], g_skinned[t[0]]), VSub(g_skinned[t[2]], g_skinned[t[0]]));
        for (int c = 0; c < 3; ++c) g_normal[t[c]] = VAdd(g_normal[t[c]], n);
    }
    for (int i = first; i < last; ++i)
        for (int c = 0; c < 3; ++c) g_normal[VM_ARM_TRI[i][c]] = VUnit(g_normal[VM_ARM_TRI[i][c]], V(0, 1, 0));
    const uint8_t cloth[3] = { sleeve.r, sleeve.g, sleeve.b };
    ArmPass(first, last, true, 0u, cloth, lightDir, brightness);
    Cuff(side, cloth, lightDir, brightness);
    ArmPass(first, last, false, SkinTexture(), cloth, lightDir, brightness);
}

void VmModel_DrawGun(const VmGunPlace *g, Vector3 lightDir, float brightness, Vector3 eye)
{
    static Vector3 world[VM_MESH_VERTS_MAX];
    if (g->mesh < 0 || g->mesh >= VM_MESH_COUNT) return;
    const VmGunMesh *m = &VM_MESH[g->mesh];
    for (int i = 0; i < m->verts; ++i) {
        const float x = (float)m->vert[i][0] * UNIT, y = (float)m->vert[i][1] * UNIT, z = (float)m->vert[i][2] * UNIT;
        world[i] = VAdd(g->origin, VAdd(VAdd(VMul(g->right, x), VMul(g->up, y)), VMul(g->forward, z)));
    }
    rlBegin(RL_TRIANGLES);
    for (int i = 0; i < m->tris; ++i) {
        const uint16_t *t = m->tri[i];
        const Vector3 a = world[t[0]], b = world[t[1]], c = world[t[2]];
        const Vector3 n = VCross(VSub(b, a), VSub(c, a));
        if (VDot(n, VSub(a, eye)) >= 0.0f) continue;                 // faces away
        rlCheckRenderBatchLimit(3);
        Colour(VM_GUN_COLOUR[t[3]], Lit(VUnit(n, V(0, 1, 0)), lightDir, brightness));
        rlVertex3f(a.x, a.y, a.z);
        rlVertex3f(b.x, b.y, b.z);
        rlVertex3f(c.x, c.y, c.z);
    }
    rlEnd();
}
