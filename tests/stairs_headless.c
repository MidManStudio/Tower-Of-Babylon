// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "stairs_headless.c"
// ============================================================================
// Round R5: the four flights of the corner stair bays, four storeys (32 m) each, mirrored from one layout. The test generates real floors, walks
// the real player controller up every flight that is built (steering it along the monsters' route, Stair_ChaseWaypoint, with the stick held
// forward), and checks the geometry the player, the shots and the monsters see. Everything is inside the macro so mray's build, which compiles
// every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DSTAIRS_HEADLESS_TEST -Isrc -Iraylib/src tests/stairs_headless.c src/player/player_controller.c src/dungeon/staircase.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -o stairs_headless
// Run:
//   ./stairs_headless
#ifdef STAIRS_HEADLESS_TEST

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "dungeon/dungeon_generator.h"
#include "dungeon/floor_access.h"
#include "dungeon/stair_collision.h"
#include "dungeon/stair_layout.h"
#include "dungeon/staircase.h"
#include "player/player_controller.h"

static int g_railCubes = 0;     // boxes drawn in the railings' colour (120, 30, 30)
void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; if (c.r == 120 && c.g == 30 && c.b == 30) ++g_railCubes; }
void DrawCylinderEx(Vector3 a, Vector3 b, float r0, float r1, int sides, Color c) { (void)a; (void)b; (void)r0; (void)r1; (void)sides; (void)c; }
bool CheckObstacleCollision(Vector3 pos, float radius) { (void)pos; (void)radius; return false; }

static FloorMap g_floor[CORNERS];       // a floor for each corner, with that corner's flight built
static int g_floorNo[CORNERS];
static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

#define DT (1.0f / 60.0f)

static PlayerController Place(float x, float y, float z, float yaw)
{
    PlayerController p;
    InitPlayerController(&p, x, z);
    TeleportPlayer(&p, (Vector3){ x, y, z }, yaw);
    return p;
}

// A floor of 45 or 64 tiles on a side for each corner, the first floor number from 1 whose flight is built in that corner.
static void MakeFloors(int tiles)
{
    for (int c = 0; c < CORNERS; ++c) {
        for (int n = 1; n < 400; ++n) {
            GenerateFloorMapSized(&g_floor[c], n, 12345678u, tiles, tiles);
            if (Floor_StairActive(&g_floor[c], c)) { g_floorNo[c] = n; break; }
        }
    }
}

// Walks the player up corner c's flight: from the foot, stick forward, yaw toward the route's next waypoint (or the top landing's middle when
// the route says to go straight). Returns the frames it took, or -1 when the player stopped getting higher for six seconds (a landing takes about three to cross).
static int ClimbToTop(const FloorMap *f, int c, PlayerController *p, float *maxStepOut, bool *airborne)
{
    Vector3 top;
    float topYaw;
    Staircase_TopPoint(f, c, &top, &topYaw);
    float maxStep = 0.0f, bestY = 0.0f;
    int lastGain = 0;
    *airborne = false;
    for (int i = 0; i < 60 * 240; ++i) {
        float wx = top.x, wz = top.z;
        float rx, rz;
        if (Stair_ChaseWaypoint(f, p->position, top, &rx, &rz)) { wx = rx; wz = rz; }
        p->yaw = atan2f(wx - p->position.x, wz - p->position.z);
        const float y0 = p->position.y;
        UpdatePlayerController(p, (Vector2){ 0.0f, -1.0f }, (Vector2){ 0.0f, 0.0f }, DT, f);
        const float dy = fabsf(p->position.y - y0);
        if (dy > maxStep) maxStep = dy;
        if (!p->isGrounded && p->position.y > 0.5f) *airborne = true;
        if (p->position.y > bestY + 0.01f) { bestY = p->position.y; lastGain = i; }
        if (p->position.y >= STAIR_TOP_Y - 0.01f && hypotf(p->position.x - top.x, p->position.z - top.z) < 0.5f) { *maxStepOut = maxStep; return i; }
        if (i - lastGain > 360) break;
    }
    *maxStepOut = maxStep;
    return -1;
}

static void TestBoxes(void)
{
    printf("the boxes\n");
    Check(Stair_BoxCount() > 240 && Stair_BoxCount() <= 320, "four storeys of steps, landings, railings and the shaft walls: about 260 boxes");
    int solid = 0, rail = 0, wall = 0, floating = 0;
    float top = 0.0f;
    for (int i = 0; i < Stair_BoxCount(); ++i) {
        const StairBox *b = Stair_Box(i);
        if (b->kind == STAIR_BOX_SOLID) { ++solid; if (b->y0 > 0.0f) ++floating; if (b->y1 > top) top = b->y1; }
        else if (b->kind == STAIR_BOX_RAIL) ++rail; else ++wall;
    }
    Check(wall == 4 && rail == 110 && solid >= 130, "4 shaft walls, 110 railing bars (27 a storey, 29 on the top one) and 34 or more steps and landings per storey");
    Check(floating > solid / 2, "the upper three storeys are slabs that hang free (the floor under them is open)");
    Check(fabsf(top - STAIR_TOP_Y) < 0.01f, "the highest surface is 32 m up");
    Check(Stair_Box(Stair_BoxCount()) == NULL && Stair_Box(-1) == NULL, "Stair_Box ends with NULL");
}

static void TestMirror(void)
{
    printf("the four corners are one flight mirrored\n");
    // Base point: the middle of run A's fourth step, on its lane: the ground is 4 steps (1 m) high there.
    const float bx = RUN_X_LOW + 3.5f * STEP_TREAD, bz = (LANE_A_Z0 + LANE_A_Z1) * 0.5f;
    for (int c = 0; c < CORNERS; ++c) {
        const FloorMap *f = &g_floor[c];
        const float wx = Bay_WorldX(f->w, c, bx), wz = Bay_WorldZ(f->h, c, bz);
        const float g = Staircase_GroundHeight(f, wx, wz, 1.0f);
        char msg[120];
        snprintf(msg, sizeof msg, "corner %d: the fourth step of run A is 1 m high where the mirror puts it", c);
        Check(fabsf(g - 1.0f) < 0.001f, msg);
        const float up = Staircase_GroundHeight(f, wx, wz, 9.0f);
        snprintf(msg, sizeof msg, "corner %d: from 9 m up, the next surface down is the storey above (the slab 8 m up + 1 m)", c);
        Check(fabsf(up - 9.0f) < 0.001f, msg);
        Check(Staircase_GroundHeight(f, 40.0f, 40.0f, 0.0f) == 0.0f, "far from every bay the ground is the floor");
    }
}

static void TestBlocking(void)
{
    printf("what blocks\n");
    const FloorMap *f = &g_floor[CORNER_NE];
    const float railBX = RUN_X_LOW + 4.0f, railBZ = LANE_A_Z0;
    const float rx = Bay_WorldX(f->w, CORNER_NE, railBX), rz = Bay_WorldZ(f->h, CORNER_NE, railBZ);
    Check(Staircase_Blocked(f, rx, rz, 0.2f, 1.5f, 1.8f), "a railing blocks a body at its height");
    Check(!Staircase_Blocked(f, rx - 6.0f, rz - 3.0f, 0.2f, 0.0f, 1.8f), "open floor in the bay in front of the flight does not");
    const float wx = Bay_WorldX(f->w, CORNER_NE, ALC_X0 - 1.0f), wz = Bay_WorldZ(f->h, CORNER_NE, PORTAL_Z);
    Check(Staircase_Blocked(f, wx, wz, 0.3f, STAIR_TOP_Y, 1.8f), "the shaft wall stops a body on the top landing from walking out over the tile wall");
    const float dx = Bay_WorldX(f->w, CORNER_NE, ALC_X0 - 1.0f), dz = Bay_WorldZ(f->h, CORNER_NE, 9.0f);
    Check(!Staircase_Blocked(f, dx, dz, 0.3f, 0.0f, 1.8f), "the doorway at floor level is open (the shaft wall starts above head height)");
    // A corner with no flight has nothing of it.
    for (int c = 0; c < CORNERS; ++c)
        if (!Floor_StairActive(f, c)) {
            const float ix = Bay_WorldX(f->w, c, RUN_X_LOW + 4.0f), iz = Bay_WorldZ(f->h, c, LANE_A_Z0);
            Check(!Staircase_Blocked(f, ix, iz, 0.2f, 1.5f, 1.8f) && Staircase_GroundHeight(f, ix, iz, 5.0f) == 0.0f, "an empty bay has no steps, no railing");
            break;
        }
}

static void TestShotsAndSpheres(void)
{
    printf("shots, spheres, distance\n");
    const FloorMap *f = &g_floor[CORNER_SW];
    const float x = Bay_WorldX(f->w, CORNER_SW, 80.0f), z = Bay_WorldZ(f->h, CORNER_SW, 8.0f);
    float t; Vector3 n;
    Check(Stair_Raycast(f, (Vector3){ x, 3.0f, z }, (Vector3){ 0.0f, -1.0f, 0.0f }, 10.0f, &t, &n) && n.y > 0.9f && t < 3.0f, "a shot down at the flight hits a step from above, normal up");
    // Along the run A lane toward the bay's corner the steps rise: a flat shot at 1 m from the foot hits a riser, whose normal faces back (mirrored).
    const float sx = Bay_WorldX(f->w, CORNER_SW, 75.0f), sz = Bay_WorldZ(f->h, CORNER_SW, 8.0f);
    const float dirx = Bay_East(CORNER_SW) ? 1.0f : -1.0f;
    Check(Stair_Raycast(f, (Vector3){ sx, 1.2f, sz }, (Vector3){ dirx, 0.0f, 0.0f }, 20.0f, &t, &n) && n.x * dirx < -0.9f, "a flat shot along the lane hits a riser whose normal faces the shooter (mirrored with the corner)");
    Vector3 c = { Bay_WorldX(f->w, CORNER_SW, 80.25f), 2.2f, z };           // just under the top of the ninth step (2.25 m)
    Check(Stair_PushOutSphere(f, &c, 0.3f) && c.y > 2.25f + 0.29f && Stair_SurfaceDistance(f, c) >= 0.29f, "a sphere just under a step's top is pushed up out of it, to a sphere radius above");
    Check(Stair_SurfaceDistance(f, (Vector3){ 40.0f, 1.0f, 40.0f }) > 1e8f, "far from a bay the distance is large");
}

static void TestClimb(const char *name)
{
    printf("climbing every flight with the real player controller (%s)\n", name);
    for (int c = 0; c < CORNERS; ++c) {
        const FloorMap *f = &g_floor[c];
        Vector3 foot;
        float yaw;
        Staircase_FootPoint(f, c, &foot, &yaw);
        PlayerController p = Place(foot.x, 0.0f, foot.z, yaw);
        float maxStep;
        bool air;
        const int frames = ClimbToTop(f, c, &p, &maxStep, &air);
        char msg[140];
        snprintf(msg, sizeof msg, "corner %d: climbs from the foot to the top landing, 32 m up (%d frames)", c, frames);
        Check(frames > 0, msg);
        snprintf(msg, sizeof msg, "corner %d: never leaves the ground and never rises more than a step in a frame (%.3f)", c, maxStep);
        Check(!air && maxStep <= 0.31f, msg);
        Check(Stair_PortalNear(f, p.position) == c, "at the top the portal of that corner is in reach, and no other");
        Check(Stair_PortalNear(f, foot) == -1, "at the foot it is not");
        float px, py, pz, pyaw;
        Stair_PortalPoint(f, c, &px, &py, &pz, &pyaw);
        Check(py > STAIR_TOP_Y && py < STAIR_TOP_Y + PORTAL_H + 0.01f && fabsf(px - Bay_WorldX(f->w, c, ALC_X0)) < 0.01f, "the portal stands in the west wall (mirrored) over the top landing");
    }
}

// ---- the railings (follow-up to round R5): bars that climb with the flight, some of them broken so that a player can fall -------------------
static FloorMap g_bare;      // a map with only what the railing gaps read: the seed, the floor number and the stair mask

static int BrokenIn(const FloorMap *f, int c, int storey) { int n = 0; for (int u = 0; u < 32; ++u) n += Stair_RailBroken(f, c, storey * 32 + u) ? 1 : 0; return n; }

static const StairBox *RailBox(int id)
{
    for (int i = 0; i < Stair_BoxCount(); ++i) { const StairBox *b = Stair_Box(i); if (b->kind == STAIR_BOX_RAIL && b->rail == id) return b; }
    return NULL;
}

static void TestRails(void)
{
    printf("the railings\n");
    // Geometry: bars with a gap under them, not walls; one per id; low near the foot and high near the landing.
    bool seen[STAIR_STOREYS * 32] = { false };
    int rails = 0, dup = 0, tall = 0, low = 0;
    for (int i = 0; i < Stair_BoxCount(); ++i) {
        const StairBox *b = Stair_Box(i);
        if (b->kind != STAIR_BOX_RAIL) continue;
        ++rails;
        if (b->rail >= STAIR_STOREYS * 32 || seen[b->rail]) ++dup; else seen[b->rail] = true;
        if (b->y1 - b->y0 > 1.0f) ++tall;
        if (b->y1 - b->y0 < 0.5f) ++low;
    }
    Check(rails == 110 && dup == 0, "every railing bar has an id of its own (storey * 32 + unit)");
    Check(tall == 0 && low == 0, "no bar is taller than a metre or shorter than half of one: bars, not a wall (the old ones were 5 m high at the foot)");
    const StairBox *foot = RailBox(0), *head = RailBox(7);
    Check(foot && head && foot->y1 < 1.6f && head->y1 > 4.5f && head->y1 < 5.1f, "a bar near the foot is by the first steps (under 1.6 m), one near the landing by the 4 m mark");
    Check(RailBox(26) != NULL && RailBox(27) == NULL && RailBox(3 * 32 + 27) != NULL && RailBox(3 * 32 + 26) == NULL, "the connector's edge bar exists below the top storey, the top landing's three on the top one only");

    // Which are broken: from the seed, the floor number and the corner alone.
    memset(&g_bare, 0, sizeof g_bare);
    g_bare.stairMask = 15;
    int rule = 1, pairs = 1, never = 1, variety = 0, apart = 0, repeat = 1;
    unsigned seenMask[64]; int nm = 0;
    for (int fl = 1; fl <= 200; ++fl) {
        g_bare.floorNumber = fl; g_bare.seed = (unsigned)fl * 2654435761u;
        for (int c = 0; c < CORNERS; ++c) {
            if (BrokenIn(&g_bare, c, 0) != 0) rule = 0;
            for (int sto = 1; sto < STAIR_STOREYS; ++sto) { const int n = BrokenIn(&g_bare, c, sto); if (n < 1 || n > 4) rule = 0; }
            for (int sto = 0; sto < STAIR_STOREYS; ++sto)
                for (int u = 0; u < 32; ++u) {
                    const bool b = Stair_RailBroken(&g_bare, c, sto * 32 + u);
                    if (b && u >= 26) never = 0;
                    if (b && ((u >= 0 && u < 16) || (u >= 18 && u < 26)) && !Stair_RailBroken(&g_bare, c, sto * 32 + (u ^ 1))) pairs = 0;
                    if (b != Stair_RailBroken(&g_bare, c, sto * 32 + u)) repeat = 0;
                }
        }
        unsigned m = 0;
        for (int u = 0; u < 32; ++u) m |= (unsigned)Stair_RailBroken(&g_bare, 0, 32 + u) << u;
        bool known = false;
        for (int k = 0; k < nm; ++k) if (seenMask[k] == m) known = true;
        if (!known && nm < 64) seenMask[nm++] = m;
        unsigned m1 = 0;
        for (int u = 0; u < 32; ++u) m1 |= (unsigned)Stair_RailBroken(&g_bare, 1, 32 + u) << u;
        if (m1 != m) ++apart;
    }
    variety = nm;
    Check(rule, "over 200 floors: the first storey is never broken, each higher one has one or two gaps (1 to 4 units)");
    Check(pairs, "a gap in a run is two units (two metres, a body fits) and two-aligned");
    Check(never, "the connector's edge and the top landing's bars are never broken");
    Check(repeat, "the same floor gives the same gaps every time (no state)");
    Check(variety >= 30, "the gaps are different from floor to floor (30 or more different patterns in 200 floors)");
    Check(apart > 100, "and from corner to corner on the same floor");
    g_bare.floorNumber = 7; g_bare.seed = 99u; g_bare.stairMask = 5;       // corners 0 and 2 only
    Check(!Stair_RailBroken(&g_bare, 1, 32 + 3) && !Stair_RailBroken(&g_bare, 1, 64 + 3) && !Stair_RailBroken(&g_bare, 1, 96 + 3), "a corner with no flight has no broken railing");

    // Physics: a body at a bar blocks exactly when the bar is whole, in every corner (mirrored) and on every storey.
    int tried = 0, wrong = 0;
    for (int c = 0; c < CORNERS; ++c) {
        const FloorMap *f = &g_floor[c];
        for (int sto = 0; sto < STAIR_STOREYS; ++sto)
            for (int u = 0; u < 30; ++u) {
                const StairBox *b = RailBox(sto * 32 + u);
                if (!b) continue;
                const float bx = 0.5f * (b->x0 + b->x1), bz = 0.5f * (b->z0 + b->z1);
                const float wx = Bay_WorldX(f->w, c, bx), wz = Bay_WorldZ(f->h, c, bz);
                const bool blocked = Staircase_Blocked(f, wx, wz, 0.2f, b->y0 - RAIL_LOW, 1.8f);
                ++tried;
                if (blocked == Stair_RailBroken(f, c, sto * 32 + u)) { ++wrong; if (wrong < 4) printf("    corner %d storey %d unit %d: blocked %d broken %d\n", c, sto, u, blocked, Stair_RailBroken(f, c, sto * 32 + u)); }
            }
    }
    char msg[140];
    snprintf(msg, sizeof msg, "a body at a bar is blocked when the bar is whole and walks through when it is broken (%d tried, %d wrong)", tried, wrong);
    Check(tried > 400 && wrong == 0, msg);

    // The real player: walks out through a gap and falls; walks at a whole bar of the same run and stays up.
    int fell = 0, stayed = 0, fallsTried = 0;
    for (int c = 0; c < CORNERS && fallsTried < 6; ++c) {
        const FloorMap *f = &g_floor[c];
        for (int sto = 1; sto < STAIR_STOREYS && fallsTried < 6; ++sto)
            for (int u = 0; u < 26 && fallsTried < 6; ++u) {
                if (u == 16 || u == 17) continue;
                const bool broken = Stair_RailBroken(f, c, sto * 32 + u);
                if (!broken) {
                    const int mate = (u < 8) ? 0 : (u < 16 ? 8 : 18);          // test a whole bar only next to a gap, in the same run
                    bool nearGap = false;
                    for (int k = mate; k < mate + 8; ++k) if (Stair_RailBroken(f, c, sto * 32 + k)) nearGap = true;
                    if (!nearGap || (u & 7) != 0) continue;
                }
                const StairBox *b = RailBox(sto * 32 + u);
                const float bx = 0.5f * (b->x0 + b->x1), tread = b->y0 - RAIL_LOW;
                const float inZ = (u < 8) ? LANE_A_Z1 - 1.5f : (u < 16 ? LANE_A_Z0 + 1.5f : LANE_B_Z0 + 1.5f), outZ = (u < 8) ? inZ + 3.0f : (u < 16 ? inZ - 3.0f : inZ - 3.0f);
                const float sx = Bay_WorldX(f->w, c, bx), sz = Bay_WorldZ(f->h, c, inZ), ex = Bay_WorldX(f->w, c, bx), ez = Bay_WorldZ(f->h, c, outZ);
                PlayerController p = Place(sx, tread, sz, atan2f(ex - sx, ez - sz));
                for (int i = 0; i < 30; ++i) UpdatePlayerController(&p, (Vector2){ 0.0f, 0.0f }, (Vector2){ 0.0f, 0.0f }, DT, f);
                for (int i = 0; i < 150; ++i) UpdatePlayerController(&p, (Vector2){ 0.0f, -1.0f }, (Vector2){ 0.0f, 0.0f }, DT, f);
                ++fallsTried;
                if (broken && p.position.y < tread - 3.0f) ++fell;
                if (!broken && p.position.y > tread - 0.6f) ++stayed;
                if ((broken && p.position.y >= tread - 3.0f) || (!broken && p.position.y <= tread - 0.6f))
                    printf("    corner %d storey %d unit %d broken %d: tread %.2f ended %.2f\n", c, sto, u, broken, tread, p.position.y);
            }
    }
    // Drawing: a broken bar is not drawn. A viewer in the middle of each bay, on the second storey, sees the bars within 20 m up and down.
    int drawOk = 1, drawnTotal = 0;
    for (int c = 0; c < CORNERS; ++c) {
        const FloorMap *f = &g_floor[c];
        const Vector3 v = { Bay_WorldX(f->w, c, 80.0f), 12.0f, Bay_WorldZ(f->h, c, 8.0f) };
        int expect = 0;
        for (int cc = 0; cc < CORNERS; ++cc) {
            if (!Floor_StairActive(f, cc) || !Stair_InBay(f, cc, v.x, v.z, 40.0f)) continue;
            for (int i = 0; i < Stair_BoxCount(); ++i) {
                const StairBox *b = Stair_Box(i);
                if (b->kind != STAIR_BOX_RAIL || b->y0 > v.y + 20.0f || b->y1 < v.y - 20.0f) continue;
                if (!Stair_RailBroken(f, cc, b->rail)) ++expect;
            }
        }
        g_railCubes = 0;
        DrawStairs(f, NULL, v);
        drawnTotal += g_railCubes;
        if (g_railCubes != expect || expect == 0) drawOk = 0;
    }
    snprintf(msg, sizeof msg, "the drawing leaves the broken bars out: in each bay exactly the whole bars in range are drawn (%d in all)", drawnTotal);
    Check(drawOk, msg);

    snprintf(msg, sizeof msg, "the real player walks out through a gap and falls (%d did) and stays on the flight at a whole bar (%d did), of %d tried", fell, stayed, fallsTried);
    Check(fallsTried >= 4 && fell + stayed == fallsTried && fell >= 2 && stayed >= 1, msg);
}

// The reach of a portal, edge by edge (found unchecked by tools/mutate_r5.py): the top landing in front of the opening, at the top, nowhere else.
static void TestPortalReach(void)
{
    printf("the portal's reach\n");
    int good = 0, bad = 0;
    for (int c = 0; c < CORNERS; ++c) {
        const FloorMap *f = &g_floor[c];
        // { base x, base z, height, in reach }
        static const struct { float x, z, y; int in; } T[] = {
            { 74.0f, 13.5f, 32.0f, 1 },  { 74.0f, 13.5f, 31.5f, 1 },  { 74.0f, 14.7f, 32.0f, 1 },  { 74.0f, 12.4f, 32.0f, 1 },  { 74.9f, 13.5f, 32.0f, 1 },
            { 74.0f, 13.5f, 0.0f, 0 },   { 74.0f, 13.5f, 8.0f, 0 },   { 74.0f, 13.5f, 24.0f, 0 },  { 74.0f, 13.5f, 31.0f, 0 },  { 74.0f, 13.5f, 36.0f, 0 },
            { 74.0f, 11.5f, 32.0f, 0 },  { 74.0f, 15.6f, 32.0f, 0 },  { 80.0f, 13.5f, 32.0f, 0 },  { 76.5f, 13.5f, 32.0f, 0 },
        };
        for (unsigned i = 0; i < sizeof T / sizeof T[0]; ++i) {
            const Vector3 p = { Bay_WorldX(f->w, c, T[i].x), T[i].y, Bay_WorldZ(f->h, c, T[i].z) };
            const int got = Stair_PortalNear(f, p);
            if ((T[i].in && got == c) || (!T[i].in && got == -1)) ++good;
            else { ++bad; if (bad < 4) printf("    corner %d point %u: got %d\n", c, i, got); }
        }
    }
    char msg[140];
    snprintf(msg, sizeof msg, "in reach: on the top landing in front of the opening (within 1.4 m sideways, 2 m of the west wall, 0.6 m under the top); out of it: lower, higher, sideways, further in (%d right, %d wrong)", good, bad);
    Check(bad == 0 && good == 14 * CORNERS, msg);
}

static void TestRoute(void)
{
    printf("the monsters' route\n");
    const FloorMap *f = &g_floor[CORNER_NW];
    Vector3 foot, top;
    float yaw;
    Staircase_FootPoint(f, CORNER_NW, &foot, &yaw);
    Staircase_TopPoint(f, CORNER_NW, &top, &yaw);
    float wx, wz;
    Check(Stair_ChaseWaypoint(f, (Vector3){ foot.x + 3.0f, 0.0f, foot.z }, top, &wx, &wz), "a monster on the floor chasing someone on the flight is given a waypoint");
    Check(!Stair_ChaseWaypoint(f, (Vector3){ 40.0f, 0.0f, 40.0f }, (Vector3){ 45.0f, 0.0f, 40.0f }, &wx, &wz), "with the stairs not involved it is given none");
    // Walk a point along the waypoints at 4 m per second: it must reach the top, climbing the storeys in order.
    Vector3 m = { foot.x, 0.0f, foot.z };
    float prevY = 0.0f;
    bool monotone = true;
    int steps = 0;
    for (; steps < 60 * 400; ++steps) {
        float gx = top.x, gz = top.z;
        if (Stair_ChaseWaypoint(f, m, top, &wx, &wz)) { gx = wx; gz = wz; }
        const float d = hypotf(gx - m.x, gz - m.z);
        if (d < 0.05f && hypotf(top.x - m.x, top.z - m.z) < 0.5f && m.y > STAIR_TOP_Y - 0.01f) break;
        const float k = fminf(1.0f, 4.0f * DT / (d + 1e-6f));
        m.x += (gx - m.x) * k; m.z += (gz - m.z) * k;
        m.y = Staircase_GroundHeight(f, m.x, m.z, m.y);
        if (m.y < prevY - 0.001f) monotone = false;
        prevY = m.y;
    }
    Check(steps < 60 * 400 && m.y > STAIR_TOP_Y - 0.01f, "a point steered along the waypoints reaches the top landing");
    Check(monotone, "and never goes down on the way up");
}

int main(void)
{
    MakeFloors(45);
    TestBoxes();
    TestMirror();
    TestBlocking();
    TestShotsAndSpheres();
    TestClimb("45 by 45");
    TestRails();
    TestPortalReach();
    TestRoute();
    MakeFloors(64);
    TestClimb("64 by 64: the bays follow the south and east edges");
    printf(g_failures ? "\n%d FAILED\n" : "\nall passed\n", g_failures);
    return g_failures ? 1 : 0;
}

#endif
