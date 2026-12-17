// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "dungeon_raycast.c"
// ============================================================================
#include "dungeon_raycast.h"
#include "floor_access.h"
#include "stair_collision.h"

#include <math.h>

#define HALF (TILE_SIZE * 0.5f)

static int TileOfWorld(float w) { return Floor_TileOfWorld(w); }

// The boxes of one column: its walls and, in the stacked zone, its decks (floor_access.h, Floor_Spans).
static int ColumnBoxes(const FloorMap *f, int tx, int tz, Vector3 mn[2 * LEVELS_MAX], Vector3 mx[2 * LEVELS_MAX])
{
    FloorSpan sp[2 * LEVELS_MAX];
    const int n = Floor_Spans(f, tx, tz, sp);
    for (int i = 0; i < n; ++i) {
        mn[i] = (Vector3){ (float)tx * TILE_SIZE - HALF, sp[i].y0 == FLOOR_BELOW ? 0.0f : sp[i].y0, (float)tz * TILE_SIZE - HALF };
        mx[i] = (Vector3){ (float)tx * TILE_SIZE + HALF, sp[i].y1, (float)tz * TILE_SIZE + HALF };
    }
    return n;
}

// True when the plan rectangle ax0..ax1, az0..az1 touches the footprint of a connector's stair.
static bool NearStair(const Connector *c, float ax0, float ax1, float az0, float az1)
{
    float x0, x1, z0, z1;
    Floor_StairRect(c, &x0, &x1, &z0, &z1);
    return ax1 >= x0 && ax0 <= x1 && az1 >= z0 && az0 <= z1;
}

static bool InsideMapXZ(const FloorMap *f, float x, float z)
{
    return x >= -HALF && x <= ((float)Floor_Width(f) - 0.5f) * TILE_SIZE && z >= -HALF && z <= ((float)Floor_Depth(f) - 0.5f) * TILE_SIZE;
}

// Slab test. Reports the entry distance and the face normal. A ray that starts
// inside the box is treated as a miss.
static bool RayBox(Vector3 o, Vector3 d, Vector3 bmin, Vector3 bmax, float *tOut, Vector3 *nOut)
{
    const float om[3] = { o.x, o.y, o.z }, dm[3] = { d.x, d.y, d.z };
    const float lo[3] = { bmin.x, bmin.y, bmin.z }, hi[3] = { bmax.x, bmax.y, bmax.z };
    float tmin = -1e30f, tmax = 1e30f;
    int axis = -1;
    for (int i = 0; i < 3; ++i) {
        if (fabsf(dm[i]) < 1e-8f) {
            if (om[i] < lo[i] || om[i] > hi[i]) return false;
            continue;
        }
        float t1 = (lo[i] - om[i]) / dm[i], t2 = (hi[i] - om[i]) / dm[i];
        if (t1 > t2) { const float s = t1; t1 = t2; t2 = s; }
        if (t1 > tmin) { tmin = t1; axis = i; }
        if (t2 < tmax) tmax = t2;
        if (tmax < tmin) return false;
    }
    if (tmin < 0.0f || axis < 0) return false;
    float n[3] = { 0.0f, 0.0f, 0.0f };
    n[axis] = dm[axis] > 0.0f ? -1.0f : 1.0f;
    *tOut = tmin;
    *nOut = (Vector3){ n[0], n[1], n[2] };
    return true;
}

bool Dungeon_Raycast(const FloorMap *f, Vector3 o, Vector3 d, float maxDist, DungeonHit *hit)
{
    float bestT = maxDist;
    Vector3 bestN = { 0.0f, 0.0f, 0.0f };
    bool found = false;

    if (d.y < -1e-6f && o.y >= -1e-4f) {
        const float t = -o.y / d.y;
        if (t >= 0.0f && t < bestT && InsideMapXZ(f, o.x + d.x * t, o.z + d.z * t)) {
            bestT = t; bestN = (Vector3){ 0.0f, 1.0f, 0.0f }; found = true;
        }
    }
    // The roof: 6 m everywhere but over the stacked zone, whose own roof is higher.
    const bool stacked = f->stack.levels >= 2;
    for (int i = 0; i < (stacked ? 2 : 1) && d.y > 1e-6f; ++i) {
        const float roofY = i == 0 ? Floor_RoofY(f) : (float)Floor_Levels(f) * LEVEL_HEIGHT;
        if (o.y > roofY + 1e-4f) continue;
        const float t = (roofY - o.y) / d.y;
        const int tx = TileOfWorld(o.x + d.x * t), tz = TileOfWorld(o.z + d.z * t);
        if (t >= 0.0f && t < bestT && Floor_HasCeiling(f, tx, tz) && Floor_InStack(f, tx, tz) == (i == 1)) {
            bestT = t; bestN = (Vector3){ 0.0f, -1.0f, 0.0f }; found = true;
        }
    }

    const float ex = o.x + d.x * maxDist, ez = o.z + d.z * maxDist;
    int x0 = TileOfWorld(fminf(o.x, ex)), x1 = TileOfWorld(fmaxf(o.x, ex));
    int z0 = TileOfWorld(fminf(o.z, ez)), z1 = TileOfWorld(fmaxf(o.z, ez));
    if (x0 < 0) x0 = 0;
    if (z0 < 0) z0 = 0;
    if (x1 >= Floor_Width(f)) x1 = Floor_Width(f) - 1;
    if (z1 >= Floor_Depth(f)) z1 = Floor_Depth(f) - 1;

    for (int tz = z0; tz <= z1; ++tz)
        for (int tx = x0; tx <= x1; ++tx) {
            Vector3 mn[2 * LEVELS_MAX], mx[2 * LEVELS_MAX];
            const int n = ColumnBoxes(f, tx, tz, mn, mx);
            for (int i = 0; i < n; ++i) {
                float t; Vector3 nn;
                if (RayBox(o, d, mn[i], mx[i], &t, &nn) && t < bestT) { bestT = t; bestN = nn; found = true; }
            }
        }

    for (int c = 0; c < f->stack.connectorCount; ++c) {            // the connector stairs
        const Connector *cn = &f->stack.conn[c];
        if (!NearStair(cn, fminf(o.x, ex), fmaxf(o.x, ex), fminf(o.z, ez), fmaxf(o.z, ez))) continue;
        for (int i = 0; i < STAIR_STEPS; ++i) {
            float lo[3], hi[3], t; Vector3 nn;
            Floor_StairStep(cn, i, lo, hi);
            if (RayBox(o, d, (Vector3){ lo[0], lo[1], lo[2] }, (Vector3){ hi[0], hi[1], hi[2] }, &t, &nn) && t < bestT) { bestT = t; bestN = nn; found = true; }
        }
    }

    {   // the flight of stairs in the up alcove is solid too
        float ts; Vector3 ns;
        if (Stair_Raycast(f, o, d, bestT, &ts, &ns)) { bestT = ts; bestN = ns; found = true; }
    }

    if (!found) { if (hit) hit->hit = false; return false; }
    if (hit) {
        hit->hit = true;
        hit->t = bestT;
        hit->normal = bestN;
        hit->point = (Vector3){ o.x + d.x * bestT, o.y + d.y * bestT, o.z + d.z * bestT };
    }
    return true;
}

// Moves the sphere out of one box. A box that stands on the floor has no face underneath to leave by.
static bool PushOutBox(Vector3 *c, float r, Vector3 mn, Vector3 mx)
{
    const float px = fminf(fmaxf(c->x, mn.x), mx.x);
    const float py = fminf(fmaxf(c->y, mn.y), mx.y);
    const float pz = fminf(fmaxf(c->z, mn.z), mx.z);
    const float dx = c->x - px, dy = c->y - py, dz = c->z - pz;
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 >= r * r) return false;
    if (d2 > 1e-10f) {
        const float d = sqrtf(d2), k = (r - d) / d;
        c->x += dx * k; c->y += dy * k; c->z += dz * k;
    } else {
        // Centre is inside the box: leave through the nearest face.
        const float exits[6] = { c->x - mn.x, mx.x - c->x, c->z - mn.z, mx.z - c->z, mx.y - c->y, mn.y > 0.0f ? c->y - mn.y : 1e30f };
        int best = 0;
        for (int i = 1; i < 6; ++i) if (exits[i] < exits[best]) best = i;
        switch (best) {
            case 0: c->x = mn.x - r; break;
            case 1: c->x = mx.x + r; break;
            case 2: c->z = mn.z - r; break;
            case 3: c->z = mx.z + r; break;
            case 4: c->y = mx.y + r; break;
            default: c->y = mn.y - r; break;
        }
    }
    return true;
}

// One pass over the boxes near the sphere. Returns true if the sphere moved.
static bool PushOutPass(const FloorMap *f, Vector3 *c, float r)
{
    bool moved = false;
    int x0 = TileOfWorld(c->x - r), z0 = TileOfWorld(c->z - r);
    int x1 = TileOfWorld(c->x + r), z1 = TileOfWorld(c->z + r);
    if (x0 < 0) x0 = 0;
    if (z0 < 0) z0 = 0;
    if (x1 >= Floor_Width(f)) x1 = Floor_Width(f) - 1;
    if (z1 >= Floor_Depth(f)) z1 = Floor_Depth(f) - 1;

    for (int tz = z0; tz <= z1; ++tz)
        for (int tx = x0; tx <= x1; ++tx) {
            Vector3 mn[2 * LEVELS_MAX], mx[2 * LEVELS_MAX];
            const int n = ColumnBoxes(f, tx, tz, mn, mx);
            for (int i = 0; i < n; ++i) if (PushOutBox(c, r, mn[i], mx[i])) moved = true;
        }
    for (int k = 0; k < f->stack.connectorCount; ++k) {
        const Connector *cn = &f->stack.conn[k];
        if (!NearStair(cn, c->x - r, c->x + r, c->z - r, c->z + r)) continue;
        for (int i = 0; i < STAIR_STEPS; ++i) {
            float lo[3], hi[3];
            Floor_StairStep(cn, i, lo, hi);
            if (PushOutBox(c, r, (Vector3){ lo[0], lo[1], lo[2] }, (Vector3){ hi[0], hi[1], hi[2] })) moved = true;
        }
    }
    return moved;
}

bool Dungeon_PushOutSphere(const FloorMap *f, Vector3 *c, float r)
{
    bool moved = false;
    // A sphere in a corner can touch two boxes, so repeat until it settles.
    for (int pass = 0; pass < 4; ++pass) {
        bool m = PushOutPass(f, c, r);
        if (Stair_PushOutSphere(f, c, r)) m = true;
        if (c->y < r) { c->y = r; m = true; }
        const float ceilY = Floor_CeilY(f, c->x, c->z, c->y);        // FLOOR_NO_CEILING (huge) over the alcoves, so nothing is clamped there
        if (c->y > ceilY - r) { c->y = ceilY - r; m = true; }
        if (!m) break;
        moved = true;
    }
    return moved;
}

static float BoxDistance(Vector3 p, Vector3 mn, Vector3 mx)
{
    const float px = fminf(fmaxf(p.x, mn.x), mx.x), py = fminf(fmaxf(p.y, mn.y), mx.y), pz = fminf(fmaxf(p.z, mn.z), mx.z);
    return sqrtf((p.x - px) * (p.x - px) + (p.y - py) * (p.y - py) + (p.z - pz) * (p.z - pz));
}

float Dungeon_SurfaceDistance(const FloorMap *f, Vector3 p)
{
    float best = fabsf(p.y);
    if (Floor_HasCeiling(f, TileOfWorld(p.x), TileOfWorld(p.z))) best = fminf(best, fabsf(Floor_CeilY(f, p.x, p.z, p.y) - p.y));

    const int x0 = TileOfWorld(p.x) - 2, x1 = TileOfWorld(p.x) + 2, z0 = TileOfWorld(p.z) - 2, z1 = TileOfWorld(p.z) + 2;
    for (int tz = z0 < 0 ? 0 : z0; tz <= z1 && tz < Floor_Depth(f); ++tz)
        for (int tx = x0 < 0 ? 0 : x0; tx <= x1 && tx < Floor_Width(f); ++tx) {
            Vector3 mn[2 * LEVELS_MAX], mx[2 * LEVELS_MAX];
            const int n = ColumnBoxes(f, tx, tz, mn, mx);
            for (int i = 0; i < n; ++i) {
                const float d = BoxDistance(p, mn[i], mx[i]);
                if (d < best) best = d;
            }
        }
    for (int c = 0; c < f->stack.connectorCount; ++c) {
        const Connector *cn = &f->stack.conn[c];
        if (!NearStair(cn, p.x - 4.0f, p.x + 4.0f, p.z - 4.0f, p.z + 4.0f)) continue;
        for (int i = 0; i < STAIR_STEPS; ++i) {
            float lo[3], hi[3];
            Floor_StairStep(cn, i, lo, hi);
            const float d = BoxDistance(p, (Vector3){ lo[0], lo[1], lo[2] }, (Vector3){ hi[0], hi[1], hi[2] });
            if (d < best) best = d;
        }
    }
    const float sd = Stair_SurfaceDistance(f, p);
    return sd < best ? sd : best;
}
