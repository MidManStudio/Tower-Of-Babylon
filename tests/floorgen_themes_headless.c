// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/themes.md, section "floorgen_themes_headless.c"
// ============================================================================
// Round R6 in the generator: which floors get which theme (the recipe), the theme's own zone fill (planter beds, fungal blobs, machine blocks: which zones,
// which cover, nothing outside the theme), and the props (dressing: deterministic, on open ground against a wall, clear of every doorway and built place,
// from the theme's pool, never in the hash). Inside a macro so mray's build does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DFLOORGEN_THEMES_HEADLESS_TEST -Isrc tests/floorgen_themes_headless.c src/dungeon/dungeon_generator.c -lm -o floorgen_themes_headless
// Run:
//   ./floorgen_themes_headless
#ifdef FLOORGEN_THEMES_HEADLESS_TEST

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "dungeon/dungeon_generator.h"
#include "dungeon/floor_access.h"
#include "dungeon/prop_data.h"
#include "dungeon/theme.h"
#include "floorgen/fg_hash.h"

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

static FloorMap g_f, g_g;
#define TOWER 12345678u

int main(void)
{
    printf("Which floors get which theme\n");
    {
        int by[THEME_COUNT] = { 0 }, total = 0, boss = 0, bossThemed = 0, firstThemed = 0;
        for (int n = 1; n <= 6000; ++n) {
            FgRecipe rec;
            GenerateRecipeFor(n, TOWER, &rec);
            if (n == 1 && rec.theme != THEME_CORPORATE) ++firstThemed;
            if (rec.kind == FLOOR_KIND_BOSS) { ++boss; if (rec.theme != THEME_CORPORATE) ++bossThemed; continue; }
            if (n >= FG_THEME_FIRST) { ++total; ++by[rec.theme]; }
        }
        char msg[200];
        snprintf(msg, sizeof msg, "over 6000 floors: corporate %d, floral %d, fungal %d, mechanical %d of %d (about 55, 15, 15 and 15 in 100)", by[0], by[1], by[2], by[3], total);
        Check(by[0] * 100 >= total * 50 && by[0] * 100 <= total * 60 && by[1] * 100 >= total * 12 && by[1] * 100 <= total * 18 && by[2] * 100 >= total * 12 && by[2] * 100 <= total * 18 && by[3] * 100 >= total * 12 && by[3] * 100 <= total * 18, msg);
        Check(firstThemed == 0, "floor 1 is always corporate");
        Check(boss > 0 && bossThemed == 0, "a boss floor is always corporate");
        FgRecipe a, b;
        GenerateRecipeFor(37, TOWER, &a); GenerateRecipeFor(37, TOWER, &b);
        Check(a.theme == b.theme && a.stackLevels == b.stackLevels && a.stairMask == b.stairMask, "the same floor of the same tower has the same recipe every time");
    }

    printf("\nThe floor carries its recipe's theme, and the hash covers it\n");
    {
        int same = 1, hashed = 1, tried = 0;
        for (int n = 2; n < 400 && tried < 40; ++n) {
            FgRecipe rec;
            GenerateRecipeFor(n, TOWER, &rec);
            if (rec.theme == THEME_CORPORATE) continue;
            ++tried;
            GenerateFloorMapSized(&g_f, n, TOWER, 64, 64);
            if (g_f.theme != rec.theme) same = 0;
            const uint32_t h = FgFloorHash(&g_f);
            g_f.theme = (uint8_t)((g_f.theme + 1) % THEME_COUNT);
            if (FgFloorHash(&g_f) == h) hashed = 0;
        }
        Check(tried >= 30 && same, "a generated floor's theme is the one its recipe gave");
        Check(hashed, "changing the theme changes the floor hash (two clients that disagree on a theme disagree on the floor)");
    }

    printf("\nThe theme's own zone fill\n");
    {
        int wrongTheme = 0, corporateOwn = 0, own[THEME_COUNT] = { 0 }, gardenBad = 0, machineBad = 0, blobCore = 0, blobRim = 0, blobSmall = 0, valid = 0, floors = 0;
        static const int sizes[3] = { 64, 100, 128 };
        for (int si = 0; si < 3; ++si)
            for (int n = 2; n <= 220; ++n) {
                GenerateFloorMapSized(&g_f, n, TOWER, sizes[si], sizes[si]);
                char why[100];
                ++floors;
                if (ValidateFloorMap(&g_f, why, sizeof why)) ++valid;
                int zonesOfOwn = 0;
                for (int i = 0; i < g_f.zoneCount; ++i) {
                    const Zone *q = &g_f.zones[i];
                    if (q->fill < ZONE_FILL_GARDEN) continue;
                    ++zonesOfOwn;
                    if (q->fill != Theme_Get(g_f.theme)->ownFill) ++wrongTheme;
                    ++own[g_f.theme];
                    int low = 0, mid = 0, cells = 0;
                    for (int z = q->z0; z <= q->z1; ++z)
                        for (int x = q->x0; x <= q->x1; ++x) {
                            const MapCell *c = &g_f.grid[z][x];
                            if (c->type != TILE_WALL || c->flags != 0) continue;                     // (a room's own walls, in a zone that has one, carry a flag)
                            if (c->cover == COVER_LOW) ++low; else if (c->cover == COVER_MID) ++mid; else ++cells;     // a full wall in the zone's interior
                        }
                    if (q->fill == ZONE_FILL_GARDEN && (mid != 0 || low == 0)) ++gardenBad;                                // beds are low cover and nothing else
                    if (q->fill == ZONE_FILL_MACHINE && (low + mid == 0)) ++machineBad;
                    if (q->fill == ZONE_FILL_SPORE) { blobCore += mid; blobRim += low; if (low + mid < 4) ++blobSmall; }
                }
                if (zonesOfOwn != g_f.themeZones) ++wrongTheme;                                                        // the report counts them
                if (g_f.theme == THEME_CORPORATE && zonesOfOwn) ++corporateOwn;
            }
        char msg[200];
        snprintf(msg, sizeof msg, "%d floors of 64, 100 and 128 tiles all validate (%d did)", floors, valid);
        Check(valid == floors, msg);
        Check(wrongTheme == 0 && corporateOwn == 0, "a zone has a theme fill only on a floor of that theme, it is the theme's own, and the report counts them");
        snprintf(msg, sizeof msg, "the themes' own fills do appear (floral %d, fungal %d, mechanical %d zones)", own[1], own[2], own[3]);
        Check(own[1] > 100 && own[2] > 100 && own[3] > 100, msg);
        Check(gardenBad == 0, "a planter-bed zone has low cover and no mid cover");
        Check(machineBad == 0, "a machine zone has cover in it");
        snprintf(msg, sizeof msg, "a fungal zone is a blob with a mid core and a low rim (%d core, %d rim tiles; none under 4 tiles)", blobCore, blobRim);
        Check(blobCore > 200 && blobRim > 200 && blobSmall == 0, msg);
    }

    printf("\nThe props\n");
    {
        int deterministic = 1, notHashed = 1, bad = 0, poolBad = 0, bossProps = 0, capped = 1, perTheme[THEME_COUNT] = { 0 }, nTheme[THEME_COUNT] = { 0 };
        for (int si = 0; si < 3; ++si) {
            static const int sizes[3] = { 45, 64, 128 };
            for (int n = 1; n <= 150; ++n) {
                GenerateFloorMapSized(&g_f, n, TOWER, sizes[si], sizes[si]);
                GenerateFloorMapSized(&g_g, n, TOWER, sizes[si], sizes[si]);
                if (g_f.propCount != g_g.propCount || memcmp(g_f.props, g_g.props, (size_t)g_f.propCount * sizeof(Prop)) != 0) deterministic = 0;
                if (g_f.propCount > PROPS_MAX) capped = 0;
                if (g_f.floorKind == FLOOR_KIND_BOSS && g_f.propCount) ++bossProps;
                const uint32_t h = FgFloorHash(&g_f);
                const int saved = g_f.propCount;
                g_f.propCount = 0;
                if (FgFloorHash(&g_f) != h) notHashed = 0;
                g_f.propCount = saved;
                perTheme[g_f.theme] += g_f.propCount; ++nTheme[g_f.theme];
                for (int i = 0; i < g_f.propCount; ++i) {
                    const Prop *p = &g_f.props[i];
                    if (p->x < 1 || p->z < 1 || p->x >= g_f.w - 1 || p->z >= g_f.h - 1) { ++bad; continue; }
                    const MapCell *c = &g_f.grid[p->z][p->x];
                    if (c->type != TILE_FLOOR || c->flags != 0) ++bad;
                    if (g_f.grid[p->z][p->x + 1].type != TILE_WALL && g_f.grid[p->z][p->x - 1].type != TILE_WALL && g_f.grid[p->z + 1][p->x].type != TILE_WALL && g_f.grid[p->z - 1][p->x].type != TILE_WALL) ++bad;
                    for (int k = 0; k < g_f.socketCount; ++k) { const Socket *s = &g_f.sockets[k]; if (p->x >= s->x0 - 2 && p->x <= s->x1 + 2 && p->z >= s->z0 - 2 && p->z <= s->z1 + 2) ++bad; }
                    for (int k = 0; k < g_f.portalCount; ++k) { const Portal *q = &g_f.portals[k]; if (p->x >= q->x0 - 2 && p->x <= q->x1 + 2 && p->z >= q->z0 - 2 && p->z <= q->z1 + 2) ++bad; }
                    if (g_f.stack.levels >= 2 && p->x >= g_f.stack.x0 - 1 && p->x <= g_f.stack.x1 + 1 && p->z >= g_f.stack.z0 - 1 && p->z <= g_f.stack.z1 + 1) ++bad;
                    if (p->kind >= PROP_DEF_COUNT || !((PROP_DEFS[p->kind].themeMask >> g_f.theme) & 1u)) ++poolBad;
                    if (p->ox < 64 || p->ox > 191 || p->oz < 64 || p->oz > 191) ++bad;
                }
            }
        }
        Check(deterministic, "the same floor has the same props, byte for byte, every time");
        Check(notHashed, "the props are not part of the floor hash");
        Check(bad == 0, "every prop stands on open, unflagged ground against a wall or cover wall, 3 tiles from every doorway and built place, off the stacked zone, near the tile's middle");
        Check(poolBad == 0, "every prop is from the pool of its floor's theme");
        Check(bossProps == 0, "a boss floor has none");
        Check(capped, "no floor has more than PROPS_MAX");
        char msg[200];
        snprintf(msg, sizeof msg, "a themed floor has more props than a corporate one (per floor: corporate %d, floral %d, fungal %d, mechanical %d)",
                 nTheme[0] ? perTheme[0] / nTheme[0] : 0, nTheme[1] ? perTheme[1] / nTheme[1] : 0, nTheme[2] ? perTheme[2] / nTheme[2] : 0, nTheme[3] ? perTheme[3] / nTheme[3] : 0);
        Check(nTheme[1] && nTheme[2] && nTheme[3] && perTheme[0] / nTheme[0] * 2 < perTheme[1] / nTheme[1] && perTheme[0] / nTheme[0] * 2 < perTheme[2] / nTheme[2] && perTheme[0] / nTheme[0] * 2 < perTheme[3] / nTheme[3], msg);
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}

#endif
