// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "fg_recipe.h"
// ============================================================================
#ifndef FG_RECIPE_H
#define FG_RECIPE_H

#include <stdbool.h>
#include <stdint.h>

#include "../dungeon/dungeon_types.h"
#include "fg_rng.h"

// Stage 0, the recipe (docs/design/08, section 5.1): what a floor is and what sockets it asks for, from the floor seed and the floor number
// and the numbers of assets/config/floorgen.mdix (baked into fg_data_baked.h). Integer only. The recipe is the same on every attempt of a
// floor: it has its own stream and does not use the attempt number.

// The numbers of floorgen.mdix, in the order of the file (tools/floorgen_bake.mjs writes them in this order).
typedef struct { int bossEvery, safeFirst, safeOneIn, missionFirst, smallMax, mediumMax, largeMax, specialMax,
                     stackFirst, stackOneIn, levels3PerMille, levels4PerMille, holes2PerMille, holes3PerMille, holes4PerMille; } FgRecipeData;

typedef struct {
    int  kind;                       // FLOOR_KIND_NORMAL or FLOOR_KIND_BOSS
    bool safe;                       // the floor asks for a safe zone
    int  missionS, missionM, missionL, special;     // how many mission sites of each size and special rooms it asks for (fewer are placed when no zone fits)
    int  stackLevels, stackHoles;                   // the levels of its stacked zone (0: none) and the holes wanted in each deck (round R4)
} FgRecipe;

static inline void FgRecipe_Make(const FgRecipeData *d, int floorNum, uint64_t seed64, FgRecipe *out)
{
    FgPcg32 rng;
    FgStream(&rng, seed64, FG_STREAM_RECIPE, 0, 0);
    out->kind = (d->bossEvery > 0 && floorNum > 0 && floorNum % d->bossEvery == 0) ? FLOOR_KIND_BOSS : FLOOR_KIND_NORMAL;
    out->safe = false;
    out->missionS = out->missionM = out->missionL = out->special = 0;
    out->stackLevels = out->stackHoles = 0;
    // The rolls are always made, in this order, so that a change to one number does not move the others.
    const bool safeRoll = FgRng_Int(&rng, 0, d->safeOneIn - 1) == 0;
    const int rs = FgRng_Int(&rng, 0, d->smallMax), rm = FgRng_Int(&rng, 0, d->mediumMax), rl = FgRng_Int(&rng, 0, d->largeMax), rx = FgRng_Int(&rng, 0, d->specialMax);
    const int sr = FgRng_Int(&rng, 0, d->stackOneIn - 1), lr = FgRng_Int(&rng, 0, 999), hr = FgRng_Int(&rng, 0, 999);
    if (out->kind == FLOOR_KIND_BOSS) return;                       // a boss floor is an arena and start rooms, nothing else
    if (floorNum >= d->stackFirst && sr == 0) {
        out->stackLevels = lr < d->levels4PerMille ? 4 : (lr < d->levels4PerMille + d->levels3PerMille ? 3 : 2);
        out->stackHoles  = hr < d->holes4PerMille ? 4 : (hr < d->holes4PerMille + d->holes3PerMille ? 3
                         : (hr < d->holes4PerMille + d->holes3PerMille + d->holes2PerMille ? 2 : 1));
    }
    out->safe = floorNum >= d->safeFirst && safeRoll;
    if (floorNum >= d->missionFirst) { out->missionS = rs; out->missionM = rm; out->missionL = rl; out->special = rx; }
}

#endif
