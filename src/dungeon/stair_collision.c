// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "stair_collision.h and stair_collision.c"
// ============================================================================
#include "stair_collision.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "floor_access.h"
#include "stair_layout.h"

#define MAX_BOXES 320
static StairBox g_boxes[MAX_BOXES];
static int  g_count = 0;
static bool g_built = false;

static void AddBox(float x0, float x1, float z0, float z1, float y0, float y1, unsigned char kind)
{
    if (g_count >= MAX_BOXES) return;
    g_boxes[g_count++] = (StairBox){ x0, x1, z0, z1, y0, y1, kind, 0 };
}

static void AddRail(int storey, int unit, float x0, float x1, float z0, float z1, float y0, float y1)
{
    const int before = g_count;
    AddBox(x0, x1, z0, z1, y0, y1, STAIR_BOX_RAIL);
    if (g_count > before) g_boxes[before].rail = (unsigned short)(storey * 32 + unit);
}

// A step or landing whose top is at `top`. Storey 0 stands on the floor; the upper storeys' are slabs half a metre thick, so the floor under
// them (and the storeys under them) stay open.
static void Solid(int storey, float x0, float x1, float z0, float z1, float top)
{
    AddBox(x0, x1, z0, z1, storey == 0 ? 0.0f : top - 0.5f, top, STAIR_BOX_SOLID);
}

static void Build(void)
{
    if (g_built) return;
    g_built = true;
    g_count = 0;
    for (int s = 0; s < STAIR_STOREYS; ++s) {
        const float B = (float)s * STAIR_STOREY_RISE;
        for (int j = 0; j < RUN_STEPS; ++j) {                      // run A
            const float x0 = RUN_X_LOW + (float)j * STEP_TREAD;
            Solid(s, x0, x0 + STEP_TREAD, LANE_A_Z0, LANE_A_Z1, B + (float)(j + 1) * STEP_RISE);
        }
        Solid(s, RUN_X_HIGH, ALC_X1, LANE_A_Z0, LANE_B_Z1, B + RUN_RISE);                 // landing
        for (int j = 0; j < RUN_STEPS; ++j) {                      // run B
            const float x1 = RUN_X_HIGH - (float)j * STEP_TREAD;
            Solid(s, x1 - STEP_TREAD, x1, LANE_B_Z0, LANE_B_Z1, B + RUN_RISE + (float)(j + 1) * STEP_RISE);
        }
        Solid(s, ALC_X0, RUN_X_LOW, LANE_B_Z0, LANE_B_Z1, B + 2.0f * RUN_RISE);           // top landing
        if (s < STAIR_STOREYS - 1)                                  // the connector to the next storey's foot, always a slab (the doorway is under it on storey 0)
            AddBox(ALC_X0, RUN_X_LOW, LANE_A_Z0, LANE_B_Z0, B + 2.0f * RUN_RISE - 0.5f, B + 2.0f * RUN_RISE, STAIR_BOX_SOLID);
        // Railings. They block, they are never stood on. A bar a third of a metre above the treads and a metre over them, one bar for two steps so that it
        // climbs with the flight (unit ids: run A south 0..7, run A north 8..15, landing north 16, landing inner edge 17, run B inner 18..25, the
        // connector's open edge 26 or, on the top storey, the top landing's inner edge 27..29). Some of 0..25 are broken per floor (RailMasks).
        const float H = RAIL_HEIGHT, L = RAIL_LOW;
        for (int k = 0; k < RUN_STEPS / 2; ++k) {                  // run A, both sides
            const float xa = RUN_X_LOW + (float)(2 * k) * STEP_TREAD, xb = xa + 2.0f * STEP_TREAD;
            const float y0 = B + (float)(2 * k + 1) * STEP_RISE + L, y1 = B + (float)(2 * k + 2) * STEP_RISE + H;
            AddRail(s, k,     xa, xb, LANE_A_Z1 - RAIL_HALF, LANE_A_Z1 + RAIL_HALF, y0, y1);
            AddRail(s, 8 + k, xa, xb, LANE_A_Z0 - RAIL_HALF, LANE_A_Z0 + RAIL_HALF, y0, y1);
        }
        AddRail(s, 16, RUN_X_HIGH, ALC_X1, LANE_A_Z0 - RAIL_HALF, LANE_A_Z0 + RAIL_HALF, B + RUN_RISE + L, B + RUN_RISE + H);                       // landing, north
        AddRail(s, 17, RUN_X_HIGH - RAIL_HALF, RUN_X_HIGH + RAIL_HALF, LANE_A_Z1, LANE_B_Z0, B + RUN_RISE + L, B + RUN_RISE + H);                   // landing, the edge over the gap
        for (int k = 0; k < RUN_STEPS / 2; ++k) {                  // run B, the side over the gap (its other side is the bay's wall)
            const float xb = RUN_X_HIGH - (float)(2 * k) * STEP_TREAD, xa = xb - 2.0f * STEP_TREAD;
            const float y0 = B + RUN_RISE + (float)(2 * k + 1) * STEP_RISE + L, y1 = B + RUN_RISE + (float)(2 * k + 2) * STEP_RISE + H;
            AddRail(s, 18 + k, xa, xb, LANE_B_Z0 - RAIL_HALF, LANE_B_Z0 + RAIL_HALF, y0, y1);
        }
        if (s < STAIR_STOREYS - 1) {                                // the connector's open north edge
            AddRail(s, 26, ALC_X0, RUN_X_LOW, LANE_A_Z0 - RAIL_HALF, LANE_A_Z0 + RAIL_HALF, B + 2.0f * RUN_RISE + L, B + 2.0f * RUN_RISE + H);
        } else {                                                    // the top landing's inner edge (no connector above the top storey)
            for (int k = 0; k < 3; ++k)
                AddRail(s, 27 + k, ALC_X0 + (float)k, ALC_X0 + (float)(k + 1), LANE_B_Z0 - RAIL_HALF, LANE_B_Z0 + RAIL_HALF, B + 2.0f * RUN_RISE + L, B + 2.0f * RUN_RISE + H);
        }
    }
    // The shaft's own walls above the tile walls (6 m): they keep a body on the flight and shut the doorway above head height.
    const float xa = ALC_X0 - TILE_SIZE * 0.5f, xb = ALC_X1 + TILE_SIZE * 0.5f, za = UP_Z0 - TILE_SIZE * 0.5f, zb = UP_Z1 + TILE_SIZE * 0.5f;
    AddBox(xa, xb, za, UP_Z0, SHAFT_WALL_Y0, SHAFT_TOP_Y, STAIR_BOX_WALL);          // north
    AddBox(xa, xb, UP_Z1, zb, SHAFT_WALL_Y0, SHAFT_TOP_Y, STAIR_BOX_WALL);          // south
    AddBox(ALC_X1, xb, UP_Z0, UP_Z1, SHAFT_WALL_Y0, SHAFT_TOP_Y, STAIR_BOX_WALL);   // east
    AddBox(xa, ALC_X0, UP_Z0, UP_Z1, SHAFT_WALL_Y0, SHAFT_TOP_Y, STAIR_BOX_WALL);   // west
}

const StairBox *Stair_Box(int i) { Build(); return (i >= 0 && i < g_count) ? &g_boxes[i] : NULL; }
int Stair_BoxCount(void) { Build(); return g_count; }

// ---- the frames --------------------------------------------------------------------------------------------------------------------
static inline float LX(const FloorMap *f, int c, float x) { return Bay_LocalX(f->w, c, x); }
static inline float LZ(const FloorMap *f, int c, float z) { return Bay_LocalZ(f->h, c, z); }
static inline float WX(const FloorMap *f, int c, float x) { return Bay_WorldX(f->w, c, x); }
static inline float WZ(const FloorMap *f, int c, float z) { return Bay_WorldZ(f->h, c, z); }

StairBox Stair_WorldBox(const FloorMap *f, int c, const StairBox *b)
{
    StairBox o = *b;
    float a = WX(f, c, b->x0), d = WX(f, c, b->x1);
    o.x0 = a < d ? a : d; o.x1 = a < d ? d : a;
    a = WZ(f, c, b->z0); d = WZ(f, c, b->z1);
    o.z0 = a < d ? a : d; o.z1 = a < d ? d : a;
    return o;
}

bool Stair_InBay(const FloorMap *f, int c, float x, float z, float margin)
{
    if (!Floor_StairActive(f, c)) return false;
    const float lx = LX(f, c, x), lz = LZ(f, c, z);
    return lx >= ALC_X0 - TILE_SIZE - margin && lx <= ALC_X1 + TILE_SIZE + margin && lz >= UP_Z0 - TILE_SIZE - margin && lz <= UP_Z1 + TILE_SIZE + margin;
}

// ---- broken railings -----------------------------------------------------------------------------------------------------------------
// Each flight above its first storey has one or two gaps in its railings on every floor: a stretch of two units (two metres: a body fits) or a
// whole landing edge. Which ones follows from the floor's seed, its number and the corner, with integer arithmetic only, so every machine agrees.
static uint32_t Mix32(uint32_t x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; }

// Bit u of masks[s] is set when unit u of storey s is broken.
static void RailMasks(const FloorMap *f, int c, uint32_t masks[STAIR_STOREYS])
{
    for (int s = 0; s < STAIR_STOREYS; ++s) {
        masks[s] = 0;
        if (s == 0) continue;
        const uint32_t h = Mix32(f->seed ^ Mix32((uint32_t)f->floorNumber * 4u + (uint32_t)c) ^ (uint32_t)(s * 0x9e3779b1u));
        const int gaps = 1 + (int)((h >> 5) & 1u);
        for (int k = 0; k < gaps; ++k) {
            const int p = (int)(Mix32(h + (uint32_t)k * 0x85ebca6bU) % 26u);        // a unit of 0..25
            if (p == 16 || p == 17) { masks[s] |= 1u << p; continue; }              // a landing edge goes whole
            const int start = p < 8 ? 0 : (p < 16 ? 8 : 18), a = start + ((p - start) & ~1);
            masks[s] |= (3u << a);                                                  // a stretch of two units in one run, two-aligned
        }
    }
}

bool Stair_RailBroken(const FloorMap *f, int c, int id)
{
    const int s = id >> 5, u = id & 31;
    if (s < 0 || s >= STAIR_STOREYS || u >= 26 || !Floor_StairActive(f, c)) return false;
    uint32_t m[STAIR_STOREYS];
    RailMasks(f, c, m);
    return ((m[s] >> u) & 1u) != 0;
}

// ---- the player's queries (declared in staircase.h) --------------------------------------------------------------------------------
float Staircase_GroundHeight(const FloorMap *f, float x, float z, float y)
{
    Build();
    float ground = 0.0f;
    const float reach = y + STEP_UP_MAX + 0.001f;
    for (int c = 0; c < CORNERS; ++c) {
        if (!Stair_InBay(f, c, x, z, 0.0f)) continue;
        const float lx = LX(f, c, x), lz = LZ(f, c, z);
        for (int i = 0; i < g_count; ++i) {
            const StairBox *b = &g_boxes[i];
            if (b->kind != STAIR_BOX_SOLID) continue;
            if (lx < b->x0 || lx > b->x1 || lz < b->z0 || lz > b->z1) continue;
            if (b->y1 <= reach && b->y1 > ground) ground = b->y1;
        }
    }
    return ground;
}

bool Staircase_Blocked(const FloorMap *f, float x, float z, float radius, float y, float height)
{
    Build();
    const float reach = y + STEP_UP_MAX + 0.001f;
    for (int c = 0; c < CORNERS; ++c) {
        if (!Stair_InBay(f, c, x, z, radius)) continue;
        const float lx = LX(f, c, x), lz = LZ(f, c, z);
        uint32_t broken[STAIR_STOREYS];
        RailMasks(f, c, broken);
        for (int i = 0; i < g_count; ++i) {
            const StairBox *b = &g_boxes[i];
            if (lx < b->x0 - radius || lx > b->x1 + radius || lz < b->z0 - radius || lz > b->z1 + radius) continue;
            if (b->kind == STAIR_BOX_RAIL && ((broken[b->rail >> 5] >> (b->rail & 31)) & 1u)) continue;      // a gap in the railing
            if (b->y1 > reach && b->y0 < y + height - 0.05f) return true;
        }
    }
    return false;
}

// ---- shots and spiders -------------------------------------------------------------------------------------------------------------
bool Stair_Raycast(const FloorMap *f, Vector3 o0, Vector3 d0, float maxDist, float *tOut, Vector3 *nOut)
{
    Build();
    float best = maxDist;
    bool hit = false;
    int bestAxis = 0, bestCorner = 0;
    float bestSign = 1.0f;
    for (int c = 0; c < CORNERS; ++c) {
        if (!Floor_StairActive(f, c)) continue;
        const float org[3] = { LX(f, c, o0.x), o0.y, LZ(f, c, o0.z) };
        const float dir[3] = { Bay_East(c) ? d0.x : -d0.x, d0.y, Bay_South(c) ? -d0.z : d0.z };
        // A ray that never comes near this bay cannot hit it: a cheap test on the ray's segment against the bay's plan.
        const float ex = org[0] + dir[0] * best, ez = org[2] + dir[2] * best;
        const float lo0 = ALC_X0 - TILE_SIZE, hi0 = ALC_X1 + TILE_SIZE, lo2 = UP_Z0 - TILE_SIZE, hi2 = UP_Z1 + TILE_SIZE;
        if ((org[0] < lo0 && ex < lo0) || (org[0] > hi0 && ex > hi0) || (org[2] < lo2 && ez < lo2) || (org[2] > hi2 && ez > hi2)) continue;
        for (int i = 0; i < g_count; ++i) {
            const StairBox *b = &g_boxes[i];
            if (b->kind == STAIR_BOX_RAIL) continue;
            const float lo[3] = { b->x0, b->y0, b->z0 }, hi[3] = { b->x1, b->y1, b->z1 };
            if (org[0] > lo[0] && org[0] < hi[0] && org[1] > lo[1] && org[1] < hi[1] && org[2] > lo[2] && org[2] < hi[2]) continue;   // starts inside
            float tmin = 0.0f, tmax = best;
            int axis = -1;
            float sign = 1.0f;
            bool miss = false;
            for (int a = 0; a < 3; ++a) {
                if (fabsf(dir[a]) < 1e-8f) {
                    if (org[a] < lo[a] || org[a] > hi[a]) { miss = true; break; }
                    continue;
                }
                const float inv = 1.0f / dir[a];
                float t0 = (lo[a] - org[a]) * inv, t1 = (hi[a] - org[a]) * inv, sg = -1.0f;    // through the low face: the normal points the other way
                if (t0 > t1) { const float t = t0; t0 = t1; t1 = t; sg = 1.0f; }
                if (t0 > tmin) { tmin = t0; axis = a; sign = sg; }
                if (t1 < tmax) tmax = t1;
                if (tmin > tmax) { miss = true; break; }
            }
            if (miss || axis < 0) continue;
            if (tmin < best) { best = tmin; hit = true; bestAxis = axis; bestSign = sign; bestCorner = c; }
        }
    }
    if (!hit) return false;
    if (tOut) *tOut = best;
    if (nOut) {
        *nOut = (Vector3){ 0.0f, 0.0f, 0.0f };
        if (bestAxis == 0) nOut->x = Bay_East(bestCorner) ? bestSign : -bestSign;
        else if (bestAxis == 1) nOut->y = bestSign;
        else nOut->z = Bay_South(bestCorner) ? -bestSign : bestSign;
    }
    return true;
}

static float Clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

bool Stair_PushOutSphere(const FloorMap *f, Vector3 *cw, float r)
{
    Build();
    bool moved = false;
    for (int cn = 0; cn < CORNERS; ++cn) {
        if (!Stair_InBay(f, cn, cw->x, cw->z, r)) continue;
        Vector3 cl = { LX(f, cn, cw->x), cw->y, LZ(f, cn, cw->z) };
        Vector3 *c = &cl;
        bool movedHere = false;
        for (int i = 0; i < g_count; ++i) {
            const StairBox *b = &g_boxes[i];
            if (b->kind == STAIR_BOX_RAIL) continue;
            if (c->x < b->x0 - r || c->x > b->x1 + r || c->y < b->y0 - r || c->y > b->y1 + r || c->z < b->z0 - r || c->z > b->z1 + r) continue;
            const float cx = Clampf(c->x, b->x0, b->x1), cy = Clampf(c->y, b->y0, b->y1), cz = Clampf(c->z, b->z0, b->z1);
            const float dx = c->x - cx, dy = c->y - cy, dz = c->z - cz;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 >= r * r) continue;
            if (d2 > 1e-10f) {
                const float dl = sqrtf(d2), k = (r - dl) / dl;
                c->x += dx * k; c->y += dy * k; c->z += dz * k;
            } else {                                                   // the centre is inside: leave by the nearest face
                const float gap[6] = { c->x - b->x0, b->x1 - c->x, c->y - b->y0, b->y1 - c->y, c->z - b->z0, b->z1 - c->z };
                int face = 0;
                for (int k = 1; k < 6; ++k) if (gap[k] < gap[face]) face = k;
                switch (face) {
                    case 0: c->x = b->x0 - r; break;
                    case 1: c->x = b->x1 + r; break;
                    case 2: c->y = b->y0 - r; break;
                    case 3: c->y = b->y1 + r; break;
                    case 4: c->z = b->z0 - r; break;
                    default: c->z = b->z1 + r; break;
                }
            }
            movedHere = true;
        }
        if (movedHere) { cw->x = WX(f, cn, cl.x); cw->y = cl.y; cw->z = WZ(f, cn, cl.z); moved = true; }
    }
    return moved;
}

float Stair_SurfaceDistance(const FloorMap *f, Vector3 p)
{
    Build();
    float best = 1e9f;
    for (int c = 0; c < CORNERS; ++c) {
        if (!Stair_InBay(f, c, p.x, p.z, 12.0f)) continue;
        const float lx = LX(f, c, p.x), lz = LZ(f, c, p.z);
        for (int i = 0; i < g_count; ++i) {
            const StairBox *b = &g_boxes[i];
            if (b->kind == STAIR_BOX_RAIL) continue;
            const float dx = lx - Clampf(lx, b->x0, b->x1), dy = p.y - Clampf(p.y, b->y0, b->y1), dz = lz - Clampf(lz, b->z0, b->z1);
            const float d = sqrtf(dx * dx + dy * dy + dz * dz);
            if (d < best) best = d;
        }
    }
    return best;
}

// ---- the route of a walking monster ----------------------------------------------------------------------------------------------
// A flight is a switchback, and a monster that only steers straight at its target runs into a railing. The route is a polyline over the
// storeys: per storey the foot of run A, the far end of run A and the landing, the start of run B, the top landing; from the second storey
// on a connector point first, where the previous top landing is joined to this foot (the segment from that landing to the connector point
// is the first of the storey's part of the route). The storey a point is on follows from its height.
#define LANE_A_MID ((LANE_A_Z0 + LANE_A_Z1) * 0.5f)
#define LANE_B_MID ((LANE_B_Z0 + LANE_B_Z1) * 0.5f)
#define LANDING_MID ((RUN_X_HIGH + ALC_X1) * 0.5f)
#define TOP_MID_X ((ALC_X0 + RUN_X_LOW) * 0.5f)
#define GATE_X (ALC_X0 - 3.0f)                      // in the hall, in front of the doorway into the bay
#define ROUTE_MAX_N (STAIR_STOREYS * 5)

static float k_rx[ROUTE_MAX_N], k_rz[ROUTE_MAX_N];
static int   k_rn = 0, k_first[STAIR_STOREYS], k_last[STAIR_STOREYS];
static bool  k_routeBuilt = false;

static void BuildRoute(void)
{
    if (k_routeBuilt) return;
    k_routeBuilt = true;
    k_rn = 0;
    for (int s = 0; s < STAIR_STOREYS; ++s) {
        if (s > 0) { k_first[s] = k_rn - 1; k_rx[k_rn] = TOP_MID_X; k_rz[k_rn++] = LANE_A_MID; } else k_first[s] = k_rn;     // storey s starts at the previous top landing: the connector is its first segment
        k_rx[k_rn] = RUN_X_LOW - 1.0f;  k_rz[k_rn++] = LANE_A_MID;
        k_rx[k_rn] = LANDING_MID;       k_rz[k_rn++] = LANE_A_MID;
        k_rx[k_rn] = LANDING_MID;       k_rz[k_rn++] = LANE_B_MID;
        k_rx[k_rn] = TOP_MID_X;         k_rz[k_rn++] = LANE_B_MID;
        k_last[s] = k_rn - 1;
    }
}

// The storey a point on the flight belongs to, from its height. The top landing of a storey is level with the next storey's foot and stands over
// the same plan, so a point of lane B (the top landing and the last tread of run B) at exactly that height is still this storey's; the
// connector (z below lane B) is the next storey's.
static int StoreyOf(float x, float z, float y)
{
    int s = (int)((y + 0.01f) / STAIR_STOREY_RISE);
    if (s > 0 && x <= RUN_X_HIGH && z >= LANE_B_Z0 && y - (float)s * STAIR_STOREY_RISE < 0.05f) --s;
    return s < 0 ? 0 : (s >= STAIR_STOREYS ? STAIR_STOREYS - 1 : s);
}

static float RouteS(int vertex)                     // distance along the route of a vertex
{
    float s = 0.0f;
    for (int i = 0; i < vertex; ++i) s += hypotf(k_rx[i + 1] - k_rx[i], k_rz[i + 1] - k_rz[i]);
    return s;
}

static float RouteProject(float px, float pz, int storey)       // distance along the route of the nearest point on the storey's part of it
{
    float bestD2 = 1e30f, bestS = RouteS(k_first[storey]);
    for (int i = k_first[storey]; i < k_last[storey]; ++i) {
        const float sx = k_rx[i + 1] - k_rx[i], sz = k_rz[i + 1] - k_rz[i], len = hypotf(sx, sz);
        const float t = Clampf(((px - k_rx[i]) * sx + (pz - k_rz[i]) * sz) / (len * len), 0.0f, 1.0f);
        const float qx = k_rx[i] + sx * t - px, qz = k_rz[i] + sz * t - pz, d2 = qx * qx + qz * qz;
        if (d2 <= bestD2 + 1e-4f) { if (d2 < bestD2) bestD2 = d2; bestS = RouteS(i) + len * t; }       // a tie goes to the later segment: the top landing is also where the connector starts
    }
    return bestS;
}

static bool OnFlightBase(float x, float z, float y)
{
    return x >= ALC_X0 && x <= ALC_X1 && z >= LANE_A_Z0 && z <= LANE_B_Z1 && y > 0.2f;
}

bool Stair_OnFlight(const FloorMap *f, float x, float z, float y)
{
    for (int c = 0; c < CORNERS; ++c)
        if (Stair_InBay(f, c, x, z, 0.0f) && OnFlightBase(LX(f, c, x), LZ(f, c, z), y)) return true;
    return false;
}

static bool ChaseWaypointBase(Vector3 from, Vector3 to, float *wx, float *wz)
{
    BuildRoute();
    const bool onE = OnFlightBase(from.x, from.z, from.y), onT = OnFlightBase(to.x, to.z, to.y);
    if (!onE && !onT) return false;
    if (!onE) {                                     // on the floor, the target is up on the flight
        // Outside the bay: to the doorway first (until in front of it and in line with it), then in through it to the foot.
        if (from.x < ALC_X0 - 0.5f && (from.x < GATE_X - 0.5f || fabsf(from.z - LANE_A_MID) > 2.5f)) { *wx = GATE_X; *wz = LANE_A_MID; return true; }
        if (hypotf(from.x - k_rx[0], from.z - k_rz[0]) > 1.0f) { *wx = k_rx[0]; *wz = k_rz[0]; return true; }    // inside: to the foot of run A
        *wx = k_rx[1]; *wz = k_rz[1];               // at the foot: walk onto it
        return true;
    }
    const float sE = RouteProject(from.x, from.z, StoreyOf(from.x, from.z, from.y));
    const float sT = onT ? RouteProject(to.x, to.z, StoreyOf(to.x, to.z, to.y)) : -1.0f;
    if (sT < sE - 0.6f) {                           // the target is below: back down the way it came
        int v = -1;
        for (int i = 0; i < k_rn; ++i) if (RouteS(i) < sE - 0.05f) v = i;
        if (v < 0) return false;                    // at the very foot: walk off at it
        *wx = k_rx[v]; *wz = k_rz[v];
        return true;
    }
    if (sT > sE + 0.6f) {                           // the target is above: on to the next corner, unless it is before it
        int v = -1;
        for (int i = 0; i < k_rn; ++i) if (RouteS(i) > sE + 0.05f) { v = i; break; }
        if (v < 0 || sT <= RouteS(v)) return false;
        *wx = k_rx[v]; *wz = k_rz[v];
        return true;
    }
    return false;                                   // close enough: straight at it
}

bool Stair_ChaseWaypoint(const FloorMap *f, Vector3 from, Vector3 to, float *wx, float *wz)
{
    for (int c = 0; c < CORNERS; ++c) {
        if (!Floor_StairActive(f, c)) continue;
        const bool nearE = Stair_InBay(f, c, from.x, from.z, 1.0f), nearT = Stair_InBay(f, c, to.x, to.z, 1.0f);
        if (!nearE && !nearT) continue;
        const Vector3 lf = { LX(f, c, from.x), from.y, LZ(f, c, from.z) }, lt = { LX(f, c, to.x), to.y, LZ(f, c, to.z) };
        float bx, bz;
        if (!ChaseWaypointBase(lf, lt, &bx, &bz)) continue;
        *wx = WX(f, c, bx); *wz = WZ(f, c, bz);
        return true;
    }
    return false;
}

// ---- the portal ----------------------------------------------------------------------------------------------------------------------
void Stair_PortalPoint(const FloorMap *f, int c, float *x, float *y, float *z, float *facingYaw)
{
    *x = WX(f, c, ALC_X0);
    *y = STAIR_TOP_Y + PORTAL_H * 0.5f;
    *z = WZ(f, c, PORTAL_Z);
    // The yaw of a player looking at the portal from inside the bay: west in the base frame (the portal is in the west wall), east in a bay
    // on the west side. The player looks along (sin yaw, cos yaw), so west is -pi/2.
    *facingYaw = Bay_East(c) ? -1.5707963f : 1.5707963f;
}

int Stair_PortalNear(const FloorMap *f, Vector3 p)
{
    for (int c = 0; c < CORNERS; ++c) {
        if (!Stair_InBay(f, c, p.x, p.z, 0.0f)) continue;
        const float lx = LX(f, c, p.x), lz = LZ(f, c, p.z);
        if (lx < ALC_X0 + 2.0f && fabsf(lz - PORTAL_Z) < PORTAL_W * 0.5f + 0.4f && p.y > STAIR_TOP_Y - 0.6f && p.y < STAIR_TOP_Y + 1.6f) return c;
    }
    return -1;
}
