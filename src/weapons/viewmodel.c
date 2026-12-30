// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "viewmodel.h and viewmodel.c"
// ============================================================================
#include "viewmodel.h"

#include <math.h>
#include <string.h>

#include "rlgl.h"
#include "vm_holds.h"
#include "../ui/view_clip.h"

static Vector3 V(float x, float y, float z) { return (Vector3){ x, y, z }; }
static Vector3 VAdd(Vector3 a, Vector3 b) { return V(a.x + b.x, a.y + b.y, a.z + b.z); }
static Vector3 VSub(Vector3 a, Vector3 b) { return V(a.x - b.x, a.y - b.y, a.z - b.z); }
static Vector3 VMul(Vector3 a, float s) { return V(a.x * s, a.y * s, a.z * s); }
static Vector3 Lerp3(Vector3 a, Vector3 b, float t) { return V(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t); }
static Vector3 VUnit(Vector3 a) { const float l = sqrtf(a.x * a.x + a.y * a.y + a.z * a.z); return l > 1e-6f ? VMul(a, 1.0f / l) : V(0, 0, 1); }
static float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
static float Smooth(float t) { t = Clamp01(t); return t * t * (3.0f - 2.0f * t); }
static float Ramp(float f, float from, float to) { return Smooth((f - from) / (to - from)); }
static float Bump(float f, float from, float to) { const float u = (f - from) / (to - from); return u > 0.0f && u < 1.0f ? sinf(3.14159265f * u) : 0.0f; }

// What is still built from parts: the pipe, the shotgun and the muzzle flashes.
static const Color VM_STEEL  = { 118, 122, 130, 255 };
static const Color VM_TAPE   = { 30, 30, 34, 255 };
static const Color VM_RED    = { 170, 30, 30, 255 };
static const Color VM_DARK   = { 74, 78, 90, 255 };
static const Color VM_WOOD   = { 78, 58, 44, 255 };
static const Color VM_FLASH  = { 255, 238, 150, 255 };

#define HANDS_FOV     75.0f       // the pack's own camera: the bare hands and the pipe are seen as their animator saw them

// ---- The view's own space: x right, y up, z forward, the eye at the origin -----------------------------
// roll turns the whole picture about the view's centre line (the aimed gun's sway to the side).
typedef struct { const AimFrame *cam; float rollSin, rollCos; } Frame;

static Vector3 World(const Frame *f, Vector3 p)
{
    const float x = p.x * f->rollCos - p.y * f->rollSin, y = p.x * f->rollSin + p.y * f->rollCos;
    const AimFrame *c = f->cam;
    return V(c->eye.x + c->right.x * x + c->up.x * y + c->forward.x * p.z,
             c->eye.y + c->right.y * x + c->up.y * y + c->forward.y * p.z,
             c->eye.z + c->right.z * x + c->up.z * y + c->forward.z * p.z);
}
static Vector3 WorldDir(const Frame *f, Vector3 d) { return VSub(World(f, d), World(f, V(0, 0, 0))); }

// Where something's own space sits in the view: a place and three turns (muzzle up, to the right, top to the right).
typedef struct { Vector3 pos; float pitch, yaw, roll; } Place;

static Vector3 Turned(const Place *p, Vector3 v)
{
    float c = cosf(p->roll), s = sinf(p->roll);
    v = V(v.x * c + v.y * s, -v.x * s + v.y * c, v.z);
    c = cosf(p->pitch); s = sinf(p->pitch);
    v = V(v.x, v.y * c + v.z * s, -v.y * s + v.z * c);
    c = cosf(p->yaw); s = sinf(p->yaw);
    return V(v.x * c + v.z * s, v.y, -v.x * s + v.z * c);
}
static Vector3 ViewOf(const Place *p, Vector3 local) { return VAdd(p->pos, Turned(p, local)); }
static Vector3 WorldOf(const Frame *f, const Place *p, Vector3 local) { return World(f, ViewOf(p, local)); }
static Vector3 DirOf(const Frame *f, const Place *p, Vector3 d) { return WorldDir(f, Turned(p, d)); }

// The tip and middle of the pipe in the last pose built.
static Vector3 g_pipeTip, g_pipeMid;
static bool    g_pipeInHand = false;

// ---- The arms ------------------------------------------------------------------------------------------
static const Vector3 SHOULDER_R = {  0.210f, -0.360f, 0.000f };      // for the arms on a gun: off screen, low
static const Vector3 ELBOW_OUT  = { 0.700f, -1.000f, -0.100f };
static const Vector3 ELBOW_AIM  = { 0.950f, -0.420f, -0.220f };      // aimed, the gun arm's elbow flares out, or the wrist is bent past what a wrist can

static VmArmPlace *NewArm(VmScene *scene, VmSide side)
{
    VmArmPlace *a = &scene->arm[scene->arms < 2 ? scene->arms++ : 1];
    a->side = side;
    return a;
}

// Fingers from a clip, then the arm reaching so the hand holds grip (world).
static void GunArm(const Frame *f, VmScene *scene, VmSide side, const VmHold *hold, Vector3 shoulder, Vector3 grip, const Place *gun, float trigger, Vector3 elbow)
{
    VmArmPlace *a = NewArm(scene, side);
    const float sx = side == VM_RIGHT ? 1.0f : -1.0f;
    VmArm_Rest(&a->pose, World(f, shoulder), 0.95f);
    VmArm_Fingers(&a->pose, side, hold->clip, 0.0f, 0x1f, 1.0f);
    if (hold->open > 0.0f) VmArm_Fingers(&a->pose, side, hold->clip, 0.0f, 0x1f, -hold->open);
    if (side == VM_RIGHT) {                  // the index lies along the trigger, and closes on it as the gun fires
        VmArm_Fingers(&a->pose, side, VM_POSE_FINGER_GUN, 0.0f, 1u << VM_INDEX, 1.0f);
        VmArm_Fingers(&a->pose, side, hold->clip, 0.0f, 1u << VM_INDEX, 0.45f + 0.35f * Clamp01(trigger));
    }
    const VmReach reach = { grip, DirOf(f, gun, hold->finger), DirOf(f, gun, hold->across), WorldDir(f, V(elbow.x * sx, elbow.y, elbow.z)) };
    VmArm_Reach(&a->pose, side, &reach);
}

// The bare hands and the pipe: both arms play the pack's clips. A swing or punch is stretched so its strike lands when the
// blow does, and eases out of and back into the idle so nothing snaps.
typedef struct { VmClip clip; float from, strike; } Strike;      // the part of the clip used starts at from; the blow is at strike
// (a jab's first quarter is a slow draw back the game has no time for: squeezed in, the arm jumped)
static const Strike PUNCH_R = { VM_POSE_JAB_R, 0.24f, 0.50f }, PUNCH_L = { VM_POSE_JAB_L, 0.24f, 0.50f };
static const Strike COMBO[VM_COMBO_STRIKES] = {
    { VM_POSE_SLASH, 0.00f, 0.52f },      // across
    { VM_POSE_STAB,  0.00f, 0.44f },      // straight in
    { VM_POSE_SLASH, 0.00f, 0.52f },      // the finisher: the same cut brought round to come down from above (FINISHER_ROLL)
};
#define FINISHER_ROLL   1.05f      // radians the third strike is turned about the line of sight
// The pack's cut drops out under the screen just after it connects: the first and third strikes are lifted (and pushed out)
// around the blow so it and the follow-through are seen.
static const Vector3 CUT_LIFT = { 0.0f, 0.070f, 0.050f }, FINISHER_LIFT = { 0.0f, 0.140f, 0.110f };
#define BLEND_IN        0.15f      // of a swing: from the idle into the clip
#define BLEND_IN_PUNCH  0.30f
#define BLEND_OUT       0.22f      // and back

static void ClipArms(const Frame *f, VmScene *scene, const Arsenal *a, const WeaponDef *def, float t, float p, int combo)
{
    const bool melee = def->kind == WEAPON_KIND_MELEE;
    const VmClip idle = melee ? VM_POSE_KNIFE_IDLE : VM_POSE_GUARD_IDLE, draw = melee ? VM_POSE_KNIFE_DRAW : VM_POSE_GUARD_DRAW;
    const VmView view = { f->cam->eye, f->cam->right, f->cam->up, f->cam->forward };
    const Strike *s = !melee ? (a->lastPunchHand == 0 ? &PUNCH_R : &PUNCH_L) : &COMBO[combo % VM_COMBO_STRIKES];

    scene->clip = idle; scene->clipSeconds = fmodf(t, VmClip_Seconds(idle));
    float in = 1.0f;
    if (p >= 0.0f) {
        const float w = Clamp01(def->windup / def->duration);
        const float u = p <= w && w > 0.0f ? s->from + (s->strike - s->from) * p / w : s->strike + (1.0f - s->strike) * (p - w) / (1.0f - w + 1e-6f);
        scene->clip = s->clip; scene->clipSeconds = Clamp01(u) * VmClip_Seconds(s->clip);
        in = Ramp(p, 0.0f, melee ? BLEND_IN : BLEND_IN_PUNCH) * (1.0f - Ramp(p, 1.0f - BLEND_OUT, 1.0f));
    } else if (a->equipT < 1.0f) {
        scene->clip = draw; scene->clipSeconds = Clamp01(a->equipT) * VmClip_Seconds(draw);
        in = 1.0f - Ramp(a->equipT, 0.70f, 1.0f);
    }

    for (int side = 0; side < 2; ++side) {
        VmArmPlace *arm = NewArm(scene, (VmSide)side);
        VmArm_Clip(&arm->pose, (VmSide)side, idle, fmodf(t, VmClip_Seconds(idle)), true, &view);
        if (scene->clip != idle) {
            VmArmPose action;
            VmArm_Clip(&action, (VmSide)side, scene->clip, scene->clipSeconds, false, &view);
            VmArm_Blend(&arm->pose, &action, in);
        }
        const int strike = combo % VM_COMBO_STRIKES;
        if (melee && p >= 0.0f && strike != 1) {
            const bool finisher = strike == VM_COMBO_STRIKES - 1;
            const Vector3 lift = WorldDir(f, VMul(finisher ? FINISHER_LIFT : CUT_LIFT, Bump(p, 0.25f, 0.95f)));
            VmArm_Move(&arm->pose, World(f, V(0.0f, -0.05f, 0.45f)), WorldDir(f, V(0, 0, 1)), finisher ? FINISHER_ROLL * Bump(p, 0.0f, 1.0f) : 0.0f, lift);
        }
    }
}

// The motion layer on arms that play clips: each arm moves as one stiff piece about a point below the middle of the view.
static void MoveArms(const Frame *f, VmScene *scene, const VmOffset *o)
{
    const Vector3 pivot = World(f, V(0.0f, -0.25f, 0.15f)), shift = WorldDir(f, o->shift);
    for (int i = 0; i < scene->arms; ++i) {
        VmArmPose *p = &scene->arm[i].pose;
        VmArm_Move(p, pivot, WorldDir(f, V(0, 0, 1)), -o->roll, V(0, 0, 0));        // about forward, positive is top to the left
        VmArm_Move(p, pivot, f->cam->right, o->pitch * 0.6f, V(0, 0, 0));
        VmArm_Move(p, pivot, f->cam->up, -o->yaw * 0.6f, shift);
    }
}

// The pipe in the right hand: through the fist, out on the index finger's side.
#define PIPE_BELOW   0.09f
#define PIPE_ABOVE   0.50f
static void AddPipe(const Frame *f, VmScene *scene)
{
    if (scene->arms < 1) return;
    const VmArmPose *arm = &scene->arm[0].pose;
    Vector3 j[VM_ARM_BONES];
    VmArm_Joints(arm, VM_RIGHT, j);
    const Vector3 grip = VmArm_GripPoint(arm, VM_RIGHT);
    const Vector3 axis = VUnit(VSub(j[VmArm_FingerBone(VM_INDEX, 0)], j[VmArm_FingerBone(VM_LITTLE, 0)]));
    #define AT(d) VAdd(grip, VMul(axis, (d)))
    PartList *list = &scene->parts;
    PartList_Add(list, Part_Cyl(AT(-PIPE_BELOW), AT(PIPE_ABOVE), 0.019f, 0.022f, 8, VM_STEEL));
    PartList_Add(list, Part_Blob(AT(PIPE_ABOVE), AT(PIPE_ABOVE + 0.018f), 0.022f, 1.0f, f->cam->up, VM_STEEL));
    PartList_Add(list, Part_Cyl(AT(-0.065f), AT(0.070f), 0.023f, 0.023f, 8, VM_TAPE));
    PartList_Add(list, Part_Cyl(AT(0.385f), AT(0.420f), 0.026f, 0.026f, 8, VM_RED));
    g_pipeTip = AT(PIPE_ABOVE + 0.018f);
    g_pipeMid = AT(PIPE_ABOVE * 0.45f);
    g_pipeInHand = true;
    #undef AT
}

// ---- Guns ----------------------------------------------------------------------------------------------
static void AddGunMesh(const Frame *f, VmScene *scene, const Place *gun, int mesh, Vector3 shift)
{
    if (scene->guns >= 2) return;
    VmGunPlace *g = &scene->gun[scene->guns++];
    g->mesh = mesh;
    g->origin = WorldOf(f, gun, shift);
    g->right = DirOf(f, gun, V(1, 0, 0));
    g->up = DirOf(f, gun, V(0, 1, 0));
    g->forward = DirOf(f, gun, V(0, 0, 1));
}

// The pump-action shotgun (it has no model yet), in gun space. No stock: it would be against the lens. The pump slides back and
// forward by pump metres.
static void AddShotgun(const Frame *f, VmScene *scene, const Place *gun, float pump)
{
    #define P(x, y, z) WorldOf(f, gun, V((x), (y), (z)))
    const Vector3 up = DirOf(f, gun, V(0, 1, 0));
    PartList *list = &scene->parts;
    PartList_Add(list, Part_Box(P(0, 0.045f, 0.015f), P(0, -0.045f, -0.015f), 0.022f, 0.026f, up, VM_WOOD));      // grip
    PartList_Add(list, Part_Box(P(0, 0.095f, -0.085f), P(0, 0.095f, 0.175f), 0.028f, 0.032f, up, VM_DARK));       // receiver
    PartList_Add(list, Part_Cyl(P(0, 0.100f, 0.175f), P(0, 0.100f, 0.555f), 0.0135f, 0.0135f, 8, VM_STEEL));      // barrel
    PartList_Add(list, Part_Cyl(P(0, 0.100f, 0.555f), P(0, 0.100f, 0.585f), 0.0165f, 0.0165f, 8, VM_TAPE));       // muzzle
    PartList_Add(list, Part_Cyl(P(0, 0.057f, 0.175f), P(0, 0.057f, 0.475f), 0.0125f, 0.0125f, 8, VM_DARK));       // magazine tube
    PartList_Add(list, Part_Box(P(0, 0.055f, 0.275f + pump), P(0, 0.055f, 0.475f + pump), 0.025f, 0.027f, up, VM_WOOD));   // pump
    PartList_Add(list, Part_Box(P(0, 0.127f, 0.515f), P(0, 0.127f, 0.530f), 0.004f, 0.006f, up, VM_STEEL));       // bead sight
    PartList_Add(list, Part_Box(P(0, 0.048f, 0.010f), P(0, 0.030f, 0.095f), 0.006f, 0.004f, up, VM_DARK));        // trigger guard
    #undef P
}
static const Vector3 SHOTGUN_BEAD = { 0.0f, 0.127f, 0.522f }, SHOTGUN_MUZZLE = { 0.0f, 0.100f, 0.585f };

// The muzzle flash at a muzzle (gun space): a cone forward and a cross, turned and sized differently for every shot.
static void AddFlash(const Frame *f, VmScene *scene, const Place *gun, float flash, Vector3 muzzle, float size, int shot)
{
    if (flash <= 0.3f) return;
    const float turn = VmMotion_ShotNoise(shot, 4) * 1.57f, grow = 1.0f + 0.30f * VmMotion_ShotNoise(shot, 5);
    const float s = (0.4f + 0.6f * flash) * size * grow;
    const Vector3 r = V(cosf(turn), sinf(turn), 0.0f), u = V(-sinf(turn), cosf(turn), 0.0f);
    #define P(v) WorldOf(f, gun, (v))
    const Vector3 at = VAdd(muzzle, V(0, 0, 0.012f)), up = DirOf(f, gun, V(0, 1, 0));
    PartList *list = &scene->parts;
    PartList_Add(list, Part_Cyl(P(muzzle), P(VAdd(muzzle, V(0, 0, 0.17f * s))), 0.036f * s, 0.004f, 6, VM_FLASH));
    PartList_Add(list, Part_Box(P(VAdd(at, VMul(r, -0.085f * s))), P(VAdd(at, VMul(r, 0.085f * s))), 0.006f, 0.006f, up, VM_FLASH));
    PartList_Add(list, Part_Box(P(VAdd(at, VMul(u, -0.055f * s))), P(VAdd(at, VMul(u, 0.055f * s))), 0.006f, 0.006f, up, VM_FLASH));
    #undef P
}

// A reload, f of the way through (0..1): where the other hand is (gun space), how the gun is turned for it, how far the
// magazine is out and the pistol's slide back. w eases the whole thing in and out.
typedef struct { Vector3 hand, mag; Vector3 shift; float pitch, roll, slide; } Reload;

static Reload ReloadPose(WeaponId weapon, float f, float w, Vector3 support, float pump)
{
    Reload r = { support, V(0, 0, 0), V(0, 0, 0), 0.0f, 0.0f, 0.0f };
    if (w <= 0.0f) return r;
    Vector3 h = support;
    if (weapon == WEAPON_SHOTGUN) {                        // one shell: from the belt up to the port, push it home, back for the next
        const Vector3 belt = V(-0.060f, -0.200f, 0.020f), port = V(-0.015f, 0.030f, 0.110f);
        (void)pump;
        h = Lerp3(belt, port, Ramp(f, 0.04f, 0.50f));
        h = VAdd(h, V(0.0f, 0.030f * Bump(f, 0.50f, 0.68f), 0.028f * Bump(f, 0.50f, 0.68f)));
        h = Lerp3(h, belt, Ramp(f, 0.64f, 0.98f));
        r.shift = V(-0.030f, 0.012f, 0.0f);
        r.pitch = 0.10f + 0.04f * Bump(f, 0.50f, 0.68f);
        r.roll = -0.35f;
    } else {                                                // a magazine: take it out, bring one, seat it, work the action
        const int mesh = weapon == WEAPON_RIFLE ? VM_GUN_AK : VM_GUN_DEAGLE;
        const Vector3 mag = VmGun_Point(mesh, VM_POINT_MAG);
        const float out = Ramp(f, 0.22f, 0.36f) - Ramp(f, 0.44f, 0.60f);
        h = Lerp3(support, mag, Ramp(f, 0.04f, 0.20f));
        h = VAdd(h, V(-0.040f * out, -0.240f * out, -0.040f * out));
        if (f > 0.20f && f < 0.62f) r.mag = V(-0.040f * out, -0.240f * out, -0.040f * out);
        const Vector3 action = weapon == WEAPON_RIFLE ? V(0.030f, 0.115f, 0.110f) : V(0.0f, 0.118f, 0.030f);
        const float pull = Ramp(f, 0.80f, 0.86f) - Ramp(f, 0.88f, 0.90f);
        h = Lerp3(h, action, Ramp(f, 0.68f, 0.79f));
        h.z -= 0.060f * pull;
        if (weapon == WEAPON_PISTOL) r.slide = 0.040f * pull;
        h = Lerp3(h, support, Ramp(f, 0.89f, 1.00f));
        r.shift = V(-0.045f, 0.020f, -0.010f);
        r.pitch = 0.20f + 0.09f * Bump(f, 0.60f, 0.70f) + 0.07f * Bump(f, 0.85f, 0.94f);      // the jolts: seated, and the action
        r.roll = -0.45f * (1.0f - 0.6f * Ramp(f, 0.66f, 0.80f));
    }
    r.hand = Lerp3(support, h, w);
    r.mag = VMul(r.mag, w);
    r.shift = VMul(r.shift, w);
    r.pitch *= w; r.roll *= w; r.slide *= w;
    return r;
}

static void Gun(const Frame *f, VmScene *scene, const Arsenal *a, float p, float ads, const VmOffset *o, int shots, float reloadAt)
{
    const VmWeaponHold *hold = &VM_HOLD[a->current];
    const bool rifle = a->current == WEAPON_RIFLE, shotgun = a->current == WEAPON_SHOTGUN, pistol = a->current == WEAPON_PISTOL;

    float pump = 0.0f;
    if (shotgun && p >= 0.0f) pump = -0.13f * sinf(3.14159265f * Clamp01((p - 0.25f) / 0.60f));     // the stroke after the shot

    // Aimed, the gun is square to the view with the top of its front sight on the centre line.
    const Vector3 sight = shotgun ? SHOTGUN_BEAD : VmGun_Point(rifle ? VM_GUN_AK : VM_GUN_DEAGLE, VM_POINT_SIGHT);
    Place gun = { Lerp3(hold->hip, V(-sight.x, -sight.y, hold->adsGrip), ads), 0.0f, hold->yaw * (1.0f - ads), hold->roll * (1.0f - ads) };

    Vector3 support = hold->left.grip;
    if (rifle) support = VAdd(support, VmGun_Point(VM_GUN_AK, VM_POINT_HAND));
    const Reload re = ReloadPose(a->current, reloadAt, Smooth(a->reloadBlend), support, pump);
    if (a->reloadBlend <= 0.0f && shotgun) support.z += pump;
    const Vector3 other = a->reloadBlend > 0.0f ? re.hand : support;
    gun.pos = VAdd(gun.pos, re.shift);
    gun.pitch += re.pitch;
    gun.roll += re.roll;

    // Raising it: up from below, a little past, and settle.
    const float e = Clamp01(a->equipT), past = e - 1.0f, raise = 1.0f - (1.0f + past * past * (2.7f * past + 1.7f));
    gun.pos.y -= 0.30f * raise;
    gun.pitch -= 0.60f * raise;
    gun.roll += 0.35f * raise;

    // The motion layer. It turns the gun about its grip at the hip and about its front sight when aimed, so aimed fire does not
    // throw the sights off the screen.
    const Vector3 pivot = VMul(sight, ads);
    const Vector3 before = ViewOf(&gun, pivot);
    gun.pitch += o->pitch; gun.yaw += o->yaw; gun.roll += o->roll;
    const Vector3 after = ViewOf(&gun, pivot);
    gun.pos = VAdd(gun.pos, VAdd(VSub(before, after), o->shift));

    GunArm(f, scene, VM_RIGHT, &hold->right, VAdd(SHOULDER_R, o->elbow), WorldOf(f, &gun, hold->right.grip), &gun, a->recoil, Lerp3(ELBOW_OUT, ELBOW_AIM, ads));
    GunArm(f, scene, VM_LEFT, &hold->left, VAdd(hold->shoulderL, o->elbow), WorldOf(f, &gun, other), &gun, 0.0f, ELBOW_OUT);

    const Vector3 slide = V(0.0f, 0.0f, -(o->slide + re.slide));
    if (pistol) { AddGunMesh(f, scene, &gun, VM_GUN_DEAGLE, V(0, 0, 0)); AddGunMesh(f, scene, &gun, VM_GUN_DEAGLE_SLIDE, slide); }
    if (rifle)  { AddGunMesh(f, scene, &gun, VM_GUN_AK, V(0, 0, 0)); AddGunMesh(f, scene, &gun, VM_GUN_AK_MAG, re.mag); }
    if (shotgun) AddShotgun(f, scene, &gun, pump);
    AddFlash(f, scene, &gun, a->flash, shotgun ? SHOTGUN_MUZZLE : VmGun_Point(rifle ? VM_GUN_AK : VM_GUN_DEAGLE, VM_POINT_MUZZLE), shotgun ? 1.6f : 1.0f, shots);
}

#define ADS_STRAFE_TILT       0.08f      // radians (4.6 degrees) the aimed gun tilts at a full strafe
#define VIEWMODEL_STRAFE_EASE_SECS 0.10f // the tilt's time to follow the move

float Viewmodel_StrafeTilt(float strafe01, float ads01)
{
    if (strafe01 > 1.0f) strafe01 = 1.0f;
    if (strafe01 < -1.0f) strafe01 = -1.0f;
    return -strafe01 * ADS_STRAFE_TILT * Clamp01(ads01);     // moving right (positive): the roll is negative, the top of the gun leans right
}

float Viewmodel_StrafeSwayStep(float current, float target, float dt)
{
    if (target > 1.0f) target = 1.0f;
    if (target < -1.0f) target = -1.0f;
    if (dt <= 0.0f) return current;
    return current + (target - current) * (1.0f - expf(-dt / VIEWMODEL_STRAFE_EASE_SECS));
}

static VmKind KindOf(WeaponId w)
{
    return w == WEAPON_PIPE ? VM_KIND_MELEE : (w == WEAPON_PISTOL ? VM_KIND_PISTOL : (w == WEAPON_SHOTGUN ? VM_KIND_SHOTGUN : (w == WEAPON_RIFLE ? VM_KIND_RIFLE : VM_KIND_BARE)));
}

void Viewmodel_Build(VmScene *out, const Arsenal *a, const AimFrame *cam, float walk01, float t)
{
    Viewmodel_BuildAimed(out, a, cam, walk01, t, 0.0f);
}

void Viewmodel_BuildAimed(VmScene *out, const Arsenal *a, const AimFrame *cam, float walk01, float t, float ads01)
{
    Viewmodel_BuildAimedSway(out, a, cam, walk01, t, ads01, 0.0f);
}

void Viewmodel_BuildAimedSway(VmScene *out, const Arsenal *a, const AimFrame *cam, float walk01, float t, float ads01, float strafe01)
{
    Viewmodel_BuildMoving(out, a, cam, walk01, t, ads01, strafe01, NULL);
}

void Viewmodel_BuildMoving(VmScene *out, const Arsenal *a, const AimFrame *cam, float walk01, float t, float ads01, float strafe01, const VmMotion *motion)
{
    (void)walk01;                                            // the walk reaches the hands through the motion layer
    PartList_Clear(&out->parts);
    out->arms = out->guns = 0;
    out->clip = VM_POSE_GUARD_IDLE;
    out->clipSeconds = 0.0f;
    g_pipeInHand = false;
    const WeaponDef *def = Weapon_Def(a->current);
    const float p = a->attackT >= 0.0f ? Clamp01(a->attackT / def->duration) : -1.0f;
    const bool gun = def->kind == WEAPON_KIND_GUN;
    const float ads = gun ? Clamp01(ads01) : 0.0f;                       // only guns have sights
    const float roll = Viewmodel_StrafeTilt(strafe01, ads);              // 0 at the hip and for what has no sights
    const Frame f = { cam, sinf(roll), cosf(roll) };
    VmOffset o;
    memset(&o, 0, sizeof o);
    if (motion) o = VmMotion_Offset(motion, ads);
    out->fov = gun ? VM_HOLD[a->current].fov : HANDS_FOV;

    // while a reload is dropped or done the pose eases out from where it was, not from its start
    const float reloadAt = a->reloading || !motion ? Arsenal_ReloadFraction(a) : motion->reloadAt;
    if (gun) Gun(&f, out, a, p, ads, &o, motion ? motion->shots : 0, reloadAt);
    else {
        ClipArms(&f, out, a, def, t, p, motion ? motion->combo : 0);
        MoveArms(&f, out, &o);
        if (def->kind == WEAPON_KIND_MELEE) AddPipe(&f, out);
    }
}

void Viewmodel_DrawScene(const VmScene *scene, const AimFrame *cam, Vector3 lightDir, float brightness)
{
    for (int i = 0; i < scene->arms; ++i) VmModel_DrawArm(&scene->arm[i].pose, scene->arm[i].side, lightDir, brightness);
    for (int i = 0; i < scene->guns; ++i) VmModel_DrawGun(&scene->gun[i], lightDir, brightness, cam->eye);
    Parts_SetBrightness(brightness);
    PartList_Draw(&scene->parts, lightDir);
    Parts_SetBrightness(1.0f);
    rlDrawRenderBatchActive();
}

bool Viewmodel_PipePoints(Vector3 *tip, Vector3 *mid)
{
    if (!g_pipeInHand) return false;
    if (tip) *tip = g_pipeTip;
    if (mid) *mid = g_pipeMid;
    return true;
}

// ---- The slash trail ------------------------------------------------------------------------------
// Samples of the pipe's tip and middle, stored relative to the camera so the trail follows the view
// while the player turns, and drawn as a ribbon that fades out.
#define TRAIL_MAX     16
#define TRAIL_LIFE    0.20f
typedef struct { float time; Vector3 tip, mid; } TrailSample;   // camera space: x right, y up, z forward
static TrailSample g_trail[TRAIL_MAX];
static int g_trailN = 0;

static Vector3 ToCam(const AimFrame *c, Vector3 w)
{
    const Vector3 d = V(w.x - c->eye.x, w.y - c->eye.y, w.z - c->eye.z);
    return V(d.x * c->right.x + d.y * c->right.y + d.z * c->right.z,
             d.x * c->up.x + d.y * c->up.y + d.z * c->up.z,
             d.x * c->forward.x + d.y * c->forward.y + d.z * c->forward.z);
}

static Vector3 FromCam(const AimFrame *c, Vector3 v)
{
    return V(c->eye.x + c->right.x * v.x + c->up.x * v.y + c->forward.x * v.z,
             c->eye.y + c->right.y * v.x + c->up.y * v.y + c->forward.y * v.z,
             c->eye.z + c->right.z * v.x + c->up.z * v.y + c->forward.z * v.z);
}

static void TrailRecord(const AimFrame *cam, float timeSecs)
{
    Vector3 tip, mid;
    if (!Viewmodel_PipePoints(&tip, &mid)) return;
    if (g_trailN == TRAIL_MAX) { for (int i = 1; i < TRAIL_MAX; ++i) g_trail[i - 1] = g_trail[i]; --g_trailN; }
    g_trail[g_trailN++] = (TrailSample){ timeSecs, ToCam(cam, tip), ToCam(cam, mid) };
}

static void TrailDraw(const AimFrame *cam, float timeSecs)
{
    // Drop what has faded.
    int keep = 0;
    for (int i = 0; i < g_trailN; ++i)
        if (timeSecs - g_trail[i].time < TRAIL_LIFE && timeSecs >= g_trail[i].time) g_trail[keep++] = g_trail[i];
    g_trailN = keep;
    if (g_trailN < 2) return;

    rlDisableDepthMask();
    for (int i = 0; i + 1 < g_trailN; ++i) {
        const TrailSample *s0 = &g_trail[i], *s1 = &g_trail[i + 1];
        const float a0 = 1.0f - (timeSecs - s0->time) / TRAIL_LIFE, a1 = 1.0f - (timeSecs - s1->time) / TRAIL_LIFE;
        const Vector3 w[4] = { FromCam(cam, s0->tip), FromCam(cam, s1->tip), FromCam(cam, s1->mid), FromCam(cam, s0->mid) };
        const float al[4] = { a0, a1, a1 * 0.25f, a0 * 0.25f };   // bright at the tip, gone toward the grip
        if (rlCheckRenderBatchLimit(8)) rlDrawRenderBatchActive();
        rlBegin(RL_QUADS);
        for (int k = 0; k < 4; ++k) { rlColor4ub(235, 238, 255, (unsigned char)(150.0f * al[k] * al[k])); rlVertex3f(w[k].x, w[k].y, w[k].z); }
        // The same quad again facing the other way, so it shows whichever side the camera sees.
        for (int k = 3; k >= 0; --k) { rlColor4ub(235, 238, 255, (unsigned char)(150.0f * al[k] * al[k])); rlVertex3f(w[k].x, w[k].y, w[k].z); }
        rlEnd();
    }
    rlDrawRenderBatchActive();
    rlEnableDepthMask();
}

// ---- The motion state of the one pair of hands on screen ----------------------------------------------
static struct {
    VmMotion m; bool ready; float time; Vector3 forward, right, eye;
    float kickPitch, kickYaw, turnedPitch, turnedYaw;      // the camera jolt handed out, and how much of it has been seen
} g_hands;

// Steps the motion from how the view moved since the last frame: how far it turned, how fast it is falling.
static const VmMotion *StepMotion(const Arsenal *a, const AimFrame *cam, float walk01, float t, float ads01)
{
    const float dt = t - g_hands.time;
    if (!g_hands.ready || dt < 0.0f || dt > 0.5f) {
        VmMotion_Reset(&g_hands.m);
        g_hands.ready = true;
        g_hands.forward = cam->forward; g_hands.right = cam->right; g_hands.eye = cam->eye;
        g_hands.kickPitch = g_hands.kickYaw = g_hands.turnedPitch = g_hands.turnedYaw = 0.0f;
    }
    VmMotionIn in = { 0 };
    in.dt = dt > 0.0f && dt <= 0.5f ? dt : 0.0f;
    in.kind = KindOf(a->current);
    in.flash = a->flash;
    in.attackT = a->attackT;
    in.walk01 = walk01;
    in.ads = ads01;
    in.reloading = a->reloading;
    in.reloadFraction = Arsenal_ReloadFraction(a);
    const float side = cam->forward.x * g_hands.right.x + cam->forward.y * g_hands.right.y + cam->forward.z * g_hands.right.z;
    const float ahead = cam->forward.x * g_hands.forward.x + cam->forward.y * g_hands.forward.y + cam->forward.z * g_hands.forward.z;
    in.lookYaw = atan2f(side, ahead);
    in.lookPitch = asinf(cam->forward.y > 1.0f ? 1.0f : (cam->forward.y < -1.0f ? -1.0f : cam->forward.y))
                 - asinf(g_hands.forward.y > 1.0f ? 1.0f : (g_hands.forward.y < -1.0f ? -1.0f : g_hands.forward.y));
    // the camera's own jolt is not the player turning
    in.lookYaw -= g_hands.kickYaw - g_hands.turnedYaw;
    in.lookPitch -= g_hands.kickPitch - g_hands.turnedPitch;
    g_hands.turnedYaw = g_hands.kickYaw; g_hands.turnedPitch = g_hands.kickPitch;
    const float drop = g_hands.eye.y - cam->eye.y;
    in.fallSpeed = in.dt > 0.0f && fabsf(drop) < 1.5f && drop > 0.0f ? drop / in.dt : 0.0f;       // a jump of the eye is a teleport
    VmMotion_Step(&g_hands.m, &in);
    g_hands.time = t; g_hands.forward = cam->forward; g_hands.right = cam->right; g_hands.eye = cam->eye;
    return &g_hands.m;
}

void Viewmodel_CameraKick(float timeSecs, float *pitch, float *yaw)
{
    *pitch = *yaw = 0.0f;
    if (g_hands.ready && timeSecs - g_hands.time < 0.2f) VmMotion_CameraKick(&g_hands.m, pitch, yaw);     // not once the hands are gone
    g_hands.kickPitch = *pitch; g_hands.kickYaw = *yaw;
}

void Viewmodel_Draw(const Arsenal *a, const AimFrame *cam, float walk01, float t, float brightness)
{
    Viewmodel_DrawAimed(a, cam, walk01, t, brightness, 0.0f);
}

void Viewmodel_DrawAimed(const Arsenal *a, const AimFrame *cam, float walk01, float t, float brightness, float ads01)
{
    Viewmodel_DrawAimedSway(a, cam, walk01, t, brightness, ads01, 0.0f);
}

void Viewmodel_DrawAimedSway(const Arsenal *a, const AimFrame *cam, float walk01, float t, float brightness, float ads01, float strafe01)
{
    static VmScene scene;
    const VmMotion *motion = StepMotion(a, cam, walk01, t, ads01);
    Viewmodel_BuildMoving(&scene, a, cam, walk01, t, ads01, strafe01, motion);

    // Light from above and to the left of the camera, in world space.
    const Vector3 light = V(-0.40f * cam->right.x + 0.80f * cam->up.x - 0.45f * cam->forward.x,
                            -0.40f * cam->right.y + 0.80f * cam->up.y - 0.45f * cam->forward.y,
                            -0.40f * cam->right.z + 0.80f * cam->up.z - 0.45f * cam->forward.z);

    // A fresh depth buffer, a depth range made for things half a metre from the eye, and the hands' own field of view.
    ViewClip_ClearDepth();
    ViewClip_ReapplyFov(scene.fov, HANDS_NEAR, HANDS_FAR);

    // The torch of the muzzle flash lights the hands; otherwise they take the light of the place.
    float b = brightness;
    if (a->flash > 0.0f && b < 0.55f + 0.45f * a->flash) b = 0.55f + 0.45f * a->flash;
    Viewmodel_DrawScene(&scene, cam, light, 0.22f + 0.78f * b);

    // The trail: samples while a swing is near its strike.
    const WeaponDef *def = Weapon_Def(a->current);
    const float p = a->attackT >= 0.0f ? a->attackT / def->duration : -1.0f;
    if (def->kind == WEAPON_KIND_MELEE && p >= 0.30f && p <= 0.70f) TrailRecord(cam, t);
    TrailDraw(cam, t);

    ViewClip_Reapply(WORLD_NEAR, WORLD_FAR);
}
