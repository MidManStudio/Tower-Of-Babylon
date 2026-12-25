// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/swarm.md, section "swarm_mesh.h and swarm_mesh.c"
// ============================================================================
#include "swarm_mesh.h"

#include <math.h>
#include <stdint.h>

#define MAX_RINGS 32          // 2 x 16 dots at most (dots_per_worm)

static Vector3 V(float x, float y, float z) { return (Vector3){ x, y, z }; }
static Vector3 Add(Vector3 a, Vector3 b) { return V(a.x + b.x, a.y + b.y, a.z + b.z); }
static Vector3 Sub(Vector3 a, Vector3 b) { return V(a.x - b.x, a.y - b.y, a.z - b.z); }
static Vector3 Mul(Vector3 a, float k) { return V(a.x * k, a.y * k, a.z * k); }
static float Dot(Vector3 a, Vector3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vector3 Cross(Vector3 a, Vector3 b) { return V(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static Vector3 Unit(Vector3 a, Vector3 other) { const float l = sqrtf(Dot(a, a)); return l > 1e-5f ? Mul(a, 1.0f / l) : other; }

// A number from 0 to 1 that is always the same for a (worm, n): the sizes and tints do not flicker from frame to frame.
static float Noise(int worm, int n)
{
    uint32_t h = (uint32_t)(worm + 1) * 2654435761u ^ (uint32_t)(n + 7) * 2246822519u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return (float)(h & 0xffffffu) / 16777215.0f;
}

static float Smooth(float x) { x = x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); return x * x * (3.0f - 2.0f * x); }

float Swarm_SkinRadius(const Swarm *s, int worm, int k)
{
    const SwarmConfig *c = &s->cfg;
    const float t = s->dotsPer > 1 ? (float)k / (float)(s->dotsPer - 1) : 0.0f, peak = c->skinPeak;
    const float shape = t < peak ? c->skinHead + (c->skinBody - c->skinHead) * Smooth(t / peak)
                                 : c->skinBody + (c->skinTail - c->skinBody) * Smooth((t - peak) / (1.0f - peak));
    const float segment = 1.0f + c->skinVary * (2.0f * Noise(worm, k + 1) - 1.0f);
    const float whole = 1.0f + c->skinVary * 0.6f * (2.0f * Noise(worm, 0) - 1.0f);
    return c->dotRadius * shape * segment * whole;
}

// A colour under one fixed lamp above and to the side, plus ambient, times how lit the place is.
static Color Lit(float r, float g, float b, Vector3 n, float light)
{
    const Vector3 lamp = { 0.40f, 0.85f, 0.35f };
    float d = Dot(n, lamp); if (d < 0.0f) d = 0.0f;
    const float k = (0.45f + 0.65f * d) * light;
    const float cr = r * k, cg = g * k, cb = b * k;
    return (Color){ (unsigned char)(cr > 255.0f ? 255.0f : cr), (unsigned char)(cg > 255.0f ? 255.0f : cg), (unsigned char)(cb > 255.0f ? 255.0f : cb), 255 };
}

int Swarm_BuildWorm(const Swarm *s, int worm, float alpha, bool near, float light, float fade, SwarmTriFn tri, void *user)
{
    if (worm < 0 || worm >= s->worms || s->dotsPer < 2) return 0;
    const int sides = near ? SWARM_SKIN_SIDES_NEAR : SWARM_SKIN_SIDES_FAR;
    const float shrink = fade > 0.2f ? 1.0f : (fade > 0.0f ? fade * 5.0f : 0.0f);
    const float tint = 0.92f + 0.16f * Noise(worm, 100);

    // the spine: a ring at each dot and, near, a narrower one between each two (the groove of an earthworm's segments)
    Vector3 at[MAX_RINGS];
    float rad[MAX_RINGS], col[MAX_RINGS][3];
    int n = 0;
    for (int k = 0; k < s->dotsPer && n + 2 <= MAX_RINGS; ++k) {
        const int i = worm * s->dotsPer + k;
        const Vector3 a = s->r[i], b = s->p[i];
        Vector3 p = Add(a, Mul(Sub(b, a), alpha));
        const float t = (float)k / (float)(s->dotsPer - 1), r = Swarm_SkinRadius(s, worm, k) * shrink;
        if (r > s->cfg.dotRadius) p.y += r - s->cfg.dotRadius;                     // a thick segment rests on the floor, not in it
        if (near && k > 0) {
            at[n] = Mul(Add(at[n - 1], p), 0.5f);
            rad[n] = 0.82f * (r + rad[n - 1]) * 0.5f;
            col[n][0] = (156.0f - 36.0f * t) * tint; col[n][1] = 98.0f - 28.0f * t; col[n][2] = 96.0f - 24.0f * t;
            ++n;
        }
        at[n] = p; rad[n] = r;
        if (k == 0) { col[n][0] = 150.0f * tint; col[n][1] = 50.0f; col[n][2] = 48.0f; }
        else        { col[n][0] = (206.0f - 46.0f * t) * tint; col[n][1] = 162.0f - 50.0f * t; col[n][2] = 146.0f - 40.0f * t; }
        ++n;
    }

    // the rings' corners; `up` is carried along the worm so the tube does not twist
    Vector3 ring[MAX_RINGS][SWARM_SKIN_SIDES_NEAR], out[MAX_RINGS][SWARM_SKIN_SIDES_NEAR];
    Color shade[MAX_RINGS][SWARM_SKIN_SIDES_NEAR];
    Vector3 carried = { 0.0f, 1.0f, 0.0f }, fwd = { 0.0f, 0.0f, 1.0f };
    for (int i = 0; i < n; ++i) {
        fwd = Unit(Sub(at[i == 0 ? 0 : i - 1], at[i == n - 1 ? n - 1 : i + 1]), fwd);           // toward the head
        Vector3 side = Cross(fwd, carried);
        if (Dot(side, side) < 0.04f) side = Cross(fwd, fabsf(fwd.x) < 0.9f ? V(1.0f, 0.0f, 0.0f) : V(0.0f, 0.0f, 1.0f));
        side = Unit(side, V(1.0f, 0.0f, 0.0f));
        const Vector3 up = Unit(Cross(side, fwd), carried);
        carried = up;
        for (int j = 0; j < sides; ++j) {
            const float a = 6.2831853f * (float)j / (float)sides;
            out[i][j] = Add(Mul(side, cosf(a)), Mul(up, sinf(a)));
            ring[i][j] = Add(at[i], Mul(out[i][j], rad[i]));
            shade[i][j] = Lit(col[i][0], col[i][1], col[i][2], out[i][j], light);
        }
    }

    int tris = 0;
#define TRI(a, ca, b, cb, c, cc) do { tri(user, (a), (ca), (b), (cb), (c), (cc)); ++tris; } while (0)
    for (int i = 0; i + 1 < n; ++i) for (int j = 0; j < sides; ++j) {
        const int k = (j + 1) % sides;
        TRI(ring[i][j], shade[i][j], ring[i][k], shade[i][k], ring[i + 1][k], shade[i + 1][k]);
        TRI(ring[i][j], shade[i][j], ring[i + 1][k], shade[i + 1][k], ring[i + 1][j], shade[i + 1][j]);
    }

    // the tail: a point
    const Vector3 back = Unit(Sub(at[n - 1], at[n - 2]), V(0.0f, 0.0f, -1.0f));
    const Vector3 tail = Add(at[n - 1], Mul(back, rad[n - 1] * 1.8f));
    const Color tailCol = Lit(col[n - 1][0], col[n - 1][1], col[n - 1][2], V(0.0f, 1.0f, 0.0f), light);
    for (int j = 0; j < sides; ++j) { const int k = (j + 1) % sides; TRI(ring[n - 1][j], shade[n - 1][j], ring[n - 1][k], shade[n - 1][k], tail, tailCol); }

    // the head
    const Vector3 nose = Unit(Sub(at[0], at[1]), V(0.0f, 0.0f, 1.0f));
    const float r0 = rad[0];
    if (!near) {
        const Vector3 tip = Add(at[0], Mul(nose, r0 * 0.9f));
        const Color tipCol = Lit(col[0][0], col[0][1], col[0][2], nose, light);
        for (int j = 0; j < sides; ++j) { const int k = (j + 1) % sides; TRI(ring[0][k], shade[0][k], ring[0][j], shade[0][j], tip, tipCol); }
        return tris;
    }
    // near: a lip ring, a dark mouth sunk into it, and teeth
    Vector3 lip[SWARM_SKIN_SIDES_NEAR];
    Color lipCol[SWARM_SKIN_SIDES_NEAR];
    for (int j = 0; j < sides; ++j) {
        lip[j] = Add(at[0], Add(Mul(nose, r0 * 0.85f), Mul(out[0][j], r0 * 0.62f)));
        lipCol[j] = Lit(col[0][0], col[0][1], col[0][2], Unit(Add(out[0][j], nose), nose), light);
    }
    const Vector3 throat = Add(at[0], Mul(nose, r0 * 0.35f));
    const Color gum = Lit(84.0f, 16.0f, 22.0f, nose, light), deep = Lit(30.0f, 4.0f, 10.0f, nose, light);
    const Color tooth = Lit(232.0f, 222.0f, 196.0f, nose, light);
    for (int j = 0; j < sides; ++j) {
        const int k = (j + 1) % sides;
        TRI(lip[j], lipCol[j], lip[k], lipCol[k], ring[0][k], shade[0][k]);
        TRI(lip[j], lipCol[j], ring[0][k], shade[0][k], ring[0][j], shade[0][j]);
        TRI(lip[k], gum, lip[j], gum, throat, deep);
        if (j % 2 == 0) {                                                          // a tooth is a flat spike, so it is given both ways round
            const Vector3 spike = Add(at[0], Add(Mul(nose, r0 * 1.45f), Mul(out[0][j], r0 * 0.22f)));
            TRI(lip[j], tooth, spike, tooth, lip[k], tooth);
            TRI(lip[k], tooth, spike, tooth, lip[j], tooth);
        }
    }
#undef TRI
    return tris;
}
