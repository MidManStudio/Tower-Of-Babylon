// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "vm_motion.h and vm_motion.c"
// ============================================================================
#include "vm_motion.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#define TAU 6.2831853f

// ---- how each gun kicks -------------------------------------------------------------------
typedef struct { float back, rise, turn, roll, lift, hz, damping, slide; } Kick;
static const Kick KICK[] = {
    //                 back m  rise rad  turn rad  roll rad  lift m   spring  damp   slide m
    [VM_KIND_PISTOL]  = { 0.050f,  0.160f,   0.022f,   0.055f,  0.014f,  4.6f,  0.60f,  0.040f },
    [VM_KIND_SHOTGUN] = { 0.090f,  0.230f,   0.028f,   0.075f,  0.022f,  3.4f,  0.62f,  0.0f },
    [VM_KIND_RIFLE]   = { 0.030f,  0.040f,   0.018f,   0.040f,  0.004f,  6.5f,  0.55f,  0.0f },
};
// aimed, the same shot moves the gun less, so the sights stay readable
#define ADS_BACK   0.55f
#define ADS_RISE   0.40f
#define ADS_SIDE   0.35f

void VmSpring_Step(VmSpring *s, float target, float hz, float damping, float dt)
{
    if (dt <= 0.0f) return;
    const float w = TAU * hz, y = s->x - target;
    if (damping < 0.999f) {
        const float wd = w * sqrtf(1.0f - damping * damping), e = expf(-damping * w * dt), c = cosf(wd * dt), sn = sinf(wd * dt);
        const float b = (s->v + damping * w * y) / wd;
        s->x = target + e * (y * c + b * sn);
        s->v = e * (s->v * c - (damping * w * s->v + w * w * y) / wd * sn);
    } else {
        const float e = expf(-w * dt), j = s->v + w * y;
        s->x = target + e * (y + j * dt);
        s->v = e * (s->v - w * j * dt);
    }
}

float VmMotion_ShotNoise(int shot, int which)
{
    uint32_t h = (uint32_t)shot * 2654435761u + (uint32_t)which * 40503u;
    h ^= h >> 13; h *= 1274126177u; h ^= h >> 16;
    return (float)(h % 2001u) / 1000.0f - 1.0f;
}

void VmMotion_Reset(VmMotion *m)
{
    memset(m, 0, sizeof *m);
    m->lastAttackT = -1.0f;
    m->sinceSwing = m->sinceShot = 10.0f;
    m->combo = VM_COMBO_STRIKES - 1;            // so the first swing is strike 0
}

static float Clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void VmMotion_Step(VmMotion *m, const VmMotionIn *in)
{
    const float dt = Clampf(in->dt, 0.0f, 0.1f);
    const float ads = Clampf(in->ads, 0.0f, 1.0f);
    const bool gun = in->kind >= VM_KIND_PISTOL;
    m->time += dt;
    m->sinceShot += dt;
    if (in->reloading) m->reloadAt = in->reloadFraction;

    // ---- the combo: a new swing is attackT appearing, or starting over ----
    const bool swung = in->attackT >= 0.0f && (m->lastAttackT < 0.0f || in->attackT < m->lastAttackT - 0.001f);
    if (swung) m->combo = m->sinceSwing <= VM_COMBO_WINDOW ? (m->combo + 1) % VM_COMBO_STRIKES : 0;
    m->sinceSwing = in->attackT >= 0.0f ? 0.0f : m->sinceSwing + dt;
    m->lastAttackT = in->attackT;

    // ---- the springs run first, so a shot's jump is on screen in the frame it happens ----
    const Kick *k = &KICK[gun ? in->kind : VM_KIND_PISTOL];
    VmSpring_Step(&m->back, 0.0f, k->hz, k->damping, dt);
    VmSpring_Step(&m->rise, 0.0f, k->hz * 0.85f, k->damping, dt);
    VmSpring_Step(&m->turn, 0.0f, k->hz, k->damping, dt);
    VmSpring_Step(&m->roll, 0.0f, k->hz * 1.1f, k->damping * 0.8f, dt);
    VmSpring_Step(&m->lift, 0.0f, k->hz, k->damping, dt);
    m->slide *= expf(-dt / 0.035f);

    if (gun && in->flash > m->lastFlash + 0.25f) {
        m->run = m->sinceShot < 0.25f ? m->run + 1 : 0;
        ++m->shots;
        m->sinceShot = 0.0f;
        const float held = 1.0f / (1.0f + 0.10f * (float)(m->run > 8 ? 8 : m->run));   // the arms brace through a burst
        const float back = 1.0f - (1.0f - ADS_BACK) * ads, rise = 1.0f - (1.0f - ADS_RISE) * ads, side = 1.0f - (1.0f - ADS_SIDE) * ads;
        m->back.x += k->back * back * held;
        m->rise.x += k->rise * rise * held * (1.0f + 0.15f * VmMotion_ShotNoise(m->shots, 0));
        m->turn.x += k->turn * side * VmMotion_ShotNoise(m->shots, 1);
        m->roll.x += k->roll * side * (0.4f * VmMotion_ShotNoise(m->shots, 2) + (VmMotion_ShotNoise(m->shots, 3) < 0.0f ? -0.6f : 0.6f));
        m->lift.x += k->lift * rise * held;
        m->slide = k->slide;
    }
    m->lastFlash = in->flash;

    // the elbows and shoulders take the kick after the hands have
    VmSpring_Step(&m->late, m->back.x, 3.0f, 0.75f, dt);
    VmSpring_Step(&m->lateUp, m->lift.x + m->rise.x * 0.06f, 3.0f, 0.75f, dt);

    // ---- trailing the view ----
    const float yawRate = dt > 0.0f ? in->lookYaw / dt : 0.0f, pitchRate = dt > 0.0f ? in->lookPitch / dt : 0.0f;
    VmSpring_Step(&m->swayYaw, Clampf(-yawRate * 0.035f, -0.085f, 0.085f), 3.2f, 0.70f, dt);
    VmSpring_Step(&m->swayPitch, Clampf(-pitchRate * 0.030f, -0.065f, 0.065f), 3.2f, 0.70f, dt);

    // ---- walking and landing ----
    const float walk = Clampf(in->walk01, 0.0f, 1.0f);
    VmSpring_Step(&m->bob, walk, 2.5f, 1.0f, dt);
    m->step = fmodf(m->step + dt * TAU * (0.9f + 0.55f * walk), TAU);     // one turn is two footfalls
    if (in->fallSpeed > m->fallPeak) m->fallPeak = in->fallSpeed;
    if (m->fallPeak > 2.5f && in->fallSpeed < 0.5f) m->land.v -= Clampf(m->fallPeak, 0.0f, 9.0f) * 0.09f;
    if (in->fallSpeed < 0.5f) m->fallPeak = 0.0f;
    VmSpring_Step(&m->land, 0.0f, 2.8f, 0.55f, dt);
}

VmOffset VmMotion_Offset(const VmMotion *m, float ads)
{
    const float calm = 1.0f - 0.80f * Clampf(ads, 0.0f, 1.0f);
    const float bob = Clampf(m->bob.x, 0.0f, 1.0f), still = 1.0f - bob;
    const float sx = sinf(m->step), up = fabsf(cosf(m->step));
    VmOffset o;
    memset(&o, 0, sizeof o);
    // a figure of eight: side to side once a stride, down twice
    o.shift.x = (0.012f * sx * bob + 0.0022f * sinf(m->time * 0.83f) * still + m->swayYaw.x * 0.14f) * calm;
    o.shift.y = (-0.014f * (up - 0.6f) * bob + 0.0035f * sinf(m->time * 1.7f) * still + m->swayPitch.x * 0.12f) * calm + m->lift.x + m->land.x;
    o.shift.z = -m->back.x;
    o.pitch = m->rise.x + (m->swayPitch.x + 0.006f * sinf(m->time * 1.7f + 0.8f) * still) * calm + m->land.x * 1.6f;
    o.yaw = m->turn.x + m->swayYaw.x * calm;
    o.roll = m->roll.x + (0.018f * sx * bob + m->swayYaw.x * 0.55f) * calm;
    o.elbow = (Vector3){ 0.0f, m->lateUp.x * 0.5f, -m->late.x * 0.55f };
    o.slide = m->slide;
    return o;
}

void VmMotion_CameraKick(const VmMotion *m, float *pitch, float *yaw)
{
    *pitch = m->rise.x * 0.16f + m->lift.x * 0.4f;
    *yaw = m->turn.x * 0.35f;
}
