// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "dungeon_generator.h"
// ============================================================================
#ifndef DUNGEON_GENERATOR_H
#define DUNGEON_GENERATOR_H

#include <stddef.h>

#include "dungeon_types.h"
#include "../floorgen/fg_recipe.h"
#include "../floorgen/fg_template.h"

// Seed for one floor, derived from the tower seed. Deterministic.
uint32_t DungeonFloorSeed(uint32_t towerSeed, int floorNum);

// Builds floor floorNum (1 or higher) into outFloor. The same tower seed and
// floor number always give the same floor.
void GenerateFloorMap(FloorMap *outFloor, int floorNum, uint32_t baseSeed);

// The same for a floor of w by h tiles, each clamped to FLOOR_TILES_MIN..FLOOR_TILES_MAX. GenerateFloorMap is this with 45 by 45
// (and every 45 by 45 floor is exactly the floor it was before sizes existed). The size is not mixed into the seed.
void GenerateFloorMapSized(FloorMap *outFloor, int floorNum, uint32_t baseSeed, int w, int h);

// Everything a floor is built from that is not the seed (docs/design/08, section 5.1). The size, and how many teams floor 1 gives a start
// room (1 to 4; one room each, as many as fit and can be made fair; other floors have none).
typedef struct { int w, h, teams; } GenParams;
void GenerateFloorMapEx(FloorMap *outFloor, int floorNum, uint32_t baseSeed, const GenParams *params);
// For tests only: with it on, floors made afterwards have the ground round the first spawn room opened (the network tests need room to sprint and dive).
void FloorGen_TestOpenSpawn(int on);

// The data a floor is built from besides its seed (round R3): the recipe numbers and the room templates, baked from assets/config/floorgen.mdix and
// templates.mdix into src/floorgen/fg_data_baked.h. A test can put its own and take them back with NULL; nothing in the game does.
void GenerateUseTemplates(const FgTemplateSet *set);
void GenerateUseRecipe(const FgRecipeData *data);
const FgTemplateSet *GenerateTemplates(void);
const FgRecipeData *GenerateRecipeData(void);
uint32_t GenerateDataHash(void);                                        // FgData_Hash of the two; every floor carries it in dataHash
void GenerateRecipeFor(int floorNum, uint32_t baseSeed, FgRecipe *out); // what the generator asks of this floor (safe zone? boss floor? how many rooms?)

// Checks the rules every floor must satisfy. On failure writes a short reason
// into why (when why is not NULL) and returns false.
bool ValidateFloorMap(const FloorMap *floor, char *why, size_t whySize);

// Name of a generation stage (GEN_STAGE_*) for reports, or "?" when out of range.
const char *GenStageName(int stage);

#endif
