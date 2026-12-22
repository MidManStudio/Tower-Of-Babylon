// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "dungeon_renderer.c"
// ============================================================================
#include "dungeon_renderer.h"

#include <math.h>
#include <stddef.h>

#include "rlgl.h"
#include "dungeon_raycast.h"
#include "floor_access.h"
#include "theme.h"
#include "prop_data.h"
#include "../lighting/lighting.h"

#define DRAW_RADIUS_TILES 18
#define VIEW_CONE_DEG     55.0f   // half angle of the cone of tiles drawn: the camera's diagonal half field of view is 53 degrees at full sprint
#define CULL_MIN_M        6.0f    // closer than this nothing is culled
#define DARK_BELOW        3       // a quad whose four corners are all under this (of 255) in every channel is not drawn: it is black
#define THROUGH_HOLE_TILES 5      // another level of the stacked zone is drawn only this near a hole: it is seen through holes only

// Face brightness by direction, so neighbouring faces read as separate surfaces.
#define SHADE_PLUS_Z      1.00f
#define SHADE_MINUS_Z     0.88f
#define SHADE_PLUS_X      0.78f
#define SHADE_MINUS_X     0.66f
#define SHADE_FLOOR       0.92f
#define SHADE_CEILING     0.85f

// Surface colours before light. Light multiplies them by a warm tint, so these are what a surface looks
// like in full light. Tune the look of the whole tower here.
// The palette of the floor being drawn (round R6): entry 0 of theme.h is exactly the colours this file had before themes. The two alcove colours are the
// old 45 by 45 floor's and are not themed.
static const ThemePalette *g_pal = &THEMES[0];
static inline Color Pal(int slot) { return (Color){ g_pal->rgb[slot][0], g_pal->rgb[slot][1], g_pal->rgb[slot][2], 255 }; }
#define COL_WALL_SHELL     Pal(THEME_COL_SHELL)
#define COL_WALL_PARTITION Pal(THEME_COL_PARTITION)
#define COL_WALL_PILLAR    Pal(THEME_COL_PILLAR)
#define COL_WALL_COVER     Pal(THEME_COL_COVER)      // a cubicle panel, a planter, a fungal growth, a machine
#define FLOOR_CARPET       Pal(THEME_COL_CARPET)
static const Color FLOOR_UP_ALCOVE   = { 96, 128, 98, 255 };
static const Color FLOOR_DOWN_ALCOVE = { 96, 104, 140, 255 };
#define CEILING_TILE       Pal(THEME_COL_CEILING)
#define COL_DECK_EDGE      Pal(THEME_COL_DECK_EDGE)  // the cut edge of a deck round a hole
#define COL_STAIR          Pal(THEME_COL_STAIR)

#define WALL_FOOT_LIGHT   0.72f   // light at the foot of a wall compared with the top, where the lamps are
#define AO_PER_SOLID      0.10f   // floor and ceiling corners darken by this for each wall tile touching them
#define AO_CONCAVE_WALL   0.82f   // the inside corner of a wall, where two walls meet

// Where surfaces fade to black. Set at the start of each draw. Colours are set per vertex from the
// distance to the viewer, so the fade is a smooth gradient across a surface instead of a step per tile.
static Vector3 g_fadeViewer;
static float   g_fadeEnd = 1.0f;

static float FadeAt(float x, float z)
{
    const float dx = x - g_fadeViewer.x, dz = z - g_fadeViewer.z;
    const float k = 1.0f - sqrtf(dx * dx + dz * dz) / g_fadeEnd;
    return k < 0.0f ? 0.0f : k;
}

static Color Surface(Color albedo, float shade, float light, float ao, float x, float z)
{
    float tr, tg, tb;
    Lighting_Tint(light, &tr, &tg, &tb);
    const float k = shade * ao * FadeAt(x, z);
    float r = (float)albedo.r * k * tr, g = (float)albedo.g * k * tg, b = (float)albedo.b * k * tb;
    if (r > 255.0f) r = 255.0f;
    if (g > 255.0f) g = 255.0f;
    if (b > 255.0f) b = 255.0f;
    return (Color){ (unsigned char)r, (unsigned char)g, (unsigned char)b, 255 };
}

// One quad, wound so the front is the side `outward` points to.
static void EmitQuad(const Vector3 p[4], const Color c[4], Vector3 outward)
{
    const Vector3 e1 = { p[1].x - p[0].x, p[1].y - p[0].y, p[1].z - p[0].z };
    const Vector3 e2 = { p[2].x - p[0].x, p[2].y - p[0].y, p[2].z - p[0].z };
    const Vector3 n = { e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x };
    const bool keep = n.x * outward.x + n.y * outward.y + n.z * outward.z >= 0.0f;
    static const int fwd[4] = { 0, 1, 2, 3 }, rev[4] = { 0, 3, 2, 1 };
    const int *o = keep ? fwd : rev;
    if (rlCheckRenderBatchLimit(4)) rlDrawRenderBatchActive();
    rlBegin(RL_QUADS);
    for (int i = 0; i < 4; ++i) {
        rlColor4ub(c[o[i]].r, c[o[i]].g, c[o[i]].b, 255);
        rlVertex3f(p[o[i]].x, p[o[i]].y, p[o[i]].z);
    }
    rlEnd();
}

// The level of the stacked zone being drawn: 0 the floor itself. Light, corner shading and walls are read from this level (round R4).
static int g_lvl = 0;

// Is a face of tile (x, z) to be seen: is any of its four neighbours lower than it (open ground, or a cover wall beside a taller one)?
static bool Exposed(const FloorMap *f, int x, int z)
{
    const float top = Floor_WallTopY(f, 0, x, z);
    return Floor_WallTopY(f, 0, x + 1, z) < top || Floor_WallTopY(f, 0, x - 1, z) < top || Floor_WallTopY(f, 0, x, z + 1) < top || Floor_WallTopY(f, 0, x, z - 1) < top;
}

// Number of full wall tiles among the four tiles that meet at corner (ci, cj). A cover wall is not counted: it is far below the ceiling and
// does not close a corner in.
static bool FullWall(const FloorMap *f, int x, int z) { return Floor_WallClass(f, g_lvl, x, z) == WALL_CLASS_FULL; }
static int SolidAround(const FloorMap *f, int ci, int cj)
{
    return (int)FullWall(f, ci - 1, cj - 1) + (int)FullWall(f, ci, cj - 1) + (int)FullWall(f, ci - 1, cj) + (int)FullWall(f, ci, cj);
}

static float CornerX(int ci) { return ((float)ci - 0.5f) * TILE_SIZE; }

// Is something worth drawing, given where the camera is and which way it looks? The thing is a sphere of `radius` metres
// around (cx, cy, cz). It is in view when the angle between the look direction and the line to it, less the angle the
// sphere itself spans, is inside the cone. (A cone is a little wider than the screen, so nothing visible is dropped.)
static float g_coneCos = 0.0f, g_coneSin = 0.0f;
static bool  g_cull = false;
static Vector3 g_eye, g_fwd;

static bool InView(float cx, float cy, float cz, float radius)
{
    if (!g_cull) return true;
    const float dx = cx - g_eye.x, dy = cy - g_eye.y, dz = cz - g_eye.z;
    const float d2 = dx * dx + dy * dy + dz * dz;
    if (d2 < CULL_MIN_M * CULL_MIN_M) return true;
    const float d = sqrtf(d2);
    const float dot = (dx * g_fwd.x + dy * g_fwd.y + dz * g_fwd.z) / d;     // cosine of the angle to the thing
    // limit = cos(cone + spanned angle) = cos(cone) cos(span) - sin(cone) sin(span), with span = atan(radius / d)
    const float r = sqrtf(d2 + radius * radius);
    const float limit = g_coneCos * (d / r) - g_coneSin * (radius / r);
    return dot > limit;
}

static float g_collapseX[4], g_collapseZ[4], g_collapseR = -1.0f;
static int   g_collapseN = 1;
void DrawFloorMapCollapse(float cx, float cz, float radius) { g_collapseX[0] = cx; g_collapseZ[0] = cz; g_collapseN = 1; g_collapseR = radius; }
void DrawFloorMapCollapseMulti(const float *cx, const float *cz, int count, float radius)
{
    if (count > 4) count = 4;
    if (count < 1) { g_collapseN = 1; g_collapseX[0] = g_collapseZ[0] = 0.0f; g_collapseR = -1.0f; return; }
    for (int i = 0; i < count; ++i) { g_collapseX[i] = cx[i]; g_collapseZ[i] = cz[i]; }
    g_collapseN = count;
    g_collapseR = radius;
}
// Whether the floor at a world point has fallen: farther than the wave's radius from every centre.
static bool CollapseGone(float wx, float wz)
{
    if (g_collapseR < 0.0f) return false;
    for (int i = 0; i < g_collapseN; ++i) if (hypotf(wx - g_collapseX[i], wz - g_collapseZ[i]) <= g_collapseR) return false;
    return true;
}

static bool g_keepDark = false;
void DrawFloorMapKeepDark(bool keep) { g_keepDark = keep; }

// The flashlight as the renderer sees it (set each frame by DrawFloorMapFlashlight).
static struct {
    const Flashlight *light;    // NULL or off: no flashlight
    Vector3 eye;
    float   range, outerRad;
    bool    glow;               // the glow fallback is in use: no shader beam
} g_flash;

void DrawFloorMapFlashlight(const Flashlight *light, Vector3 eye, bool glowFallback)
{
    g_flash.light = (light && light->level > 0.0f) ? light : NULL;
    g_flash.eye = eye;
    g_flash.glow = glowFallback;
    if (g_flash.light) {
        const FlashlightConfig *c = Flashlight_Config();
        g_flash.range = c->range;
        g_flash.outerRad = c->beamOuterDeg * (3.14159265f / 180.0f);
    }
}

// The soft glow that stands in for the beam when the shader is not in use.
static float Glow(float x, float y, float z)
{
    return (g_flash.light && g_flash.glow) ? Flashlight_GlowAt(g_flash.light, g_flash.eye, (Vector3){ x, y, z }) : 0.0f;
}

// Can the beam (or the glow) reach this quad? Tested on a sphere around it: out of range, or outside the cone widened by the
// angle the sphere spans from the light.
static bool QuadInLight(const Vector3 p[4])
{
    if (!g_flash.light) return false;
    Vector3 c = { (p[0].x + p[1].x + p[2].x + p[3].x) * 0.25f, (p[0].y + p[1].y + p[2].y + p[3].y) * 0.25f, (p[0].z + p[1].z + p[2].z + p[3].z) * 0.25f };
    float r = 0.0f;
    for (int i = 0; i < 4; ++i) {
        const float dx = p[i].x - c.x, dy = p[i].y - c.y, dz = p[i].z - c.z;
        const float d = sqrtf(dx * dx + dy * dy + dz * dz);
        if (d > r) r = d;
    }
    const float vx = c.x - g_flash.eye.x, vy = c.y - g_flash.eye.y, vz = c.z - g_flash.eye.z;
    const float d = sqrtf(vx * vx + vy * vy + vz * vz);
    if (g_flash.glow && d - r < 6.0f) return true;              // within reach of the glow
    if (d - r > g_flash.range) return false;
    if (d <= r) return true;                                    // the light is inside the sphere
    const Vector3 dir = g_flash.light->dir;
    const float cosA = (vx * dir.x + vy * dir.y + vz * dir.z) / d;
    const float spread = asinf(r / d > 1.0f ? 1.0f : r / d);
    const float limit = g_flash.outerRad + spread;
    return limit >= 3.14159265f || cosA >= cosf(limit);
}

static bool Dark(const Color c[4], const Vector3 p[4])
{
    if (g_keepDark) return false;
    for (int i = 0; i < 4; ++i) if (c[i].r >= DARK_BELOW || c[i].g >= DARK_BELOW || c[i].b >= DARK_BELOW) return false;
    return !QuadInLight(p);          // black, and the flashlight cannot reach it: nothing to draw
}

// A flat tile surface at height y: floor faces up, ceiling faces down.
static void DrawSurfaceTile(const FloorMap *f, int x, int z, float y, Color albedo, float shade, bool up)
{
    const int ci[4] = { x, x + 1, x + 1, x };
    const int cj[4] = { z, z, z + 1, z + 1 };
    Vector3 p[4];
    Color c[4];
    for (int i = 0; i < 4; ++i) {
        const float wx = CornerX(ci[i]), wz = CornerX(cj[i]);
        const float ao = 1.0f - AO_PER_SOLID * (float)SolidAround(f, ci[i], cj[i]);
        p[i] = (Vector3){ wx, y, wz };
        c[i] = Surface(albedo, shade, Lighting_CornerAt(g_lvl, ci[i], cj[i]) + Glow(wx, y, wz), ao, wx, wz);
    }
    if (Dark(c, p)) return;
    EmitQuad(p, c, (Vector3){ 0.0f, up ? 1.0f : -1.0f, 0.0f });
}

// ---- ceiling tiles with a light in them -----------------------------------------------------------
// A light is part of the ceiling. The tile is cut into nine rectangles that touch along their edges and never overlap:
// four of ceiling around the frame, four of dark frame around the panel, and the glowing panel. Nothing is laid over
// anything else, so the picture does not depend on how finely the phone's depth buffer can tell two nearby surfaces
// apart (an earlier version laid a frame and a panel 2 cm and 4 cm below the ceiling, and on the phone the dark
// frame won most of the panel back, leaving slivers of white).
static const Color LIGHT_FRAME = { 46, 43, 34, 255 };

static Color Lerp4(const Color c[4], float u, float v)
{
    // c[0] at (u 0, v 0), c[1] at (1, 0), c[2] at (1, 1), c[3] at (0, 1)
    const float w0 = (1.0f - u) * (1.0f - v), w1 = u * (1.0f - v), w2 = u * v, w3 = (1.0f - u) * v;
    return (Color){ (unsigned char)((float)c[0].r * w0 + (float)c[1].r * w1 + (float)c[2].r * w2 + (float)c[3].r * w3),
                    (unsigned char)((float)c[0].g * w0 + (float)c[1].g * w1 + (float)c[2].g * w2 + (float)c[3].g * w3),
                    (unsigned char)((float)c[0].b * w0 + (float)c[1].b * w1 + (float)c[2].b * w2 + (float)c[3].b * w3) , 255 };
}

// A glowing panel stays bright until well into the dark, so a lit corridor can be seen from its far end,
// then fades out with the rest of the world.
static float GlowFade(float x, float z)
{
    const float dx = x - g_fadeViewer.x, dz = z - g_fadeViewer.z;
    const float d = sqrtf(dx * dx + dz * dz);
    const float start = g_fadeEnd * 0.65f;
    if (d <= start) return 1.0f;
    const float k = 1.0f - (d - start) / (g_fadeEnd - start);
    return k < 0.0f ? 0.0f : k;
}

typedef struct { float x0, z0, x1, z1; } Rect;

static void CeilingRect(const Color tile[4], Rect t, Rect r, int kind, Color flat, float y)
{
    // kind 0: ceiling, interpolated from the tile's corner colours; 1: a flat colour that is faded per corner
    const float xs[4] = { r.x0, r.x1, r.x1, r.x0 }, zs[4] = { r.z0, r.z0, r.z1, r.z1 };
    Vector3 p[4];
    Color c[4];
    for (int i = 0; i < 4; ++i) {
        p[i] = (Vector3){ xs[i], y, zs[i] };
        if (kind == 0) {
            c[i] = Lerp4(tile, (xs[i] - t.x0) / (t.x1 - t.x0), (zs[i] - t.z0) / (t.z1 - t.z0));
        } else {
            const float k = kind == 1 ? FadeAt(xs[i], zs[i]) : GlowFade(xs[i], zs[i]);
            c[i] = (Color){ (unsigned char)((float)flat.r * k), (unsigned char)((float)flat.g * k), (unsigned char)((float)flat.b * k), 255 };
        }
    }
    EmitQuad(p, c, (Vector3){ 0.0f, -1.0f, 0.0f });
}

static void DrawCeilingWithPanel(const FloorMap *f, int x, int z, float y, const Fixture *fx)
{
    // The tile's own corner colours, as for any ceiling tile.
    const int ci[4] = { x, x + 1, x + 1, x };
    const int cj[4] = { z, z, z + 1, z + 1 };
    Color tile[4];
    for (int i = 0; i < 4; ++i) {
        const float ao = 1.0f - AO_PER_SOLID * (float)SolidAround(f, ci[i], cj[i]);
        tile[i] = Surface(CEILING_TILE, SHADE_CEILING, Lighting_CornerAt(g_lvl, ci[i], cj[i]) + Glow(CornerX(ci[i]), y, CornerX(cj[i])), ao, CornerX(ci[i]), CornerX(cj[i]));
    }
    const Rect T = { CornerX(x), CornerX(z), CornerX(x + 1), CornerX(z + 1) };
    const float hl = (fx->alongX ? LIGHT_PANEL_LEN : LIGHT_PANEL_WID) * 0.5f, hw = (fx->alongX ? LIGHT_PANEL_WID : LIGHT_PANEL_LEN) * 0.5f;
    const Rect P = { fx->x - hl, fx->z - hw, fx->x + hl, fx->z + hw };
    const Rect F = { P.x0 - LIGHT_FRAME_RIM, P.z0 - LIGHT_FRAME_RIM, P.x1 + LIGHT_FRAME_RIM, P.z1 + LIGHT_FRAME_RIM };
    const Color none = { 0, 0, 0, 255 };

    // Ceiling around the frame
    CeilingRect(tile, T, (Rect){ T.x0, T.z0, T.x1, F.z0 }, 0, none, y);
    CeilingRect(tile, T, (Rect){ T.x0, F.z1, T.x1, T.z1 }, 0, none, y);
    CeilingRect(tile, T, (Rect){ T.x0, F.z0, F.x0, F.z1 }, 0, none, y);
    CeilingRect(tile, T, (Rect){ F.x1, F.z0, T.x1, F.z1 }, 0, none, y);
    // Frame around the panel
    CeilingRect(tile, T, (Rect){ F.x0, F.z0, F.x1, P.z0 }, 1, LIGHT_FRAME, y);
    CeilingRect(tile, T, (Rect){ F.x0, P.z1, F.x1, F.z1 }, 1, LIGHT_FRAME, y);
    CeilingRect(tile, T, (Rect){ F.x0, P.z0, P.x0, P.z1 }, 1, LIGHT_FRAME, y);
    CeilingRect(tile, T, (Rect){ P.x1, P.z0, F.x1, P.z1 }, 1, LIGHT_FRAME, y);
    // The panel itself
    float r, g, b;
    Lighting_PanelColour(fx, &r, &g, &b);
    CeilingRect(tile, T, P, 2, (Color){ (unsigned char)r, (unsigned char)g, (unsigned char)b, 255 }, y);
}

// One face of a wall: corners a and b at the foot, c and d at the top, over the corners (i0, j0) and (i1, j1).
static void DrawWallFace(const FloorMap *f, int i0, int j0, int i1, int j1, float y0, float y1, Vector3 outward, Color albedo, float shade)
{
    const float x0 = CornerX(i0), z0 = CornerX(j0), x1 = CornerX(i1), z1 = CornerX(j1);
    const float l0 = Lighting_CornerAt(g_lvl, i0, j0), l1 = Lighting_CornerAt(g_lvl, i1, j1);
    const float a0 = SolidAround(f, i0, j0) == 3 ? AO_CONCAVE_WALL : 1.0f;
    const float a1 = SolidAround(f, i1, j1) == 3 ? AO_CONCAVE_WALL : 1.0f;
    const Vector3 p[4] = { { x0, y0, z0 }, { x1, y0, z1 }, { x1, y1, z1 }, { x0, y1, z0 } };
    const Color c[4] = {
        Surface(albedo, shade, l0 * WALL_FOOT_LIGHT + Glow(x0, y0, z0), a0, x0, z0), Surface(albedo, shade, l1 * WALL_FOOT_LIGHT + Glow(x1, y0, z1), a1, x1, z1),
        Surface(albedo, shade, l1 + Glow(x1, y1, z1), a1, x1, z1),                   Surface(albedo, shade, l0 + Glow(x0, y1, z0), a0, x0, z0)
    };
    if (Dark(c, p)) return;
    EmitQuad(p, c, outward);
}

// Draws the faces of wall tile (x, z) that look at something lower: open ground (the face runs from the ground up), or a lower cover wall
// (it runs from that wall's top up). Each face is drawn once and is its own quad, so there are no hidden faces and no two surfaces share a
// plane. y0 is the ground the tile stands on and y1 the top of its wall.
static void DrawWallFaces(const FloorMap *f, int x, int z, float y0, float y1, Color base)
{
    const float top = y1 - y0;
    float nb = Floor_WallTopY(f, g_lvl, x + 1, z);
    if (nb < top) DrawWallFace(f, x + 1, z, x + 1, z + 1, y0 + nb, y1, (Vector3){ 1, 0, 0 }, base, SHADE_PLUS_X);
    nb = Floor_WallTopY(f, g_lvl, x - 1, z);
    if (nb < top) DrawWallFace(f, x, z, x, z + 1, y0 + nb, y1, (Vector3){ -1, 0, 0 }, base, SHADE_MINUS_X);
    nb = Floor_WallTopY(f, g_lvl, x, z + 1);
    if (nb < top) DrawWallFace(f, x, z + 1, x + 1, z + 1, y0 + nb, y1, (Vector3){ 0, 0, 1 }, base, SHADE_PLUS_Z);
    nb = Floor_WallTopY(f, g_lvl, x, z - 1);
    if (nb < top) DrawWallFace(f, x, z, x + 1, z, y0 + nb, y1, (Vector3){ 0, 0, -1 }, base, SHADE_MINUS_Z);
}

static Color FloorColour(int x, int z)
{
    if (x >= 37 && x <= 43 && z >= 1 && z <= 7)   return FLOOR_UP_ALCOVE;
    if (x >= 37 && x <= 43 && z >= 37 && z <= 43) return FLOOR_DOWN_ALCOVE;
    return FLOOR_CARPET;
}

// ---- the stacked zone (round R4) -------------------------------------------------------------------------------------------
static bool NearHole(const FloorMap *f, int x, int z)
{
    for (int i = 0; i < f->stack.connectorCount; ++i) {
        const Connector *c = &f->stack.conn[i];
        if (x >= c->x0 - THROUGH_HOLE_TILES && x <= c->x1 + THROUGH_HOLE_TILES && z >= c->z0 - THROUGH_HOLE_TILES && z <= c->z1 + THROUGH_HOLE_TILES) return true;
    }
    return false;
}

// The face on one side of tile (x, z), from y0 to y1, seen from that side's neighbour (dir 0..3 as DIR_*), or from the tile
// itself when `inward`.
static void DrawSide(const FloorMap *f, int x, int z, int dir, float y0, float y1, bool inward, Color base)
{
    static const float SHADE[4] = { SHADE_PLUS_X, SHADE_MINUS_X, SHADE_PLUS_Z, SHADE_MINUS_Z };
    static const Vector3 OUT[4] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    const int i0 = dir == DIR_EAST ? x + 1 : x, j0 = dir == DIR_SOUTH ? z + 1 : z;
    const int i1 = dir == DIR_WEST ? x : x + 1, j1 = dir == DIR_NORTH ? z : z + 1;
    const Vector3 n = inward ? (Vector3){ -OUT[dir].x, 0.0f, -OUT[dir].z } : OUT[dir];
    DrawWallFace(f, i0, j0, i1, j1, y0, y1, n, base, SHADE[dir]);
}

// What the stacked zone adds on one tile of its interior or border: deck tops and undersides, what stands on the decks, the cut
// edges round the holes, the ceilings, and the border walls above 6 m. The floor and the walls of level 0 are drawn by DrawView.
static void DrawStackTile(const FloorMap *f, int x, int z, int viewLevel, float yOffset)
{
    static const int DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
    const int levels = Floor_Levels(f);
    const float wx = (float)x * TILE_SIZE, wz = (float)z * TILE_SIZE;
    const bool fallen = CollapseGone(wx, wz);

    if (!Floor_InStack(f, x, z)) {                              // the border
        for (int d = 0; d < 4; ++d) {
            const int nx = x + DX[d], nz = z + DZ[d];
            if (!Floor_InStack(f, nx, nz)) continue;
            for (int k = 1; k < levels; ++k) {
                if (k != viewLevel && !NearHole(f, nx, nz)) continue;
                const float y = yOffset + (float)k * LEVEL_HEIGHT;
                if (!InView(wx, y + 3.0f, wz, 3.4f)) continue;
                g_lvl = k;
                DrawSide(f, x, z, d, y, y + LEVEL_HEIGHT, false, COL_WALL_SHELL);
            }
            // The edge of deck 1 above an opening in the border: the portal's ceiling is higher than the deck's underside.
            const float top = yOffset + LEVEL_HEIGHT;
            if (!Floor_Solid(f, 0, x, z) && Floor_Deck(f, 1, nx, nz) != DECK_HOLE && InView(wx, top, wz, 1.6f)) {
                g_lvl = 0;
                DrawSide(f, x, z, d, top - DECK_THICK, top, true, COL_DECK_EDGE);
            }
        }
        g_lvl = 0;
        return;
    }

    const bool near = NearHole(f, x, z);
    for (int k = 0; k < levels; ++k) {
        const bool shown = k == viewLevel || near;
        const float y = yOffset + (float)k * LEVEL_HEIGHT;
        const int cell = k > 0 ? Floor_Deck(f, k, x, z) : DECK_OPEN;
        g_lvl = k;
        if (k > 0 && cell != DECK_HOLE) {
            if (shown && cell == DECK_OPEN && !fallen && InView(wx, y, wz, 1.5f)) DrawSurfaceTile(f, x, z, y, FLOOR_CARPET, SHADE_FLOOR, true);
            if (shown && cell == DECK_PILLAR && InView(wx, y + 3.0f, wz, 3.4f)) DrawWallFaces(f, x, z, y, y + LEVEL_HEIGHT, COL_WALL_PILLAR);
            if (shown && (cell == DECK_LOW || cell == DECK_MID)) {
                const float h = Floor_WallTopY(f, k, x, z);
                if (InView(wx, y + h * 0.5f, wz, 1.6f)) {
                    DrawWallFaces(f, x, z, y, y + h, COL_WALL_COVER);
                    DrawSurfaceTile(f, x, z, y + h, COL_WALL_COVER, SHADE_FLOOR, true);
                }
            }
            for (int d = 0; d < 4; ++d)                         // the cut edges round a hole
                if (Floor_InStack(f, x + DX[d], z + DZ[d]) && Floor_Deck(f, k, x + DX[d], z + DZ[d]) == DECK_HOLE && InView(wx, y, wz, 1.6f))
                    DrawSide(f, x, z, d, y - DECK_THICK, y, false, COL_DECK_EDGE);
        }
        // The ceiling of this level: the underside of the next deck, or the zone's roof.
        const bool roof = k + 1 >= levels;
        if (!shown || Floor_WallClass(f, k, x, z) == WALL_CLASS_FULL || (!roof && Floor_Deck(f, k + 1, x, z) == DECK_HOLE)) continue;
        const float cy = yOffset + (float)(k + 1) * LEVEL_HEIGHT - (roof ? 0.0f : DECK_THICK);
        if (!InView(wx, cy, wz, 1.5f)) continue;
        const Fixture *panel = Lighting_PanelAt(k, x, z);
        if (panel) DrawCeilingWithPanel(f, x, z, cy, panel);
        else       DrawSurfaceTile(f, x, z, cy, CEILING_TILE, SHADE_CEILING, false);
    }
    g_lvl = 0;
}

// The light of a level at a world point: the four corners round it, blended.
static float LevelLight(int level, float wx, float wz)
{
    const float gx = wx / TILE_SIZE + 0.5f, gz = wz / TILE_SIZE + 0.5f;
    const int ci = (int)floorf(gx), cj = (int)floorf(gz);
    const float fx = gx - (float)ci, fz = gz - (float)cj;
    const float a = Lighting_CornerAt(level, ci, cj), b = Lighting_CornerAt(level, ci + 1, cj);
    const float c = Lighting_CornerAt(level, ci, cj + 1), d = Lighting_CornerAt(level, ci + 1, cj + 1);
    return (a + (b - a) * fx) * (1.0f - fz) + (c + (d - c) * fx) * fz;
}

static void DrawLitQuad(int level, const Vector3 p[4], Vector3 outward, Color albedo, float shade)
{
    Color c[4];
    for (int i = 0; i < 4; ++i)
        c[i] = Surface(albedo, shade, LevelLight(level, p[i].x, p[i].z) + Glow(p[i].x, p[i].y, p[i].z), 1.0f, p[i].x, p[i].z);
    if (!Dark(c, p)) EmitQuad(p, c, outward);
}

// A connector stair: the tread and riser of every step, its two sides, and the back under the upper deck.
static void DrawConnector(const Connector *cn, float yOffset)
{
    const bool alongX = cn->dir == DIR_EAST || cn->dir == DIR_WEST;
    const float up = (cn->dir == DIR_EAST || cn->dir == DIR_SOUTH) ? 1.0f : -1.0f;     // which way the stair climbs along its axis
    for (int i = 0; i < STAIR_STEPS; ++i) {
        float lo[3], hi[3];
        Floor_StairStep(cn, i, lo, hi);
        const float y0 = lo[1] + yOffset, y1 = hi[1] + yOffset, below = y1 - FLOOR_STAIR_RISE;
        if (!InView((lo[0] + hi[0]) * 0.5f, y1, (lo[2] + hi[2]) * 0.5f, 3.5f)) continue;
        const int k = cn->from;
        const Vector3 tread[4] = { { lo[0], y1, lo[2] }, { hi[0], y1, lo[2] }, { hi[0], y1, hi[2] }, { lo[0], y1, hi[2] } };
        DrawLitQuad(k, tread, (Vector3){ 0, 1, 0 }, COL_STAIR, SHADE_FLOOR);
        if (alongX) {
            const float front = up > 0.0f ? lo[0] : hi[0];
            const Vector3 riser[4] = { { front, below, lo[2] }, { front, below, hi[2] }, { front, y1, hi[2] }, { front, y1, lo[2] } };
            DrawLitQuad(k, riser, (Vector3){ -up, 0, 0 }, COL_STAIR, SHADE_MINUS_X);
            for (int side = 0; side < 2; ++side) {
                const float z = side ? hi[2] : lo[2];
                const Vector3 q[4] = { { lo[0], y0, z }, { hi[0], y0, z }, { hi[0], y1, z }, { lo[0], y1, z } };
                DrawLitQuad(k, q, (Vector3){ 0, 0, side ? 1.0f : -1.0f }, COL_STAIR, side ? SHADE_PLUS_Z : SHADE_MINUS_Z);
            }
            if (i == STAIR_STEPS - 1) {
                const float back = up > 0.0f ? hi[0] : lo[0];
                const Vector3 q[4] = { { back, y0, lo[2] }, { back, y0, hi[2] }, { back, y1, hi[2] }, { back, y1, lo[2] } };
                DrawLitQuad(k, q, (Vector3){ up, 0, 0 }, COL_STAIR, SHADE_PLUS_X);
            }
        } else {
            const float front = up > 0.0f ? lo[2] : hi[2];
            const Vector3 riser[4] = { { lo[0], below, front }, { hi[0], below, front }, { hi[0], y1, front }, { lo[0], y1, front } };
            DrawLitQuad(k, riser, (Vector3){ 0, 0, -up }, COL_STAIR, SHADE_MINUS_Z);
            for (int side = 0; side < 2; ++side) {
                const float x = side ? hi[0] : lo[0];
                const Vector3 q[4] = { { x, y0, lo[2] }, { x, y0, hi[2] }, { x, y1, hi[2] }, { x, y1, lo[2] } };
                DrawLitQuad(k, q, (Vector3){ side ? 1.0f : -1.0f, 0, 0 }, COL_STAIR, side ? SHADE_PLUS_X : SHADE_MINUS_X);
            }
            if (i == STAIR_STEPS - 1) {
                const float back = up > 0.0f ? hi[2] : lo[2];
                const Vector3 q[4] = { { lo[0], y0, back }, { hi[0], y0, back }, { hi[0], y1, back }, { lo[0], y1, back } };
                DrawLitQuad(k, q, (Vector3){ 0, 0, up }, COL_STAIR, SHADE_PLUS_Z);
            }
        }
    }
}

// ---- props (round R6) ------------------------------------------------------------------------------------------------------
// A prop is a few dozen triangles in the palette's prop slots, drawn through the same lit-vertex path as the walls: each corner takes the light of the
// ground tile it stands on (bilinear between the tile's four corners), the flashlight's glow and the distance fade. They do not collide.
#define PROP_DRAW_M    22.0f     // metres: beyond this a prop is not drawn
#define PROP_DRAW_MAX  64        // at most this many props in one frame

static void DrawProp(const FloorMap *f, const Prop *pr, float yOffset)
{
    const PropDef *def = &PROP_DEFS[pr->kind < PROP_DEF_COUNT ? pr->kind : 0];
    const float cx = ((float)pr->x + ((float)pr->ox - 128.0f) / 256.0f) * TILE_SIZE, cz = ((float)pr->z + ((float)pr->oz - 128.0f) / 256.0f) * TILE_SIZE;
    const float ang = (float)pr->yaw * (6.2831853f / 256.0f), cs = cosf(ang), sn = sinf(ang);
    const float fx = ((float)pr->ox) / 256.0f, fz = ((float)pr->oz) / 256.0f;             // where in the tile: 0 to 1
    const float l00 = Lighting_CornerAt(0, pr->x, pr->z), l10 = Lighting_CornerAt(0, pr->x + 1, pr->z);
    const float l01 = Lighting_CornerAt(0, pr->x, pr->z + 1), l11 = Lighting_CornerAt(0, pr->x + 1, pr->z + 1);
    const float tile = (l00 * (1.0f - fx) + l10 * fx) * (1.0f - fz) + (l01 * (1.0f - fx) + l11 * fx) * fz;
    const Vector3 centre = { cx, yOffset + (float)def->heightCm * 0.005f, cz };
    for (int t = 0; t < def->triN; ++t) {
        const PropTri *tri = &def->tri[t];
        Vector3 p[4];
        for (int k = 0; k < 3; ++k) {
            const float lx = (float)tri->v[k][0] * 0.01f, ly = (float)tri->v[k][1] * 0.01f, lz = (float)tri->v[k][2] * 0.01f;
            p[k] = (Vector3){ cx + lx * cs + lz * sn, yOffset + ly, cz - lx * sn + lz * cs };
        }
        p[3] = p[2];
        const Vector3 e1 = { p[1].x - p[0].x, p[1].y - p[0].y, p[1].z - p[0].z }, e2 = { p[2].x - p[0].x, p[2].y - p[0].y, p[2].z - p[0].z };
        Vector3 n = { e1.y * e2.z - e1.z * e2.y, e1.z * e2.x - e1.x * e2.z, e1.x * e2.y - e1.y * e2.x };
        const float nl = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
        if (nl < 1e-9f) continue;
        const Vector3 mid = { (p[0].x + p[1].x + p[2].x) / 3.0f, (p[0].y + p[1].y + p[2].y) / 3.0f, (p[0].z + p[1].z + p[2].z) / 3.0f };
        const Vector3 outward = { mid.x - centre.x, mid.y - centre.y, mid.z - centre.z };       // the props are convex enough: the face looks away from the middle
        if (n.x * outward.x + n.y * outward.y + n.z * outward.z < 0.0f) { n.x = -n.x; n.y = -n.y; n.z = -n.z; }
        float shade = 0.72f + 0.28f * (n.y / nl);
        if (shade < 0.45f) shade = 0.45f;
        const Color albedo = Pal(THEME_COL_PROP_A + (tri->slot > 2 ? 2 : tri->slot));
        Color c[4];
        for (int k = 0; k < 4; ++k) c[k] = Surface(albedo, shade, tile + Glow(p[k].x, p[k].y, p[k].z), 1.0f, p[k].x, p[k].z);
        if (Dark(c, p)) continue;
        EmitQuad(p, c, outward);
    }
}

static void DrawProps(const FloorMap *f, Vector3 viewer, float yOffset)
{
    int drawn = 0;
    for (int i = 0; i < f->propCount && drawn < PROP_DRAW_MAX; ++i) {
        const Prop *pr = &f->props[i];
        const float cx = (float)pr->x * TILE_SIZE, cz = (float)pr->z * TILE_SIZE;
        const float dx = cx - viewer.x, dz = cz - viewer.z;
        if (dx * dx + dz * dz > PROP_DRAW_M * PROP_DRAW_M) continue;
        if (!InView(cx, yOffset + 0.5f, cz, 1.2f)) continue;
        DrawProp(f, pr, yOffset);
        ++drawn;
    }
}

static void DrawView(const FloorMap *floor, Vector3 viewer, float yOffset)
{
    const int vx = (int)(viewer.x / TILE_SIZE + 0.5f);
    const int vz = (int)(viewer.z / TILE_SIZE + 0.5f);
    const float maxDist = (float)DRAW_RADIUS_TILES * TILE_SIZE;
    g_pal = Theme_Get(floor->theme);
    g_fadeViewer = viewer;
    g_fadeEnd = maxDist - 1.5f;   // a surface dropped at maxDist is already fully black at its nearest vertex
    const float ceilY = yOffset + Floor_RoofY(floor);
    const float midY = yOffset + Floor_RoofY(floor) * 0.5f;
    const int viewLevel = Floor_InStack(floor, vx, vz) ? Floor_LevelOfY(floor, viewer.y - yOffset) : 0;
    g_lvl = 0;

    for (int z = vz - DRAW_RADIUS_TILES; z <= vz + DRAW_RADIUS_TILES; ++z) {
        if (z < 0 || z >= Floor_Depth(floor)) continue;
        for (int x = vx - DRAW_RADIUS_TILES; x <= vx + DRAW_RADIUS_TILES; ++x) {
            if (x < 0 || x >= Floor_Width(floor)) continue;
            const float tx = (float)x * TILE_SIZE, tz = (float)z * TILE_SIZE;
            const float dx = tx - viewer.x, dz = tz - viewer.z;
            const float d = sqrtf(dx * dx + dz * dz);
            if (d > maxDist) continue;

            // On a deck nothing outside the stacked zone can be seen; its own tiles get their upper levels here.
            const bool ring = Floor_InStackRing(floor, x, z);
            if (viewLevel > 0 && !ring) continue;
            if (ring) {
                if (d - 1.5f <= g_fadeEnd) DrawStackTile(floor, x, z, viewLevel, yOffset);
                if (viewLevel > 0 && !NearHole(floor, x, z)) continue;     // level 0 is out of sight under the deck here
            }

            const int cls = Floor_WallClass(floor, 0, x, z);
            if (cls == WALL_CLASS_FULL) {
                if (!Exposed(floor, x, z)) continue;
                if (!InView(tx, midY, tz, 3.4f)) continue;      // a wall tile reaches 3 m up and down from its middle
                Color base = COL_WALL_SHELL;
                const uint8_t variant = Floor_Variant(floor, 0, x, z);
                if (variant == WALL_PARTITION) base = COL_WALL_PARTITION;
                else if (variant == WALL_PILLAR) base = COL_WALL_PILLAR;
                DrawWallFaces(floor, x, z, yOffset, yOffset + Floor_WallTopY(floor, 0, x, z), base);
            } else {
                // Open ground or a cover wall: a floor tile or the cover's faces and top, and a ceiling tile above it wherever there is a ceiling.
                // Beyond the fade distance everything is black, so it is not drawn at all.
                if (d - 1.5f > g_fadeEnd) continue;
                if (cls == WALL_CLASS_OPEN) {
                    const bool fallen = CollapseGone(tx, tz);
                    if (!fallen && InView(tx, yOffset, tz, 1.5f)) DrawSurfaceTile(floor, x, z, yOffset, FloorColour(x, z), SHADE_FLOOR, true);
                } else {
                    const float top = Floor_WallTopY(floor, 0, x, z);
                    if (InView(tx, yOffset + top * 0.5f, tz, 1.6f)) {
                        DrawWallFaces(floor, x, z, yOffset, yOffset + top, COL_WALL_COVER);
                        DrawSurfaceTile(floor, x, z, yOffset + top, COL_WALL_COVER, SHADE_FLOOR, true);
                    }
                }
                if (Floor_HasCeiling(floor, x, z) && !Floor_InStack(floor, x, z) && InView(tx, ceilY, tz, 1.5f)) {      // (the zone's ceilings: DrawStackTile)
                    const Fixture *panel = Lighting_PanelOnTile(x, z);
                    if (panel) DrawCeilingWithPanel(floor, x, z, ceilY, panel);
                    else       DrawSurfaceTile(floor, x, z, ceilY, CEILING_TILE, SHADE_CEILING, false);
                }
            }
        }
    }

    if (viewLevel == 0) DrawProps(floor, viewer, yOffset);                 // props stand on the ground; from a deck they are not drawn

    for (int i = 0; i < floor->stack.connectorCount; ++i) {
        const Connector *cn = &floor->stack.conn[i];
        const float cx = (float)(cn->x0 + cn->x1) * 0.5f * TILE_SIZE, cz = (float)(cn->z0 + cn->z1) * 0.5f * TILE_SIZE;
        if (hypotf(cx - viewer.x, cz - viewer.z) <= maxDist) DrawConnector(cn, yOffset);
    }
}

void DrawFloorMapView(const FloorMap *floor, Vector3 eye, Vector3 forward, float yOffset)
{
    const float l = sqrtf(forward.x * forward.x + forward.y * forward.y + forward.z * forward.z);
    g_cull = l > 0.5f;
    if (g_cull) {
        g_eye = eye;
        g_fwd = (Vector3){ forward.x / l, forward.y / l, forward.z / l };
        g_coneCos = cosf(VIEW_CONE_DEG * (3.14159265f / 180.0f));
        g_coneSin = sinf(VIEW_CONE_DEG * (3.14159265f / 180.0f));
    }
    DrawView(floor, eye, yOffset);
}

void DrawFloorMapFacing(const FloorMap *floor, Vector3 viewer, float fwdX, float fwdZ, float yOffset)
{
    // The old flat version: the camera is taken to be level, at head height over the viewer.
    DrawFloorMapView(floor, (Vector3){ viewer.x, yOffset + 1.8f, viewer.z }, (Vector3){ fwdX, 0.0f, fwdZ }, yOffset);
}

void DrawFloorMap(const FloorMap *floor, Vector3 viewer, float yOffset)
{
    DrawFloorMapView(floor, viewer, (Vector3){ 0.0f, 0.0f, 0.0f }, yOffset);
}
