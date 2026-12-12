// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "fg_template.h"
// ============================================================================
#ifndef FG_TEMPLATE_H
#define FG_TEMPLATE_H

#include <stdbool.h>
#include <stdint.h>

#include "../dungeon/dungeon_types.h"
#include "fg_recipe.h"
#include "fg_rng.h"

// The room templates (docs/design/08, section 9): hand-made rooms the generator stamps into the places its sockets reserved. A template is
// data (assets/config/templates.mdix, baked by tools/floorgen_bake.mjs into fg_data_baked.h), so a room is added without touching code. Header
// only and integer only. The grid of a template is its rows separated by '/', all the same length:
//   #  a full wall   .  open ground   l  a low cover wall   m  a mid cover wall   D  a door (open ground in the outer ring)
//   S  sentinel spot   $  shop spot   L  loot spot   M  monster spot   B  boss spot      (a spot is open ground with a marker on it)
#define FG_TK_SAFE      1     // a room in the safe zone (the shop)
#define FG_TK_MISSION_S 2
#define FG_TK_MISSION_M 3
#define FG_TK_MISSION_L 4
#define FG_TK_SPECIAL   5
#define FG_TEMPLATES_MAX 64

typedef struct {
    const char *id;
    uint8_t     kind, weight;      // kind: FG_TK_*; weight 1 to 100
    uint16_t    firstFloor;
    uint8_t     w, h;
    const char *grid;
} FgTemplate;

typedef struct { const FgTemplate *t; int n; } FgTemplateSet;

// The cell at (x, z) as the room is drawn.
static inline char FgTemplate_Cell(const FgTemplate *t, int x, int z) { return t->grid[z * (t->w + 1) + x]; }

// Orientations (as for clusters): bit 0 swaps the axes, bit 1 mirrors x, bit 2 mirrors z. The size and a cell of the room as turned.
static inline int FgTemplate_W(const FgTemplate *t, int orient) { return (orient & 1) ? t->h : t->w; }
static inline int FgTemplate_H(const FgTemplate *t, int orient) { return (orient & 1) ? t->w : t->h; }
static inline char FgTemplate_At(const FgTemplate *t, int orient, int x, int z)
{
    const int w = FgTemplate_W(t, orient), h = FgTemplate_H(t, orient);
    if (orient & 2) x = w - 1 - x;
    if (orient & 4) z = h - 1 - z;
    return (orient & 1) ? FgTemplate_Cell(t, z, x) : FgTemplate_Cell(t, x, z);
}

// Does it fit a zone interior of zw by zh, with the lane (MIN_CORRIDOR_TILES) all round it, in this orientation?
static inline bool FgTemplate_FitsZone(const FgTemplate *t, int orient, int zw, int zh)
{
    return FgTemplate_W(t, orient) + 2 * MIN_CORRIDOR_TILES <= zw && FgTemplate_H(t, orient) + 2 * MIN_CORRIDOR_TILES <= zh;
}
static inline bool FgTemplate_FitsZoneAny(const FgTemplate *t, int zw, int zh) { return FgTemplate_FitsZone(t, 0, zw, zh) || FgTemplate_FitsZone(t, 1, zw, zh); }

// Is there a room of this kind, open on this floor, that fits a zone of zw by zh?
static inline bool FgTemplates_Any(const FgTemplateSet *set, int kind, int floorNum, int zw, int zh)
{
    for (int i = 0; i < set->n; ++i)
        if (set->t[i].kind == kind && set->t[i].firstFloor <= floorNum && FgTemplate_FitsZoneAny(&set->t[i], zw, zh)) return true;
    return false;
}

// One room of this kind, by weight, from the ones open on this floor that fit; its index in the set, or -1.
static inline int FgTemplates_Pick(const FgTemplateSet *set, int kind, int floorNum, int zw, int zh, FgPcg32 *rng)
{
    int total = 0;
    for (int i = 0; i < set->n; ++i)
        if (set->t[i].kind == kind && set->t[i].firstFloor <= floorNum && FgTemplate_FitsZoneAny(&set->t[i], zw, zh)) total += set->t[i].weight;
    if (total <= 0) return -1;
    int roll = FgRng_Int(rng, 0, total - 1);
    for (int i = 0; i < set->n; ++i) {
        if (!(set->t[i].kind == kind && set->t[i].firstFloor <= floorNum && FgTemplate_FitsZoneAny(&set->t[i], zw, zh))) continue;
        if (roll < set->t[i].weight) return i;
        roll -= set->t[i].weight;
    }
    return -1;
}

// ---- the hash of the data (tools/floorgen_bake.mjs computes the same, FNV-1a, over the same bytes) -------------------------------
static inline uint32_t FgData_Byte(uint32_t h, unsigned b) { return (h ^ (b & 255u)) * 16777619u; }
static inline uint32_t FgData_Str(uint32_t h, const char *s) { while (*s) h = FgData_Byte(h, (unsigned char)*s++); return FgData_Byte(h, 0u); }
static inline uint32_t FgData_Hash(const FgRecipeData *r, const FgTemplateSet *set)
{
    const int v[] = { r->bossEvery, r->safeFirst, r->safeOneIn, r->missionFirst, r->smallMax, r->mediumMax, r->largeMax, r->specialMax,
                      r->stackFirst, r->stackOneIn, r->levels3PerMille, r->levels4PerMille, r->holes2PerMille, r->holes3PerMille, r->holes4PerMille };
    uint32_t h = 2166136261u;
    for (int i = 0; i < (int)(sizeof v / sizeof v[0]); ++i) for (int k = 0; k < 4; ++k) h = FgData_Byte(h, (unsigned)v[i] >> (8 * k));
    for (int i = 0; i < set->n; ++i) {
        const FgTemplate *t = &set->t[i];
        h = FgData_Str(h, t->id);
        h = FgData_Byte(h, t->kind); h = FgData_Byte(h, t->weight);
        h = FgData_Byte(h, t->firstFloor & 255u); h = FgData_Byte(h, (unsigned)t->firstFloor >> 8);
        h = FgData_Byte(h, t->w); h = FgData_Byte(h, t->h);
        h = FgData_Str(h, t->grid);
    }
    return h;
}

#endif
