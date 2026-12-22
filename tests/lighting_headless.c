// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/lighting.md, section "lighting_headless.c"
// ============================================================================
// Checks the ceiling lights: where they hang, how many are dead, that light stops at walls, that dead
// zones are dark and lit ones are lit, and how the lights move. Inside a macro so mray's build, which
// compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DLIGHTING_HEADLESS_TEST -Isrc -Iraylib/src tests/lighting_headless.c src/lighting/lighting.c src/dungeon/dungeon_raycast.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -o lighting_headless
// Run:
//   ./lighting_headless                      checks only
//   LIGHT_DUMP=out.txt ./lighting_headless   also writes the light of floor 1 as a grid
#ifdef LIGHTING_HEADLESS_TEST

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "dungeon/dungeon_generator.h"
#include "dungeon/dungeon_raycast.h"
#include "dungeon/floor_access.h"
#include "dungeon/theme.h"
#include "lighting/lighting.h"

void rlBegin(int mode) { (void)mode; }
void rlEnd(void) {}
void rlColor4ub(unsigned char r, unsigned char g, unsigned char b, unsigned char a) { (void)r; (void)g; (void)b; (void)a; }
void rlVertex3f(float x, float y, float z) { (void)x; (void)y; (void)z; }
bool rlCheckRenderBatchLimit(int n) { (void)n; return false; }
void rlDrawRenderBatchActive(void) {}

static FloorMap g_floor;
static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

static void Fill(FloorMap *f, int wallX)
{
    for (int z = 0; z < MAP_HEIGHT; ++z)
        for (int x = 0; x < MAP_WIDTH; ++x) {
            f->grid[z][x].type = (x == 0 || z == 0 || x == MAP_WIDTH - 1 || z == MAP_HEIGHT - 1 || x == wallX) ? TILE_WALL : TILE_FLOOR;
            f->grid[z][x].variant = 0;
            f->grid[z][x].flags = 0;
            f->grid[z][x].cover = 0;                 // a floor generated before has left its cover walls behind, and a low wall lets light over it
        }
    f->seed = 5u; f->floorNumber = 1;
    f->w = MAP_WIDTH; f->h = MAP_HEIGHT; f->socketCount = 0; f->zoneCount = 0; f->portalCount = 0; f->stairMask = 0; f->stack.levels = 0;     // a hand-made floor: no bays, no rooms, no stack
}

int main(void)
{
    printf("Placement\n");
    GenerateFloorMap(&g_floor, 1, 2026u);
    Lighting_BuildForFloor(&g_floor, 1);
    const int n = Lighting_FixtureCount();
    Check(n > 60 && n <= LIGHT_MAX_FIXTURES, "a floor has dozens of fixtures");
    int onOpen = 1, hasCeiling = 1, spacingOk = 1, panels = 0, lamps = 0;
    for (int i = 0; i < n; ++i) {
        const Fixture *f = Lighting_Fixture(i);
        if (!f->hasPanel) { ++lamps; continue; }
        ++panels;
        if (!Floor_LightOpen(&g_floor, 0, f->tx, f->tz)) onOpen = 0;
        if (!Floor_HasCeiling(&g_floor, f->tx, f->tz)) hasCeiling = 0;
        for (int j = 0; j < i; ++j) {
            const Fixture *g = Lighting_Fixture(j);
            if (!g->hasPanel) continue;
            if (abs(g->tx - f->tx) + abs(g->tz - f->tz) < 2) spacingOk = 0;
        }
    }
    Check(onOpen, "every panel hangs over an open tile or a cover wall (light passes over it; a full wall has no ceiling to hang from)");
    Check(hasCeiling, "and a tile that has a ceiling (none over the inside of a stair bay that holds a flight)");
    Check(spacingOk, "and no two panels sit on top of each other");
    Check(lamps >= 2 + SPAWN_ROOMS + 1 && lamps <= CORNERS + SPAWN_ROOMS + 1, "a steady lamp, with no panel, in each stair bay that holds a flight (2 to 4), each spawn room and the elevator");
    int lookup = 1, perTile = 0;
    for (int i = 0; i < n; ++i) { const Fixture *f = Lighting_Fixture(i); if (f->hasPanel) { if (Lighting_PanelOnTile(f->tx, f->tz) != f) lookup = 0; ++perTile; } }
    Check(lookup && perTile == panels, "each panel is found by the tile it hangs over, one per tile");
    Check(Lighting_PanelOnTile(-1, 3) == NULL && Lighting_PanelOnTile(3, 999) == NULL && Lighting_PanelOnTile(UP_PAD_X, UP_PAD_Z) == NULL, "and tiles without one, or off the map, have none");

    printf("Patches of light and dark\n");
    int total = 0, counts[LIGHT_MODE_COUNT] = { 0 };
    int patchRuns = 0, patchSame = 0;
    for (int floorNo = 1; floorNo <= 20; ++floorNo) {
        GenerateFloorMap(&g_floor, floorNo, 4000u + (unsigned)floorNo * 31u);
        Lighting_BuildForFloor(&g_floor, floorNo);
        for (int i = 0; i < Lighting_FixtureCount(); ++i) {
            const Fixture *f = Lighting_Fixture(i);
            if (!f->hasPanel) continue;
            ++counts[f->mode]; ++total;
            // Neighbouring fixtures (6 m apart) tend to share a mood: that is what makes dark patches.
            for (int j = 0; j < i; ++j) {
                const Fixture *g = Lighting_Fixture(j);
                if (!g->hasPanel) continue;
                if (abs(g->tx - f->tx) + abs(g->tz - f->tz) == LIGHT_LATTICE_TILES) {
                    ++patchRuns;
                    const int fa = f->mode == LIGHT_DEAD, ga = g->mode == LIGHT_DEAD;
                    if (fa == ga) ++patchSame;
                }
            }
        }
    }
    const float fOn = (float)counts[LIGHT_ON] / (float)total, fDim = (float)counts[LIGHT_DIM] / (float)total;
    const float fFl = (float)counts[LIGHT_FLICKER] / (float)total, fDead = (float)counts[LIGHT_DEAD] / (float)total;
    printf("    over 20 floors: on %.0f%%  dim %.0f%%  flicker %.0f%%  dead %.0f%%\n", fOn * 100, fDim * 100, fFl * 100, fDead * 100);
    Check(fOn > 0.25f && fOn < 0.65f, "about a third to a half of the lights work");
    Check(fDead > 0.15f && fDead < 0.50f, "a fifth to a half are dead");
    Check(fDim > 0.05f && fFl > 0.03f, "and there are dim ones and flickering ones too");
    Check(patchRuns > 0 && (float)patchSame / (float)patchRuns > 0.75f, "neighbours share a mood more often than not, so dead lights come in patches");

    printf("Light on the floor\n");
    GenerateFloorMap(&g_floor, 1, 2026u);
    Lighting_BuildForFloor(&g_floor, 1);
    Lighting_Update(10.0f);
    float maxL = 0.0f, minL = 1.0f; int dark = 0, lit = 0, open = 0;
    int wallsDark = 1, inRange = 1;
    for (int z = 0; z < MAP_HEIGHT; ++z)
        for (int x = 0; x < MAP_WIDTH; ++x) {
            const float l = Lighting_Tile(x, z);
            if (l < 0.0f || l > 1.0f || !isfinite(l)) inRange = 0;
            if (Tile_IsSolid(&g_floor, x, z)) { if (!Floor_LightOpen(&g_floor, 0, x, z) && l != 0.0f) wallsDark = 0; continue; }     // a cover wall may be lit
            ++open;
            if (l > maxL) maxL = l;
            if (l < minL) minL = l;
            if (l < 0.05f) ++dark;
            if (l > 0.5f) ++lit;
        }
    Check(inRange, "light is between 0 and 1 everywhere");
    Check(wallsDark, "a full wall tile holds no light of its own");
    Check(maxL > 0.8f, "under a working light the floor is nearly fully lit");
    Check((float)dark / (float)open > 0.10f, "at least a tenth of the open floor is in the dark");
    Check((float)lit / (float)open > 0.15f, "and at least a seventh is properly lit");
    int cornersOk = 1;
    for (int j = 0; j <= MAP_HEIGHT; ++j) for (int i = 0; i <= MAP_WIDTH; ++i) { const float c = Lighting_Corner(i, j); if (c < 0.0f || c > 1.0f || !isfinite(c)) cornersOk = 0; }
    Check(cornersOk, "and so is the light at every corner");
    Check(Lighting_Corner(-3, 4) == 0.0f && Lighting_Corner(4, 999) == 0.0f, "outside the map there is none");

    // The ground before the stairs' doors and in the spawn rooms is always lit.
    int arrivalsLit = 1;
    for (int floorNo = 1; floorNo <= 20; ++floorNo) {
        GenerateFloorMap(&g_floor, floorNo, 4000u + (unsigned)floorNo * 31u);
        Lighting_BuildForFloor(&g_floor, floorNo);
        for (int k = 0; k < 8; ++k) {
            Lighting_Update(0.37f * (float)k + 1.0f);
            for (int c = 0; c < CORNERS; ++c) {
                if (!Floor_StairActive(&g_floor, c)) continue;
                int ax, az;
                Bay_Approach(g_floor.w, g_floor.h, c, &ax, &az);
                if (Lighting_Tile(ax, az) < 0.4f) arrivalsLit = 0;
            }
            for (int r = 0; r < SPAWN_ROOMS; ++r) {
                float x, z, yaw;
                if (Floor_SpawnPoint(&g_floor, r, &x, &z, &yaw) && Lighting_Tile(Floor_TileOfWorld(x), Floor_TileOfWorld(z)) < 0.4f) arrivalsLit = 0;
            }
        }
    }
    Check(arrivalsLit, "the ground before every staircase that is built and in every spawn room is lit on all 20 floors, at all times tried");

    printf("Light does not go through walls\n");
    Fill(&g_floor, 12);
    Lighting_BuildForFloor(&g_floor, 1);
    Lighting_SetAllModes(LIGHT_DEAD);
    // Fixture on tile (11, 11): next to the wall at x = 12.
    int idx = -1;
    for (int i = 0; i < Lighting_FixtureCount(); ++i) if (Lighting_Fixture(i)->tx == 11 && Lighting_Fixture(i)->tz == 11) idx = i;
    Check(idx >= 0, "there is a fixture on tile (11, 11)");
    if (idx >= 0) {
        Lighting_SetMode(idx, LIGHT_ON);
        Lighting_Update(10.0f);
        Check(Lighting_Tile(11, 11) > 0.8f, "beneath it the floor is bright");
        Check(Lighting_Tile(9, 11) > Lighting_Tile(7, 11), "and it fades with distance");
        Check(Lighting_Tile(10, 13) > 0.1f, "and it lights the floor around it");
        Check(Lighting_Tile(13, 11) == 0.0f && Lighting_Tile(13, 10) == 0.0f && Lighting_Tile(14, 12) == 0.0f, "but the floor on the other side of the wall gets none");
        Check(Lighting_Tile(1, 1) == 0.0f, "and the dead rest of the floor is dark");
        Check(Lighting_Corner(12, 11) > 0.0f && Lighting_Corner(13, 11) == 0.0f, "corners at the wall: lit on its near face, dark on its far face");
        const float ap = Lighting_AtPoint((Vector3){ 22.0f, 0.0f, 22.0f });
        const float far = Lighting_AtPoint((Vector3){ 100.0f, 0.0f, 22.0f });
        Check(ap > 0.7f && far == 0.0f, "Lighting_AtPoint reads the light under the fixture and in the dark");
        const float mid = Lighting_AtPoint((Vector3){ 18.0f, 0.0f, 22.0f });
        Check(mid > far && mid < ap, "and in between it interpolates");
    }

    printf("Light moves\n");
    Fill(&g_floor, 12);
    Lighting_BuildForFloor(&g_floor, 1);
    int found[LIGHT_MODE_COUNT]; for (int m = 0; m < LIGHT_MODE_COUNT; ++m) found[m] = -1;
    for (int i = 0; i < Lighting_FixtureCount(); ++i) { const Fixture *f = Lighting_Fixture(i); if (f->hasPanel && found[f->mode] < 0) found[f->mode] = i; }
    // Make sure each mode is present by forcing three fixtures.
    Lighting_SetMode(0, LIGHT_ON); Lighting_SetMode(1, LIGHT_DIM); Lighting_SetMode(2, LIGHT_FLICKER); Lighting_SetMode(3, LIGHT_DEAD);
    float minV[4] = { 9, 9, 9, 9 }, maxV[4] = { -9, -9, -9, -9 }; int zero[4] = { 0 };
    const int samples = 4000;
    for (int k = 0; k < samples; ++k) {
        Lighting_Update(0.0173f * (float)k);
        for (int m = 0; m < 4; ++m) {
            const float v = Lighting_Fixture(m)->level;
            if (v < minV[m]) minV[m] = v;
            if (v > maxV[m]) maxV[m] = v;
            if (v < 0.15f) ++zero[m];
        }
    }
    printf("    on %.2f..%.2f   dim %.2f..%.2f   flicker %.2f..%.2f (off %d of %d)   dead %.2f..%.2f (off %d of %d)\n", minV[0], maxV[0], minV[1], maxV[1], minV[2], maxV[2], zero[2], samples, minV[3], maxV[3], zero[3], samples);
    Check(minV[0] > 0.9f && maxV[0] <= 1.0f, "a working light hums a little and never goes out");
    Check(minV[1] > 0.15f && maxV[1] < 0.45f, "a dim light stays weak");
    Check(minV[2] < 0.15f && maxV[2] > 0.85f, "a flickering light goes nearly out and comes back to nearly full");
    Check(zero[2] > samples / 50 && zero[2] < samples / 3, "but is out only a small part of the time");
    Check(zero[3] > samples * 9 / 10 && maxV[3] > 0.3f, "a dead light is dark nearly all the time, but twitches back now and then");

    printf("Tint and cost\n");
    float r, g, b;
    Lighting_Tint(0.0f, &r, &g, &b);
    Check(b > r && r < 0.1f, "with no light a surface is faintly blue and very dark");
    Lighting_Tint(1.0f, &r, &g, &b);
    Check(r > g && g > b && r > 0.9f, "in full light it is warm and bright");
    Fixture litF = { 0 }, deadF = { 0 }, weakF = { 0 };
    litF.level = 1.0f; deadF.level = 0.0f; weakF.level = 0.3f;
    float lr, lg, lb, dr, dg, db, wr, wg, wb;
    Lighting_PanelColour(&litF, &lr, &lg, &lb); Lighting_PanelColour(&deadF, &dr, &dg, &db); Lighting_PanelColour(&weakF, &wr, &wg, &wb);
    Check(lr > 240 && lg > 230 && lb > 200 && lr >= lg && lg >= lb, "a lit panel glows warm white");
    Check(dr < 40 && dg < 40 && db < 40, "a dead panel is dark grey");
    Check(wr > dr && wr < lr && wr > wg - 1 && wg > wb, "a dim panel is a weak amber between the two");
    GenerateFloorMap(&g_floor, 1, 2026u);
    Lighting_BuildForFloor(&g_floor, 1);
    const clock_t t0 = clock();
    for (int k = 0; k < 2000; ++k) Lighting_Update(0.016f * (float)k);
    const double ms = 1000.0 * (double)(clock() - t0) / CLOCKS_PER_SEC / 2000.0;
    printf("    Lighting_Update: %.3f ms per call on this machine\n", ms);
    Check(ms < 1.0, "updating the whole floor's light takes under a millisecond here");

    // ---- the theme's lights (round R6) ---------------------------------------------------------------------------------------
    printf("The theme's lights\n");
    {
        GenerateFloorMapSized(&g_floor, 1, 12345678u, 100, 100);
        g_floor.theme = THEME_CORPORATE;
        Lighting_BuildForFloor(&g_floor, 1);
        int same = 1;
        for (int i = 0; i <= 20; ++i) {
            const float light = (float)i / 20.0f;
            float r, g, b;
            Lighting_Tint(light, &r, &g, &b);
            if (r != 0.045f + light * 1.00f || g != 0.050f + light * 0.90f || b != 0.070f + light * 0.64f) same = 0;       // the formula this function had before themes
        }
        Check(same, "a corporate floor's light colour is exactly the old formula, bit for bit, at 21 light levels");
        float cr, cg, cb, fr, fg, fb, ur, ug, ub, mr, mg, mb;
        Lighting_Tint(0.8f, &cr, &cg, &cb);
        g_floor.theme = THEME_FLORAL;   Lighting_BuildForFloor(&g_floor, 1); Lighting_Tint(0.8f, &fr, &fg, &fb);
        g_floor.theme = THEME_FUNGAL;   Lighting_BuildForFloor(&g_floor, 1); Lighting_Tint(0.8f, &ur, &ug, &ub);
        g_floor.theme = THEME_MECHANICAL; Lighting_BuildForFloor(&g_floor, 1); Lighting_Tint(0.8f, &mr, &mg, &mb);
        Check(fg / fr > cg / cr + 0.05f && ub / ug > cb / cg + 0.05f && mb / mr > cb / cr + 0.05f, "a floral floor's light leans green, a fungal one's violet, a mechanical one's cold, against the corporate one");
        {   // each channel is the old formula times the theme's tint over 1000, for every theme
            int exact = 1;
            for (int t = 0; t < THEME_COUNT; ++t) {
                g_floor.theme = (uint8_t)t; Lighting_BuildForFloor(&g_floor, 1);
                float r, g, b;
                Lighting_Tint(0.8f, &r, &g, &b);
                const float er = (0.045f + 0.8f * 1.00f) * (float)THEMES[t].tintPm[0] / 1000.0f, eg = (0.050f + 0.8f * 0.90f) * (float)THEMES[t].tintPm[1] / 1000.0f, eb = (0.070f + 0.8f * 0.64f) * (float)THEMES[t].tintPm[2] / 1000.0f;
                if (fabsf(r - er) > 1e-5f || fabsf(g - eg) > 1e-5f || fabsf(b - eb) > 1e-5f) exact = 0;
            }
            Check(exact, "each channel of every theme's light is the old formula times its tint over 1000, all three channels");
        }
        g_floor.theme = THEME_CORPORATE; Lighting_BuildForFloor(&g_floor, 1); Lighting_Tint(0.8f, &cr, &cg, &cb);
        Check(cr == 0.045f + 0.8f * 1.00f, "and the next corporate floor is back to the old colour (the tint belongs to the floor built last)");

        int dead[THEME_COUNT] = { 0 }, total[THEME_COUNT] = { 0 };
        for (int n = 1; n <= 30; ++n) {
            for (int t = 0; t < THEME_COUNT; ++t) {
                GenerateFloorMapSized(&g_floor, n, 12345678u, 100, 100);
                g_floor.theme = (uint8_t)t;
                Lighting_BuildForFloor(&g_floor, n);
                for (int i = 0; i < Lighting_FixtureCount(); ++i) { ++total[t]; if (Lighting_Fixture(i)->mode == LIGHT_DEAD) ++dead[t]; }
            }
        }
        char msg[200];
        snprintf(msg, sizeof msg, "over 30 floors the share of dead lights grows with the theme's push toward dark: corporate %d, floral %d, mechanical %d, fungal %d per 1000", dead[0] * 1000 / total[0], dead[1] * 1000 / total[1], dead[3] * 1000 / total[3], dead[2] * 1000 / total[2]);
        Check((long long)dead[2] * total[0] > (long long)dead[0] * total[2] * 108 / 100 && (long long)dead[3] * total[0] >= (long long)dead[0] * total[3] && (long long)dead[1] * total[0] <= (long long)dead[0] * total[1] * 11 / 10 + total[0] / 100, msg);
    }

    // ---- the mezzanine of a small floor (round R5 follow-up) ----------------------------------------------------------------
    printf("The mezzanine\n");
    {
        int found = 0;
        for (int n = 2; n < 3000 && !found; ++n) {
            GenerateFloorMapSized(&g_floor, n, 12345678u, 64, 64);
            if (g_floor.stack.levels == 2 && g_floor.stack.margin == MEZZ_MARGIN_TILES) found = n;
        }
        Check(found != 0, "(a floor of 64 tiles with a mezzanine was found)");
        if (found) {
            const Stack *s = &g_floor.stack;
            Lighting_BuildForFloor(&g_floor, found);
            int up = 0, upOk = 1, groundOk = 1, groundIn = 0, overHole = 0, outsideBad = 0;
            for (int i = 0; i < Lighting_FixtureCount(); ++i) {
                const Fixture *fx = Lighting_Fixture(i);
                if (fx->storey == 1) { ++up; if (fabsf(fx->ceilY - 2.0f * LEVEL_HEIGHT) > 0.01f || !Floor_InStack(&g_floor, fx->tx, fx->tz)) upOk = 0; }
                else if (Floor_InStack(&g_floor, fx->tx, fx->tz) && fx->storey == 0) {
                    ++groundIn;
                    if (fabsf(fx->ceilY - (LEVEL_HEIGHT - DECK_THICK)) > 0.01f) groundOk = 0;
                    if (Floor_Deck(&g_floor, 1, fx->tx, fx->tz) == DECK_HOLE) ++overHole;
                } else if (fx->storey == 0 && fabsf(fx->ceilY - WALL_HEIGHT) > 0.01f && fx->ceilY < 8.0f) ++outsideBad;     // beside the rectangle the ceiling is the floor's own, 6 m
            }
            Check(upOk, "every panel of the loft is inside the rectangle, hung under the roof at 12 m");
            Check(groundOk && overHole == 0, "the ground panels under the deck hang at 5.6 m, and none hangs where the deck has a hole");
            Check(outsideBad == 0, "and the ground panels beside the rectangle keep their 6 m ceiling");
            Check(Lighting_FixtureCount() <= LIGHT_MAX_FIXTURES - 4, "the fixtures fit the cap");
            Lighting_Update(3.0f);
            int outside = 0;
            for (int cj = 0; cj <= g_floor.h; ++cj) for (int ci = 0; ci <= g_floor.w; ++ci) {
                const int in = ci >= s->x0 && ci <= s->x1 + 1 && cj >= s->z0 && cj <= s->z1 + 1;
                if (!in && Lighting_CornerAt(1, ci, cj) != 0.0f) ++outside;
            }
            Check(outside == 0, "the loft's light stops at the rectangle's edge");
            printf("    (%d loft panels, %d ground panels under the deck)\n", up, groundIn);
        }
    }

    // ---- the stacked zone (round R4) ----------------------------------------------------------------------------------------
    printf("The stacked zone\n");
    {
        int found = 0;
        for (int n = 2; n < 3000 && !found; ++n) {
            GenerateFloorMapSized(&g_floor, n, 12345678u, 100, 100);       // round R5: a stacked zone needs 100 tiles or more
            if (g_floor.stack.levels == 2) found = n;
        }
        Check(found != 0, "(a floor with a stacked zone was found)");
        if (found) {
            const Stack *s = &g_floor.stack;
            Lighting_BuildForFloor(&g_floor, found);
            int up = 0, upOk = 1, groundOk = 1, groundIn = 0, overHole = 0;
            for (int i = 0; i < Lighting_FixtureCount(); ++i) {
                const Fixture *fx = Lighting_Fixture(i);
                if (fx->storey == 1) { ++up; if (fabsf(fx->ceilY - 2.0f * LEVEL_HEIGHT) > 0.01f || !Floor_InStack(&g_floor, fx->tx, fx->tz)) upOk = 0; }
                else if (Floor_InStack(&g_floor, fx->tx, fx->tz) && fx->storey == 0) {
                    ++groundIn;
                    if (fabsf(fx->ceilY - (LEVEL_HEIGHT - DECK_THICK)) > 0.01f) groundOk = 0;
                    if (Floor_Deck(&g_floor, 1, fx->tx, fx->tz) == DECK_HOLE) ++overHole;
                }
            }
            Check(up > 0 && upOk, "the deck has its own panels, in the zone, hung under the roof at 12 m");
            Check(groundIn > 0 && groundOk, "and the ground under it has panels hung under the deck, at 5.6 m");
            Check(overHole == 0, "none hangs where the deck has a hole (there is no ceiling there)");
            Check(Lighting_FixtureCount() <= LIGHT_MAX_FIXTURES - 4, "the fixtures still fit the cap");
            Lighting_Update(3.0f);
            int litDeck = 0, outside = 0;
            for (int cj = 0; cj <= g_floor.h; ++cj) for (int ci = 0; ci <= g_floor.w; ++ci) {
                const float v = Lighting_CornerAt(1, ci, cj);
                const int in = ci >= s->x0 && ci <= s->x1 + 1 && cj >= s->z0 && cj <= s->z1 + 1;
                if (in && v > 0.05f) ++litDeck;
                if (!in && v != 0.0f) ++outside;
            }
            Check(litDeck > 20, "the deck is lit");
            Check(outside == 0, "and only the deck: no light at an upper level outside the zone");
            // the light of a point is the level its height says
            int differs = 0, exact = 1;
            for (int cj = s->z0; cj <= s->z1; ++cj) for (int ci = s->x0; ci <= s->x1; ++ci) {
                const float px = ((float)ci - 0.5f) * TILE_SIZE, pz = ((float)cj - 0.5f) * TILE_SIZE;
                const float hi = Lighting_AtPoint((Vector3){ px, LEVEL_HEIGHT + 0.63f, pz }), lo = Lighting_AtPoint((Vector3){ px, 0.63f, pz });
                if (fabsf(hi - Lighting_CornerAt(1, ci, cj)) > 1e-5f || fabsf(lo - Lighting_CornerAt(0, ci, cj)) > 1e-5f) exact = 0;
                if (fabsf(hi - lo) > 0.02f) ++differs;
            }
            Check(exact, "the light at a point of the zone is the corner light of the level its height is on");
            Check(differs > 10, "and the two levels are lit differently");
            // light from the deck falls through a hole to the ground
            float sum = 0.0f; int holes = 0;
            for (int z = s->z0; z <= s->z1; ++z) for (int x = s->x0; x <= s->x1; ++x) if (Floor_Deck(&g_floor, 1, x, z) == DECK_HOLE) { sum += Lighting_Tile(x, z); ++holes; }
            Check(holes > 0 && sum / (float)holes > 0.1f, "the ground under a hole is lit");
            int fallOk = 1, fallSome = 0;
            for (int z = s->z0; z <= s->z1; ++z) for (int x = s->x0; x <= s->x1; ++x) if (Floor_Deck(&g_floor, 1, x, z) == DECK_HOLE) {
                if (Lighting_Tile(x, z) < 0.7f * Lighting_TileAt(1, x, z) - 1e-5f) fallOk = 0;
                if (Lighting_TileAt(1, x, z) > 0.2f) ++fallSome;
            }
            Check(fallOk && fallSome > 0, "and no tile under a hole is darker than 0.7 of the deck's light above it (the light falls through)");
            // windowed update inside the zone equals the whole update, level 1 too
            static float full[MAP_MAX + 1][MAP_MAX + 1];
            Lighting_Update(7.5f);
            for (int cj = s->z0; cj <= s->z1 + 1; ++cj) for (int ci = s->x0; ci <= s->x1 + 1; ++ci) full[cj][ci] = Lighting_CornerAt(1, ci, cj);
            Lighting_Update(2.0f);
            Lighting_UpdateAround(7.5f, (float)(s->x0 + s->x1) * 0.5f * TILE_SIZE, (float)(s->z0 + s->z1) * 0.5f * TILE_SIZE);
            int same = 1;
            for (int cj = s->z0; cj <= s->z1 + 1; ++cj) for (int ci = s->x0; ci <= s->x1 + 1; ++ci) if (fabsf(full[cj][ci] - Lighting_CornerAt(1, ci, cj)) > 1e-5f) same = 0;
            Check(same, "the windowed update gives the whole update's light on the deck");
        }
    }

    // ---- floors bigger than 45 by 45 ----------------------------------------------------------------------------------------
    printf("Floors bigger than 45 by 45\n");
    {
        static const int SIZES[3] = { 64, 100, 128 };
        static float fullT[MAP_MAX][MAP_MAX], staleT[MAP_MAX][MAP_MAX], fullC[MAP_MAX + 1][MAP_MAX + 1];
        int capOk = 1, windowSame = 1, outsideKept = 1, changedSomething = 0;
        for (int si = 0; si < 3; ++si) {
            const int sz = SIZES[si];
            for (int k = 0; k < 4; ++k) {
                GenerateFloorMapSized(&g_floor, 1 + k, 6000u + (unsigned)(si * 10 + k), sz, sz);
                Lighting_BuildForFloor(&g_floor, 1 + k);
                long pool = 0;
                for (int i = 0; i < Lighting_FixtureCount(); ++i) pool += Lighting_Fixture(i)->count;
                if (Lighting_FixtureCount() > LIGHT_MAX_FIXTURES - 4 || pool > LIGHT_POOL_ENTRIES * 95L / 100L) capOk = 0;
                // Viewers: the south-east corner, the middle, the north-west corner, on the stairs, and far outside the floor.
                const float views[5][2] = { { (float)(sz - 3) * TILE_SIZE, (float)(sz - 3) * TILE_SIZE }, { (float)(sz / 2) * TILE_SIZE, (float)(sz / 2) * TILE_SIZE },
                                            { 2.0f, 2.0f }, { (float)(sz - 5) * TILE_SIZE, 4.0f * TILE_SIZE }, { -400.0f, -400.0f } };
                for (int v = 0; v < 5; ++v) {
                    const float tOld = 3.0f + (float)k, tNew = 11.37f + (float)v;
                    Lighting_Update(tNew);                                      // the answer: the whole floor at tNew
                    for (int z = 0; z < sz; ++z) for (int x = 0; x < sz; ++x) fullT[z][x] = Lighting_Tile(x, z);
                    for (int cj = 0; cj <= sz; ++cj) for (int ci = 0; ci <= sz; ++ci) fullC[cj][ci] = Lighting_Corner(ci, cj);
                    Lighting_Update(tOld);                                      // stale values, as at an earlier frame
                    for (int z = 0; z < sz; ++z) for (int x = 0; x < sz; ++x) staleT[z][x] = Lighting_Tile(x, z);
                    Lighting_UpdateAround(tNew, views[v][0], views[v][1]);
                    const int cx = (int)floorf(views[v][0] / TILE_SIZE + 0.5f), cz = (int)floorf(views[v][1] / TILE_SIZE + 0.5f);
                    for (int z = 0; z < sz; ++z)
                        for (int x = 0; x < sz; ++x) {
                            const float now = Lighting_Tile(x, z);
                            const int inWin = abs(x - cx) <= LIGHT_WINDOW_TILES && abs(z - cz) <= LIGHT_WINDOW_TILES;
                            const int farOut = abs(x - cx) > LIGHT_WINDOW_TILES + 2 * 6 + 1 || abs(z - cz) > LIGHT_WINDOW_TILES + 2 * 6 + 1;
                            if (inWin && now != fullT[z][x]) windowSame = 0;
                            if (farOut && now != staleT[z][x]) outsideKept = 0;
                            if (now != staleT[z][x]) changedSomething = 1;
                        }
                    for (int cj = 0; cj <= sz; ++cj)
                        for (int ci = 0; ci <= sz; ++ci) {
                            const float now = Lighting_Corner(ci, cj);
                            const int inWin = ci >= cx - LIGHT_WINDOW_TILES && ci <= cx + LIGHT_WINDOW_TILES + 1 && cj >= cz - LIGHT_WINDOW_TILES && cj <= cz + LIGHT_WINDOW_TILES + 1;
                            if (inWin && now != fullC[cj][ci]) windowSame = 0;
                        }
                }
            }
        }
        Check(capOk, "a 64, 100 or 128 floor stays inside the fixture cap and the influence pool (95 percent of it at most)");
        Check(LIGHT_POOL_ENTRIES >= (LIGHT_MAX_FIXTURES - 2) * 45 + 2 * 109, "and the pool holds every fixture lighting every tile it can reach (45 for a lattice fixture, 109 for a stair lamp), so it cannot run out");
        Check(changedSomething, "the windowed update does change the light (the comparison below is not of two stale floors)");
        Check(windowSame, "inside the window the windowed update gives exactly the whole-floor update's tile and corner light, for five viewer places on 12 floors (a corner on the window's edge reads the tile outside it, so that one is fresh too)");
        Check(outsideKept, "and far outside it nothing is touched");

        GenerateFloorMapSized(&g_floor, 3, 777u, 128, 128);
        Lighting_BuildForFloor(&g_floor, 3);
        clock_t b0 = clock();
        for (int k = 0; k < 1000; ++k) Lighting_Update(0.016f * (float)k);
        const double fullMs = 1000.0 * (double)(clock() - b0) / CLOCKS_PER_SEC / 1000.0;
        b0 = clock();
        for (int k = 0; k < 1000; ++k) Lighting_UpdateAround(0.016f * (float)k, 128.0f, 128.0f);
        const double winMs = 1000.0 * (double)(clock() - b0) / CLOCKS_PER_SEC / 1000.0;
        printf("    128 by 128: whole floor %.3f ms, window %.3f ms per call on this machine\n", fullMs, winMs);
        Check(winMs < 0.5, "on 128 by 128 the window update takes under half a millisecond here");
    }

    if (getenv("LIGHT_DUMP")) {
        Lighting_Update(10.0f);
        FILE *fp = fopen(getenv("LIGHT_DUMP"), "w");
        if (fp) {
            for (int z = 0; z < MAP_HEIGHT; ++z) {
                for (int x = 0; x < MAP_WIDTH; ++x) fprintf(fp, "%d ", Tile_IsSolid(&g_floor, x, z) ? -1 : (int)(Lighting_Tile(x, z) * 100.0f));
                fprintf(fp, "\n");
            }
            fclose(fp);
        }
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
