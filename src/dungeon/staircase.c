// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "staircase.h and staircase.c"
// ============================================================================
#include "staircase.h"

#include <math.h>

#include "floor_access.h"
#include "stair_collision.h"
#include "stair_layout.h"

// ---- Places -----------------------------------------------------------------
void Staircase_FootPoint(const FloorMap *f, int c, Vector3 *pos, float *yaw)
{
    int ax, az;
    Bay_Approach(f->w, f->h, c, &ax, &az);
    *pos = (Vector3){ Tile_ToWorld(ax), 0.0f, Tile_ToWorld(az) };
    *yaw = Bay_East(c) ? 1.5707963f : -1.5707963f;       // the door is in the wall that faces the floor: the way in is toward the corner, east for a bay on the east side
}

void Staircase_TopPoint(const FloorMap *f, int c, Vector3 *pos, float *yaw)
{
    float px, py, pz;
    Stair_PortalPoint(f, c, &px, &py, &pz, yaw);
    const float inX = Bay_East(c) ? 1.2f : -1.2f;            // a metre and a bit in front of the portal, into the bay
    *pos = (Vector3){ px + inX, STAIR_TOP_Y, pz };
}

// ---- Drawing ---------------------------------------------------------------
static Color Mix(Color a, Color b, float t)
{
    return (Color){ (unsigned char)((float)a.r + ((float)b.r - (float)a.r) * t),
                    (unsigned char)((float)a.g + ((float)b.g - (float)a.g) * t),
                    (unsigned char)((float)a.b + ((float)b.b - (float)a.b) * t), 255 };
}

static void Cuboid(float x0, float x1, float y0, float y1, float z0, float z1, Color c)
{
    DrawCube((Vector3){ 0.5f * (x0 + x1), 0.5f * (y0 + y1), 0.5f * (z0 + z1) }, x1 - x0, y1 - y0, z1 - z0, c);
}

// A box given in the base frame, drawn in corner c's.
static void BaseCuboid(const FloorMap *f, int c, float x0, float x1, float y0, float y1, float z0, float z1, Color col)
{
    const StairBox in = { x0, x1, z0, z1, y0, y1, 0, 0 };
    const StairBox w = Stair_WorldBox(f, c, &in);
    Cuboid(w.x0, w.x1, y0, y1, w.z0, w.z1, col);
}

#define STAIRS_DRAW_RANGE 40.0f
#define STAIRS_DRAW_Y     20.0f      // storeys more than this far above or below the viewer are skipped

static void DrawBay(const FloorMap *f, int c, float portalOpen, Vector3 viewer)
{
    bool brokenRail[STAIR_STOREYS * 32];                              // railing ids this floor has broken, for this corner
    for (int id = 0; id < STAIR_STOREYS * 32; ++id) brokenRail[id] = Stair_RailBroken(f, c, id);
    const Color body = (Color){ 50, 50, 58, 255 };
    const Color treadA = (Color){ 98, 92, 94, 255 };
    const Color treadB = (Color){ 80, 76, 80, 255 };
    const Color rail = (Color){ 120, 30, 30, 255 };
    const Color wall = (Color){ 52, 52, 60, 255 };
    const float xa = ALC_X0 - TILE_SIZE * 0.5f, xb = ALC_X1 + TILE_SIZE * 0.5f, za = UP_Z0 - TILE_SIZE * 0.5f, zb = UP_Z1 + TILE_SIZE * 0.5f;

    int solid = 0;
    for (int i = 0; i < Stair_BoxCount(); ++i) {
        const StairBox *b = Stair_Box(i);
        if (b->kind == STAIR_BOX_WALL) {                                  // the shaft above the tile walls
            if (b->y1 < viewer.y - STAIRS_DRAW_Y - 6.0f) continue;
            const float y0 = viewer.y - STAIRS_DRAW_Y > WALL_HEIGHT ? viewer.y - STAIRS_DRAW_Y : WALL_HEIGHT;
            const float y1 = viewer.y + STAIRS_DRAW_Y < b->y1 ? viewer.y + STAIRS_DRAW_Y : b->y1;
            if (y1 > y0) BaseCuboid(f, c, b->x0, b->x1, y0, y1, b->z0, b->z1, wall);
            continue;
        }
        if (b->y0 > viewer.y + STAIRS_DRAW_Y || b->y1 < viewer.y - STAIRS_DRAW_Y) { if (b->kind == STAIR_BOX_SOLID) ++solid; continue; }
        if (b->kind == STAIR_BOX_RAIL) { if (!brokenRail[b->rail]) BaseCuboid(f, c, b->x0, b->x1, b->y0, b->y1, b->z0, b->z1, rail); continue; }
        BaseCuboid(f, c, b->x0, b->x1, b->y0, b->y1, b->z0, b->z1, body);
        BaseCuboid(f, c, b->x0, b->x1, b->y1, b->y1 + 0.03f, b->z0, b->z1, (solid & 1) ? treadB : treadA);
        ++solid;
    }
    if (viewer.y > SHAFT_TOP_Y - STAIRS_DRAW_Y - 8.0f) BaseCuboid(f, c, xa, xb, SHAFT_TOP_Y, SHAFT_TOP_Y + 0.2f, za, zb, (Color){ 20, 20, 25, 255 });   // cap

    // The warp portal in the west wall over the top landing: a frame, and a plane that is dark until the way is open.
    if (viewer.y > STAIR_TOP_Y - STAIRS_DRAW_Y - 8.0f) {
        const float z0 = PORTAL_Z - PORTAL_W * 0.5f, z1 = PORTAL_Z + PORTAL_W * 0.5f, y0 = STAIR_TOP_Y, y1 = STAIR_TOP_Y + PORTAL_H;
        const Color frame = (Color){ 36, 36, 42, 255 };
        BaseCuboid(f, c, ALC_X0, ALC_X0 + 0.25f, y0, y1 + 0.25f, z0 - 0.25f, z0, frame);
        BaseCuboid(f, c, ALC_X0, ALC_X0 + 0.25f, y0, y1 + 0.25f, z1, z1 + 0.25f, frame);
        BaseCuboid(f, c, ALC_X0, ALC_X0 + 0.25f, y1, y1 + 0.25f, z0 - 0.25f, z1 + 0.25f, frame);
        const Color off = (Color){ 14, 14, 18, 255 }, on = (Color){ 150, 120, 255, 255 };
        BaseCuboid(f, c, ALC_X0, ALC_X0 + 0.10f, y0, y1, z0, z1, Mix(off, on, portalOpen));
        const Color lamp = portalOpen > 0.5f ? (Color){ 60, 220, 90, 255 } : (Color){ 210, 30, 30, 255 };
        BaseCuboid(f, c, ALC_X0, ALC_X0 + 0.15f, y1 + 0.3f, y1 + 0.55f, PORTAL_Z - 0.15f, PORTAL_Z + 0.15f, lamp);
    }
}

void DrawStairs(const FloorMap *f, const float portalOpen[CORNERS], Vector3 viewer)
{
    for (int c = 0; c < CORNERS; ++c) {
        if (!Floor_StairActive(f, c)) continue;
        if (!Stair_InBay(f, c, viewer.x, viewer.z, STAIRS_DRAW_RANGE)) continue;     // the flights are a few thousand vertices: skip them when far away
        DrawBay(f, c, portalOpen ? portalOpen[c] : 0.0f, viewer);
    }
}
