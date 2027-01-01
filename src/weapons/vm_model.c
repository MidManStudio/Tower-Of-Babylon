// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "vm_model.h and vm_model.c"
// ============================================================================
#include "vm_model.h"

#include <math.h>
#include <string.h>

#include "rlgl.h"
#include "vm_data.h"

#define UNIT          0.0001f    // the baked positions are in tenths of a millimetre
#define RIG_EYE_Y     1.743f     // where the pack's camera stands in the rig's own space
#define SKIN_TEXTURE  "assets/models/arms/arms_01.png"     // the pack's own, as it is

// does not compile when vm_data.h was baked for another number of arm bones (see VM_ARM_BONES in vm_model.h)
typedef char vm_bones_match[sizeof(((VmArmSide *)0)->parent) == 22 ? 1 : -1];
typedef char vm_clips_match[VM_CLIP_COUNT == (int)VM_POSE_COUNT && VM_MESH_COUNT == (int)VM_GUN_MESHES ? 1 : -1];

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

// ---- clips ---------------------------------------------------------------------------------
float VmClip_Seconds(VmClip clip) { return VM_CLIPS[clip].seconds; }

static VmQuat Nlerp(VmQuat a, VmQuat b, float t)
{
    if (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.0f) b = (VmQuat){ -b.x, -b.y, -b.z, -b.w };
    VmQuat q = { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t };
    const float l = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return l > 1e-6f ? (VmQuat){ q.x / l, q.y / l, q.z / l, q.w / l } : a;
}

static VmQuat Stored(const int16_t q[4]) { const float k = 1.0f / 32767.0f; return (VmQuat){ (float)q[0] * k, (float)q[1] * k, (float)q[2] * k, (float)q[3] * k }; }

// The two frames either side of a time and how far between them.
static float Frames(VmClip clip, float seconds, bool loop, int *a, int *b)
{
    const VmClipData *c = &VM_CLIPS[clip];
    float u = c->seconds > 0.0f ? seconds / c->seconds : 0.0f;
    if (loop) u -= floorf(u);
    else u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
    const float at = u * (float)(c->frames - 1);
    *a = (int)at; if (*a > c->frames - 2) *a = c->frames - 2;
    *b = *a + 1;
    return at - (float)*a;
}

void VmArm_Clip(VmArmPose *pose, VmSide side, VmClip clip, float seconds, bool loop, const VmView *view)
{
    int a, b;
    const float t = Frames(clip, seconds, loop, &a, &b);
    const VmFrame *fa = &VM_CLIPS[clip].frame[a][side], *fb = &VM_CLIPS[clip].frame[b][side];
    for (int i = 0; i < VM_ARM_BONES; ++i) pose->local[i] = Nlerp(Stored(fa->q[i]), Stored(fb->q[i]), t);
    // rig space to the world: the rig looks along +z with its right at -x
    const M3 basis = { { -view->right.x, view->up.x, view->forward.x, -view->right.y, view->up.y, view->forward.y, -view->right.z, view->up.z, view->forward.z } };
    const M3 upper = MFromQuat(pose->local[0]), world = MMul(&basis, &upper);
    pose->local[0] = QuatFromM(&world);
    Vector3 s;
    s.x = ((float)fa->shoulder[0] + ((float)fb->shoulder[0] - (float)fa->shoulder[0]) * t) * UNIT;
    s.y = ((float)fa->shoulder[1] + ((float)fb->shoulder[1] - (float)fa->shoulder[1]) * t) * UNIT - RIG_EYE_Y;
    s.z = ((float)fa->shoulder[2] + ((float)fb->shoulder[2] - (float)fa->shoulder[2]) * t) * UNIT;
    pose->shoulder = VAdd(view->eye, MApply(&basis, s));
    pose->scale = 1.0f;
}

void VmArm_Blend(VmArmPose *pose, const VmArmPose *to, float weight)
{
    const float w = weight < 0.0f ? 0.0f : (weight > 1.0f ? 1.0f : weight);
    for (int i = 0; i < VM_ARM_BONES; ++i) pose->local[i] = Nlerp(pose->local[i], to->local[i], w);
    pose->shoulder = VAdd(pose->shoulder, VMul(VSub(to->shoulder, pose->shoulder), w));
    pose->scale += (to->scale - pose->scale) * w;
}

void VmArm_Fingers(VmArmPose *pose, VmSide side, VmClip clip, float seconds, unsigned mask, float weight)
{
    int a, b;
    const float t = Frames(clip, seconds, false, &a, &b);
    const VmFrame *fa = &VM_CLIPS[clip].frame[a][side], *fb = &VM_CLIPS[clip].frame[b][side];
    for (int f = 0; f < VM_FINGERS; ++f) {
        if (!(mask & (1u << f))) continue;
        // the finger's three joints, and for all but the thumb the palm bone under it
        int bones[4] = { VM_FINGER_BONE[f][0], VM_FINGER_BONE[f][1], VM_FINGER_BONE[f][2], -1 };
        if (f != VM_THUMB) bones[3] = VM_ARM_SIDE[side].parent[VM_FINGER_BONE[f][0]];
        for (int k = 0; k < 4; ++k) {
            const int i = bones[k];
            if (i <= VM_BONE_HAND) continue;
            if (weight >= 0.0f) pose->local[i] = Nlerp(pose->local[i], Nlerp(Stored(fa->q[i]), Stored(fb->q[i]), t), weight > 1.0f ? 1.0f : weight);
            else pose->local[i] = Nlerp(pose->local[i], (VmQuat){ 0, 0, 0, 1 }, weight < -1.0f ? 1.0f : -weight);
        }
    }
}

void VmArm_Move(VmArmPose *pose, Vector3 pivot, Vector3 axis, float radians, Vector3 shift)
{
    const Vector3 a = VUnit(axis, V(0, 1, 0));
    const float sn = sinf(radians * 0.5f);
    const VmQuat q = { a.x * sn, a.y * sn, a.z * sn, cosf(radians * 0.5f) };
    const M3 m = MFromQuat(q);
    pose->shoulder = VAdd(VAdd(pivot, MApply(&m, VSub(pose->shoulder, pivot))), shift);
    pose->local[0] = QuatMul(q, pose->local[0]);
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
    static const float AK[4][2]     = { { VM_AK_MUZZLE_Y, VM_AK_MUZZLE_Z }, { VM_AK_HAND_Y, VM_AK_HAND_Z }, { VM_AK_MAG_Y, VM_AK_MAG_Z }, { VM_AK_SIGHT_Y, VM_AK_SIGHT_Z } };
    static const float DEAGLE[4][2] = { { VM_DEAGLE_MUZZLE_Y, VM_DEAGLE_MUZZLE_Z }, { VM_DEAGLE_HAND_Y, VM_DEAGLE_HAND_Z }, { VM_DEAGLE_MAG_Y, VM_DEAGLE_MAG_Z },
                                        { VM_DEAGLE_SIGHT_Y, VM_DEAGLE_SIGHT_Z } };
    const float *p = mesh == VM_GUN_DEAGLE || mesh == VM_GUN_DEAGLE_SLIDE ? DEAGLE[which] : AK[which];
    return V(0.0f, p[0], p[1]);
}

// ---- drawing -------------------------------------------------------------------------------
// The light on a surface: what the pack's own preview shows, scaled by how bright it is where the player stands.
static float Lit(Vector3 n, Vector3 lightDir, float brightness)
{
    const float d = VDot(n, lightDir);
    return (0.55f + 0.55f * (d > 0.0f ? d : 0.0f)) * brightness;
}

static void Colour(const uint8_t rgb[3], float k)
{
    const float r = (float)rgb[0] * k, g = (float)rgb[1] * k, b = (float)rgb[2] * k;
    rlColor4ub((unsigned char)(r > 255.0f ? 255.0f : r), (unsigned char)(g > 255.0f ? 255.0f : g), (unsigned char)(b > 255.0f ? 255.0f : b), 255);
}

// The skin texture, loaded the first time an arm is drawn (there is no GPU before that). 0 when it could not be: the arms are
// then drawn in the texture's average colour.
static unsigned int SkinTexture(void)
{
    static unsigned int id;
    static bool tried;
    if (!tried) { tried = true; id = LoadTexture(SKIN_TEXTURE).id; }
    return id;
}

static Vector3 g_skinned[VM_ARM_VERTS], g_normal[VM_ARM_VERTS];

void VmModel_DrawArm(const VmArmPose *pose, VmSide side, Vector3 lightDir, float brightness)
{
    static const uint8_t PLAIN[3] = { 255, 255, 255 };       // the texture gives the colour
    const int first = side == VM_RIGHT ? 0 : VM_ARM_RIGHT_TRIS, last = side == VM_RIGHT ? VM_ARM_RIGHT_TRIS : VM_ARM_TRIS;
    VmModel_Skin(pose, side, g_skinned);
    M3 turn[VM_ARM_BONES];
    Vector3 joint[VM_ARM_BONES];
    Chain(pose, side, turn, joint);
    for (int i = 0; i < VM_ARM_VERTS; ++i) {                 // the model's own normals, turned with the bones
        const VmArmVert *v = &VM_ARM_VERT[i];
        if (v->side != (uint8_t)side) continue;
        const Vector3 n = V((float)v->nx, (float)v->ny, (float)v->nz);
        Vector3 sum = V(0, 0, 0);
        for (int k = 0; k < 4; ++k)
            if (v->weight[k]) sum = VAdd(sum, VMul(MApply(&turn[v->bone[k]], n), (float)v->weight[k]));
        g_normal[i] = VUnit(sum, V(0, 1, 0));
    }
    const unsigned int texture = SkinTexture();
    // The batch is sent before and after: starting a new kind of shape would otherwise leave the skin bound for what is drawn next.
    rlDrawRenderBatchActive();
    if (texture) rlSetTexture(texture);
    rlBegin(RL_TRIANGLES);
    if (texture) rlSetTexture(texture);                  // beginning a new kind of shape puts the plain texture back
    for (int i = first; i < last; ++i) {
        const uint16_t *t = VM_ARM_TRI[i];
        rlCheckRenderBatchLimit(3);                      // sends the batch when it is full and keeps the shape and texture
        for (int c = 0; c < 3; ++c) {
            const VmArmVert *v = &VM_ARM_VERT[t[c]];
            const Vector3 p = g_skinned[t[c]];
            Colour(texture ? PLAIN : VM_SKIN_MEAN, Lit(g_normal[t[c]], lightDir, brightness));
            rlTexCoord2f((float)v->u / 65535.0f, (float)v->v / 65535.0f);
            rlVertex3f(p.x, p.y, p.z);
        }
    }
    rlEnd();
    rlDrawRenderBatchActive();
    if (texture) rlSetTexture(0);
}

void VmModel_DrawGun(const VmGunPlace *g, Vector3 lightDir, float brightness, Vector3 eye)
{
    static Vector3 world[VM_MESH_VERTS_MAX];
    static float light[VM_MESH_VERTS_MAX], shine[VM_MESH_VERTS_MAX];
    if (g->mesh < 0 || g->mesh >= VM_MESH_COUNT) return;
    const VmGunMesh *m = &VM_MESH[g->mesh];
    for (int i = 0; i < m->verts; ++i) {
        const VmGunVert *v = &m->vert[i];
        const float x = (float)v->x * UNIT, y = (float)v->y * UNIT, z = (float)v->z * UNIT;
        world[i] = VAdd(g->origin, VAdd(VAdd(VMul(g->right, x), VMul(g->up, y)), VMul(g->forward, z)));
        const Vector3 n = VAdd(VAdd(VMul(g->right, (float)v->nx / 127.0f), VMul(g->up, (float)v->ny / 127.0f)), VMul(g->forward, (float)v->nz / 127.0f));
        light[i] = Lit(n, lightDir, brightness);
        // Glossy metal, as the files have it: a highlight from the light, the edges catching it, and the surroundings from above.
        const Vector3 toEye = VUnit(VSub(eye, world[i]), V(0, 0, 1));
        const Vector3 half = VUnit(VAdd(VUnit(lightDir, V(0, 1, 0)), toEye), V(0, 1, 0));
        float nh = VDot(n, half), edge = 1.0f - VDot(n, toEye), sky = 0.5f + 0.5f * n.y;
        nh = nh > 0.0f ? nh : 0.0f; edge = edge < 0.0f ? 0.0f : (edge > 1.0f ? 1.0f : edge);
        const float nh4 = nh * nh * nh * nh, nh16 = nh4 * nh4 * nh4 * nh4;
        shine[i] = (0.38f * nh16 + 0.14f * edge * edge * edge + 0.05f * sky) * brightness;
    }
    rlBegin(RL_TRIANGLES);
    for (int i = 0; i < m->tris; ++i) {
        const uint16_t *t = m->tri[i];
        const Vector3 a = world[t[0]], b = world[t[1]], c = world[t[2]];
        if (VDot(VCross(VSub(b, a), VSub(c, a)), VSub(a, eye)) >= 0.0f) continue;     // faces away
        rlCheckRenderBatchLimit(3);
        const uint8_t *mat = VM_GUN_COLOUR[t[3]];
        const float gloss = 255.0f * ((float)mat[3] / 255.0f + 0.3f) * (1.0f - (float)mat[4] / 255.0f);
        for (int k = 0; k < 3; ++k) {
            float rgb[3];
            for (int c2 = 0; c2 < 3; ++c2) { rgb[c2] = (float)mat[c2] * light[t[k]] + gloss * shine[t[k]]; if (rgb[c2] > 255.0f) rgb[c2] = 255.0f; }
            rlColor4ub((unsigned char)rgb[0], (unsigned char)rgb[1], (unsigned char)rgb[2], 255);
            rlVertex3f(world[t[k]].x, world[t[k]].y, world[t[k]].z);
        }
    }
    rlEnd();
}

void VmModel_DrawFloorGun(int mesh, Vector3 centre, float yaw, Vector3 lightDir, float brightness, Vector3 eye)
{
    if (mesh != VM_GUN_AK && mesh != VM_GUN_DEAGLE) return;
    // The middle of the gun and the part that goes with it (the next mesh: magazine or slide), in gun space.
    int lo[3] = { 32767, 32767, 32767 }, hi[3] = { -32768, -32768, -32768 };
    for (int k = mesh; k <= mesh + 1; ++k)
        for (int i = 0; i < VM_MESH[k].verts; ++i) {
            const int at[3] = { VM_MESH[k].vert[i].x, VM_MESH[k].vert[i].y, VM_MESH[k].vert[i].z };
            for (int a = 0; a < 3; ++a) { if (at[a] < lo[a]) lo[a] = at[a]; if (at[a] > hi[a]) hi[a] = at[a]; }
        }
    const float half = 0.5f * UNIT;
    VmGunPlace g = { .mesh = mesh, .forward = V(cosf(yaw), 0.0f, sinf(yaw)), .up = V(0, 1, 0) };
    g.right = VCross(g.forward, g.up);                    // as a camera's: the gun is not mirrored
    g.origin = VSub(centre, VAdd(VAdd(VMul(g.right, (float)(lo[0] + hi[0]) * half), VMul(g.up, (float)(lo[1] + hi[1]) * half)), VMul(g.forward, (float)(lo[2] + hi[2]) * half)));
    VmModel_DrawGun(&g, lightDir, brightness, eye);
    g.mesh = mesh + 1;
    VmModel_DrawGun(&g, lightDir, brightness, eye);
}
