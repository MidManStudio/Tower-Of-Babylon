// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/swarm.md, section "swarm_draw.c"
// ============================================================================
#include <math.h>
#include <stddef.h>

#include "raylib.h"
#include "rlgl.h"

#include "swarm.h"
#include "swarm_mesh.h"
#include "../lighting/lighting.h"

static void Emit(void *user, Vector3 a, Color ca, Vector3 b, Color cb, Vector3 c, Color cc)
{
    (void)user;
    rlColor4ub(ca.r, ca.g, ca.b, ca.a); rlVertex3f(a.x, a.y, a.z);
    rlColor4ub(cb.r, cb.g, cb.b, cb.a); rlVertex3f(b.x, b.y, b.z);
    rlColor4ub(cc.r, cc.g, cc.b, cc.a); rlVertex3f(c.x, c.y, c.z);
}

// Each worm is a skin over its chain of dots (swarm_mesh.c): ribbed, with a mouth and teeth up close, a plain thin tube far off (the phone draws
// them all), all dimmed by how dark the place is. The health box is a thin red frame with a small glowing cube in it, so there is something to aim
// at; it flashes white when hit. No test can run this file (it needs a window); the mesh it draws is tested in tests/swarm_headless.c.
void Swarm_Draw(const Swarm *s, Vector3 viewer, float alpha)
{
    if (s->state == SWARM_NONE) return;
    float light = Lighting_AtPoint(s->core);
    light = 0.22f + 0.78f * (light < 0.0f ? 0.0f : (light > 1.0f ? 1.0f : light));
    const float fade = s->state == SWARM_DEAD ? 1.0f - s->deathT / s->cfg.deathSecs : 1.0f;     // the dead sink out of sight as they go
    for (int w = 0; w < s->worms; ++w) {
        const Vector3 head = s->p[w * s->dotsPer];
        const float dx = head.x - viewer.x, dy = head.y - viewer.y, dz = head.z - viewer.z, d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > 45.0f * 45.0f) continue;
        rlCheckRenderBatchLimit(3 * 512);                        // a near worm is under 512 triangles
        rlBegin(RL_TRIANGLES);
        Swarm_BuildWorm(s, w, alpha, d2 < 9.0f * 9.0f, light, fade, Emit, NULL);
        rlEnd();
    }
    if (s->cfg.showCore && Swarm_Alive(s)) {
        const float pulse = 0.5f + 0.5f * sinf(s->time * 6.0f);
        const bool hurt = s->hurtT > 0.0f;
        const Color frame = hurt ? (Color){ 255, 255, 255, 255 } : (Color){ 220, (unsigned char)(40 + 30 * pulse), 40, 255 };
        const float h = s->coreHalf * 2.0f;
        DrawCubeWires(s->core, h, h, h, frame);
        const float g = 0.12f + 0.05f * pulse;
        DrawCube(s->core, g, g, g, hurt ? (Color){ 255, 255, 255, 255 } : (Color){ 255, 70, 50, 255 });
    }
}
