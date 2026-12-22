// Brought to u by MidManStudio
// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/themes.md, section "theme.h"
// ============================================================================
#ifndef THEME_H
#define THEME_H

#include <stdint.h>

#include "dungeon_types.h"

// Round R6. A theme is data: a palette, how the lights behave, how a floor's normal zones are filled, and how thickly its props stand. Entry 0 (corporate) is
// exactly the colours and the lights the game had before themes: tests/theme_headless.c holds the old numbers and proves it. Integer only, so that the
// generator may read it (the fill shares and the prop density); the renderer and the lighting turn the colours and per mille values into floats.

// The palette slots. The first eight are the renderer's surfaces; the last three are the accents the props are recoloured with (what a model's materials map to).
enum {
    THEME_COL_SHELL = 0,      // the outer walls and the walls of rooms
    THEME_COL_PARTITION,
    THEME_COL_PILLAR,
    THEME_COL_COVER,          // cover walls: cubicle panels, planters, fungal growth, machines
    THEME_COL_CARPET,         // the ground
    THEME_COL_CEILING,
    THEME_COL_DECK_EDGE,
    THEME_COL_STAIR,
    THEME_COL_PROP_A,
    THEME_COL_PROP_B,
    THEME_COL_PROP_C,
    THEME_COL_COUNT
};

typedef struct {
    const char *name;
    uint8_t  rgb[THEME_COL_COUNT][3];
    int16_t  tintPm[3];       // the lights' colour: Lighting_Tint's red, green and blue are multiplied by this over 1000
    int16_t  darkBiasPm;      // added (over 1000) to the patch mood that decides which lights are on, dim, flickering or dead: more is darker
    uint8_t  fillPct[5];      // the share of the normal zones that get a cubicle farm, a lounge, an office block, a storage block and the theme's own fill (the rest are halls)
    uint8_t  ownFill;         // the theme's own fill: ZONE_FILL_*
    int16_t  propPm;          // props per mille of the open tiles that stand against a wall or a cover wall
} ThemePalette;

static const ThemePalette THEMES[THEME_COUNT] = {
    { "corporate",
      { { 176, 160, 112 }, { 170, 150, 108 }, { 188, 168, 122 }, { 150, 143, 124 }, { 122, 104, 66 }, { 150, 146, 128 }, { 118, 108, 86 }, { 142, 134, 112 },
        { 100, 96, 84 }, { 128, 110, 78 }, { 70, 66, 60 } },
      { 1000, 1000, 1000 }, 0, { 20, 25, 15, 10, 0 }, ZONE_FILL_HALL, 25 },
    { "floral",
      { { 150, 164, 118 }, { 142, 158, 112 }, { 162, 176, 128 }, { 92, 128, 80 }, { 82, 108, 62 }, { 138, 152, 122 }, { 96, 110, 80 }, { 124, 138, 106 },
        { 64, 110, 58 }, { 128, 86, 62 }, { 196, 150, 170 } },
      { 930, 1040, 900 }, 0, { 8, 14, 8, 4, 40 }, ZONE_FILL_GARDEN, 120 },
    { "fungal",
      { { 150, 128, 150 }, { 142, 120, 142 }, { 164, 140, 162 }, { 118, 88, 128 }, { 92, 70, 98 }, { 128, 114, 134 }, { 100, 84, 104 }, { 128, 114, 128 },
        { 170, 96, 120 }, { 196, 184, 160 }, { 120, 190, 150 } },
      { 1040, 900, 1080 }, 80, { 6, 12, 6, 4, 45 }, ZONE_FILL_SPORE, 140 },
    { "mechanical",
      { { 128, 134, 140 }, { 118, 124, 130 }, { 142, 148, 154 }, { 176, 112, 62 }, { 84, 88, 94 }, { 108, 112, 118 }, { 90, 94, 100 }, { 118, 122, 128 },
        { 120, 126, 134 }, { 150, 92, 56 }, { 200, 170, 60 } },
      { 920, 990, 1100 }, 30, { 10, 8, 10, 20, 35 }, ZONE_FILL_MACHINE, 100 },
};

static inline const ThemePalette *Theme_Get(int theme) { return &THEMES[(theme >= 0 && theme < THEME_COUNT) ? theme : THEME_CORPORATE]; }

#endif
