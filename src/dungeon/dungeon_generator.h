// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "dungeon_generator.h"
// ============================================================================
#ifndef DUNGEON_GENERATOR_H
#define DUNGEON_GENERATOR_H

#include <stddef.h>

#include "dungeon_types.h"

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

// Checks the rules every floor must satisfy. On failure writes a short reason
// into why (when why is not NULL) and returns false.
bool ValidateFloorMap(const FloorMap *floor, char *why, size_t whySize);

// Name of a generation stage (GEN_STAGE_*) for reports, or "?" when out of range.
const char *GenStageName(int stage);

#endif
