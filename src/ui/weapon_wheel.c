// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/quick_use.md, section "The weapon wheel"
// ============================================================================
#include "weapon_wheel.h"

#include <math.h>

#define PI_F 3.14159265358979f

void WeaponWheel_Fill(WeaponWheel *w, int w0, int w1, int cur)
{
    w->n = 0; w->current = 0;
    for (int i = 0; i < WHEEL_MAX; ++i) w->weapon[i] = 0;
    if (w0 <= 0 && w1 <= 0) return;                                    // nothing carried: nothing to choose
    w->weapon[w->n++] = 0;                                             // the fists
    if (w0 > 0) w->weapon[w->n++] = w0;
    if (w1 > 0 && w1 != w0 && w->n < WHEEL_MAX) w->weapon[w->n++] = w1;
    for (int i = 0; i < w->n; ++i) if (w->weapon[i] == cur) { w->current = i; break; }
}

static float EntryAngle(int n, int i) { return -PI_F * 0.5f + 2.0f * PI_F * (float)i / (float)n; }

void Wheel_EntryPos(int n, int i, float cx, float cy, float ring, float *x, float *y)
{
    const float a = EntryAngle(n > 0 ? n : 1, i);
    *x = cx + cosf(a) * ring;
    *y = cy + sinf(a) * ring;
}

int Wheel_Pick(int n, float dx, float dy, float minDrag)
{
    if (n <= 0) return -1;
    if (dx * dx + dy * dy < minDrag * minDrag) return -1;
    const float a = atan2f(dy, dx);
    int best = 0; float bestDiff = 1e9f;
    for (int i = 0; i < n; ++i) {
        float d = fabsf(a - EntryAngle(n, i));
        while (d > 2.0f * PI_F) d -= 2.0f * PI_F;
        if (d > PI_F) d = 2.0f * PI_F - d;
        if (d < bestDiff) { bestDiff = d; best = i; }
    }
    return best;
}
