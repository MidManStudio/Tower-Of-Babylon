// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/cheats.md, section "floor_places.h and floor_places.c"
// ============================================================================
#include "floor_places.h"

#include <math.h>

#include "../dungeon/dungeon_generator.h"
#include "../dungeon/floor_access.h"
#include "../dungeon/floor_elevator.h"
#include "../dungeon/staircase.h"
#include "../floorgen/fg_levels.h"

#define PLACE_FLOORS 999          // the panel's highest floor number (SOLO_FLOOR_MAX)

// The corner of the n-th staircase that is built (0 first), or -1.
static int NthStair(const FloorMap *map, int n)
{
    for (int c = 0; c < 4; ++c) if (Floor_StairActive(map, c) && n-- == 0) return c;
    return -1;
}

int FloorPlace_Stairs(const FloorMap *map)
{
    int count = 0;
    for (int c = 0; c < 4; ++c) if (Floor_StairActive(map, c)) ++count;
    return count;
}

bool FloorPlace(const FloorMap *map, const FloorGame *clock, FloorPlaceKind kind, int n, Vector3 *pos, float *yaw)
{
    float x = 0.0f, z = 0.0f, a = *yaw;
    switch (kind) {
    case PLACE_CONSOLE:
        if (!FloorGame_ConsolePosition(clock, &x, &z)) return false;
        *pos = (Vector3){ x, 0.0f, z };
        return true;
    case PLACE_GENERATOR:
        if (!FloorGame_GeneratorPosition(clock, &x, &z)) return false;
        *pos = (Vector3){ x + 1.2f, 0.0f, z }; *yaw = -1.5708f;
        return true;
    case PLACE_BAY:
    case PLACE_PORTAL: {
        const int c = NthStair(map, n);
        if (c < 0) return false;
        if (kind == PLACE_BAY) Staircase_FootPoint(map, c, pos, yaw); else Staircase_TopPoint(map, c, pos, yaw);
        return true;
    }
    case PLACE_ELEVATOR: {
        const Socket *k = Floor_ElevatorSocket(map);
        if (!k || !Floor_ElevatorDoorPoint(map, &x, &z)) return false;
        float ox = 0.0f, oz = 0.0f;
        switch (k->dir) { case DIR_EAST: ox = 4.0f; break; case DIR_WEST: ox = -4.0f; break; case DIR_SOUTH: oz = 4.0f; break; default: oz = -4.0f; break; }
        *pos = (Vector3){ x + ox, 0.0f, z + oz }; *yaw = atan2f(-ox, -oz);
        return true;
    }
    case PLACE_STAIR: {
        if (map->stack.levels < 2) return false;
        const Connector *c = &map->stack.conn[0];              // the first one always goes up from the floor
        int tx, tz;
        FgStack_EndTile(c, false, 1, &tx, &tz);
        static const float YAW[4] = { 1.5708f, -1.5708f, 0.0f, 3.14159f };          // by DIR_*: facing the way the stair climbs
        *pos = (Vector3){ (float)tx * TILE_SIZE, 0.0f, (float)tz * TILE_SIZE }; *yaw = YAW[c->dir];
        return true;
    }
    case PLACE_SPAWN:
        if (!Floor_SpawnPoint(map, n & 3, &x, &z, &a)) return false;
        *pos = (Vector3){ x, 0.0f, z }; *yaw = a;
        return true;
    }
    return false;
}

int Floor_NextStacked(uint32_t towerSeed, int after)
{
    for (int i = 1; i <= PLACE_FLOORS; ++i) {
        const int n = 1 + (after - 1 + i) % PLACE_FLOORS;
        FgRecipe rec;
        GenerateRecipeFor(n, towerSeed, &rec);
        if (rec.stackLevels >= 2) return n;
    }
    return after;
}

int Floor_NextThemed(uint32_t towerSeed, int after, int theme)
{
    for (int i = 1; i <= PLACE_FLOORS; ++i) {
        const int n = 1 + (after - 1 + i) % PLACE_FLOORS;
        FgRecipe rec;
        GenerateRecipeFor(n, towerSeed, &rec);
        if (rec.theme == theme) return n;
    }
    return after;
}
