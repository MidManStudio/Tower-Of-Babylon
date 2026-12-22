// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/themes.md, section "theme_headless.c"
// ============================================================================
// The theme table (src/dungeon/theme.h, round R6): entry 0 is exactly the colours and the light the game had before themes (the numbers below are copied from
// the old renderer and lighting, not read from the table), the other three are told apart, every share and density is in range, and every theme has props.
// Needs nothing but the headers; inside a macro so mray's build does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DTHEME_HEADLESS_TEST -Isrc tests/theme_headless.c -lm -o theme_headless
// Run:
//   ./theme_headless
#ifdef THEME_HEADLESS_TEST

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dungeon/theme.h"
#include "dungeon/prop_data.h"

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

int main(void)
{
    printf("Corporate is what the game looked like before themes\n");
    {
        // The colours of dungeon_renderer.c before round R6, in the order of the slots.
        static const uint8_t OLD[8][3] = { { 176, 160, 112 }, { 170, 150, 108 }, { 188, 168, 122 }, { 150, 143, 124 }, { 122, 104, 66 }, { 150, 146, 128 }, { 118, 108, 86 }, { 142, 134, 112 } };
        const ThemePalette *c = &THEMES[THEME_CORPORATE];
        int same = 1;
        for (int slot = 0; slot < 8; ++slot) for (int k = 0; k < 3; ++k) if (c->rgb[slot][k] != OLD[slot][k]) same = 0;
        Check(same, "the eight surface colours of the corporate palette are the old renderer's, number for number");
        Check(c->tintPm[0] == 1000 && c->tintPm[1] == 1000 && c->tintPm[2] == 1000 && c->darkBiasPm == 0, "its lights are untinted and unbiased");
        Check(c->fillPct[0] == 20 && c->fillPct[1] == 25 && c->fillPct[2] == 15 && c->fillPct[3] == 10 && c->fillPct[4] == 0 && c->ownFill == ZONE_FILL_HALL, "its zone shares are the old 20, 25, 15 and 10 in 100, and it has no fill of its own");
        Check(strcmp(c->name, "corporate") == 0 && THEME_CORPORATE == 0, "and it is entry 0, named corporate");
    }

    printf("\nThe other three are told apart\n");
    {
        int apart = 1, dist = 1000;
        for (int a = 0; a < THEME_COUNT; ++a)
            for (int b = a + 1; b < THEME_COUNT; ++b) {
                int worst = 1000;
                for (int slot = 0; slot < 8; ++slot) {                 // the biggest step in any channel of the walls, the cover and the ground
                    int d = 0;
                    for (int k = 0; k < 3; ++k) { const int dd = abs((int)THEMES[a].rgb[slot][k] - (int)THEMES[b].rgb[slot][k]); if (dd > d) d = dd; }
                    if (slot == THEME_COL_SHELL || slot == THEME_COL_COVER || slot == THEME_COL_CARPET) { if (d < worst) worst = d; }
                }
                if (worst < 14) apart = 0;
                if (worst < dist) dist = worst;
            }
        char msg[160];
        snprintf(msg, sizeof msg, "any two themes differ by at least 14 in some channel on the walls, the cover and the ground (the least is %d)", dist);
        Check(apart, msg);
        int dim = 1;
        for (int t = 0; t < THEME_COUNT; ++t) for (int slot = 0; slot < THEME_COL_COUNT; ++slot) for (int k = 0; k < 3; ++k) if (THEMES[t].rgb[slot][k] > 210) dim = 0;
        Check(dim, "no colour of any theme is brighter than 210 in any channel: they stay dim (horror)");
        Check(THEMES[THEME_FLORAL].tintPm[1] > THEMES[THEME_FLORAL].tintPm[0] && THEMES[THEME_FUNGAL].tintPm[2] > THEMES[THEME_FUNGAL].tintPm[1] && THEMES[THEME_MECHANICAL].tintPm[2] > THEMES[THEME_MECHANICAL].tintPm[0], "the lights lean green in a floral floor, violet in a fungal one, cold in a mechanical one");
        Check(THEMES[THEME_FUNGAL].darkBiasPm > THEMES[THEME_MECHANICAL].darkBiasPm && THEMES[THEME_MECHANICAL].darkBiasPm > 0, "a fungal floor is darker than a mechanical one, and both than corporate");
    }

    printf("\nThe numbers are in range\n");
    {
        int sums = 1, own = 1, pm = 1, tint = 1, names = 1;
        for (int t = 0; t < THEME_COUNT; ++t) {
            int sum = 0;
            for (int k = 0; k < 5; ++k) sum += THEMES[t].fillPct[k];
            if (sum > 100) sums = 0;
            if (t != THEME_CORPORATE && (THEMES[t].ownFill < ZONE_FILL_GARDEN || THEMES[t].ownFill > ZONE_FILL_LAST || THEMES[t].fillPct[4] == 0)) own = 0;
            if (THEMES[t].propPm < 1 || THEMES[t].propPm > 400) pm = 0;
            for (int k = 0; k < 3; ++k) if (THEMES[t].tintPm[k] < 700 || THEMES[t].tintPm[k] > 1300) tint = 0;
            if (THEMES[t].darkBiasPm < 0 || THEMES[t].darkBiasPm > 300 || !THEMES[t].name[0]) names = 0;
            for (int u = t + 1; u < THEME_COUNT; ++u) if (strcmp(THEMES[t].name, THEMES[u].name) == 0) names = 0;
        }
        Check(sums, "the zone shares of every theme add up to 100 at most (the rest are halls)");
        Check(own, "every theme but corporate has a fill of its own, with a share, and it is one of the three new fills");
        Check(pm && tint && names, "the prop densities, the light tints and the mood biases are in range, and the names are unique");
        Check(Theme_Get(-1) == &THEMES[0] && Theme_Get(THEME_COUNT) == &THEMES[0] && Theme_Get(2) == &THEMES[2], "Theme_Get takes any number: a number out of range is corporate");
    }

    printf("\nEvery theme has props\n");
    {
        int per[THEME_COUNT] = { 0 }, tris = 1, over = 1, weights = 1, heights = 1;
        for (int i = 0; i < PROP_DEF_COUNT; ++i) {
            const PropDef *d = &PROP_DEFS[i];
            for (int t = 0; t < THEME_COUNT; ++t) if ((d->themeMask >> t) & 1u) ++per[t];
            if (d->triN == 0 || d->triN > 120) over = 0;
            if (d->weight == 0) weights = 0;
            if (d->heightCm < 10 || d->heightCm > 300) heights = 0;
            for (int k = 0; k < d->triN; ++k) {
                if (d->tri[k].slot > 2) tris = 0;
                for (int v = 0; v < 3; ++v) for (int c = 0; c < 3; ++c) if (d->tri[k].v[v][c] < -200 || d->tri[k].v[v][c] > 300) tris = 0;
            }
        }
        char msg[160];
        snprintf(msg, sizeof msg, "every theme has at least three props (%d, %d, %d, %d)", per[0], per[1], per[2], per[3]);
        Check(per[0] >= 3 && per[1] >= 3 && per[2] >= 3 && per[3] >= 3, msg);
        Check(over && weights && heights, "no prop is over 120 triangles, none has weight 0, none is under 10 cm or over 3 m tall");
        Check(tris, "every triangle has a palette slot of 0 to 2 and its corners are within 2 m of the origin one way, 3 m up");
        Check(PROP_DEF_COUNT <= 64 && PROPS_MAX <= 1024, "the prop table and a floor's prop list stay small");
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}

#endif
