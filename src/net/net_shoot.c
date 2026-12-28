// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net_shots.md, section "net_shoot.h and net_shoot.c"
// ============================================================================
#include "net_shoot.h"

#include <math.h>

#include "../dungeon/dungeon_raycast.h"

bool NetShoot_RayCylinder(Vector3 o, Vector3 d, float maxT, Vector3 pos, float radius, float height, float grow, float *t)
{
    const float R = radius + grow, y0 = pos.y - grow, y1 = pos.y + height + grow;
    float tLo = 0.0f, tHi = maxT;
    // The slab between the bottom and the top.
    if (fabsf(d.y) < 1e-6f) {
        if (o.y < y0 || o.y > y1) return false;
    } else {
        float a = (y0 - o.y) / d.y, b = (y1 - o.y) / d.y;
        if (a > b) { const float x = a; a = b; b = x; }
        if (a > tLo) tLo = a;
        if (b < tHi) tHi = b;
    }
    // The circle on the floor plane: |(o + t d) - pos|^2 = R^2 over x and z.
    const float ox = o.x - pos.x, oz = o.z - pos.z;
    const float A = d.x * d.x + d.z * d.z, C = ox * ox + oz * oz - R * R;
    if (A < 1e-9f) {                                                    // straight up or down: inside the circle or not at all
        if (C > 0.0f) return false;
    } else {
        const float B = d.x * ox + d.z * oz, disc = B * B - A * C;
        if (disc < 0.0f) return false;
        const float sq = sqrtf(disc), t0 = (-B - sq) / A, t1 = (-B + sq) / A;
        if (t0 > tLo) tLo = t0;
        if (t1 < tHi) tHi = t1;
    }
    if (tLo > tHi) return false;
    *t = tLo;
    return true;
}

static float Reach(const ProjectileConfig *cfg, float speed)
{
    float r = cfg->maxRange;
    const float fly = speed * cfg->lifetime;
    if (cfg->lifetime > 0.0f && speed > 0.0f && (r <= 0.0f || fly < r)) r = fly;
    return r > 0.0f ? r : 0.0f;
}

int NetShoot_Judge(const FloorMap *map, const ShotPlan *plan, const ProjectileConfig *cfg, float damage,
                   const NetShootTarget *targets, int nTargets, NetShootHit *out, int max)
{
    int nOut = 0;
    if (!plan || !cfg || !out || max < 1 || plan->n < 1 || nTargets < 1 || !targets) return 0;
    const int allowed = cfg->piercing == PIERCE_NONE ? 1 : (cfg->maxHits < 1 ? 1 : cfg->maxHits);
    for (int p = 0; p < plan->n && p < GUNFIRE_MAX_PELLETS; ++p) {
        const Vector3 d = plan->dir[p];
        float reach = Reach(cfg, plan->speed[p]);
        if (reach <= 0.0f) continue;
        if (map) {
            DungeonHit wh = { 0 };
            if (Dungeon_Raycast(map, plan->origin, d, reach, &wh) && wh.hit && wh.t < reach) reach = wh.t;      // a wall ends the pellet
        }
        // The bodies it reaches, nearest first (a small insertion sort: a floor has at most 32 of them).
        float ts[64]; int idx[64]; int m = 0;
        for (int i = 0; i < nTargets && m < 64; ++i) {
            float t;
            if (!NetShoot_RayCylinder(plan->origin, d, reach, targets[i].pos, targets[i].radius, targets[i].height, cfg->radius, &t)) continue;
            int at = m++;
            while (at > 0 && ts[at - 1] > t) { ts[at] = ts[at - 1]; idx[at] = idx[at - 1]; --at; }
            ts[at] = t; idx[at] = i;
        }
        int taken = 0;
        for (int k = 0; k < m && taken < allowed; ++k) {
            const float dmg = Projectile_FalloffDamage(cfg, damage, ts[k]);
            const uint16_t id = targets[idx[k]].id;
            int earlier = 0;                                          // several shapes may make up one body: a pellet counts it once
            while (earlier < k && targets[idx[earlier]].id != id) ++earlier;
            if (earlier < k) continue;
            ++taken;
            int j = 0;
            while (j < nOut && out[j].id != id) ++j;
            if (j == nOut) { if (nOut >= max) continue; out[nOut++] = (NetShootHit){ id, 0.0f, 0 }; }
            out[j].damage += dmg;
            out[j].pellets += 1;
        }
    }
    return nOut;
}

uint8_t NetShoot_SpeedByte(const ProjectileConfig *cfg, float speed)
{
    const float span = cfg->speedMax - cfg->speedMin;
    if (span <= 1e-4f) return 0;
    float u = (speed - cfg->speedMin) / span;
    if (!(u > 0.0f)) u = 0.0f;
    if (u > 1.0f) u = 1.0f;
    return (uint8_t)lroundf(u * 255.0f);
}
float NetShoot_SpeedFromByte(const ProjectileConfig *cfg, uint8_t b) { return cfg->speedMin + (cfg->speedMax - cfg->speedMin) * ((float)b / 255.0f); }
