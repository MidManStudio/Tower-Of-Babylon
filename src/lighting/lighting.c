// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/lighting.md, section "lighting.h and lighting.c"
// ============================================================================
#include "lighting.h"
#include "../dungeon/floor_access.h"
#include "../dungeon/theme.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>


#define TONE_GAIN      2.0f
#define INFLUENCE_POOL LIGHT_POOL_ENTRIES     // a 128 by 128 floor with cover uses about 60,000 (6 bytes each); the cap is every fixture lighting every tile it can reach

static Fixture  g_fix[LIGHT_MAX_FIXTURES];
static int      g_nFix = 0;
static uint16_t g_poolIdx[INFLUENCE_POOL];   // offset of the tile in g_sum (under 20,300)
static float    g_poolW[INFLUENCE_POOL];
static int      g_poolN = 0;

#define UP_LEVELS (LEVELS_MAX - 1)
#define UP_CELLS  (STACK_SIDE_MAX * STACK_SIDE_MAX)
#define BASE_CELLS (MAP_MAX * MAP_MAX)
static float g_sum[BASE_CELLS + UP_LEVELS * UP_CELLS];   // summed light before the tone curve: the floor (z * MAP_MAX + x), then each deck level
static float g_tile[MAP_MAX][MAP_MAX];            // 0 to 1
static float g_corner[MAP_MAX + 1][MAP_MAX + 1];
static bool  g_open[MAP_MAX][MAP_MAX];            // an open tile: not a wall
static int   g_panelAt[MAP_MAX][MAP_MAX];         // index of the fixture whose panel hangs over the tile, or -1
static int   g_w = 0, g_h = 0;                 // the size of the floor built for; nothing is lit before the first one
static uint32_t g_seed = 1;
// The stacked zone's decks (round R4): g_levels is 1 when there is none.
static int   g_levels = 1, g_sx = 0, g_sz = 0, g_sw = 0, g_sh = 0;
static bool  g_upOpen[UP_LEVELS][STACK_SIDE_MAX][STACK_SIDE_MAX];      // light passes (anything but a pillar)
static bool  g_upHole[UP_LEVELS][STACK_SIDE_MAX][STACK_SIDE_MAX];      // light falls through to the level below
static int   g_upPanel[UP_LEVELS][STACK_SIDE_MAX][STACK_SIDE_MAX];
static float g_upTile[UP_LEVELS][STACK_SIDE_MAX][STACK_SIDE_MAX];
static float g_upCorner[UP_LEVELS][STACK_SIDE_MAX + 1][STACK_SIDE_MAX + 1];

// ---- hashing ---------------------------------------------------------------------------------
static uint32_t Hash3(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h = a * 0x9E3779B1u ^ b * 0x85EBCA77u ^ c * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return h;
}
static float Hash01(uint32_t a, uint32_t b, uint32_t c) { return (float)(Hash3(a, b, c) & 0xFFFFFFu) / 16777216.0f; }

// Smooth patches: value noise over a coarse lattice, so neighbouring fixtures share a mood.
static float Patch(float px, float pz, uint32_t salt)
{
    const float gx = px / (float)LIGHT_ZONE_TILES, gz = pz / (float)LIGHT_ZONE_TILES;
    const int ix = (int)floorf(gx), iz = (int)floorf(gz);
    float fx = gx - (float)ix, fz = gz - (float)iz;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fz = fz * fz * (3.0f - 2.0f * fz);
    const float a = Hash01(g_seed ^ salt, (uint32_t)ix, (uint32_t)iz);
    const float b = Hash01(g_seed ^ salt, (uint32_t)(ix + 1), (uint32_t)iz);
    const float c = Hash01(g_seed ^ salt, (uint32_t)ix, (uint32_t)(iz + 1));
    const float d = Hash01(g_seed ^ salt, (uint32_t)(ix + 1), (uint32_t)(iz + 1));
    return (a + (b - a) * fx) * (1.0f - fz) + (c + (d - c) * fx) * fz;
}

// ---- tile line of sight --------------------------------------------------------------------------
static bool Open(int x, int z) { return x >= 0 && x < g_w && z >= 0 && z < g_h && g_open[z][x]; }
static bool OpenAt(int storey, int x, int z)
{
    if (storey == 0) return Open(x, z);
    const int i = x - g_sx, j = z - g_sz;
    return storey < g_levels && i >= 0 && j >= 0 && i < g_sw && j < g_sh && g_upOpen[storey - 1][j][i];
}
static float ToneOf(float sum) { return sum > 0.0f ? 1.0f - expf(-TONE_GAIN * sum) : 0.0f; }

static bool LineOfSight(int storey, int x0, int z0, int x1, int z1)
{
    int dx = abs(x1 - x0), dz = abs(z1 - z0);
    const int sx = x0 < x1 ? 1 : -1, sz = z0 < z1 ? 1 : -1;
    int err = dx - dz, x = x0, z = z0;
    while (x != x1 || z != z1) {
        const int e2 = 2 * err;
        int nx = x, nz = z;
        if (e2 > -dz) { err -= dz; nx += sx; }
        if (e2 < dx)  { err += dx; nz += sz; }
        if (nx != x && nz != z && !OpenAt(storey, nx, z) && !OpenAt(storey, x, nz)) return false;   // squeezes through a diagonal pinch
        x = nx; z = nz;
        if (!OpenAt(storey, x, z)) return false;
    }
    return true;
}

// ---- building ------------------------------------------------------------------------------------
static void AddInfluence(Fixture *fx)
{
    fx->first = g_poolN;
    fx->count = 0;
    const float rm2 = (float)(fx->reach * 2) * (float)(fx->reach * 2) + LIGHT_HEIGHT * LIGHT_HEIGHT;
    const float w0 = (1.0f - LIGHT_HEIGHT * LIGHT_HEIGHT / rm2) * (1.0f - LIGHT_HEIGHT * LIGHT_HEIGHT / rm2);
    for (int dz = -fx->reach; dz <= fx->reach; ++dz) {
        for (int dx = -fx->reach; dx <= fx->reach; ++dx) {
            const int x = fx->tx + dx, z = fx->tz + dz;
            if (!OpenAt(fx->storey, x, z)) continue;
            const float h2 = (float)(dx * dx + dz * dz) * TILE_SIZE * TILE_SIZE;
            const float d2 = h2 + LIGHT_HEIGHT * LIGHT_HEIGHT;
            if (d2 >= rm2) continue;
            if (!LineOfSight(fx->storey, fx->tx, fx->tz, x, z)) continue;
            const float k = 1.0f - d2 / rm2;
            if (g_poolN >= INFLUENCE_POOL) return;
            g_poolIdx[g_poolN] = (uint16_t)(fx->storey == 0 ? z * MAP_MAX + x
                                                           : BASE_CELLS + (fx->storey - 1) * UP_CELLS + (z - g_sz) * STACK_SIDE_MAX + (x - g_sx));
            g_poolW[g_poolN] = k * k / w0;
            ++g_poolN;
            ++fx->count;
        }
    }
}

static float g_tint[3] = { 1.0f, 1.0f, 1.0f };   // the theme's light colour (round R6); 1 for corporate
static float g_darkBias = 0.0f;                  // the theme's push toward dark; 0 for corporate

static LightMode PickMode(float dark, float own)
{
    // dark: the patch's mood, 0 bright to 1 dead. own: this fixture's own roll, 0 to 1.
    if (dark < 0.36f) return own < 0.05f ? LIGHT_FLICKER : (own < 0.12f ? LIGHT_DIM : LIGHT_ON);
    if (dark < 0.50f) return own < 0.30f ? LIGHT_ON : (own < 0.60f ? LIGHT_DIM : (own < 0.80f ? LIGHT_FLICKER : LIGHT_DEAD));
    if (dark < 0.68f) return own < 0.58f ? LIGHT_DEAD : (own < 0.80f ? LIGHT_DIM : (own < 0.91f ? LIGHT_FLICKER : LIGHT_ON));
    return own < 0.92f ? LIGHT_DEAD : LIGHT_DIM;
}

static void AddFixture(int storey, float ceilY, int tx, int tz, bool panel, int reach, LightMode mode, uint32_t id)
{
    if (g_nFix >= LIGHT_MAX_FIXTURES) return;
    Fixture *fx = &g_fix[g_nFix++];
    fx->tx = tx; fx->tz = tz;
    fx->x = (float)tx * TILE_SIZE; fx->z = (float)tz * TILE_SIZE;
    fx->mode = mode;
    fx->alongX = (Hash3(g_seed, id, 7u) & 1u) != 0u;
    fx->hasPanel = panel;
    fx->phase = Hash01(g_seed, id, 11u) * 100.0f;
    fx->level = 0.0f;
    fx->reach = reach;
    fx->storey = storey;
    fx->ceilY = ceilY;
    AddInfluence(fx);
    if (panel) { if (storey == 0) g_panelAt[tz][tx] = g_nFix - 1; else g_upPanel[storey - 1][tz - g_sz][tx - g_sx] = g_nFix - 1; }
}

static LightMode ModeFor(int tx, int tz, uint32_t id)
{
    // Value noise sits near the middle, so stretch it: the extremes are what make a patch clearly dark or clearly lit.
    float patch = 0.5f + (Patch((float)tx, (float)tz, 0x51u) - 0.5f) * 2.1f;
    patch = patch < 0.0f ? 0.0f : (patch > 1.0f ? 1.0f : patch);
    const float dark = 0.88f * patch + 0.12f * Hash01(g_seed, id, 3u);
    return PickMode(dark + g_darkBias, Hash01(g_seed, id, 5u));
}

void Lighting_BuildForFloor(const FloorMap *f, int floorNumber)
{
    g_nFix = 0;
    g_poolN = 0;
    {                                                  // round R6: the theme's lights
        const ThemePalette *th = Theme_Get(f->theme);
        for (int i = 0; i < 3; ++i) g_tint[i] = (float)th->tintPm[i] / 1000.0f;
        g_darkBias = (float)th->darkBiasPm / 1000.0f;
    }
    g_w = f->w;
    g_h = f->h;
    for (int z = 0; z < g_h; ++z) for (int x = 0; x < g_w; ++x) g_panelAt[z][x] = -1;
    g_seed = (f->seed ^ ((uint32_t)floorNumber * 2654435761u)) | 1u;
    for (int z = 0; z < g_h; ++z)
        for (int x = 0; x < g_w; ++x) g_open[z][x] = Floor_LightOpen(f, 0, x, z);        // light passes over a cover wall
    g_levels = Floor_Levels(f);
    g_sx = f->stack.x0; g_sz = f->stack.z0;
    g_sw = g_levels > 1 ? f->stack.x1 - g_sx + 1 : 0;
    g_sh = g_levels > 1 ? f->stack.z1 - g_sz + 1 : 0;
    for (int k = 1; k < g_levels; ++k)
        for (int j = 0; j < g_sh; ++j)
            for (int i = 0; i < g_sw; ++i) {
                g_upOpen[k - 1][j][i] = Floor_LightOpen(f, k, g_sx + i, g_sz + j);
                g_upHole[k - 1][j][i] = Floor_Deck(f, k, g_sx + i, g_sz + j) == DECK_HOLE;
                g_upPanel[k - 1][j][i] = -1;
            }

    // Panels hang over open tiles that have a ceiling, one lattice cell each. A lattice point that falls
    // in a wall moves to a neighbouring open tile, or is left out.
    for (int lz = 0; lz * LIGHT_LATTICE_TILES + 2 < g_h - 1; ++lz) {
        for (int lx = 0; lx * LIGHT_LATTICE_TILES + 2 < g_w - 1; ++lx) {
            int tx = lx * LIGHT_LATTICE_TILES + 2, tz = lz * LIGHT_LATTICE_TILES + 2;
            if (!Open(tx, tz)) {
                static const int ox[4] = { 1, -1, 0, 0 }, oz[4] = { 0, 0, 1, -1 };
                bool moved = false;
                for (int k = 0; k < 4 && !moved; ++k)
                    if (Open(tx + ox[k], tz + oz[k])) { tx += ox[k]; tz += oz[k]; moved = true; }
                if (!moved) continue;
            }
            if (Floor_BayAt(f, tx, tz) >= 0) continue;                                          // a stair bay has no ceiling (or is solid)
            // Where deck 1 has a hole there is no ceiling for this level's panel: the light of the level above falls down it.
            if (Floor_InStack(f, tx, tz) && Floor_Deck(f, 1, tx, tz) == DECK_HOLE) continue;
            const float ceilY = Floor_InStack(f, tx, tz) ? LEVEL_HEIGHT - DECK_THICK : Floor_RoofY(f);
            const uint32_t id = (uint32_t)(lz * 64 + lx);
            LightMode m = ModeFor(tx, tz, id);
            // The ground round every spawn room and every staircase that is built is always lit, so arriving on a floor is never blind.
            if (Floor_NearArrival(f, tx, tz, 4)) m = LIGHT_ON;
            // Two lattice points shifted onto the same or neighbouring tiles (beside a wall, as the zone borders are): one panel there.
            if (g_panelAt[tz][tx] >= 0 || (tx > 0 && g_panelAt[tz][tx - 1] >= 0) || (tx + 1 < g_w && g_panelAt[tz][tx + 1] >= 0) ||
                (tz > 0 && g_panelAt[tz - 1][tx] >= 0) || (tz + 1 < g_h && g_panelAt[tz + 1][tx] >= 0)) continue;
            AddFixture(0, ceilY, tx, tz, true, LIGHT_REACH_TILES, m, id);
        }
    }

    // The decks: the same lattice over the stacked zone, one set under each ceiling.
    for (int k = 1; k < g_levels; ++k)
        for (int tz = g_sz; tz < g_sz + g_sh; ++tz)
            for (int tx = g_sx; tx < g_sx + g_sw; ++tx) {
                if (tx % LIGHT_LATTICE_TILES != 2 || tz % LIGHT_LATTICE_TILES != 2 || !OpenAt(k, tx, tz)) continue;
                if (k + 1 < g_levels && g_upHole[k][tz - g_sz][tx - g_sx]) continue;       // no ceiling here
                const float ceilY = k + 1 < g_levels ? (float)(k + 1) * LEVEL_HEIGHT - DECK_THICK : (float)g_levels * LEVEL_HEIGHT;
                const uint32_t id = 20000u + (uint32_t)(k * 16384 + tz * 128 + tx);
                AddFixture(k, ceilY, tx, tz, true, LIGHT_REACH_TILES, ModeFor(tx, tz, id), id);
            }

    // One steady lamp in each stair bay that holds a flight (no panel: the bay is open to the shaft), one in each spawn room, one in the elevator.
    for (int c = 0; c < CORNERS; ++c) {
        if (!Floor_StairActive(f, c)) continue;
        int x0, z0, x1, z1;
        Bay_Block(f->w, f->h, c, &x0, &z0, &x1, &z1);
        AddFixture(0, Floor_RoofY(f), (x0 + x1) / 2, (z0 + z1) / 2, false, 6, LIGHT_ON, 9001u + (uint32_t)c);
    }
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *k = &f->sockets[i];
        if (k->kind == SOCKET_SPAWN) AddFixture(0, Floor_RoofY(f), (k->x0 + k->x1) / 2, (k->z0 + k->z1) / 2, false, 6, LIGHT_ON, 9100u + (uint32_t)k->slot);
        else if (k->kind == SOCKET_ELEVATOR) AddFixture(0, Floor_RoofY(f), (k->x0 + k->x1) / 2, (k->z0 + k->z1) / 2, false, 5, LIGHT_ON, 9200u);
    }
    memset(g_upTile, 0, sizeof g_upTile);
    memset(g_upCorner, 0, sizeof g_upCorner);
    memset(g_tile, 0, sizeof g_tile);
    memset(g_corner, 0, sizeof g_corner);
}

// ---- animation -----------------------------------------------------------------------------------
static float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

static float Animate(const Fixture *f, float t)
{
    const float p = f->phase;
    switch (f->mode) {
        case LIGHT_ON:
            return 1.0f + 0.025f * sinf(t * 53.0f + p) * sinf(t * 7.1f + p * 0.3f);          // a faint hum
        case LIGHT_DIM:
            return 0.30f + 0.06f * sinf(t * 0.8f + p) + 0.03f * sinf(t * 9.0f + p * 2.0f);   // weak and unsteady
        case LIGHT_FLICKER: {
            // Mostly on. Every few seconds it stutters for about a second: on and off in 40 ms steps.
            const float period = 4.0f + 3.0f * Hash01((uint32_t)(p * 7.0f), 1u, 2u);
            const float ph = fmodf(t + p, period);
            const float burst = 0.55f + 0.7f * Hash01((uint32_t)(p * 7.0f), 3u, 4u);
            if (ph < burst) {
                const uint32_t step = (uint32_t)(t * 25.0f);
                return (Hash3(step, (uint32_t)(p * 13.0f), 9u) & 3u) == 0u ? 0.10f : 0.95f;
            }
            return 0.92f + 0.03f * sinf(t * 41.0f + p);
        }
        case LIGHT_DEAD:
        default: {
            // Dead, except that now and then it twitches back for a moment.
            const float period = 23.0f + 17.0f * Hash01((uint32_t)(p * 5.0f), 5u, 6u);
            const float ph = fmodf(t + p * 3.0f, period);
            if (ph < 0.12f) return (Hash3((uint32_t)(t * 30.0f), (uint32_t)(p * 3.0f), 1u) & 1u) ? 0.55f : 0.0f;
            return 0.0f;
        }
    }
}

// The decks' tiles and corners, and the light that falls through the holes onto the level below. Runs between the floor's tiles and
// the floor's corners.
static void UpdateDecks(void)
{
    if (g_levels < 2) return;
    for (int k = 1; k < g_levels; ++k)
        for (int j = 0; j < g_sh; ++j)
            for (int i = 0; i < g_sw; ++i) g_upTile[k - 1][j][i] = ToneOf(g_sum[BASE_CELLS + (k - 1) * UP_CELLS + j * STACK_SIDE_MAX + i]);
    for (int k = g_levels - 1; k >= 1; --k)             // from the top down, so a hole under a hole passes it on
        for (int j = 0; j < g_sh; ++j)
            for (int i = 0; i < g_sw; ++i) {
                if (!g_upHole[k - 1][j][i]) continue;
                float *below = k == 1 ? &g_tile[g_sz + j][g_sx + i] : &g_upTile[k - 2][j][i];
                const float falls = 0.7f * g_upTile[k - 1][j][i];
                if (falls > *below) *below = falls;
            }
    for (int k = 1; k < g_levels; ++k)
        for (int j = 0; j <= g_sh; ++j)
            for (int i = 0; i <= g_sw; ++i) {
                float sum = 0.0f;
                int n = 0;
                for (int dz = -1; dz <= 0; ++dz)
                    for (int dx = -1; dx <= 0; ++dx) {
                        if (!OpenAt(k, g_sx + i + dx, g_sz + j + dz)) continue;
                        sum += g_upTile[k - 1][j + dz][i + dx];
                        ++n;
                    }
                g_upCorner[k - 1][j][i] = n ? sum / (float)n : 0.0f;
            }
}

void Lighting_Update(float t)
{
    memset(g_sum, 0, sizeof g_sum);
    float *flat = g_sum;
    for (int i = 0; i < g_nFix; ++i) {
        Fixture *f = &g_fix[i];
        f->level = Clamp01(Animate(f, t) * 1.05f) ;
        if (f->level < 0.002f) continue;
        for (int k = f->first; k < f->first + f->count; ++k) flat[g_poolIdx[k]] += g_poolW[k] * f->level;
    }
    for (int z = 0; z < g_h; ++z)
        for (int x = 0; x < g_w; ++x) {
            g_tile[z][x] = ToneOf(g_sum[z * MAP_MAX + x]);
        }
    UpdateDecks();
    // Corner light is the mean of the open tiles around the corner.
    for (int cj = 0; cj <= g_h; ++cj)
        for (int ci = 0; ci <= g_w; ++ci) {
            float sum = 0.0f;
            int n = 0;
            for (int dz = -1; dz <= 0; ++dz)
                for (int dx = -1; dx <= 0; ++dx) {
                    if (!Open(ci + dx, cj + dz)) continue;
                    sum += g_tile[cj + dz][ci + dx];
                    ++n;
                }
            g_corner[cj][ci] = n ? sum / (float)n : 0.0f;
        }
}

// The same as Lighting_Update, for the window round the viewer. A fixture that lights a window tile stands within its reach of the
// window, and everything such a fixture lights is within twice its reach of it, so clearing the window padded by twice the longest
// reach (the stair lamps, 6 tiles) means every sum a fixture adds to lands on a cleared tile. Only the tiles of the window and the
// one-tile margin are ever read, so the padding is not needed for correctness; it keeps the sums beyond them from growing without
// bound. Fixtures are added in the same order as in the full update, so the sums are the same floats.
#define LIGHT_MAX_REACH 6
void Lighting_UpdateAround(float t, float viewerX, float viewerZ)
{
    if (g_w <= 2 * LIGHT_WINDOW_TILES + 1 && g_h <= 2 * LIGHT_WINDOW_TILES + 1) { Lighting_Update(t); return; }   // the window would be the whole floor
    const int cx = (int)floorf(viewerX / TILE_SIZE + 0.5f), cz = (int)floorf(viewerZ / TILE_SIZE + 0.5f);
    int x0 = cx - LIGHT_WINDOW_TILES, x1 = cx + LIGHT_WINDOW_TILES, z0 = cz - LIGHT_WINDOW_TILES, z1 = cz + LIGHT_WINDOW_TILES;
    if (x0 < 0) x0 = 0;
    if (z0 < 0) z0 = 0;
    if (x1 > g_w - 1) x1 = g_w - 1;
    if (z1 > g_h - 1) z1 = g_h - 1;
    if (x0 > x1 || z0 > z1) return;                                   // the viewer is far outside the floor

    // A corner on the edge of the window reads the tile just outside it (a corner lies between four tiles), so the tiles, and the
    // fixtures that light them, run one further on every side.
    const int xa = x0 > 0 ? x0 - 1 : 0, za = z0 > 0 ? z0 - 1 : 0;
    const int xb = x1 < g_w - 1 ? x1 + 1 : g_w - 1, zb = z1 < g_h - 1 ? z1 + 1 : g_h - 1;
    const int pad = 2 * LIGHT_MAX_REACH;
    const int cx0 = xa - pad < 0 ? 0 : xa - pad, cx1 = xb + pad > g_w - 1 ? g_w - 1 : xb + pad;
    const int cz0 = za - pad < 0 ? 0 : za - pad, cz1 = zb + pad > g_h - 1 ? g_h - 1 : zb + pad;
    for (int z = cz0; z <= cz1; ++z) memset(&g_sum[z * MAP_MAX + cx0], 0, (size_t)(cx1 - cx0 + 1) * sizeof(float));
    if (g_levels > 1) memset(&g_sum[BASE_CELLS], 0, (size_t)(g_levels - 1) * UP_CELLS * sizeof(float));

    float *flat = g_sum;
    for (int i = 0; i < g_nFix; ++i) {
        Fixture *f = &g_fix[i];
        if (f->tx + f->reach < xa || f->tx - f->reach > xb || f->tz + f->reach < za || f->tz - f->reach > zb) continue;
        f->level = Clamp01(Animate(f, t) * 1.05f);
        if (f->level < 0.002f) continue;
        for (int k = f->first; k < f->first + f->count; ++k) flat[g_poolIdx[k]] += g_poolW[k] * f->level;
    }
    for (int z = za; z <= zb; ++z)
        for (int x = xa; x <= xb; ++x) g_tile[z][x] = ToneOf(g_sum[z * MAP_MAX + x]);
    UpdateDecks();
    for (int cj = z0; cj <= z1 + 1; ++cj)
        for (int ci = x0; ci <= x1 + 1; ++ci) {
            float sum = 0.0f;
            int n = 0;
            for (int dz = -1; dz <= 0; ++dz)
                for (int dx = -1; dx <= 0; ++dx) {
                    if (!Open(ci + dx, cj + dz)) continue;
                    sum += g_tile[cj + dz][ci + dx];
                    ++n;
                }
            g_corner[cj][ci] = n ? sum / (float)n : 0.0f;
        }
}

// ---- reading -------------------------------------------------------------------------------------
float Lighting_Corner(int ci, int cj)
{
    if (ci < 0 || ci > g_w || cj < 0 || cj > g_h) return 0.0f;
    return g_corner[cj][ci];
}

float Lighting_CornerAt(int storey, int ci, int cj)
{
    if (storey <= 0) return Lighting_Corner(ci, cj);
    const int i = ci - g_sx, j = cj - g_sz;
    if (storey >= g_levels || i < 0 || j < 0 || i > g_sw || j > g_sh) return 0.0f;
    return g_upCorner[storey - 1][j][i];
}

float Lighting_TileAt(int storey, int tx, int tz)
{
    if (storey <= 0) return Lighting_Tile(tx, tz);
    const int i = tx - g_sx, j = tz - g_sz;
    if (storey >= g_levels || i < 0 || j < 0 || i >= g_sw || j >= g_sh) return 0.0f;
    return g_upTile[storey - 1][j][i];
}

float Lighting_Tile(int tx, int tz)
{
    return Open(tx, tz) ? g_tile[tz][tx] : 0.0f;
}

float Lighting_AtPoint(Vector3 p)
{
    const float gx = p.x / TILE_SIZE + 0.5f, gz = p.z / TILE_SIZE + 0.5f;
    const int ci = (int)floorf(gx), cj = (int)floorf(gz);
    const float fx = gx - (float)ci, fz = gz - (float)cj;
    // Over the stacked zone the height says which level's light this is.
    int storey = 0;
    const int tx = (int)floorf(p.x / TILE_SIZE + 0.5f) - g_sx, tz = (int)floorf(p.z / TILE_SIZE + 0.5f) - g_sz;
    if (g_levels > 1 && tx >= 0 && tz >= 0 && tx < g_sw && tz < g_sh && p.y > 0.0f) {
        storey = (int)((p.y + 0.3f) / LEVEL_HEIGHT);
        if (storey >= g_levels) storey = g_levels - 1;
    }
    const float a = Lighting_CornerAt(storey, ci, cj), b = Lighting_CornerAt(storey, ci + 1, cj);
    const float c = Lighting_CornerAt(storey, ci, cj + 1), d = Lighting_CornerAt(storey, ci + 1, cj + 1);
    return (a + (b - a) * fx) * (1.0f - fz) + (c + (d - c) * fx) * fz;
}

void Lighting_Tint(float light, float *r, float *g, float *b)
{
    // Ambient is a very dim blue grey; lit surfaces take a warm fluorescent colour.
    *r = (0.045f + light * 1.00f) * g_tint[0];
    *g = (0.050f + light * 0.90f) * g_tint[1];
    *b = (0.070f + light * 0.64f) * g_tint[2];
}

int Lighting_FixtureCount(void) { return g_nFix; }
const Fixture *Lighting_Fixture(int i) { return (i >= 0 && i < g_nFix) ? &g_fix[i] : NULL; }

int Lighting_CountMode(LightMode m)
{
    int n = 0;
    for (int i = 0; i < g_nFix; ++i) n += (g_fix[i].hasPanel && g_fix[i].mode == m) ? 1 : 0;
    return n;
}

void Lighting_SetMode(int i, LightMode m)
{
    if (i >= 0 && i < g_nFix) g_fix[i].mode = m;
}

void Lighting_SetAllModes(LightMode m)
{
    for (int i = 0; i < g_nFix; ++i) if (g_fix[i].hasPanel) g_fix[i].mode = m;
}

// ---- panels ----------------------------------------------------------------------------------------
const Fixture *Lighting_PanelAt(int storey, int tx, int tz)
{
    if (storey <= 0) return Lighting_PanelOnTile(tx, tz);
    const int i = tx - g_sx, j = tz - g_sz;
    if (storey >= g_levels || i < 0 || j < 0 || i >= g_sw || j >= g_sh) return NULL;
    const int n = g_upPanel[storey - 1][j][i];
    return n >= 0 ? &g_fix[n] : NULL;
}

const Fixture *Lighting_PanelOnTile(int tx, int tz)
{
    if (tx < 0 || tx >= g_w || tz < 0 || tz >= g_h) return NULL;
    const int i = g_panelAt[tz][tx];
    return i >= 0 ? &g_fix[i] : NULL;
}

void Lighting_PanelColour(const Fixture *f, float *r, float *g, float *b)
{
    const float lv = f->level > 1.0f ? 1.0f : f->level;
    *r = 24.0f + lv * (255.0f - 24.0f);
    *g = 24.0f + lv * (190.0f - 24.0f + 56.0f * lv);
    *b = 22.0f + lv * (120.0f - 22.0f + 94.0f * lv);
}
