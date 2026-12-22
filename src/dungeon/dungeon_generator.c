// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "dungeon_generator.c"
// ============================================================================
#include "dungeon_generator.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../floorgen/fg_bitrow.h"
#include "../floorgen/fg_clock.h"
#include "../floorgen/fg_cover.h"
#include "../floorgen/fg_zones.h"
#include "../floorgen/fg_fixed.h"
#include "../floorgen/fg_levels.h"
#include "../floorgen/fg_probe.h"
#include "../floorgen/fg_skeleton.h"
#include "../floorgen/fg_data_baked.h"
#include "theme.h"
#include "prop_data.h"
#include "../floorgen/fg_rng.h"
#include "../platform/platform.h"

#if TOWER_GINDEMA
#include "../security/gindema.h"
#include "floor_quality_gate_gvm.h"
#endif

// Integer only: no float, no double and no libm in this file (docs/floorgen.md). The one float, the display fraction in the
// report, carries the allow marker and is never read by the layout. tests/floorgen_integer_headless.c keeps it that way.

#define GEN_MAX_ATTEMPTS 8
#define MAX_PARTITIONS   56                       // on a 45 by 45 floor; scaled by the floor's area (ScaleByArea)
#define SEGMENT_MIN      5
#define SEGMENT_MAX      18
#define DOOR_WIDTH       3
#define DOOR_MIN_LENGTH  9

// A probe's open span is cut when it exceeds a target. The target is large near
// the stair doors and shrinks toward the middle of the floor, so the tower gets
// tighter the further you are from where you arrived. Distances are Q16.16 tiles.
#define SPAN_NEAR  FX_FROM_INT(17)
#define SPAN_FAR   FX_FROM_INT(9)
#define RAMP_TILES 30

#define PILLAR_OPEN_MEAN (FX_FROM_INT(11) / 2)   // 5.5 tiles
#define PILLAR_MIN_SPAN  FX_FROM_INT(8)
#define PILLAR_CHANCE_PM 700                      // per mille

// Pillar halls: open squares reserved before partitioning.
#define HALL_RADIUS      5
#define HALL_MIN_DIST_SQ (14 * 14)
#define POCKET_KEEP_MIN  20

#define ROUTE_MIN        52                       // on a 45 by 45 floor; scaled by the floor's height (RouteMinFor)
#define ROUTE_MAX        260                      // likewise, by width plus height (RouteMaxFor)
#define WALKABLE_MIN_PCT 55
#define WALKABLE_MAX_PCT 90

// Scratch arrays are sized for the biggest floor; a floor of w by h tiles uses the first w * h entries, indexed z * w + x.
#define TILES_MAX  (MAP_MAX * MAP_MAX)
#define MAX_HALLS  40                              // 4 halls on 45 by 45, scaled by area, rounded up

// Quantities that grow with the floor are written as (value on the 45 by 45 floor) * (this floor's area) / (that floor's area), in
// integers, so on 45 by 45 they are exactly the old numbers and every old seed still gives the same floor.
#define SOLO_HALL_AREA ((MAP_WIDTH - 2) * (MAP_HEIGHT - 2))   // 43 by 43, the open hall of the 45 by 45 floor
static int ScaleByArea(int valueSolo, int hallArea) { return valueSolo * hallArea / SOLO_HALL_AREA; }
// The shortest route to the stairs a floor may have. The mean route grows by about 1.3 tiles per tile of height (measured: 60 at
// 45, 90 at 64, 113 at 81, 138 at 100, 171 at 128), so the minimum, 87 percent of the mean at 45, grows by 7/6 of a tile.
static int RouteMinFor(int h)         { return ROUTE_MIN + (h - MAP_HEIGHT) * 7 / 6; }
static int RouteMaxFor(int w, int h)  { return ROUTE_MAX * (w + h) / (MAP_WIDTH + MAP_HEIGHT); }

static uint32_t Hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352dU;
    x ^= x >> 15; x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

static uint32_t MixSeed(uint32_t a, uint32_t b) { return Hash32(a ^ Hash32(b + 0x9e3779b9U)); }

uint32_t DungeonFloorSeed(uint32_t towerSeed, int floorNum)
{
    return MixSeed(towerSeed, (uint32_t)floorNum * 0x9e3779b1U);
}

const char *GenStageName(int stage)
{
    static const char *const names[GEN_STAGE_COUNT] = { "shell", "skeleton", "protect", "fill", "halls", "partitions", "pillars", "pockets", "measure" };
    return stage >= 0 && stage < GEN_STAGE_COUNT ? names[stage] : "?";
}

typedef struct {
    FloorMap    *f;
    int          w, h;                            // the floor's size
    int          apX[12], apZ[12], apN;           // round R5: the open tiles in front of the doors that matter (the stair bays that hold a flight, the spawn rooms, the elevator)
    int          hallArea;                        // open tiles of the empty hall, (w - 2) * (h - 2)
    int          probeCols, probeRows;            // the probe lattice of this size
    int          maxPartitions;
    FgPcg32      rng;
    FgBitGrid    solid;                           // the walls of f, kept in step with it by SetWall and SetOpen
    FgProbeField pf;
    bool         prot[MAP_MAX][MAP_MAX];          // tiles the generator must leave alone
    bool         hall[MAP_MAX][MAP_MAX];          // kept open of partitions, filled with pillars
    int          hallX[MAX_HALLS], hallZ[MAX_HALLS], hallCount;
    bool         trackProbes;                     // while set, SetWall keeps the probe field in step (the partition pass)
    int          teams;                           // start rooms wanted on floor 1 and in a boss arena
    FgRecipe     rec;                             // what this floor is and asks for (round R3): the recipe
    FgRecipe     recUse;                          // the same, or with nothing asked for in the fallback attempt
    FgSkeleton   sk;                              // the grid the zones were cut from
} Ctx;

// The active data (round R3): the baked set unless a test put its own (GenerateUseTemplates, GenerateUseRecipe).
static const FgTemplateSet g_bakedSet = { FG_TEMPLATES_BAKED, FG_TEMPLATES_BAKED_COUNT };
static const FgTemplateSet *g_tplSet = &g_bakedSet;
static const FgRecipeData *g_recipeData = &FG_RECIPE_BAKED;


static FgGraph g_graph;                           // the zone graph's distances, for the fairness choice (36 KB, static: not for the stack)

static inline bool InB(const Ctx *c, int x, int z) { return x >= 0 && z >= 0 && x < c->w && z < c->h; }

static inline bool IsReserved(const FloorMap *f, int x, int z) { return f->grid[z][x].flags & CELL_RESERVED; }

// Used before there is a Ctx, to stamp the fixed shell.
static void StampWall(FloorMap *f, int x, int z, uint8_t variant)
{
    f->grid[z][x].type    = TILE_WALL;
    f->grid[z][x].variant = variant;
    f->grid[z][x].cover   = 0;          // a full wall unless SetCover says otherwise
}

// The two ways a tile changes during generation. Both keep the bit grid in step with the floor.
static void SetWall(Ctx *c, int x, int z, uint8_t variant)
{
    StampWall(c->f, x, z, variant);
    FgBitGrid_Set(&c->solid, x, z, true);
    if (c->trackProbes) FgProbeField_TileChanged(&c->solid, &c->pf, x, z);
}

static void SetOpen(Ctx *c, int x, int z)
{
    c->f->grid[z][x].type    = TILE_FLOOR;
    c->f->grid[z][x].variant = 0;
    c->f->grid[z][x].cover   = 0;
    FgBitGrid_Set(&c->solid, x, z, false);
}

static void SyncBits(Ctx *c)
{
    FgBitGrid_Init(&c->solid, c->w, c->h);
    for (int z = 0; z < c->h; ++z)
        for (int x = 0; x < c->w; ++x)
            if (c->f->grid[z][x].type == TILE_WALL) FgBitGrid_Set(&c->solid, x, z, true);
}

// The part of every floor of this size that never changes: since round R5 only the border ring (the four stair bays, the spawn rooms and the
// elevator are sockets, stamped with the skeleton). f->w and f->h are set before this is called.
static void StampShell(FloorMap *f)
{
    const int W = f->w, H = f->h;
    for (int z = 0; z < H; ++z)
        for (int x = 0; x < W; ++x) {
            MapCell *c = &f->grid[z][x];
            const bool border = x == 0 || z == 0 || x == W - 1 || z == H - 1;
            c->type = border ? TILE_WALL : TILE_FLOOR;
            c->discovered = false;
            c->variant = WALL_SHELL;
            c->flags = border ? CELL_RESERVED : 0;
            c->cover = 0;
        }
    f->startX = f->startZ = f->stairsX = f->stairsZ = f->downX = f->downZ = f->arriveAboveX = f->arriveAboveZ = 0;
    f->elevatorX = f->elevatorZ = 0;
    f->stairMask = 0;
}

// ---- the skeleton, stamped ---------------------------------------------------------------------------------------------------
// The zones, portals and sockets are decided by fg_skeleton.h; these put them on the tiles.

// A wall of the skeleton or of a start room: reserved, so the layout passes leave it alone. The shell's own walls stay as they are.
static void StampBorderWall(FloorMap *f, int x, int z)
{
    MapCell *cell = &f->grid[z][x];
    if (cell->type == TILE_WALL && (cell->flags & CELL_RESERVED)) return;
    cell->type = TILE_WALL;
    cell->variant = WALL_PARTITION;
    cell->flags |= CELL_RESERVED;
}

static void OpenCell(FloorMap *f, int x, int z, uint8_t flags)
{
    MapCell *cell = &f->grid[z][x];
    cell->type = TILE_FLOOR;
    cell->variant = WALL_SHELL;
    cell->flags = flags;
}

// One-tile walls between the zones, the gaps merging left in them, and the portals.
static void StampZones(Ctx *c)
{
    FloorMap *f = c->f;
    const FgSkeleton *sk = &c->sk;
    for (int i = 1; i < sk->cols; ++i)
        for (int z = 1; z <= c->h - 2; ++z) StampBorderWall(f, sk->bx[i], z);
    for (int j = 1; j < sk->rows; ++j)
        for (int x = 1; x <= c->w - 2; ++x) StampBorderWall(f, x, sk->bz[j]);
    for (int k = 0; k < sk->openCount; ++k)
        for (int t = sk->open[k].lo; t <= sk->open[k].hi; ++t) {
            if (sk->open[k].vertical) OpenCell(f, sk->open[k].coord, t, 0); else OpenCell(f, t, sk->open[k].coord, 0);
        }
    for (int p = 0; p < f->portalCount; ++p) {
        const Portal *q = &f->portals[p];
        for (int z = q->z0; z <= q->z1; ++z)
            for (int x = q->x0; x <= q->x1; ++x) OpenCell(f, x, z, CELL_PORTAL);
    }
}

// Rooms with a ring (start rooms, spawn rooms, stair bays, the elevator): a ring of reserved wall, the inside reserved open ground, a door of
// three tiles in the middle of the side that faces `dir`. A stair bay with no flight is solid all through. The console and the generator are
// only marked (CELL_SOCKET), so nothing is built on them. The elevator's door tiles are generated open and flagged CELL_DOOR: the
// simulation shuts them (floor_elevator.h), so that no pass of the generator takes the car for a walled-off pocket.
static void StampSockets(Ctx *c)
{
    FloorMap *f = c->f;
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        if (FgSocket_HasRing(s->kind)) {
            if (s->kind == SOCKET_STAIRS && !((f->stairMask >> s->slot) & 1)) {              // no flight in this corner: a solid block
                for (int z = s->z0; z <= s->z1; ++z)
                    for (int x = s->x0; x <= s->x1; ++x) { StampWall(f, x, z, WALL_SHELL); f->grid[z][x].flags |= CELL_RESERVED; }
                continue;
            }
            for (int z = s->z0; z <= s->z1; ++z)
                for (int x = s->x0; x <= s->x1; ++x) {
                    const bool ring = x == s->x0 || x == s->x1 || z == s->z0 || z == s->z1;
                    if (ring) StampBorderWall(f, x, z);
                    else OpenCell(f, x, z, CELL_RESERVED | CELL_SOCKET);
                }
            int dx0, dz0, dx1, dz1;
            FgDoor_Tiles(s, &dx0, &dz0, &dx1, &dz1);
            for (int z = dz0; z <= dz1; ++z)
                for (int x = dx0; x <= dx1; ++x) OpenCell(f, x, z, CELL_RESERVED | CELL_SOCKET | (s->kind == SOCKET_ELEVATOR ? CELL_DOOR : 0));
        } else if (s->kind == SOCKET_CONSOLE || s->kind == SOCKET_POWER) {
            for (int z = s->z0; z <= s->z1; ++z)
                for (int x = s->x0; x <= s->x1; ++x) f->grid[z][x].flags |= CELL_SOCKET;
        }
    }
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        const int cx = (s->x0 + s->x1) / 2, cz = (s->z0 + s->z1) / 2;
        if (s->kind == SOCKET_SPAWN && s->slot == 0) { f->startX = Tile_ToWorld(cx); f->startZ = Tile_ToWorld(cz); f->arriveAboveX = f->startX; f->arriveAboveZ = f->startZ; }
        else if (s->kind == SOCKET_CONSOLE) { f->consoleX = Tile_ToWorld(cx); f->consoleZ = Tile_ToWorld(cz); }
        else if (s->kind == SOCKET_ELEVATOR) { f->elevatorX = Tile_ToWorld(cx); f->elevatorZ = Tile_ToWorld(cz); }
        else if (s->kind == SOCKET_STAIRS && ((f->stairMask >> s->slot) & 1) && f->stairsX == 0) {     // the first flight's foot, for the older fields
            int ax, az; Bay_Approach(c->w, c->h, s->slot, &ax, &az);
            f->stairsX = Tile_ToWorld(ax); f->stairsZ = Tile_ToWorld(az);
        }
    }
}

// Stages 1 to 3 on the floor: the skeleton, the zone graph and the sockets, from their own streams, then stamped. False when the start
// rooms cannot be made fair to the teams (the attempt is thrown away); the fallback attempt takes any assignment, so it cannot fail.
static bool BuildSkeleton(Ctx *c, uint64_t seed64, uint32_t attempt, bool fallback)
{
    FloorMap *f = c->f;
    FgPcg32 rng;
    f->zoneCount = f->portalCount = f->socketCount = f->startCount = 0;
    f->stairMask = c->rec.stairMask;
    f->safeZone = 0;
    f->consoleSet = false;
    f->consoleX = f->consoleZ = f->elevatorX = f->elevatorZ = Tile_ToWorld(0);
    FgStream(&rng, seed64, FG_STREAM_SKELETON, 0, attempt);
    FgSkeleton_Build(f, &rng, &c->sk, c->rec.kind == FLOOR_KIND_BOSS);
    FgStream(&rng, seed64, FG_STREAM_GRAPH, 0, attempt);
    FgPcg32 safeRng;
    FgStream(&safeRng, seed64, FG_STREAM_GRAPH, 1, attempt);
    FgGraph_Build(f, &rng, (f->zoneCount + 2) / 3, &g_graph, c->recUse.safe ? &safeRng : NULL);
    FgStream(&rng, seed64, FG_STREAM_SOCKETS, 0, attempt);
    (void)fallback;
    if (!FgSockets_Assign(f, &rng, &g_graph, c->teams, FG_FAIR_PERCENT, &c->recUse, g_tplSet)) return false;
    StampZones(c);
    StampSockets(c);
    return true;
}

static void MarkProt(Ctx *c, int x0, int z0, int x1, int z1)
{
    if (x0 < 0) x0 = 0;
    if (z0 < 0) z0 = 0;
    if (x1 > c->w - 1) x1 = c->w - 1;
    if (z1 > c->h - 1) z1 = c->h - 1;
    for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) c->prot[z][x] = true;
}

// The open tile two steps in front of a ring socket's door: where its way in meets the floor.
static void DoorFront(const Socket *k, int *x, int *z)
{
    int x0, z0, x1, z1;
    FgDoor_Tiles(k, &x0, &z0, &x1, &z1);
    *x = (x0 + x1) / 2; *z = (z0 + z1) / 2;
    switch (k->dir) { case DIR_EAST: *x += 2; break; case DIR_WEST: *x -= 2; break; case DIR_SOUTH: *z += 2; break; default: *z -= 2; break; }
}

// The tile a floor is entered at while it is built: the middle of the first spawn room. False on a floor with no spawn room.
static bool ArrivalTile(const FloorMap *f, int *x, int *z)
{
    for (int i = 0; i < f->socketCount; ++i)
        if (f->sockets[i].kind == SOCKET_SPAWN && f->sockets[i].slot == 0) { *x = (f->sockets[i].x0 + f->sockets[i].x1) / 2; *z = (f->sockets[i].z0 + f->sockets[i].z1) / 2; return true; }
    return false;
}

#define FRONT_RADIUS_TILES 4

static void BuildProtectMask(Ctx *c, bool discs)       // discs false: without the open discs before the doors (a mezzanine's stair may stand in them, not on a lane)
{
    const int r2 = FRONT_RADIUS_TILES * FRONT_RADIUS_TILES;        // round R5: the open ground before a door; there are eight doors that matter (the zones are small), the lane before each is kept clear besides
    const FloorMap *f = c->f;
    c->apN = 0;
    for (int i = 0; i < f->socketCount; ++i) {                    // the doors that matter
        const Socket *s = &f->sockets[i];
        if (!FgSocket_HasRing(s->kind) || s->kind == SOCKET_START || c->apN >= 12) continue;
        if (s->kind == SOCKET_STAIRS && !((f->stairMask >> s->slot) & 1)) continue;
        if (s->kind == SOCKET_STAIRS) Bay_Approach(c->w, c->h, s->slot, &c->apX[c->apN], &c->apZ[c->apN]);
        else DoorFront(s, &c->apX[c->apN], &c->apZ[c->apN]);
        ++c->apN;
    }
    for (int z = 0; z < c->h; ++z)
        for (int x = 0; x < c->w; ++x) {
            bool p = IsReserved(c->f, x, z);
            for (int k = 0; discs && k < c->apN && !p; ++k) {
                const int dx = x - c->apX[k], dz = z - c->apZ[k];
                if (dx * dx + dz * dz <= r2) p = true;
            }
            c->prot[z][x] = p;
        }
    // Nothing is built in a portal or two tiles round it, on the console, the generator or the elevator or a tile round them, or in front of a door.
    for (int i = 0; i < f->portalCount; ++i) MarkProt(c, f->portals[i].x0 - 2, f->portals[i].z0 - 2, f->portals[i].x1 + 2, f->portals[i].z1 + 2);
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        if (s->kind == SOCKET_CONSOLE || s->kind == SOCKET_POWER || s->kind == SOCKET_ELEVATOR) MarkProt(c, s->x0 - 1, s->z0 - 1, s->x1 + 1, s->z1 + 1);
        if (!FgSocket_HasRing(s->kind)) continue;                // a room's place is not chosen yet (fill stage)
        int lx0, lz0, lx1, lz1;
        FgDoor_Lane(s, &lx0, &lz0, &lx1, &lz1);
        MarkProt(c, lx0, lz0, lx1, lz1);
    }
}

// ---- zone types, rooms and cover (rounds R2 and R3) -----------------------------------------------------------------------------------
// A zone is filled with the old partitions and pillars (ZONE_FILL_HALL) or with one of: a cubicle farm, a lounge, an office block, a storage
// hall (round R3), the safe zone, the boss arena. Cover tiles are walls like any other (the player is stopped by them), but low: shots,
// sight and light go over them (docs/design/08, section 8). Every tile a fill puts down has to be open ground, outside the protect mask,
// and keep FG_LANE_TILES open tiles from every other wall; a zone is accepted only when its portals and sockets are still connected inside
// it. Rooms (round R3) are stamped first, into the zones whose sockets ask for one, and the fill goes round them.
#define LOUNGE_MIN_INTERIOR 9            // a lounge fits a 3 by 3 cluster and the lanes round it
#define FILL_CUBICLE_PCT    20           // the share of the normal zones that get each type; the rest are halls
#define FILL_LOUNGE_PCT     25
#define FILL_OFFICE_PCT     15
#define FILL_STORAGE_PCT    10
#define FILL_RETRIES        3
#define ROOM_TRIES          48
#define ARENA_CLUSTERS_MAX  24

static int g_coverPlaced[TILES_MAX];            // the tiles of the zone being filled (z * MAP_MAX + x), to take back when the zone is refused
static int g_coverPlacedN, g_coverOnlyN;        // how many tiles, and how many of them are cover

static void SetCover(Ctx *c, int x, int z, uint8_t cls)
{
    StampWall(c->f, x, z, WALL_COVER);
    c->f->grid[z][x].cover = cls;
    FgBitGrid_Set(&c->solid, x, z, true);
    if (g_coverPlacedN < TILES_MAX) g_coverPlaced[g_coverPlacedN++] = z * MAP_MAX + x;
    ++g_coverOnlyN;
}

static void SetPartition(Ctx *c, int x, int z)
{
    StampWall(c->f, x, z, WALL_PARTITION);
    FgBitGrid_Set(&c->solid, x, z, true);
    if (g_coverPlacedN < TILES_MAX) g_coverPlaced[g_coverPlacedN++] = z * MAP_MAX + x;
}

static void TakeCoverBack(Ctx *c)
{
    for (int i = 0; i < g_coverPlacedN; ++i) SetOpen(c, g_coverPlaced[i] % MAP_MAX, g_coverPlaced[i] / MAP_MAX);
    g_coverPlacedN = g_coverOnlyN = 0;
}

// Can a wall stand on (x, z)? Open ground, outside the protect mask, and no wall of any kind (the border, a start room, a room, another
// cluster) within FG_LANE_TILES of it. The tiles of what is being placed are not on the map yet, so they do not count.
static bool CoverTileOk(const Ctx *c, int x, int z)
{
    if (!InB(c, x, z) || c->prot[z][x] || c->f->grid[z][x].type != TILE_FLOOR) return false;
    for (int dz = -FG_LANE_TILES; dz <= FG_LANE_TILES; ++dz)
        for (int dx = -FG_LANE_TILES; dx <= FG_LANE_TILES; ++dx)
            if (!InB(c, x + dx, z + dz) || FgBitGrid_Test(&c->solid, x + dx, z + dz)) return false;
    return true;
}

static void AddMarker(FloorMap *f, int kind, int socket, int x, int z)
{
    if (f->markerCount >= MARKERS_MAX) return;
    Marker *m = &f->markers[f->markerCount++];
    m->kind = (uint8_t)kind; m->socket = (uint8_t)socket; m->x = (uint8_t)x; m->z = (uint8_t)z;
}

static int FillLounge(Ctx *c, const Zone *q, FgPcg32 *rng, int want)
{
    const int w = q->x1 - q->x0 + 1, h = q->z1 - q->z0 + 1;
    int placed = 0;
    for (int tries = 0; tries < 60 + 20 * want && placed < want; ++tries) {
        FgCluster cl;
        FgCluster_Roll(rng, &cl);
        if (cl.w > w || cl.h > h) continue;
        const int px = q->x0 + FgRng_Int(rng, 0, w - cl.w), pz = q->z0 + FgRng_Int(rng, 0, h - cl.h);
        bool ok = true;
        for (int i = 0; i < cl.n && ok; ++i) ok = CoverTileOk(c, px + cl.cell[i].dx, pz + cl.cell[i].dz);
        if (!ok) continue;
        for (int i = 0; i < cl.n; ++i) SetCover(c, px + cl.cell[i].dx, pz + cl.cell[i].dz, cl.cls);
        ++placed;
    }
    return placed;
}

static int LoungeWant(const Zone *q) { const int n = 1 + (q->x1 - q->x0 + 1) * (q->z1 - q->z0 + 1) / 60; return n > 8 ? 8 : n; }

// ---- a theme's own fill (round R6): planter beds, fungal blobs, machine blocks ----------------------------------------------------------------
// Each is a list of cover tiles of one low or mid class, placed like a lounge's clusters (open ground, outside the protect mask, FG_LANE_TILES from any wall).
#define THEME_SHAPE_CELLS 24
typedef struct { int w, h, n; struct { int8_t dx, dz; uint8_t cls; } cell[THEME_SHAPE_CELLS]; } ThemeShape;

static void ShapeRect(FgPcg32 *rng, ThemeShape *s, int w, int h, uint8_t cls)
{
    if (FgRng_Chance(rng, 500)) { const int t = w; w = h; h = t; }              // either way round
    s->w = w; s->h = h; s->n = 0;
    for (int dz = 0; dz < h; ++dz) for (int dx = 0; dx < w && s->n < THEME_SHAPE_CELLS; ++dx) { s->cell[s->n].dx = (int8_t)dx; s->cell[s->n].dz = (int8_t)dz; s->cell[s->n].cls = cls; ++s->n; }
}

// A planter bed (floral): a low bed 2 wide and 4 to 6 long, now and then a single pot.
static void ShapeBed(FgPcg32 *rng, ThemeShape *s)
{
    if (FgRng_Chance(rng, 150)) ShapeRect(rng, s, 1, 1, COVER_LOW);
    else ShapeRect(rng, s, 2, FgRng_Int(rng, 4, 6), COVER_LOW);
}

// A machine (mechanical): a block 2 to 3 by 2 to 3 of mid cover, a taller 2 by 4 or 5, or a low run of pipes 1 by 5 to 8.
static void ShapeMachine(FgPcg32 *rng, ThemeShape *s)
{
    const int pick = FgRng_Int(rng, 0, 99);
    if (pick < 45) ShapeRect(rng, s, FgRng_Int(rng, 2, 3), FgRng_Int(rng, 2, 3), COVER_MID);
    else if (pick < 70) ShapeRect(rng, s, 2, FgRng_Int(rng, 4, 5), COVER_MID);
    else ShapeRect(rng, s, 1, FgRng_Int(rng, 5, 8), COVER_LOW);
}

// A fungal growth (spore): a blob grown by cellular automaton on a 9 by 9 grid whose rows are bit masks: random cells, then two smoothing passes (a cell
// lives when five or more of the nine cells round it, itself included, do), then the biggest connected piece, at most THEME_SHAPE_CELLS tiles. The core is
// mid cover, the rim low. Returns false when the growth is too small to be worth a tile.
#define BLOB_SIDE 9
static int BlobCount(const uint16_t row[BLOB_SIDE], int x, int z)
{
    int n = 0;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
            const int xx = x + dx, zz = z + dz;
            if (xx >= 0 && zz >= 0 && xx < BLOB_SIDE && zz < BLOB_SIDE && ((row[zz] >> xx) & 1u)) ++n;
        }
    return n;
}

static bool ShapeBlob(FgPcg32 *rng, ThemeShape *s)
{
    uint16_t row[BLOB_SIDE], next[BLOB_SIDE];
    for (int z = 0; z < BLOB_SIDE; ++z) {
        row[z] = 0;
        for (int x = 0; x < BLOB_SIDE; ++x) if (FgRng_Chance(rng, 560)) row[z] = (uint16_t)(row[z] | (1u << x));
    }
    for (int pass = 0; pass < 2; ++pass) {
        for (int z = 0; z < BLOB_SIDE; ++z) {
            next[z] = 0;
            for (int x = 0; x < BLOB_SIDE; ++x) if (BlobCount(row, x, z) >= 5) next[z] = (uint16_t)(next[z] | (1u << x));
        }
        memcpy(row, next, sizeof row);
    }
    int best = 0, bestAt = -1;                                               // the biggest 4-connected piece, found by flood fill
    int label[BLOB_SIDE][BLOB_SIDE], labels = 0;
    memset(label, 0, sizeof label);
    for (int z = 0; z < BLOB_SIDE; ++z)
        for (int x = 0; x < BLOB_SIDE; ++x) {
            if (!((row[z] >> x) & 1u) || label[z][x]) continue;
            int stack[BLOB_SIDE * BLOB_SIDE], sp = 0, count = 0;
            stack[sp++] = z * BLOB_SIDE + x; label[z][x] = ++labels;
            while (sp > 0) {
                const int at = stack[--sp], ax = at % BLOB_SIDE, az = at / BLOB_SIDE;
                ++count;
                static const int DX[4] = { 1, -1, 0, 0 }, DZ[4] = { 0, 0, 1, -1 };
                for (int d = 0; d < 4; ++d) {
                    const int nx = ax + DX[d], nz = az + DZ[d];
                    if (nx < 0 || nz < 0 || nx >= BLOB_SIDE || nz >= BLOB_SIDE || !((row[nz] >> nx) & 1u) || label[nz][nx]) continue;
                    label[nz][nx] = labels; stack[sp++] = nz * BLOB_SIDE + nx;
                }
            }
            if (count > best) { best = count; bestAt = labels; }
        }
    if (best < 4) return false;
    int x0 = BLOB_SIDE, z0 = BLOB_SIDE, x1 = -1, z1 = -1;
    for (int z = 0; z < BLOB_SIDE; ++z) for (int x = 0; x < BLOB_SIDE; ++x) if (label[z][x] == bestAt) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (z < z0) z0 = z; if (z > z1) z1 = z; }
    s->w = x1 - x0 + 1; s->h = z1 - z0 + 1; s->n = 0;
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1 && s->n < THEME_SHAPE_CELLS; ++x) {
            if (label[z][x] != bestAt) continue;
            const bool core = x > 0 && z > 0 && x < BLOB_SIDE - 1 && z < BLOB_SIDE - 1 && label[z][x - 1] == bestAt && label[z][x + 1] == bestAt && label[z - 1][x] == bestAt && label[z + 1][x] == bestAt;
            s->cell[s->n].dx = (int8_t)(x - x0); s->cell[s->n].dz = (int8_t)(z - z0); s->cell[s->n].cls = core ? COVER_MID : COVER_LOW; ++s->n;
        }
    return s->n >= 4;
}

static int FillThemed(Ctx *c, const Zone *q, FgPcg32 *rng, int want, int kind)
{
    const int w = q->x1 - q->x0 + 1, h = q->z1 - q->z0 + 1;
    int placed = 0;
    for (int tries = 0; tries < 70 + 20 * want && placed < want; ++tries) {
        ThemeShape sh;
        if (kind == ZONE_FILL_GARDEN) ShapeBed(rng, &sh);
        else if (kind == ZONE_FILL_MACHINE) ShapeMachine(rng, &sh);
        else if (!ShapeBlob(rng, &sh)) continue;
        if (sh.w > w || sh.h > h) continue;
        const int px = q->x0 + FgRng_Int(rng, 0, w - sh.w), pz = q->z0 + FgRng_Int(rng, 0, h - sh.h);
        bool ok = true;
        for (int i = 0; i < sh.n && ok; ++i) ok = CoverTileOk(c, px + sh.cell[i].dx, pz + sh.cell[i].dz);
        if (!ok) continue;
        for (int i = 0; i < sh.n; ++i) SetCover(c, px + sh.cell[i].dx, pz + sh.cell[i].dz, sh.cell[i].cls);
        ++placed;
    }
    return placed;
}

static bool IsThemeFill(int fill) { return fill == ZONE_FILL_GARDEN || fill == ZONE_FILL_SPORE || fill == ZONE_FILL_MACHINE; }

static int FillCubicles(Ctx *c, const Zone *q, FgPcg32 *rng)
{
    FgCubicle p;
    if (!FgCubicle_Plan(q->x0, q->z0, q->x1 - q->x0 + 1, q->z1 - q->z0 + 1, &p)) return 0;
    uint8_t dividers[FG_CUBICLE_BLOCKS_MAX];
    for (int b = 0; b < p.blocks; ++b) dividers[b] = FgRng_Chance(rng, 300) ? COVER_MID : COVER_LOW;
    // Every tile of the farm first, so that one that does not fit refuses the whole farm; the farm's own tiles are not on the map yet.
    for (int z = q->z0; z <= q->z1; ++z)
        for (int x = q->x0; x <= q->x1; ++x)
            if (FgCubicle_At(&p, x, z, dividers) && !CoverTileOk(c, x, z)) return 0;
    int placed = 0;
    for (int z = q->z0; z <= q->z1; ++z)
        for (int x = q->x0; x <= q->x1; ++x) {
            const int cls = FgCubicle_At(&p, x, z, dividers);
            if (cls) { SetCover(c, x, z, (uint8_t)cls); ++placed; }
        }
    return placed;
}

// Shelf rows of mid cover (round R3).
static int FillStorage(Ctx *c, const Zone *q)
{
    FgStorage p;
    if (!FgStorage_Plan(q->x0, q->z0, q->x1 - q->x0 + 1, q->z1 - q->z0 + 1, &p)) return 0;
    for (int z = q->z0; z <= q->z1; ++z)
        for (int x = q->x0; x <= q->x1; ++x)
            if (FgStorage_At(&p, x, z) && !CoverTileOk(c, x, z)) return 0;
    int placed = 0;
    for (int z = q->z0; z <= q->z1; ++z)
        for (int x = q->x0; x <= q->x1; ++x)
            if (FgStorage_At(&p, x, z)) { SetCover(c, x, z, COVER_MID); ++placed; }
    return placed;
}

// An office block of full walls with door gaps (round R3).
static int FillOffices(Ctx *c, const Zone *q, FgPcg32 *rng)
{
    FgOffices p;
    if (!FgOffices_Plan(q->x0, q->z0, q->x1 - q->x0 + 1, q->z1 - q->z0 + 1, FgRng_Chance(rng, 500), &p)) return 0;
    for (int z = q->z0; z <= q->z1; ++z)
        for (int x = q->x0; x <= q->x1; ++x)
            if (FgOffices_At(&p, x, z) && !CoverTileOk(c, x, z)) return 0;
    int placed = 0;
    for (int z = q->z0; z <= q->z1; ++z)
        for (int x = q->x0; x <= q->x1; ++x)
            if (FgOffices_At(&p, x, z)) { SetPartition(c, x, z); ++placed; }
    return placed;
}

// Does every portal and every start room, console and elevator of zone `zi` still reach the others over open ground inside the zone? (The
// border ring is included, since a portal is a gap in it.) A zone with fewer than two of them is trivially fine.
static bool ZoneStillConnected(const Ctx *c, int zi)
{
    static int queue[TILES_MAX];
    static unsigned char seen[MAP_MAX][MAP_MAX];
    const FloorMap *f = c->f;
    const Zone *q = &f->zones[zi];
    const int x0 = q->x0 - 1, z0 = q->z0 - 1, x1 = q->x1 + 1, z1 = q->z1 + 1;
    int want[PORTALS_MAX + SOCKETS_MAX][2], wantN = 0;
    for (int i = 0; i < f->portalCount; ++i) {
        const Portal *p = &f->portals[i];
        if (p->a != zi && p->b != zi) continue;
        want[wantN][0] = (p->x0 + p->x1) / 2; want[wantN][1] = (p->z0 + p->z1) / 2; ++wantN;
    }
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *k = &f->sockets[i];
        if (k->zone != zi || k->kind == 0) continue;
        const bool wanted = k->kind == SOCKET_START || k->kind == SOCKET_CONSOLE || k->kind == SOCKET_ELEVATOR || k->kind == SOCKET_SPAWN || k->kind == SOCKET_POWER
                         || (k->kind == SOCKET_STAIRS && ((f->stairMask >> k->slot) & 1));
        if (!wanted) continue;
        want[wantN][0] = (k->x0 + k->x1) / 2; want[wantN][1] = (k->z0 + k->z1) / 2; ++wantN;
    }
    if (wantN < 2) return true;
    for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) seen[z][x] = 0;
    int head = 0, tail = 0;
    queue[tail++] = want[0][1] * MAP_MAX + want[0][0];
    seen[want[0][1]][want[0][0]] = 1;
    static const int ox[4] = { 1, -1, 0, 0 }, oz[4] = { 0, 0, 1, -1 };
    while (head < tail) {
        const int cur = queue[head++], cx = cur % MAP_MAX, cz = cur / MAP_MAX;
        for (int k = 0; k < 4; ++k) {
            const int nx = cx + ox[k], nz = cz + oz[k];
            if (nx < x0 || nx > x1 || nz < z0 || nz > z1 || seen[nz][nx] || FgBitGrid_Test(&c->solid, nx, nz)) continue;
            seen[nz][nx] = 1;
            queue[tail++] = nz * MAP_MAX + nx;
        }
    }
    for (int i = 0; i < wantN; ++i) if (!seen[want[i][1]][want[i][0]]) return false;
    return true;
}

// ---- rooms from templates (round R3) -----------------------------------------------------------------------------------------------
// Stamps a template for socket `si` into its zone: one picked by weight that fits, turned and mirrored at random, put somewhere that keeps a
// lane of FG_LANE_TILES round it (every tile of it passes CoverTileOk). Walls and cover are stamped, doors and spots stay open ground, every
// cell is marked CELL_SOCKET, the spots become markers, and the footprint is kept out of the later passes. The footprint of a mission or
// special socket is filled in; the safe zone's socket keeps the whole zone as its footprint and only gets the template's index in its slot.
// False when nothing fits (the caller drops the socket).
static bool StampRoom(Ctx *c, int si, FgPcg32 *rng)
{
    FloorMap *f = c->f;
    Socket *s = &f->sockets[si];
    const Zone *q = &f->zones[s->zone];
    const int zw = q->x1 - q->x0 + 1, zh = q->z1 - q->z0 + 1;
    const int ti = FgTemplates_Pick(g_tplSet, s->kind - 3, f->floorNumber, zw, zh, rng);
    if (ti < 0) return false;
    const FgTemplate *t = &g_tplSet->t[ti];
    for (int tries = 0; tries < ROOM_TRIES; ++tries) {
        const int o = FgRng_Int(rng, 0, 7);
        if (!FgTemplate_FitsZone(t, o, zw, zh)) continue;
        const int tw = FgTemplate_W(t, o), th = FgTemplate_H(t, o);
        const int px = q->x0 + FgRng_Int(rng, 0, zw - tw), pz = q->z0 + FgRng_Int(rng, 0, zh - th);
        bool ok = true;
        for (int z = pz; z < pz + th && ok; ++z) for (int x = px; x < px + tw && ok; ++x) ok = CoverTileOk(c, x, z);
        if (!ok) continue;
        for (int z = 0; z < th; ++z)
            for (int x = 0; x < tw; ++x) {
                const int gx = px + x, gz = pz + z;
                const char ch = FgTemplate_At(t, o, x, z);
                if (ch == '#') { StampWall(f, gx, gz, WALL_PARTITION); FgBitGrid_Set(&c->solid, gx, gz, true); }
                else if (ch == 'l' || ch == 'm') { SetCover(c, gx, gz, ch == 'l' ? COVER_LOW : COVER_MID); }
                else if (ch == 'S') AddMarker(f, MARKER_SENTINEL, si, gx, gz);
                else if (ch == '$') AddMarker(f, MARKER_SHOP, si, gx, gz);
                else if (ch == 'L') AddMarker(f, MARKER_LOOT, si, gx, gz);
                else if (ch == 'M') AddMarker(f, MARKER_MONSTER, si, gx, gz);
                else if (ch == 'B') AddMarker(f, MARKER_BOSS, si, gx, gz);
                f->grid[gz][gx].flags |= CELL_SOCKET;
            }
        f->coverTiles += g_coverOnlyN;
        g_coverPlacedN = g_coverOnlyN = 0;                     // a room is not taken back
        MarkProt(c, px, pz, px + tw - 1, pz + th - 1);
        if (s->kind != SOCKET_SAFE) { s->x0 = (uint8_t)px; s->z0 = (uint8_t)pz; s->x1 = (uint8_t)(px + tw - 1); s->z1 = (uint8_t)(pz + th - 1); }
        s->slot = (uint8_t)ti;
        return true;
    }
    return false;
}

// The safe zone's marks: every tile of it and of its two gates is CELL_SAFE, a margin of FG_LANE_TILES outside the gates is CELL_NOSPAWN,
// and a sentinel marker stands inside each gate.
static void StampSafe(Ctx *c, int safeSock)
{
    FloorMap *f = c->f;
    const int zi = f->sockets[safeSock].zone;
    const Zone *q = &f->zones[zi];
    for (int z = q->z0; z <= q->z1; ++z) for (int x = q->x0; x <= q->x1; ++x) f->grid[z][x].flags |= CELL_SAFE;
    for (int i = 0; i < f->portalCount; ++i) {             // both gates are safe before any margin is marked: a gate near the other one is not a margin
        const Portal *p = &f->portals[i];
        if (p->a != zi && p->b != zi) continue;
        for (int z = p->z0; z <= p->z1; ++z) for (int x = p->x0; x <= p->x1; ++x) f->grid[z][x].flags |= CELL_SAFE;
    }
    for (int i = 0; i < f->portalCount; ++i) {
        const Portal *p = &f->portals[i];
        if (p->a != zi && p->b != zi) continue;
        for (int z = p->z0 - FG_LANE_TILES; z <= p->z1 + FG_LANE_TILES; ++z)
            for (int x = p->x0 - FG_LANE_TILES; x <= p->x1 + FG_LANE_TILES; ++x)
                if (InB(c, x, z) && !(f->grid[z][x].flags & CELL_SAFE)) f->grid[z][x].flags |= CELL_NOSPAWN;
        const int mx = (p->x0 + p->x1) / 2, mz = (p->z0 + p->z1) / 2;
        if (p->vertical) AddMarker(f, MARKER_SENTINEL, safeSock, q->x1 + 1 == p->x0 ? p->x0 - 1 : p->x0 + 1, mz);
        else             AddMarker(f, MARKER_SENTINEL, safeSock, mx, q->z1 + 1 == p->z0 ? p->z0 - 1 : p->z0 + 1);
    }
}

// Removes the sockets whose room did not fit (kind 0) and renumbers the markers that point at the others.
static void CompactSockets(FloorMap *f)
{
    int map[SOCKETS_MAX], n = 0;
    for (int k = 0; k < f->socketCount; ++k) {
        map[k] = -1;
        if (f->sockets[k].kind == 0) continue;
        map[k] = n;
        f->sockets[n++] = f->sockets[k];
    }
    f->socketCount = n;
    for (int i = 0; i < f->markerCount; ++i)
        if (f->markers[i].socket != 255) f->markers[i].socket = (uint8_t)(map[f->markers[i].socket] < 0 ? 255 : map[f->markers[i].socket]);
}

static bool PlanFits(int want, const Zone *q)
{
    const int w = q->x1 - q->x0 + 1, h = q->z1 - q->z0 + 1;
    FgCubicle pc; FgOffices po; FgStorage ps;
    switch (want) {
        case ZONE_FILL_CUBICLES: return FgCubicle_Plan(q->x0, q->z0, w, h, &pc);
        case ZONE_FILL_OFFICES:  return FgOffices_Plan(q->x0, q->z0, w, h, false, &po);
        case ZONE_FILL_STORAGE:  return FgStorage_Plan(q->x0, q->z0, w, h, &ps);
        case ZONE_FILL_LOUNGE:
        case ZONE_FILL_GARDEN: case ZONE_FILL_SPORE: case ZONE_FILL_MACHINE: return w >= LOUNGE_MIN_INTERIOR && h >= LOUNGE_MIN_INTERIOR;
        default:                 return true;
    }
}

// Fills one zone with `want`, with up to FILL_RETRIES tries from their own sub-streams. True when a fill was kept (the zone stays a hall otherwise).
static bool FillOne(Ctx *c, int zi, int want, int lounges, uint64_t seed64, uint32_t attempt)
{
    FloorMap *f = c->f;
    const Zone *q = &f->zones[zi];
    for (int retry = 0; retry < FILL_RETRIES; ++retry) {
        FgPcg32 rng;
        FgStream(&rng, seed64, FG_STREAM_COVER, ((uint32_t)zi << 4) | (uint32_t)(1 + retry), attempt);
        g_coverPlacedN = g_coverOnlyN = 0;
        int placed;
        switch (want) {
            case ZONE_FILL_CUBICLES: placed = FillCubicles(c, q, &rng); break;
            case ZONE_FILL_OFFICES:  placed = FillOffices(c, q, &rng); break;
            case ZONE_FILL_STORAGE:  placed = FillStorage(c, q); break;
            case ZONE_FILL_GARDEN: case ZONE_FILL_SPORE: case ZONE_FILL_MACHINE: placed = FillThemed(c, q, &rng, lounges, want); break;
            default:                 placed = FillLounge(c, q, &rng, lounges); break;
        }
        if (placed > 0 && ZoneStillConnected(c, zi)) { f->coverTiles += g_coverOnlyN; g_coverPlacedN = g_coverOnlyN = 0; return true; }
        TakeCoverBack(c);
    }
    return false;
}

// ---- the stacked zone (round R4) -----------------------------------------------------------------------------------------

static int ZoneArea(const Zone *q) { return (q->x1 - q->x0 + 1) * (q->z1 - q->z0 + 1); }
#define ZONE_SIDE_MAX_POS 400     // the candidate positions of a mezzanine in one zone

// The small floors have no zone without a socket: every zone holds a stair bay, a spawn room or the elevator. Their stack is a mezzanine
// (the owner's choice of 2026-12-18): a rectangle of 7 by 8 up to 9 by 10 tiles inside a zone whose sockets are only such fixed places,
// on open ground clear of every one of them and their rings, with its one hole (margin 1) where the hole's tiles are open ground and the
// stair's tiles are unprotected. Two levels. -1 when no zone has room.
static const int MEZZ_SIZES[6][2] = { { 9, 10 }, { 10, 9 }, { 8, 9 }, { 9, 8 }, { 7, 8 }, { 8, 7 } };

static int ChooseMezzanine(Ctx *c, uint64_t seed64, uint32_t attempt, int keep[2][2])
{
    FloorMap *f = c->f;
    int cand[ZONES_MAX], n = 0;
    for (int i = 0; i < f->zoneCount; ++i) {
        if (f->zones[i].kind != ZONE_NORMAL || i == f->safeZone - 1) continue;
        bool fixedOnly = true;
        for (int k = 0; k < f->socketCount; ++k) {
            const int kind = f->sockets[k].kind;
            if (f->sockets[k].zone == i && kind != SOCKET_STAIRS && kind != SOCKET_SPAWN && kind != SOCKET_ELEVATOR) fixedOnly = false;
        }
        if (fixedOnly) cand[n++] = i;
    }
    FgPcg32 rng;
    FgStream(&rng, seed64, FG_STREAM_LEVELS, 2, attempt);
    for (int i = n - 1; i > 0; --i) { const int j = FgRng_Int(&rng, 0, i), t = cand[i]; cand[i] = cand[j]; cand[j] = t; }
    static bool mezzProt[MAP_MAX][MAP_MAX], kept[MAP_MAX][MAP_MAX];       // the protect mask without the discs before the doors: the lanes, the portals and the sockets stay
    memcpy(kept, c->prot, sizeof kept);
    BuildProtectMask(c, false);
    memcpy(mezzProt, c->prot, sizeof mezzProt);
    memcpy(c->prot, kept, sizeof kept);
    const FgGround ground = { f, (const bool (*)[MAP_MAX])mezzProt };
    static Stack trial;
    for (int sz = 0; sz < 6; ++sz) {                                        // the biggest that fits somewhere
        const int w = MEZZ_SIZES[sz][0], h = MEZZ_SIZES[sz][1];
        for (int ci = 0; ci < n; ++ci) {
            const Zone *q = &f->zones[cand[ci]];
            int px[ZONE_SIDE_MAX_POS], pz[ZONE_SIDE_MAX_POS], np = 0;
            for (int z = q->z0; z + h - 1 <= q->z1; ++z)
                for (int x = q->x0; x + w - 1 <= q->x1; ++x) {
                    bool ok = true;
                    for (int zz = z; ok && zz < z + h; ++zz) for (int xx = x; xx < x + w; ++xx) if (f->grid[zz][xx].type != TILE_FLOOR) { ok = false; break; }
                    for (int zz = z - 1; ok && zz <= z + h; ++zz)               // the rectangle and its ring clear of every built place: the ring may stand on a
                        for (int xx = x - 1; xx <= x + w; ++xx) {            // wall of a room (the loft's wall rests on it), on nothing else that is built
                            const bool ring = xx < x || xx >= x + w || zz < z || zz >= z + h;
                            for (int k = 0; ok && k < f->socketCount; ++k) {
                                const Socket *o = &f->sockets[k];
                                if (xx < o->x0 || xx > o->x1 || zz < o->z0 || zz > o->z1) continue;
                                if (!ring || o->kind == SOCKET_STAIRS || f->grid[zz][xx].type != TILE_WALL) ok = false;
                            }
                        }
                    if (ok && np < ZONE_SIDE_MAX_POS) { px[np] = x; pz[np] = z; ++np; }
                }
            for (int t = 0; t < np && t < 12; ++t) {                             // a few at random: the hole needs open ground for its stair
                const int j = FgRng_Int(&rng, t, np - 1), tx = px[j], tz = pz[j];
                px[j] = px[t]; pz[j] = pz[t]; px[t] = tx; pz[t] = tz;
                if (FgStack_PlanRect(&trial, cand[ci], tx, tz, tx + w - 1, tz + h - 1, MEZZ_MARGIN_TILES, 2, 1, keep, OPEN_RADIUS_TILES, &rng, &ground) >= 2) {
                    f->stack = trial;
                    return cand[ci];
                }
            }
        }
    }
    return -1;
}

// The zone that gets the extra levels, with its connectors planned in f->stack; -1 when this floor has none. Only a normal zone
// with no socket qualifies (never a start room, the console, a mission site, a special room or the safe zone); when there is none
// a mezzanine is tried (above).
static int ChooseStack(Ctx *c, uint64_t seed64, uint32_t attempt)
{
    FloorMap *f = c->f;
    if (c->recUse.stackLevels < 2) return -1;
    int cand[ZONES_MAX], n = 0;
    for (int i = 0; i < f->zoneCount; ++i) {
        if (f->zones[i].kind != ZONE_NORMAL || i == f->safeZone - 1 || !FgStack_ZoneFits(&f->zones[i])) continue;
        bool taken = false;
        for (int k = 0; k < f->socketCount; ++k) if (f->sockets[k].kind != 0 && f->sockets[k].zone == i) taken = true;
        if (!taken) cand[n++] = i;
    }
    FgPcg32 rng;
    FgStream(&rng, seed64, FG_STREAM_LEVELS, 0, attempt);
    for (int i = n - 1; i > 0; --i) { const int j = FgRng_Int(&rng, 0, i), t = cand[i]; cand[i] = cand[j]; cand[j] = t; }
    for (int i = 1; i < n; ++i)             // the largest first (the shuffle decides between equals): room for cover up there
        for (int j = i; j > 0 && ZoneArea(&f->zones[cand[j]]) > ZoneArea(&f->zones[cand[j - 1]]); --j) { const int t = cand[j]; cand[j] = cand[j - 1]; cand[j - 1] = t; }
    int keep[2][2] = { { c->apX[0], c->apZ[0] }, { c->apX[c->apN > 1 ? 1 : 0], c->apZ[c->apN > 1 ? 1 : 0] } };
    static Stack trial;
    int best = -1, bestLevels = 0;
    for (int i = 0; i < n && bestLevels < c->recUse.stackLevels; ++i) {       // the first zone that takes every level asked, else the best
        const int got = FgStack_Plan(&trial, &f->zones[cand[i]], cand[i], c->recUse.stackLevels, c->recUse.stackHoles, keep, OPEN_RADIUS_TILES, &rng);
        if (got > bestLevels) { bestLevels = got; best = cand[i]; f->stack = trial; }
    }
    return best >= 0 ? best : ChooseMezzanine(c, seed64, attempt, keep);
}

// Level 0 of the stacked zone, then its decks. The ground stairs stand as reserved walls while the layout is built, so that every
// later pass keeps its lanes round them; FinishStairs turns them into marked floor.
static void FillAtrium(Ctx *c, int zi, uint64_t seed64, uint32_t attempt)
{
    FloorMap *f = c->f;
    Zone *q = &f->zones[zi];
    for (int i = 0; i < f->stack.connectorCount; ++i) {
        const Connector *s = &f->stack.conn[i];
        if (s->from != 0) continue;
        int x0, z0, x1, z1;
        FgStack_StairTiles(s, &x0, &z0, &x1, &z1);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) { SetWall(c, x, z, WALL_PARTITION); f->grid[z][x].flags |= CELL_RESERVED | CELL_STAIR; }
    }
    for (int z = q->z0; z <= q->z1; ++z)
        for (int x = q->x0; x <= q->x1; ++x)
            if (FgStack_Pillar(&f->stack, x, z) && !c->prot[z][x] && f->grid[z][x].type == TILE_FLOOR) {
                SetWall(c, x, z, WALL_PILLAR);
                f->grid[z][x].flags |= CELL_RESERVED;           // the decks stand on it
            }
    FillOne(c, zi, ZONE_FILL_LOUNGE, LoungeWant(q) / 2 + 1, seed64, attempt);
    FgPcg32 rng;
    FgStream(&rng, seed64, FG_STREAM_LEVELS, 1, attempt);
    FgStack_Decks(f, &rng);
    q->fill = ZONE_FILL_ATRIUM;
    MarkProt(c, q->x0, q->z0, q->x1, q->z1);
}

// The ground stairs become floor again, marked. Returns how many tiles that was.
static int FinishStairs(Ctx *c)
{
    FloorMap *f = c->f;
    int n = 0;
    for (int i = 0; i < f->stack.connectorCount; ++i) {
        const Connector *s = &f->stack.conn[i];
        if (s->from != 0) continue;
        int x0, z0, x1, z1;
        FgStack_StairTiles(s, &x0, &z0, &x1, &z1);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) if (f->grid[z][x].type == TILE_WALL) { SetOpen(c, x, z); ++n; }
    }
    return n;
}

// Stage "fill": the safe zone and the boss arena, then every normal zone: a room from its socket when it has one, then a type rolled from the
// zone's own stream (a hall cannot fail). A zone with a fill or a room is closed to the halls, partitions and pillars of the later passes.
// The fallback attempt has neither fills nor rooms.
static void FillZones(Ctx *c, uint64_t seed64, uint32_t attempt, bool fallback)
{
    FloorMap *f = c->f;
    f->coverTiles = 0; f->cubicleZones = f->loungeZones = f->officeZones = f->storageZones = f->themeZones = 0; f->markerCount = 0;
    g_coverPlacedN = g_coverOnlyN = 0;
    for (int i = 0; i < f->zoneCount; ++i) f->zones[i].fill = ZONE_FILL_HALL;
    if (fallback) return;
    const int safeIdx = f->safeZone - 1;
    const int stackZone = ChooseStack(c, seed64, attempt);
    for (int i = 0; i < f->zoneCount; ++i) {
        Zone *q = &f->zones[i];
        if (q->kind != ZONE_NORMAL) continue;
        if (i == stackZone) { FillAtrium(c, i, seed64, attempt); continue; }
        FgPcg32 rng;
        int safeSock = -1, roomSock = -1;
        for (int k = 0; k < f->socketCount; ++k) {
            if (f->sockets[k].zone != i) continue;
            if (f->sockets[k].kind == SOCKET_SAFE) safeSock = k;
            else if (Socket_IsMission(f->sockets[k].kind)) roomSock = k;
        }
        if (f->floorKind == FLOOR_KIND_BOSS) {                      // the arena: a boss spot in the middle, then a lot of cover round it
            q->fill = ZONE_FILL_ARENA;
            static const int off[6][2] = { { 6, 0 }, { -6, 0 }, { 0, 6 }, { 0, -6 }, { 9, 0 }, { -9, 0 } };
            for (int k = 0; k < 6; ++k) {
                const int bx = FgZoneCx(q) + off[k][0], bz = FgZoneCz(q) + off[k][1];
                if (!InB(c, bx, bz) || c->prot[bz][bx] || f->grid[bz][bx].type != TILE_FLOOR) continue;
                AddMarker(f, MARKER_BOSS, 255, bx, bz);
                MarkProt(c, bx - 2, bz - 2, bx + 2, bz + 2);
                break;
            }
            int want = 3 + (q->x1 - q->x0 + 1) * (q->z1 - q->z0 + 1) / 45;
            if (want > ARENA_CLUSTERS_MAX) want = ARENA_CLUSTERS_MAX;
            FillOne(c, i, ZONE_FILL_LOUNGE, want, seed64, attempt);
            MarkProt(c, q->x0, q->z0, q->x1, q->z1);
            continue;
        }
        if (i == safeIdx && safeSock >= 0) {                        // the safe zone: marks, a shop room, a few clusters
            StampSafe(c, safeSock);
            q->fill = ZONE_FILL_SAFE;
            FgStream(&rng, seed64, FG_STREAM_COVER, ((uint32_t)i << 4) | 4u, attempt);
            if (!StampRoom(c, safeSock, &rng)) f->sockets[safeSock].slot = 255;
            FillOne(c, i, ZONE_FILL_LOUNGE, LoungeWant(q) / 2 + 1, seed64, attempt);
            MarkProt(c, q->x0, q->z0, q->x1, q->z1);
            continue;
        }
        if (roomSock >= 0) {                                        // a mission site or a special room
            FgStream(&rng, seed64, FG_STREAM_COVER, ((uint32_t)i << 4) | 4u, attempt);
            if (!StampRoom(c, roomSock, &rng)) { f->sockets[roomSock].kind = 0; roomSock = -1; }
        }
        FgStream(&rng, seed64, FG_STREAM_COVER, (uint32_t)i << 4, attempt);
        const int roll = FgRng_Int(&rng, 0, 99);
        int want = ZONE_FILL_HALL, edge = 0;
        const ThemePalette *th = Theme_Get(f->theme);            // the shares of the theme (corporate: the numbers this file has always had)
        if      (roll < (edge += th->fillPct[0])) want = ZONE_FILL_CUBICLES;
        else if (roll < (edge += th->fillPct[1])) want = ZONE_FILL_LOUNGE;
        else if (roll < (edge += th->fillPct[2])) want = ZONE_FILL_OFFICES;
        else if (roll < (edge += th->fillPct[3])) want = ZONE_FILL_STORAGE;
        else if (th->ownFill != ZONE_FILL_HALL && roll < (edge += th->fillPct[4])) want = th->ownFill;
        if (want != ZONE_FILL_HALL && want != ZONE_FILL_LOUNGE && !IsThemeFill(want) && (roomSock >= 0 || !PlanFits(want, q))) want = ZONE_FILL_LOUNGE;   // a room leaves no space for a farm
        if ((want == ZONE_FILL_LOUNGE || IsThemeFill(want)) && !PlanFits(want, q)) want = ZONE_FILL_HALL;
        if (want != ZONE_FILL_HALL && FillOne(c, i, want, LoungeWant(q), seed64, attempt)) {
            q->fill = (uint8_t)want;
            if (want == ZONE_FILL_CUBICLES) ++f->cubicleZones;
            else if (want == ZONE_FILL_LOUNGE) ++f->loungeZones;
            else if (want == ZONE_FILL_OFFICES) ++f->officeZones;
            else if (IsThemeFill(want)) ++f->themeZones;
            else ++f->storageZones;
        }
        if (q->fill != ZONE_FILL_HALL || roomSock >= 0) MarkProt(c, q->x0, q->z0, q->x1, q->z1);   // the later passes leave it alone
    }
    CompactSockets(f);
    g_coverPlacedN = g_coverOnlyN = 0;
}

// Squared distance from a tile to the nearer of the two approach points.
static int DistToApproachSq(const Ctx *c, int x, int z)
{
    int best = 1 << 28;
    for (int k = 0; k < c->apN; ++k) {
        const int dx = x - c->apX[k], dz = z - c->apZ[k], d = dx * dx + dz * dz;
        if (d < best) best = d;
    }
    return best;
}

// The span a probe may have at this tile, Q16.16 tiles: SPAN_NEAR at the approach points, falling in a straight line to SPAN_FAR
// at RAMP_TILES away or more.
static Fx SpanTarget(const Ctx *c, int tileX, int tileZ)
{
    Fx t = FgDistFx2(DistToApproachSq(c, tileX, tileZ)) / RAMP_TILES;
    if (t > FX_ONE) t = FX_ONE;
    return SPAN_NEAR - (Fx)(((int64_t)(SPAN_NEAR - SPAN_FAR) * t) >> FX_SHIFT);
}

// Number of free tiles from (x, z) in direction (dx, dz), not counting the start.
static int ScanFree(const Ctx *c, int x, int z, int dx, int dz)
{
    if (dx > 0) return FgBitGrid_RunE(&c->solid, x, z);
    if (dx < 0) return FgBitGrid_RunW(&c->solid, x, z);
    if (dz > 0) return FgBitGrid_RunS(&c->solid, x, z);
    return FgBitGrid_RunN(&c->solid, x, z);
}

// Wall segment on column `line` (vertical, runs along z) or row `line`
// (horizontal, runs along x), tiles a..b. Every tile must be open floor outside
// the protected area, and the band MIN_CORRIDOR_TILES wide on both sides must
// be free of solid tiles so no corridor narrower than that is created.
static bool SegmentFits(const Ctx *c, bool vertical, int line, int a, int b)
{
    for (int i = a; i <= b; ++i) {
        const int x = vertical ? line : i;
        const int z = vertical ? i : line;
        if (!InB(c, x, z) || c->prot[z][x] || c->hall[z][x] || c->f->grid[z][x].type != TILE_FLOOR) return false;
        if (!FgBitGrid_SidesFree(&c->solid, vertical, line, i, MIN_CORRIDOR_TILES)) return false;
    }
    return true;
}

static bool PlacePartition(Ctx *c, int px, int pz, bool vertical)
{
    const int dx = vertical ? 1 : 0;
    const int dz = vertical ? 0 : 1;
    const int lo = ScanFree(c, px, pz, -dx, -dz);
    const int hi = ScanFree(c, px, pz, dx, dz);
    const int coord = vertical ? px : pz;
    const int cmin = coord - lo + MIN_CORRIDOR_TILES;
    const int cmax = coord + hi - MIN_CORRIDOR_TILES;
    if (cmax < cmin) return false;
    const int origin = vertical ? pz : px;

    for (int attempt = 0; attempt < 12; ++attempt) {
        int line;
        const uint32_t pick = FgPcg32_Range(&c->rng, 0u, 1000u);
        if (pick < 200u)      line = cmin + FgRng_Int(&c->rng, 0, 1);   // narrow lane against one wall
        else if (pick < 400u) line = cmax - FgRng_Int(&c->rng, 0, 1);
        else                  line = FgRng_Int(&c->rng, cmin, cmax);

        int a = origin, b = origin;
        if (!SegmentFits(c, vertical, line, a, b)) continue;

        const int target = FgRng_Int(&c->rng, SEGMENT_MIN + 2, SEGMENT_MAX);
        bool growA = true, growB = true;
        while (b - a + 1 < target && (growA || growB)) {
            if (growB) { if (SegmentFits(c, vertical, line, b + 1, b + 1)) ++b; else growB = false; }
            if (b - a + 1 >= target) break;
            if (growA) { if (SegmentFits(c, vertical, line, a - 1, a - 1)) --a; else growA = false; }
        }
        const int len = b - a + 1;
        if (len < SEGMENT_MIN) continue;

        int gap0 = -1;
        if (len >= DOOR_MIN_LENGTH) gap0 = FgRng_Int(&c->rng, a + 2, b - DOOR_WIDTH - 1);
        for (int i = a; i <= b; ++i) {
            if (gap0 >= 0 && i >= gap0 && i < gap0 + DOOR_WIDTH) continue;
            SetWall(c, vertical ? line : i, vertical ? i : line, WALL_PARTITION);
        }
        return true;
    }
    return false;
}

static int PartitionPass(Ctx *c)
{
    bool exhausted[FG_PROBE_MAX];
    memset(exhausted, 0, sizeof exhausted);
    int placed = 0;

    // The probe field is analysed once and kept in step by SetWall (FgProbeField_TileChanged), and each probe's span target, which
    // depends on its position only, is worked out once: the same numbers as analysing and measuring everything on every round.
    FgProbeField_Analyze(&c->solid, &c->pf, false);
    Fx targets[FG_PROBE_MAX];
    for (int i = 0; i < c->pf.count; ++i) targets[i] = SpanTarget(c, c->pf.probes[i].tileX, c->pf.probes[i].tileZ);
    c->trackProbes = true;

    while (placed < c->maxPartitions) {
        int best = -1;
        Fx bestExcess = 0;
        bool bestVertical = true;
        for (int i = 0; i < c->pf.count; ++i) {
            const FgProbe *p = &c->pf.probes[i];
            if (!p->active || exhausted[i]) continue;
            const Fx target = targets[i];
            const Fx exX = p->spanX - target;
            const Fx exZ = p->spanZ - target;
            const Fx ex = exX > exZ ? exX : exZ;
            if (ex > bestExcess) { bestExcess = ex; best = i; bestVertical = exX >= exZ; }
        }
        if (best < 0) break;

        const FgProbe *p = &c->pf.probes[best];
        bool ok = PlacePartition(c, p->tileX, p->tileZ, bestVertical);
        if (!ok) {
            const Fx target = targets[best];
            const Fx other = bestVertical ? p->spanZ : p->spanX;
            if (other > target) ok = PlacePartition(c, p->tileX, p->tileZ, !bestVertical);
        }
        if (ok) ++placed; else exhausted[best] = true;
    }
    c->trackProbes = false;
    return placed;
}

static bool TryPillar(Ctx *c, int x, int z)
{
    if (!InB(c, x, z) || c->prot[z][x] || !FgBitGrid_Open3x3(&c->solid, x, z)) return false;
    SetWall(c, x, z, WALL_PILLAR);
    return true;
}

static void PickHalls(Ctx *c)
{
    memset(c->hall, 0, sizeof c->hall);
    c->hallCount = 0;
    const int wantSolo = FgRng_Int(&c->rng, 2, 4);                  // the draw is the same on every size
    int want = ScaleByArea(wantSolo, c->hallArea);
    if (want > MAX_HALLS) want = MAX_HALLS;
    const int triesMax = ScaleByArea(60, c->hallArea);
    for (int tries = 0; tries < triesMax && c->hallCount < want; ++tries) {
        const int cx = FG_PROBE_ORIGIN + FG_PROBE_STRIDE * FgRng_Int(&c->rng, 1, c->probeCols - 2);
        const int cz = FG_PROBE_ORIGIN + FG_PROBE_STRIDE * FgRng_Int(&c->rng, 1, c->probeRows - 2);
        if (DistToApproachSq(c, cx, cz) < HALL_MIN_DIST_SQ) continue;
        if (cx - HALL_RADIUS < 1 || cx + HALL_RADIUS > c->w - 2) continue;
        if (cz - HALL_RADIUS < 1 || cz + HALL_RADIUS > c->h - 2) continue;
        bool clash = false;
        for (int i = 0; i < c->hallCount; ++i)
            if (abs(cx - c->hallX[i]) < 2 * HALL_RADIUS + 2 && abs(cz - c->hallZ[i]) < 2 * HALL_RADIUS + 2) clash = true;
        for (int dz = -HALL_RADIUS; dz <= HALL_RADIUS && !clash; ++dz)
            for (int dx = -HALL_RADIUS; dx <= HALL_RADIUS; ++dx)
                if (c->prot[cz + dz][cx + dx]) { clash = true; break; }
        if (clash) continue;
        for (int dz = -HALL_RADIUS; dz <= HALL_RADIUS; ++dz)
            for (int dx = -HALL_RADIUS; dx <= HALL_RADIUS; ++dx) c->hall[cz + dz][cx + dx] = true;
        c->hallX[c->hallCount] = cx;
        c->hallZ[c->hallCount] = cz;
        ++c->hallCount;
    }
}

// Pillars go on a regular lattice. Reserved halls get the full lattice. Rooms the
// probes found to be wide open get a looser, partial one.
static int PillarPass(Ctx *c)
{
    int placed = 0;
    for (int h = 0; h < c->hallCount; ++h)
        for (int oz = -FG_PROBE_STRIDE; oz <= FG_PROBE_STRIDE; oz += FG_PROBE_STRIDE)
            for (int ox = -FG_PROBE_STRIDE; ox <= FG_PROBE_STRIDE; ox += FG_PROBE_STRIDE)
                if (TryPillar(c, c->hallX[h] + ox, c->hallZ[h] + oz)) ++placed;

    FgProbeField_Analyze(&c->solid, &c->pf, true);
    for (int i = 0; i < c->pf.count; ++i) {
        const FgProbe *p = &c->pf.probes[i];
        if (!p->active || p->meanReach < PILLAR_OPEN_MEAN) continue;
        if (p->spanX < PILLAR_MIN_SPAN || p->spanZ < PILLAR_MIN_SPAN) continue;
        for (int oz = -FG_PROBE_STRIDE / 2; oz <= FG_PROBE_STRIDE / 2; oz += FG_PROBE_STRIDE)
            for (int ox = -FG_PROBE_STRIDE / 2; ox <= FG_PROBE_STRIDE / 2; ox += FG_PROBE_STRIDE) {
                if (!FgRng_Chance(&c->rng, PILLAR_CHANCE_PM)) continue;
                if (TryPillar(c, p->tileX + ox, p->tileZ + oz)) ++placed;
            }
    }
    return placed;
}

static int g_queue[TILES_MAX];
static int g_dist[TILES_MAX];

// Breadth-first flood over walkable tiles. Fills g_dist (-1 = unreached) and
// returns how many tiles were reached.
static int Flood(const FloorMap *f, int sx, int sz)
{
    const int W = f->w, n = f->w * f->h;
    for (int i = 0; i < n; ++i) g_dist[i] = -1;
    if (Tile_IsSolid(f, sx, sz)) return 0;
    int head = 0, tail = 0;
    g_dist[sz * W + sx] = 0;
    g_queue[tail++] = sz * W + sx;
    static const int dxs[4] = { 1, -1, 0, 0 };
    static const int dzs[4] = { 0, 0, 1, -1 };
    while (head < tail) {
        const int cur = g_queue[head++];
        const int cx = cur % W, cz = cur / W;
        for (int k = 0; k < 4; ++k) {
            const int nx = cx + dxs[k], nz = cz + dzs[k];
            if (Tile_IsSolid(f, nx, nz)) continue;
            const int ni = nz * W + nx;
            if (g_dist[ni] >= 0) continue;
            g_dist[ni] = g_dist[cur] + 1;
            g_queue[tail++] = ni;
        }
    }
    return tail;
}

static int g_cost[TILES_MAX];
static int g_prev[TILES_MAX];
static unsigned char g_done[TILES_MAX];
static unsigned char g_reach[TILES_MAX];  // 1 = reachable from the arrival point
static unsigned char g_pocket[TILES_MAX]; // 1 = tile of the pocket being handled
static int g_pocketList[TILES_MAX];

// A binary heap of tiles ordered by (cost, index), with decrease-key. The order is total, so it pops tiles in exactly the order the
// old scan chose them (cheapest first, the lowest index among equals) and every old floor comes out the same; it costs n log n
// where the scan cost n squared, which is what made 128 by 128 floors unaffordable (docs/design/08, section 13.4).
static int g_heap[TILES_MAX];
static int g_heapPos[TILES_MAX];          // where a tile sits in g_heap, -1 when it is not in it
static int g_heapN;

static inline bool HeapLess(int a, int b) { return g_cost[a] < g_cost[b] || (g_cost[a] == g_cost[b] && a < b); }

static void HeapUp(int i)
{
    const int node = g_heap[i];
    while (i > 0) {
        const int parent = (i - 1) / 2;
        if (!HeapLess(node, g_heap[parent])) break;
        g_heap[i] = g_heap[parent];
        g_heapPos[g_heap[i]] = i;
        i = parent;
    }
    g_heap[i] = node;
    g_heapPos[node] = i;
}

static void HeapDown(int i)
{
    const int node = g_heap[i];
    for (;;) {
        const int l = 2 * i + 1;
        if (l >= g_heapN) break;
        const int r = l + 1;
        const int m = (r < g_heapN && HeapLess(g_heap[r], g_heap[l])) ? r : l;
        if (!HeapLess(g_heap[m], node)) break;
        g_heap[i] = g_heap[m];
        g_heapPos[g_heap[i]] = i;
        i = m;
    }
    g_heap[i] = node;
    g_heapPos[node] = i;
}

// Adds a tile, or moves it up after its cost fell.
static void HeapPushOrLower(int node)
{
    if (g_heapPos[node] < 0) { g_heap[g_heapN] = node; g_heapPos[node] = g_heapN; ++g_heapN; }
    HeapUp(g_heapPos[node]);
}

static int HeapPop(void)
{
    const int top = g_heap[0];
    g_heapPos[top] = -1;
    --g_heapN;
    if (g_heapN > 0) { g_heap[0] = g_heap[g_heapN]; g_heapPos[g_heap[0]] = 0; HeapDown(0); }
    return top;
}

// Cheapest route from the pocket to the reachable region. Walking open ground
// costs 1, going through a wall costs 6, reserved walls and cover walls are off limits. The
// route is opened with a 3x3 brush that leaves cover walls standing (round R3: a cluster is never cut).
static bool CarveToReachable(Ctx *c)
{
    FloorMap *f = c->f;
    const int W = c->w, n = c->w * c->h;
    g_heapN = 0;
    for (int i = 0; i < n; ++i) {
        g_cost[i] = g_pocket[i] ? 0 : INT_MAX;
        g_prev[i] = -1;
        g_done[i] = 0;
        g_heapPos[i] = -1;
    }
    for (int i = 0; i < n; ++i)
        if (g_pocket[i]) HeapPushOrLower(i);
    static const int dxs[4] = { 1, -1, 0, 0 };
    static const int dzs[4] = { 0, 0, 1, -1 };

    int goal = -1;
    while (g_heapN > 0) {
        const int u = HeapPop();
        if (g_reach[u]) { goal = u; break; }
        g_done[u] = 1;
        const int ux = u % W, uz = u / W;
        for (int k = 0; k < 4; ++k) {
            const int nx = ux + dxs[k], nz = uz + dzs[k];
            if (!InB(c, nx, nz)) continue;
            const bool solid = Tile_IsSolid(f, nx, nz);
            if (solid && (IsReserved(f, nx, nz) || f->grid[nz][nx].cover)) continue;     // a cover wall is never cut through (round R3)
            const int ni = nz * W + nx;
            const int step = solid ? 6 : 1;
            if (g_cost[u] + step < g_cost[ni]) { g_cost[ni] = g_cost[u] + step; g_prev[ni] = u; HeapPushOrLower(ni); }
        }
    }
    if (goal < 0) return false;

    for (int cur = goal; cur >= 0; cur = g_prev[cur]) {
        const int cx = cur % W, cz = cur / W;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const int x = cx + dx, z = cz + dz;
                if (!InB(c, x, z) || IsReserved(f, x, z)) continue;
                if (f->grid[z][x].type == TILE_WALL && f->grid[z][x].cover) continue;       // nor clipped by the brush: a cluster stays whole
                SetOpen(c, x, z);
            }
    }
    return true;
}

// Every open tile the arrival point cannot reach belongs to a pocket. A pocket
// that is large, or that holds a reserved tile such as an alcove, is joined to
// the rest with a doorway. Small leftovers are filled in.
static void ConnectPockets(Ctx *c)
{
    FloorMap *f = c->f;
    const int W = c->w, n = c->w * c->h;
    static const int dxs[4] = { 1, -1, 0, 0 };
    static const int dzs[4] = { 0, 0, 1, -1 };

    const int passMax = ScaleByArea(40, c->hallArea);
    for (int pass = 0; pass < passMax; ++pass) {
        int ax = 1, az = 1;
        ArrivalTile(f, &ax, &az);
        Flood(f, ax, az);
        for (int i = 0; i < n; ++i) g_reach[i] = g_dist[i] >= 0;

        int start = -1;
        for (int i = 0; i < n && start < 0; ++i)
            if (!g_reach[i] && !Tile_IsSolid(f, i % W, i / W)) start = i;
        if (start < 0) return;

        memset(g_pocket, 0, sizeof g_pocket);
        int head = 0, tail = 0;
        bool hasReserved = false;
        g_pocket[start] = 1;
        g_pocketList[tail++] = start;
        while (head < tail) {
            const int cur = g_pocketList[head++];
            const int cx = cur % W, cz = cur / W;
            if (IsReserved(f, cx, cz)) hasReserved = true;
            for (int k = 0; k < 4; ++k) {
                const int nx = cx + dxs[k], nz = cz + dzs[k];
                if (Tile_IsSolid(f, nx, nz)) continue;
                const int ni = nz * W + nx;
                if (g_pocket[ni] || g_reach[ni]) continue;
                g_pocket[ni] = 1;
                g_pocketList[tail++] = ni;
            }
        }

        if (tail >= POCKET_KEEP_MIN || hasReserved) {
            if (CarveToReachable(c)) continue;
        }
        for (int i = 0; i < tail; ++i) {
            const int x = g_pocketList[i] % W, z = g_pocketList[i] / W;
            if (!IsReserved(f, x, z)) SetWall(c, x, z, WALL_PARTITION);
        }
    }
}

typedef struct {
    bool  reservedIntact;
    bool  stairsReached;               // every stair bay that holds a flight can be walked to from the first spawn room
    bool  pointsReached;               // so can the other spawn rooms, the elevator, the console and the generator
    int   pathLength;
    int   pockets;
    int   openTiles;
    int   routeMax;                    // the longest route to the stairs this floor's size allows
    bool  socketsOk;                   // false when the sockets could not be given out
} Metrics;

// The tile a socket is walked to: the middle of a room or of a 3 by 3 socket (all of them open ground since the doors are generated open).
static void SocketTile(const Socket *k, int *x, int *z) { *x = (k->x0 + k->x1) / 2; *z = (k->z0 + k->z1) / 2; }

// What a floor must let a team do: start in any spawn room, walk to the console, and from there to a staircase, or by the generator to the
// elevator. `pathLength` is the longest such walk over the four spawn rooms (the console, then the farthest flight or the generator and the
// elevator, whichever is longer): the quality targets read it as they read the old route to the stairs. A floor built by hand (no spawn room) is measured from its first open tile and has no route.
static void Measure(const FloorMap *f, Metrics *m)
{
    static FloorMap canon;
    const int W = f->w, H = f->h;
    canon.w = W;
    canon.h = H;
    StampShell(&canon);

    m->reservedIntact = true;
    for (int z = 0; z < H && m->reservedIntact; ++z)
        for (int x = 0; x < W; ++x) {
            if (!IsReserved(&canon, x, z)) continue;
            const MapCell *a = &f->grid[z][x];
            const MapCell *b = &canon.grid[z][x];
            if (!(a->flags & CELL_RESERVED) || a->type != b->type || a->variant != b->variant) {
                m->reservedIntact = false;
                break;
            }
        }
    m->routeMax = RouteMaxFor(W, H);
    m->socketsOk = true;
    m->stairsReached = m->pointsReached = true;
    m->pathLength = 0;

    int spawn[SPAWN_ROOMS][2], ns = 0, console[2] = { -1, -1 }, power[2] = { -1, -1 }, lift[2] = { -1, -1 };
    int stairs[CORNERS][2], nst = 0;
    int others[SOCKETS_MAX][2], no = 0;
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *k = &f->sockets[i];
        int x, z;
        SocketTile(k, &x, &z);
        if (k->kind == SOCKET_SPAWN && k->slot < SPAWN_ROOMS) { spawn[k->slot][0] = x; spawn[k->slot][1] = z; if (k->slot + 1 > ns) ns = k->slot + 1; }
        else if (k->kind == SOCKET_CONSOLE) { console[0] = x; console[1] = z; }
        else if (k->kind == SOCKET_POWER) { power[0] = x; power[1] = z; if (no < SOCKETS_MAX) { others[no][0] = x; others[no][1] = z; ++no; } }
        else if (k->kind == SOCKET_ELEVATOR) { DoorFront(k, &lift[0], &lift[1]); if (no < SOCKETS_MAX) { others[no][0] = x; others[no][1] = z; ++no; } }
        else if (k->kind == SOCKET_STAIRS && ((f->stairMask >> k->slot) & 1) && nst < CORNERS) { Bay_Approach(W, H, k->slot, &stairs[nst][0], &stairs[nst][1]); ++nst; }
        else if (k->kind == SOCKET_START && no < SOCKETS_MAX) { others[no][0] = x; others[no][1] = z; ++no; }
    }
    int reached;
    if (ns == 0) {                                                   // a floor built by hand
        int sx = -1, sz = -1;
        for (int z = 0; z < H && sx < 0; ++z) for (int x = 0; x < W; ++x) if (!Tile_IsSolid(f, x, z)) { sx = x; sz = z; break; }
        reached = sx < 0 ? 0 : Flood(f, sx, sz);
    } else {
        int worst = 0;
        for (int r = ns - 1; r >= 1; --r) {                          // the other spawn rooms first, so that the last flood (spawn room 0) is the one left in g_dist
            Flood(f, spawn[r][0], spawn[r][1]);
            if (console[0] >= 0) {
                const int d = g_dist[console[1] * W + console[0]];
                if (d < 0) m->pointsReached = false; else if (d > worst) worst = d;
            }
        }
        reached = Flood(f, spawn[0][0], spawn[0][1]);
        if (console[0] >= 0) {
            const int d = g_dist[console[1] * W + console[0]];
            if (d < 0) m->pointsReached = false; else if (d > worst) worst = d;
        }
        for (int r = 1; r < ns; ++r) if (g_dist[spawn[r][1] * W + spawn[r][0]] < 0) m->pointsReached = false;
        for (int k = 0; k < no; ++k) if (g_dist[others[k][1] * W + others[k][0]] < 0) m->pointsReached = false;
        for (int k = 0; k < nst; ++k) if (g_dist[stairs[k][1] * W + stairs[k][0]] < 0) m->stairsReached = false;
        // From the console to the farthest flight; without a console, the walk from each spawn room to its nearest flight.
        int toStairs = 0;
        if (console[0] >= 0 && nst > 0) {
            Flood(f, console[0], console[1]);
            int far = 0;                                             // the farthest flight: the longest walk a team may have to make
            for (int k = 0; k < nst; ++k) { const int d = g_dist[stairs[k][1] * W + stairs[k][0]]; if (d > far) far = d; }
            toStairs = far;
            if (power[0] >= 0 && lift[0] >= 0) {                     // or the way by the elevator: the console, the generator, the elevator's door
                const int toPower = g_dist[power[1] * W + power[0]];
                Flood(f, power[0], power[1]);
                const int toLift = g_dist[lift[1] * W + lift[0]];
                if (toPower >= 0 && toLift >= 0 && toPower + toLift > toStairs) toStairs = toPower + toLift;
            }
            reached = Flood(f, spawn[0][0], spawn[0][1]);            // leave g_dist as the spawn room 0 flood
        } else if (nst > 0) {
            for (int r = 0; r < ns; ++r) {
                Flood(f, spawn[r][0], spawn[r][1]);
                int best = 1 << 28;
                for (int k = 0; k < nst; ++k) { const int d = g_dist[stairs[k][1] * W + stairs[k][0]]; if (d >= 0 && d < best) best = d; }
                if (best != 1 << 28 && best > worst) worst = best;
            }
            reached = Flood(f, spawn[0][0], spawn[0][1]);
        }
        m->pathLength = worst + toStairs;
    }

    int open = 0;
    for (int z = 0; z < H; ++z)
        for (int x = 0; x < W; ++x)
            if (!Tile_IsSolid(f, x, z)) ++open;
    m->pockets = open - reached;
    m->openTiles = open;
}

// The rules every floor must satisfy, including the fallback layout. NULL when they hold.
static const char *MetricsError(const Metrics *m)
{
    if (!m->socketsOk)                  return "the sockets could not be given out";
    if (!m->reservedIntact)             return "fixed shell was changed";
    if (!m->stairsReached)              return "a staircase is not reachable from the first spawn room";
    if (!m->pointsReached)              return "a spawn room, the elevator, the console or the generator is not reachable";
    if (m->pockets != 0)                return "walkable pockets cut off from arrival";
    if (m->pathLength > m->routeMax)    return "route to the stairs is too long";
    return NULL;
}

// The skeleton of a floor: zones inside the floor and apart, portals open and between the zones they join, sockets where they say. NULL
// when it is sound or the floor has none (one built by hand).
static const char *SkeletonError(const FloorMap *f)
{
    if (f->zoneCount == 0) return NULL;
    if (f->zoneCount > ZONES_MAX || f->portalCount > PORTALS_MAX || f->socketCount > SOCKETS_MAX) return "skeleton tables are over full";
    for (int a = 0; a < f->zoneCount; ++a) {
        const Zone *A = &f->zones[a];
        if (A->x0 < 1 || A->z0 < 1 || A->x1 > f->w - 2 || A->z1 > f->h - 2 || A->x0 > A->x1 || A->z0 > A->z1) return "a zone is outside the map";
        for (int b = a + 1; b < f->zoneCount; ++b) {
            const Zone *B = &f->zones[b];
            if (!(A->x1 < B->x0 || B->x1 < A->x0 || A->z1 < B->z0 || B->z1 < A->z0)) return "two zones overlap";
        }
    }
    for (int p = 0; p < f->portalCount; ++p) {
        const Portal *q = &f->portals[p];
        const int len = q->vertical ? q->z1 - q->z0 + 1 : q->x1 - q->x0 + 1;
        if (q->a >= f->zoneCount || q->b >= f->zoneCount || len < 3 || len > 5) return "a portal is malformed";
        for (int z = q->z0; z <= q->z1; ++z)
            for (int x = q->x0; x <= q->x1; ++x)
                if (f->grid[z][x].type == TILE_WALL || !(f->grid[z][x].flags & CELL_PORTAL)) return "a portal is not open";
    }
    int rooms = 0, spawns = 0, bays = 0, active = 0, elevators = 0, consoles = 0, powers = 0;
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        const int sw = s->x1 - s->x0 + 1, sh = s->z1 - s->z0 + 1;
        if (FgSocket_HasRing(s->kind)) {
            const bool solid = s->kind == SOCKET_STAIRS && !((f->stairMask >> s->slot) & 1);
            if (s->kind == SOCKET_START) { ++rooms; if (sw != START_ROOM_TILES || sh != START_ROOM_TILES) return "a start room is not 9 by 9"; }
            else if (s->kind == SOCKET_SPAWN) {
                ++spawns;
                const bool alongX = s->dir == DIR_SOUTH || s->dir == DIR_NORTH;
                if ((alongX ? sw : sh) != SPAWN_LONG_TILES || (alongX ? sh : sw) != SPAWN_DEEP_TILES) return "a spawn room is not 9 long by 5 deep";
            } else if (s->kind == SOCKET_STAIRS) {
                ++bays;
                if (sw != BAY_TILES || sh != BAY_TILES) return "a stair bay is not 9 by 9";
                if (!solid) ++active;
            } else {
                ++elevators;
                if (sw != ELEVATOR_TILES || sh != ELEVATOR_TILES) return "the elevator is not 5 by 5";
            }
            if (solid) {
                for (int z = s->z0; z <= s->z1; ++z)
                    for (int x = s->x0; x <= s->x1; ++x)
                        if (f->grid[z][x].type != TILE_WALL || !(f->grid[z][x].flags & CELL_RESERVED)) return "a stair bay with no flight is not solid";
                continue;
            }
            for (int z = s->z0 + 1; z < s->z1; ++z)
                for (int x = s->x0 + 1; x < s->x1; ++x)
                    if (f->grid[z][x].type == TILE_WALL || !(f->grid[z][x].flags & CELL_RESERVED)) return "a room with a ring is not open inside";
            int dx0, dz0, dx1, dz1, doors = 0;
            FgDoor_Tiles(s, &dx0, &dz0, &dx1, &dz1);
            for (int z = dz0; z <= dz1; ++z)
                for (int x = dx0; x <= dx1; ++x) {
                    const MapCell *d = &f->grid[z][x];
                    if (d->type != TILE_WALL || (d->flags & CELL_DOOR)) ++doors;       // the elevator's door tiles count shut or open
                    if (s->kind == SOCKET_ELEVATOR && !(d->flags & CELL_DOOR)) return "an elevator door tile is not flagged";
                }
            if (doors != 3) return "a room with a ring has not exactly one door of three tiles";
        } else if (s->kind == SOCKET_CONSOLE || s->kind == SOCKET_POWER) {
            if (s->kind == SOCKET_CONSOLE) ++consoles; else ++powers;
            for (int z = s->z0; z <= s->z1; ++z)
                for (int x = s->x0; x <= s->x1; ++x)
                    if (f->grid[z][x].type == TILE_WALL || !(f->grid[z][x].flags & CELL_SOCKET)) return "a socket is not open ground";
        }
    }
    if (rooms != f->startCount) return "start room count does not match the sockets";
    {
        int bits = 0;
        for (int c = 0; c < CORNERS; ++c) bits += (f->stairMask >> c) & 1;
        if (bays != CORNERS || spawns != SPAWN_ROOMS) return "a map does not have four stair bays and four spawn rooms";
        if (bits < 2 || bits > CORNERS || bits != active) return "the stair mask does not match the stair bays";
        if (f->floorKind != FLOOR_KIND_BOSS && elevators != 1) return "a map does not have exactly one elevator";
        if (f->floorKind == FLOOR_KIND_BOSS && elevators != 0) return "a boss map has an elevator";
        if (consoles > 1 || powers > 1 || (powers == 1 && consoles != 1)) return "the console and the generator sockets do not match";
    }
    return NULL;
}

// Cover (round R2): the cover byte means what it says, a cover wall is a WALL_COVER wall, none stands on a tile the layout reserved, and only a
// normal zone has a fill. NULL when it is sound or the floor has no cover (one built by hand).
// Is (x, z) inside the footprint of a safe, mission or special socket?
static bool InRoom(const FloorMap *f, int x, int z)
{
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        if (Socket_IsRoom(s->kind) && x >= s->x0 && x <= s->x1 && z >= s->z0 && z <= s->z1) return true;
    }
    return false;
}

static const char *CoverError(const FloorMap *f)
{
    for (int z = 0; z < f->h; ++z)
        for (int x = 0; x < f->w; ++x) {
            const MapCell *c = &f->grid[z][x];
            if (c->type != TILE_WALL) { if (c->cover) return "a cover byte on a tile that is not a wall"; continue; }
            if (c->cover > COVER_MID) return "a cover byte out of range";
            if ((c->cover != 0) != (c->variant == WALL_COVER)) return "a cover wall without its variant, or the variant without cover";
            if (c->cover && (c->flags & (CELL_RESERVED | CELL_PORTAL))) return "a cover wall on a reserved or portal tile";
            if (c->cover && (c->flags & CELL_SOCKET) && !InRoom(f, x, z)) return "a cover wall on a socket tile that is not in a room";
        }
    for (int i = 0; i < f->zoneCount; ++i) {
        if (f->zones[i].fill > ZONE_FILL_LAST) return "a zone with an unknown fill";
        if (f->zones[i].fill != ZONE_FILL_HALL && f->zones[i].kind != ZONE_NORMAL) return "a fill on a zone that is not a normal one";
    }
    return NULL;
}

// Rooms, markers, the safe zone and the arena (round R3). NULL when sound, or when the floor was built by hand (no zones).
static const char *RoomError(const FloorMap *f)
{
    if (f->zoneCount == 0) return NULL;
    if (f->dataHash != GenerateDataHash()) return "the map was built from other room data than the generator holds";
    int arenas = 0, safes = 0;
    for (int i = 0; i < f->zoneCount; ++i) { if (f->zones[i].fill == ZONE_FILL_ARENA) ++arenas; if (f->zones[i].fill == ZONE_FILL_SAFE) ++safes; }
    if (f->floorKind == FLOOR_KIND_BOSS) {
        if (f->zoneCount != 1 || f->zones[0].fill != ZONE_FILL_ARENA || f->safeZone != 0) return "a boss map is not one arena";
        for (int i = 0; i < f->socketCount; ++i) if (Socket_IsRoom(f->sockets[i].kind)) return "a boss map has a room socket";
    } else if (arenas) return "an arena on a map that is not a boss map";
    if (f->safeZone == 0) { if (safes) return "a safe zone that the map does not know of"; }
    else {
        const int sz = f->safeZone - 1;
        if (sz >= f->zoneCount || safes != 1 || f->zones[sz].fill != ZONE_FILL_SAFE) return "the safe zone is not the zone filled as one";
        int gates = 0, sentinels = 0, socket = 0;
        for (int p = 0; p < f->portalCount; ++p) if (f->portals[p].a == sz || f->portals[p].b == sz) ++gates;
        for (int i = 0; i < f->socketCount; ++i) if (f->sockets[i].kind == SOCKET_SAFE && f->sockets[i].zone == sz) ++socket;
        for (int i = 0; i < f->markerCount; ++i) if (f->markers[i].kind == MARKER_SENTINEL && f->markers[i].socket < f->socketCount && f->sockets[f->markers[i].socket].kind == SOCKET_SAFE) ++sentinels;
        if (gates != 2) return "the safe zone has not exactly two gates";
        if (socket != 1 || sentinels != 2) return "the safe zone has not one socket and two sentinels";
        const Zone *q = &f->zones[sz];
        for (int z = q->z0; z <= q->z1; ++z) for (int x = q->x0; x <= q->x1; ++x) if (!(f->grid[z][x].flags & CELL_SAFE)) return "a tile of the safe zone is not marked safe";
    }
    for (int i = 0; i < f->markerCount; ++i) {
        const Marker *m = &f->markers[i];
        if (m->kind < MARKER_SENTINEL || m->kind > MARKER_BOSS || !(m->socket == 255 || m->socket < f->socketCount)) return "a marker is malformed";
        if (m->x >= f->w || m->z >= f->h || f->grid[m->z][m->x].type == TILE_WALL) return "a marker is not on open ground";
    }
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *s = &f->sockets[i];
        if (!Socket_IsRoom(s->kind)) continue;
        if (s->zone >= f->zoneCount) return "a room socket is in no zone";
        const Zone *q = &f->zones[s->zone];
        if (s->x0 < q->x0 || s->z0 < q->z0 || s->x1 > q->x1 || s->z1 > q->z1 || s->x0 > s->x1 || s->z0 > s->z1) return "a room is not inside its zone";
        if (s->kind == SOCKET_SAFE) continue;
        for (int z = s->z0; z <= s->z1; ++z)
            for (int x = s->x0; x <= s->x1; ++x)
                if (!(f->grid[z][x].flags & CELL_SOCKET) || (f->grid[z][x].flags & (CELL_RESERVED | CELL_PORTAL))) return "a room's cell is not marked as the room's";
    }
    return NULL;
}

// Levels (round R4): the stacked zone is sound, and only it is called an atrium.
static const char *LevelError(const FloorMap *f)
{
    int atriums = 0;
    for (int i = 0; i < f->zoneCount; ++i) if (f->zones[i].fill == ZONE_FILL_ATRIUM) ++atriums;
    if (f->stack.levels == 0) return atriums ? "an atrium without levels" : NULL;
    if (atriums != 1) return "the map does not have one atrium";
    if (f->floorKind == FLOOR_KIND_BOSS) return "a boss map with levels";
    return FgStack_Error(f);
}

bool ValidateFloorMap(const FloorMap *f, char *why, size_t whySize)
{
    Metrics m;
    Measure(f, &m);
    const char *err = MetricsError(&m);
    if (!err) err = SkeletonError(f);
    if (!err) err = CoverError(f);
    if (!err) err = RoomError(f);
    if (!err) err = LevelError(f);
    if (err && why && whySize) snprintf(why, whySize, "%s", err);
    return err == NULL;
}

// Quality targets. A generated layout that misses them is thrown away and
// rebuilt from the next sub-stream. Whole-number comparisons: open tiles against the hall area.
static bool MeetsTargets(const FloorMap *f)
{
    if (f->floorKind == FLOOR_KIND_BOSS) return true;               // an arena is meant to be open: no route or walkability target
    const int hallArea = (f->w - 2) * (f->h - 2);
    return f->pathLength >= RouteMinFor(f->h)
        && f->openTiles * 100 >= WALKABLE_MIN_PCT * hallArea
        && f->openTiles * 100 <= WALKABLE_MAX_PCT * hallArea;
}

#if TOWER_GINDEMA
// Runs MeetsTargets through gindema-vm instead of the native formula above,
// which stays compiled in either way as the fallback: a generated floor must
// never depend on gindema actually being linked and working. The program is
// loaded once (lazily, on the first floor of the process) and kept for the
// process's life; any failure to load or run it -- gindema not linked right,
// a corrupted build, anything -- falls straight back to MeetsTargets rather
// than ever stopping floor generation. See docs/dungeon.md's note on this
// function for how floor_quality_gate.gvm was cross-checked against this
// exact formula before being trusted here.
static bool GindemaMeetsTargets(const FloorMap *f)
{
    static GindemaVmProgram *program = NULL;
    static bool loadFailed = false;

    if (program == NULL && !loadFailed) {
        const int rc = gindema_vm_program_load(g_floorQualityGateGvm, g_floorQualityGateGvmLen, &program);
        if (rc != GINDEMA_OK) {
            fprintf(stderr, "GINDEMA: floor_quality_gate load failed (rc=%d); falling back to the native quality gate\n", rc);
            loadFailed = true;
        }
    }
    if (program != NULL) {
        const int64_t args[4] = { f->pathLength, f->openTiles, f->w, f->h };
        int64_t out = 0;
        const int rc = gindema_vm_run_i64(program, args, 4, &out);
        if (rc == GINDEMA_OK) return out != 0;
        fprintf(stderr, "GINDEMA: floor_quality_gate run failed (rc=%d); falling back to the native quality gate\n", rc);
    }
    return MeetsTargets(f);
}
#define FLOOR_MEETS_TARGETS(f) GindemaMeetsTargets(f)
#else
#define FLOOR_MEETS_TARGETS(f) MeetsTargets(f)
#endif

static void StageEnd(FloorMap *f, GenStage s, uint32_t t0) { f->stageMicros[s] += FgClockMicros() - t0; }

// One attempt. Every random choice comes from a stream of its own (the zone's halls, partitions and pillars), keyed by the floor's
// seed and the attempt number, so the stages do not disturb each other.
// ---- dressing: stage 7 (round R6) ----------------------------------------------------------------------------------------------------------
// Props are cosmetic: drawn, never read by the simulation, never part of the floor hash. They stand on open ground against a wall or a cover wall, at least
// two tiles from a doorway or a built place, never on the ground under a stair or in a stacked zone, thicker the more the theme asks (ThemePalette.propPm),
// the kind drawn from the theme's pool by weight (PROP_DEFS, prop_data.h). Uses the stream FG_STREAM_DRESS already set on c->rng.
static bool NearBuilt(const FloorMap *f, int x, int z, int r)
{
    for (int k = 0; k < f->socketCount; ++k) {
        const Socket *s = &f->sockets[k];
        if (x >= s->x0 - r && x <= s->x1 + r && z >= s->z0 - r && z <= s->z1 + r) return true;
    }
    for (int k = 0; k < f->portalCount; ++k) {
        const Portal *p = &f->portals[k];
        if (x >= p->x0 - r && x <= p->x1 + r && z >= p->z0 - r && z <= p->z1 + r) return true;
    }
    return false;
}

static void Dress(Ctx *c)
{
    FloorMap *f = c->f;
    f->propCount = 0;
    if (f->floorKind == FLOOR_KIND_BOSS) return;                              // an arena stays bare
    int pool[PROP_DEF_COUNT], n = 0, total = 0;
    for (int i = 0; i < PROP_DEF_COUNT; ++i) if ((PROP_DEFS[i].themeMask >> f->theme) & 1u) { pool[n++] = i; total += PROP_DEFS[i].weight; }
    if (n == 0) return;
    const int pm = Theme_Get(f->theme)->propPm;
    for (int z = 1; z < f->h - 1; ++z)
        for (int x = 1; x < f->w - 1; ++x) {
            if (f->propCount >= PROPS_MAX) return;
            const MapCell *cell = &f->grid[z][x];
            if (cell->type != TILE_FLOOR || cell->flags != 0) continue;       // open ground, nothing reserved, no portal, no socket, no stair, no door
            if (f->stack.levels >= 2 && x >= f->stack.x0 - 1 && x <= f->stack.x1 + 1 && z >= f->stack.z0 - 1 && z <= f->stack.z1 + 1) continue;
            if (f->grid[z][x + 1].type != TILE_WALL && f->grid[z][x - 1].type != TILE_WALL && f->grid[z + 1][x].type != TILE_WALL && f->grid[z - 1][x].type != TILE_WALL) continue;
            if (NearBuilt(f, x, z, 2)) continue;
            if (FgRng_Int(&c->rng, 0, 999) >= pm) continue;
            int pick = FgRng_Int(&c->rng, 0, total - 1), k = 0;
            while (pick >= PROP_DEFS[pool[k]].weight) { pick -= PROP_DEFS[pool[k]].weight; ++k; }
            Prop *p = &f->props[f->propCount++];
            p->x = (uint8_t)x; p->z = (uint8_t)z;
            p->ox = (uint8_t)FgRng_Int(&c->rng, 64, 191); p->oz = (uint8_t)FgRng_Int(&c->rng, 64, 191);
            p->yaw = (uint8_t)FgRng_Int(&c->rng, 0, 255);
            p->kind = (uint8_t)pool[k];
        }
}

static void BuildAttempt(FloorMap *f, uint32_t floorSeed, uint32_t attempt, bool fallback, int teams, Metrics *m)
{
    static Ctx c;
    const uint64_t seed64 = FgFloorSeed64(floorSeed);
    c.f = f;
    c.w = f->w;
    c.h = f->h;
    c.hallArea = (c.w - 2) * (c.h - 2);
    c.probeCols = ((c.w - 1 - FG_PROBE_ORIGIN) / FG_PROBE_STRIDE) + 1;
    c.probeRows = ((c.h - 1 - FG_PROBE_ORIGIN) / FG_PROBE_STRIDE) + 1;
    c.maxPartitions = ScaleByArea(MAX_PARTITIONS, c.hallArea);
    c.teams = teams;
    FgRecipe_Make(g_recipeData, f->floorNumber, seed64, &c.rec);
    c.recUse = c.rec;
    if (fallback) { c.recUse.safe = false; c.recUse.missionS = c.recUse.missionM = c.recUse.missionL = c.recUse.special = 0; }   // the fallback has no rooms
    f->floorKind = c.rec.kind;
    f->theme = (uint8_t)c.rec.theme;
    f->propCount = 0;
    f->dataHash = GenerateDataHash();
    uint32_t t = FgClockMicros();

    StampShell(f);
    memset(&f->stack, 0, sizeof f->stack);
    StageEnd(f, GEN_STAGE_SHELL, t);

    t = FgClockMicros();
    const bool socketsOk = BuildSkeleton(&c, seed64, attempt, fallback);
    StageEnd(f, GEN_STAGE_SKELETON, t);
    if (!socketsOk) {                                              // the sockets could not be given out: the attempt is over before the layout
        memset(m, 0, sizeof *m);
        m->reservedIntact = true;
        m->routeMax = RouteMaxFor(f->w, f->h);
        m->socketsOk = false;
        return;
    }

    t = FgClockMicros();
    SyncBits(&c);
    BuildProtectMask(&c, true);
    StageEnd(f, GEN_STAGE_PROTECT, t);

    t = FgClockMicros();
    FillZones(&c, seed64, attempt, fallback);
    StageEnd(f, GEN_STAGE_FILL, t);

    t = FgClockMicros();
    FgStream(&c.rng, seed64, FG_STREAM_ZONE, FG_ZONE_HALLS, attempt);
    PickHalls(&c);
    StageEnd(f, GEN_STAGE_HALLS, t);

    t = FgClockMicros();
    FgStream(&c.rng, seed64, FG_STREAM_ZONE, FG_ZONE_PARTITIONS, attempt);
    f->partitions = fallback ? 0 : PartitionPass(&c);
    StageEnd(f, GEN_STAGE_PARTITIONS, t);

    t = FgClockMicros();
    FgStream(&c.rng, seed64, FG_STREAM_ZONE, FG_ZONE_PILLARS, attempt);
    f->pillars = PillarPass(&c);
    StageEnd(f, GEN_STAGE_PILLARS, t);

    t = FgClockMicros();
    ConnectPockets(&c);
    StageEnd(f, GEN_STAGE_POCKETS, t);
    // The pocket pass may open a cover wall on its way: the report counts what is left.
    f->coverTiles = 0;
    for (int z = 0; z < f->h; ++z) for (int x = 0; x < f->w; ++x) if (f->grid[z][x].type == TILE_WALL && f->grid[z][x].cover) ++f->coverTiles;

    t = FgClockMicros();
    Measure(f, m);                        // with the ground stairs still standing as walls: the route it measures is a walking one
    m->openTiles += FinishStairs(&c);
    f->pathLength = m->pathLength;
    f->openTiles = m->openTiles;
    f->walkableFraction = (float)m->openTiles / (float)c.hallArea;   // FLOAT-OK: display only, never read by the layout
    StageEnd(f, GEN_STAGE_MEASURE, t);

    FgStream(&c.rng, seed64, FG_STREAM_DRESS, 0, attempt);
    Dress(&c);
}

// A test hook (round R5): with it on, every floor made afterwards has the ground round its first spawn room opened (21 by 21 tiles, the border kept),
// so that the movement scenarios of the network tests, which sprint, slide and dive from where a player starts, have room to. Off by default; the
// server and the client make the same floor either way, as the hook is a process-wide switch and both sides run in the one process.
static int g_testOpenSpawn = 0;
void FloorGen_TestOpenSpawn(int on) { g_testOpenSpawn = on; }
static void TestOpenAroundSpawn(FloorMap *f)
{
    int cx, cz;
    if (!g_testOpenSpawn || !ArrivalTile(f, &cx, &cz)) return;
    for (int z = cz - 10; z <= cz + 10; ++z)
        for (int x = cx - 10; x <= cx + 10; ++x)
            if (x >= 1 && z >= 1 && x < f->w - 1 && z < f->h - 1) f->grid[z][x].type = TILE_FLOOR;
}

void GenerateFloorMapEx(FloorMap *outFloor, int floorNum, uint32_t baseSeed, const GenParams *params)
{
    const uint32_t started = FgClockMicros();
    const int w = params->w, h = params->h;
    const int teams = params->teams < 1 ? 1 : (params->teams > 4 ? 4 : params->teams);
    outFloor->w = w < FLOOR_TILES_MIN ? FLOOR_TILES_MIN : (w > FLOOR_TILES_MAX ? FLOOR_TILES_MAX : w);
    outFloor->h = h < FLOOR_TILES_MIN ? FLOOR_TILES_MIN : (h > FLOOR_TILES_MAX ? FLOOR_TILES_MAX : h);
    const uint32_t floorSeed = DungeonFloorSeed(baseSeed, floorNum);
    outFloor->floorNumber = floorNum;
    outFloor->seed = floorSeed;
    memset(outFloor->stageMicros, 0, sizeof outFloor->stageMicros);

    Metrics m;
    for (int attempt = 0; attempt < GEN_MAX_ATTEMPTS; ++attempt) {
        BuildAttempt(outFloor, floorSeed, (uint32_t)attempt, false, teams, &m);
        if (MetricsError(&m) == NULL && (outFloor->floorKind == FLOOR_KIND_BOSS || FLOOR_MEETS_TARGETS(outFloor))) {      // an arena has no route or walkability target
            outFloor->attempts = attempt + 1;
            outFloor->usedFallback = false;
            outFloor->genMicros = FgClockMicros() - started;
            TestOpenAroundSpawn(outFloor);
            return;
        }
    }
    // Pillar hall with no partitions. It always passes, so the player is never stuck.
    BuildAttempt(outFloor, floorSeed, GEN_MAX_ATTEMPTS, true, teams, &m);
    outFloor->attempts = GEN_MAX_ATTEMPTS;
    outFloor->usedFallback = true;
    outFloor->genMicros = FgClockMicros() - started;
    TestOpenAroundSpawn(outFloor);
}

// The 45 by 45 solo floor. src/net and the older tests build floors through this call.
void GenerateFloorMap(FloorMap *outFloor, int floorNum, uint32_t baseSeed)
{
    GenerateFloorMapSized(outFloor, floorNum, baseSeed, MAP_WIDTH, MAP_HEIGHT);
}

// The same floor of w by h tiles for one team (floor 1 has one start room).
void GenerateFloorMapSized(FloorMap *outFloor, int floorNum, uint32_t baseSeed, int w, int h)
{
    const GenParams p = { w, h, 1 };
    GenerateFloorMapEx(outFloor, floorNum, baseSeed, &p);
}

// ---- the data the generator holds (round R3) ------------------------------------------------------------------------------------
void GenerateUseTemplates(const FgTemplateSet *set) { g_tplSet = set ? set : &g_bakedSet; }
void GenerateUseRecipe(const FgRecipeData *data) { g_recipeData = data ? data : &FG_RECIPE_BAKED; }
const FgTemplateSet *GenerateTemplates(void) { return g_tplSet; }
const FgRecipeData *GenerateRecipeData(void) { return g_recipeData; }
uint32_t GenerateDataHash(void) { return FgData_Hash(g_recipeData, g_tplSet); }
void GenerateRecipeFor(int floorNum, uint32_t baseSeed, FgRecipe *out)
{
    FgRecipe_Make(g_recipeData, floorNum, FgFloorSeed64(DungeonFloorSeed(baseSeed, floorNum)), out);
}
