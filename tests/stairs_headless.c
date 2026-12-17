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

#include "dungeon/dungeon_generator.h"
#include "dungeon/floor_access.h"
#include "dungeon/stair_collision.h"
#include "dungeon/stair_layout.h"
#include "dungeon/staircase.h"
#include "player/player_controller.h"

void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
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
    Check(Stair_BoxCount() > 120 && Stair_BoxCount() <= 200, "four storeys of steps, landings, railings and the shaft walls: about 170 boxes");
    int solid = 0, rail = 0, wall = 0, floating = 0;
    float top = 0.0f;
    for (int i = 0; i < Stair_BoxCount(); ++i) {
        const StairBox *b = Stair_Box(i);
        if (b->kind == STAIR_BOX_SOLID) { ++solid; if (b->y0 > 0.0f) ++floating; if (b->y1 > top) top = b->y1; }
        else if (b->kind == STAIR_BOX_RAIL) ++rail; else ++wall;
    }
    Check(wall == 4 && rail >= 20 && solid >= 130, "4 shaft walls, railings, and 34 or more steps and landings per storey");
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
    TestRoute();
    MakeFloors(64);
    TestClimb("64 by 64: the bays follow the south and east edges");
    printf(g_failures ? "\n%d FAILED\n" : "\nall passed\n", g_failures);
    return g_failures ? 1 : 0;
}

#endif
