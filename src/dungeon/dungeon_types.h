// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/dungeon.md, section "dungeon_types.h"
// ============================================================================
#ifndef DUNGEON_TYPES_H
#define DUNGEON_TYPES_H

#include <stdint.h>
#include <stdbool.h>

// A floor is 45 to 128 tiles on a side (docs/design/08, section 2). Every floor array is MAP_MAX by MAP_MAX and a floor uses the
// w by h corner of it that is its own size (FloorMap.w and .h; Floor_Width and Floor_Depth in floor_access.h). Anything that
// walks, bounds or strides over a floor reads the floor's size, never MAP_WIDTH.
#define MAP_MAX         128
#define FLOOR_TILES_MIN 45
#define FLOOR_TILES_MAX MAP_MAX

// The size of the floors a single-player game builds, in tiles on a side (GameSim_Init reads it), FLOOR_TILES_MIN to FLOOR_TILES_MAX.
// 45 is the solo floor; 64 is the size planned for two teams. Online play builds 45 by 45 floors whatever this says: src/net makes
// them with GenerateFloorMap until the size travels in the join message (docs/design/08, section 12).
#ifndef TOWER_FLOOR_TILES
#define TOWER_FLOOR_TILES 45
#endif

// The solo floor, 45 by 45: what GenerateFloorMap builds and the size most tests build by hand. Code that has to work on floors of
// any size must not use these two (tests/floor_access_headless.c keeps the moved source files off them).
#define MAP_WIDTH    45
#define MAP_HEIGHT   45
#define TILE_SIZE    2.0f
#define WALL_HEIGHT  6.0f
#define FLOOR_HEIGHT 8.0f   // vertical distance between two floors
// The two cover classes (round R2): a low wall hides a player who is lying (eye 0.40 m) and is shot over by a standing one (eye 0.63 m);
// a mid wall hides a standing player. A full wall is WALL_HEIGHT. Metres above the floor.
#define WALL_LOW_HEIGHT 0.45f
#define WALL_MID_HEIGHT 0.85f

// Narrowest corridor the generator may create, in tiles.
#define MIN_CORRIDOR_TILES 3

// ---- Fixed layout, identical on every floor of one size ---------------------
// The hall is everything inside the border ring. Two stair alcoves sit in the
// east corners. The generator is never allowed to change them. The numbers below
// are those of the 45 by 45 floor; a floor of w by h tiles has the same shell
// anchored to its east and south edges, which the Bay_* helpers below give.
//   up alcove   : x 36..43, z 0..8   (door in the west wall at z 3..5)
//   down alcove : x 36..43, z 36..44 (door in the west wall at z 39..41)
#define HALL_X0 1
#define HALL_X1 43
#define HALL_Z0 1
#define HALL_Z1 43

#define STAIR_WALL_X   36
#define UP_ALCOVE_Z0   0
#define UP_ALCOVE_Z1   8
#define DOWN_ALCOVE_Z0 36
#define DOWN_ALCOVE_Z1 44
#define UP_DOOR_Z0     3
#define UP_DOOR_Z1     5
#define DOWN_DOOR_Z0   39
#define DOWN_DOOR_Z1   41

#define UP_PAD_X   40
#define UP_PAD_Z   4
#define DOWN_PAD_X 40
#define DOWN_PAD_Z 40

// Where the player appears. Arriving from below puts you in the down alcove,
// arriving from above puts you in the up alcove, so every floor has to be crossed.
#define ARRIVE_BELOW_X 38
#define ARRIVE_BELOW_Z 40
#define ARRIVE_ABOVE_X 38
#define ARRIVE_ABOVE_Z 4

// Open ground just outside each alcove door.
#define UP_APPROACH_X   35
#define UP_APPROACH_Z   4
#define DOWN_APPROACH_X 35
#define DOWN_APPROACH_Z 40

// Tiles within this distance of an approach point are kept free of walls and pillars.
#define OPEN_RADIUS_TILES 6

// ---- the four stair bays (round R5, docs/design/08 section 5 and docs/dungeon.md "Stair bays") ------------------------------------
// Every floor has a stair bay in each of its four corners: a 9 by 9 block (border and wall ring included, 7 by 7 open inside) with a door of
// three tiles in the wall that faces the floor. Two to four of the bays hold a flight (FloorMap.stairMask); the others are solid. The flight
// is the one that used to stand in the north east alcove of a 45 by 45 floor, four storeys of it (32 m); it is laid out once in that "base"
// frame and every bay is that frame mirrored and moved (Bay_* below). The base frame is the 45 by 45 floor's north east corner.
enum { CORNER_NW = 0, CORNER_NE = 1, CORNER_SW = 2, CORNER_SE = 3, CORNERS = 4 };
#define DIR_EAST_ 0
#define DIR_WEST_ 1
#define BAY_TILES 9
static inline bool Bay_East(int c)  { return (c & 1) != 0; }
static inline bool Bay_South(int c) { return (c & 2) != 0; }
// A tile of the base frame -> the tile of corner c on a w by h floor, and a point in metres likewise (the maps are their own inverse
// for the mirrored axes; Bay_Local* take a world point back to the base frame).
static inline int   Bay_TileX(int w, int c, int bx)   { return Bay_East(c) ? bx + (w - MAP_WIDTH) : (MAP_WIDTH - 1 - bx); }
static inline int   Bay_TileZ(int h, int c, int bz)   { return Bay_South(c) ? h - 1 - bz : bz; }
// (a tile's centre is at 2 m times its index, so a mirror about the floor's middle is about (size - 1) tiles: 88 m on a 45 wide floor)
static inline float Bay_WorldX(int w, int c, float xb) { (void)w; return Bay_East(c) ? xb + (float)(w - MAP_WIDTH) * TILE_SIZE : (float)(MAP_WIDTH - 1) * TILE_SIZE - xb; }
static inline float Bay_WorldZ(int h, int c, float zb) { return Bay_South(c) ? (float)(h - 1) * TILE_SIZE - zb : zb; }
static inline float Bay_LocalX(int w, int c, float x)  { return Bay_East(c) ? x - (float)(w - MAP_WIDTH) * TILE_SIZE : (float)(MAP_WIDTH - 1) * TILE_SIZE - x; }
static inline float Bay_LocalZ(int h, int c, float z)  { return Bay_South(c) ? (float)(h - 1) * TILE_SIZE - z : z; }
// The 9 by 9 block of corner c, inclusive tiles.
static inline void Bay_Block(int w, int h, int c, int *x0, int *z0, int *x1, int *z1)
{
    *x0 = Bay_East(c) ? w - BAY_TILES : 0;      *x1 = *x0 + BAY_TILES - 1;
    *z0 = Bay_South(c) ? h - BAY_TILES : 0;     *z1 = *z0 + BAY_TILES - 1;
}
// The open tile just outside the door of corner c (the foot of the way in), and which way the door faces.
static inline void Bay_Approach(int w, int h, int c, int *x, int *z) { *x = Bay_East(c) ? w - 10 : 9; *z = Bay_South(c) ? h - 5 : 4; }
static inline int  Bay_DoorDir(int c) { return Bay_East(c) ? DIR_WEST_ : DIR_EAST_; }

typedef enum {
    TILE_WALL = 0,
    TILE_FLOOR,
    TILE_CORRIDOR,
    TILE_STAIRS_UP,
    TILE_ELEVATOR_UP,
    TILE_HAZARD_ZONE,
    TILE_STAIRS_DOWN
} TileType;

// MapCell.variant for TILE_WALL
#define WALL_SHELL     0
#define WALL_PARTITION 1
#define WALL_PILLAR    2
#define WALL_COVER     3     // a cover wall (MapCell.cover says how high)

// MapCell.cover (round R2). 0 is a full wall, so a floor built by hand, or by the old generator, has none.
#define COVER_LOW 1
#define COVER_MID 2

// MapCell.flags
#define CELL_RESERVED 0x01   // the shell, zone borders and start rooms: the layout passes leave them alone
#define CELL_PORTAL   0x02   // a tile of an opening cut through a zone border
#define CELL_SOCKET   0x04   // inside the footprint of a socket (start room, console, elevator, a mission or special room)
#define CELL_SAFE     0x08   // inside the safe zone (and its two gates): the simulation does not let anything fight here (round R3)
#define CELL_NOSPAWN  0x10   // the margin outside the safe zone's gates: no monster is placed here
#define CELL_STAIR    0x20   // level 0 under a connector stair (round R4): ground monsters and spawns keep off it
#define CELL_DOOR     0x40   // a tile of the elevator's door (round R5): generated open, the simulation shuts and opens it (floor_elevator.h)

// ---- the zone skeleton (docs/design/08, sections 5.2 to 5.4) ----------------------------------------------------------------
// The floor west of the east strip is a grid of rectangular zones separated by one-tile walls; two zones that share a border are
// joined by portals, openings 3 to 5 tiles wide. A socket is a reserved place with a role. Coordinates are tiles, rectangles are
// inclusive, and a zone's rectangle is its interior (the border walls are outside it).
#define ZONES_MAX   96
#define PORTALS_MAX 192
#define SOCKETS_MAX 64
#define MARKERS_MAX 128
#define START_ROOM_TILES 9     // a start room is 9 by 9 tiles with 7 by 7 inside and a door 3 tiles wide
#define SPAWN_LONG_TILES 9     // a spawn room (round R5) is 9 long by 5 deep, flush with the edge, with a door of 3 tiles in the long side that faces in
#define SPAWN_DEEP_TILES 5
#define ELEVATOR_TILES   5     // the elevator (round R5): a 5 by 5 block with the car (3 by 3) inside and a door of 3 tiles in one side
#define SPAWN_ROOMS      4     // always four, at the middle of the north, east, south and west edge (index 0, 1, 2, 3)

enum { ZONE_NORMAL = 0, ZONE_STRIP = 1 };                         // ZONE_STRIP: the middle of the east strip, between the alcoves
// What a zone is filled with: the hall is the old partitions and pillars (round R2 added the farm and the lounge, round R3 the rest).
enum { ZONE_FILL_HALL = 0, ZONE_FILL_CUBICLES = 1, ZONE_FILL_LOUNGE = 2, ZONE_FILL_OFFICES = 3, ZONE_FILL_STORAGE = 4, ZONE_FILL_SAFE = 5, ZONE_FILL_ARENA = 6, ZONE_FILL_ATRIUM = 7,
       ZONE_FILL_GARDEN = 8, ZONE_FILL_SPORE = 9, ZONE_FILL_MACHINE = 10 };   // round R6: a theme's own fill (planter beds, fungal blobs, machine blocks)
#define ZONE_FILL_LAST ZONE_FILL_MACHINE

// Round R6: a floor has a theme, chosen by its recipe. The palettes, light moods, fill shares and prop pools are the rows of theme.h.
enum { THEME_CORPORATE = 0, THEME_FLORAL = 1, THEME_FUNGAL = 2, THEME_MECHANICAL = 3, THEME_COUNT = 4 };

// A prop (round R6): a cosmetic model on the ground, drawn and never read by the simulation, never part of the floor hash. Position in tiles plus an
// offset of up to half a tile either way (ox and oz, 128 is the middle of the tile), yaw in 256ths of a turn, kind an index into PROP_DEFS (prop_data.h).
typedef struct { uint8_t x, z, ox, oz, yaw, kind; } Prop;
#define PROPS_MAX 640
// SOCKET_SAFE is the whole safe zone (its slot is the index of the shop room stamped in it, or 255); the mission and special sockets are
// the footprints of rooms stamped from the templates (their slot is the template's index).
enum { SOCKET_START = 1, SOCKET_CONSOLE = 2, SOCKET_ELEVATOR = 3, SOCKET_SAFE = 4, SOCKET_MISSION_S = 5, SOCKET_MISSION_M = 6, SOCKET_MISSION_L = 7, SOCKET_SPECIAL = 8,
       SOCKET_SPAWN = 9, SOCKET_POWER = 10, SOCKET_STAIRS = 11 };   // round R5: a team spawn room at the middle of an edge, the generator, a stair bay
// The room sockets (the safe zone, mission sites, special rooms) are kinds SOCKET_SAFE to SOCKET_SPECIAL; the round R5 kinds come after them.
#define Socket_IsRoom(k)    ((k) >= SOCKET_SAFE && (k) <= SOCKET_SPECIAL)
#define Socket_IsMission(k) ((k) >= SOCKET_MISSION_S && (k) <= SOCKET_SPECIAL)
// A marker is a cell of a template or a place the generator picked, for the simulation to read: where a sentinel stands, the shop, a loot spot.
enum { MARKER_SENTINEL = 1, MARKER_SHOP = 2, MARKER_LOOT = 3, MARKER_MONSTER = 4, MARKER_BOSS = 5 };
enum { FLOOR_KIND_NORMAL = 0, FLOOR_KIND_BOSS = 1 };
enum { DIR_EAST = 0, DIR_WEST = 1, DIR_SOUTH = 2, DIR_NORTH = 3 };   // the way a start room's door faces

typedef struct { uint8_t x0, z0, x1, z1, kind, fill; } Zone;     // fill: ZONE_FILL_*
typedef struct { uint8_t a, b, x0, z0, x1, z1, vertical, pad; } Portal;   // a, b: the zones; vertical 1 = in a wall that runs along z
typedef struct { uint8_t kind, zone, x0, z0, x1, z1, slot, dir; } Socket;  // the footprint; slot: team slot of a start room

// ---- rooms with a ring (round R5) ------------------------------------------------------------------------------------------------
// The tiles of a socket's door (3 tiles in the middle of the side that faces `dir`) and the lane in front of it that is kept free (3 deep,
// one tile wider each side than the door). Only the sockets with a ring: start rooms, spawn rooms, stair bays, the elevator.
static inline void FgDoor_Tiles(const Socket *s, int *x0, int *z0, int *x1, int *z1)
{
    const int mx = (s->x0 + s->x1) / 2, mz = (s->z0 + s->z1) / 2;
    switch (s->dir) {
        case DIR_EAST:  *x0 = *x1 = s->x1; *z0 = mz - 1; *z1 = mz + 1; break;
        case DIR_WEST:  *x0 = *x1 = s->x0; *z0 = mz - 1; *z1 = mz + 1; break;
        case DIR_SOUTH: *z0 = *z1 = s->z1; *x0 = mx - 1; *x1 = mx + 1; break;
        default:        *z0 = *z1 = s->z0; *x0 = mx - 1; *x1 = mx + 1; break;
    }
}

static inline void FgDoor_Lane(const Socket *s, int *x0, int *z0, int *x1, int *z1)
{
    FgDoor_Tiles(s, x0, z0, x1, z1);
    switch (s->dir) {
        case DIR_EAST:  *x0 += 1; *x1 += 3; *z0 -= 1; *z1 += 1; break;
        case DIR_WEST:  *x0 -= 3; *x1 -= 1; *z0 -= 1; *z1 += 1; break;
        case DIR_SOUTH: *z0 += 1; *z1 += 3; *x0 -= 1; *x1 += 1; break;
        default:        *z0 -= 3; *z1 -= 1; *x0 -= 1; *x1 += 1; break;
    }
}

static inline bool FgSocket_HasRing(int kind) { return kind == SOCKET_START || kind == SOCKET_SPAWN || kind == SOCKET_STAIRS || kind == SOCKET_ELEVATOR; }

typedef struct { uint8_t kind, socket, x, z; } Marker;                     // socket: the index of the socket whose room it is in

// ---- stacked zones (round R4, docs/design/08 section 7) ----------------------------------------------------------------------
// At most one zone of a floor has more than one level. Level 0 is the floor itself (grid[][]); level k (1..levels-1) is a deck whose
// walking surface is at k * LEVEL_HEIGHT, over the zone's interior only. Every pair of neighbouring levels is joined by at least one
// connector, a straight stair inside a hole of the upper deck.
#define LEVELS_MAX        4
#define LEVEL_HEIGHT      WALL_HEIGHT
#define DECK_THICK        0.4f
#define STACK_SIDE_MAX    36     // the longest side of a zone that can be stacked
#define CONNECTORS_MAX    12
#define STAIR_RUN_TILES   6      // 24 steps of 0.5 m: 12 m of run for the 6 m rise
#define STAIR_WIDE_TILES  3
#define STAIR_STEPS       24
#define HOLE_WIDE_TILES   5      // the stair and a 2 tile open drop beside it
#define HOLE_MARGIN_TILES 3      // a hole is at least this far from the zone's border
#define MEZZ_MARGIN_TILES 1      // the same for a mezzanine, the small stack of the floors whose zones all hold a fixed place (Stack.margin)

enum { DECK_OPEN = 0, DECK_HOLE = 1, DECK_PILLAR = 2, DECK_LOW = 3, DECK_MID = 4 };

// A connector: the hole x0..x1, z0..z1 (tiles) in the deck of level from + 1, and the stair in it that climbs the way `dir` (DIR_*)
// from level `from`. side 0: the stair takes the three tiles with the lower coordinate across the hole, side 1 the higher three.
typedef struct { uint8_t x0, z0, x1, z1, dir, side, from; } Connector;

typedef struct {
    uint8_t   levels;                 // 0: this floor has no stacked zone (a floor built by hand); else 2..LEVELS_MAX
    uint8_t   zone, x0, z0, x1, z1;   // which zone, and the stack's interior (the zone's whole interior, or for a mezzanine a rectangle inside it)
    uint8_t   connectorCount;
    uint8_t   margin;                 // 0: a whole zone, holes HOLE_MARGIN_TILES from its border; MEZZ_MARGIN_TILES: a mezzanine, a rectangle inside a zone that holds a fixed place
    Connector conn[CONNECTORS_MAX];
    uint8_t   deck[LEVELS_MAX - 1][STACK_SIDE_MAX * STACK_SIDE_MAX];   // level k is deck[k - 1][(z - z0) * STACK_SIDE_MAX + (x - x0)], DECK_*
} Stack;

// The stages of one generation, for the timings in the report (FloorMap.stageMicros).
typedef enum {
    GEN_STAGE_SHELL = 0,    // the fixed shell
    GEN_STAGE_SKELETON,     // the zones, the zone graph, the sockets, and stamping them
    GEN_STAGE_PROTECT,      // the protect mask
    GEN_STAGE_FILL,         // the zone types and the cubicle farms and lounges (cover)
    GEN_STAGE_HALLS,        // choosing the pillar halls
    GEN_STAGE_PARTITIONS,   // the probe-driven partition pass
    GEN_STAGE_PILLARS,      // the pillar pass
    GEN_STAGE_POCKETS,      // connecting or filling the pockets
    GEN_STAGE_MEASURE,      // measuring and judging the layout
    GEN_STAGE_COUNT
} GenStage;

typedef struct {
    TileType type;
    bool     discovered;
    uint8_t  variant;
    uint8_t  flags;
    uint8_t  cover;      // for a TILE_WALL: 0 a full wall, COVER_LOW or COVER_MID a cover wall (variant WALL_COVER); 0 on every other tile
} MapCell;

typedef struct {
    int      floorNumber;
    uint32_t seed;
    int      w, h;                          // this floor's size in tiles, FLOOR_TILES_MIN to FLOOR_TILES_MAX; set by the generator
    MapCell  grid[MAP_MAX][MAP_MAX];        // indexed [z][x]; only the w by h corner is the floor

    float startX, startZ;               // arrival from below (world units)
    float stairsX, stairsZ;             // up pad
    float elevatorX, elevatorZ;         // the elevator socket (world units); 0, 0 when the floor has none
    float downX, downZ;                 // down pad
    float arriveAboveX, arriveAboveZ;   // arrival from above

    // The skeleton: zones, the portals between them, the sockets. All zero on a floor built by hand.
    int    zoneCount, portalCount, socketCount;
    int    startCount;                  // start rooms: floor 1 only, one per team (clamped to the rooms that fit)
    float  consoleX, consoleZ;          // the console socket (world units); consoleSet says whether there is one
    bool   consoleSet;
    Zone   zones[ZONES_MAX];
    Portal portals[PORTALS_MAX];
    Socket sockets[SOCKETS_MAX];
    int    floorKind;                   // FLOOR_KIND_NORMAL or FLOOR_KIND_BOSS (round R3)
    int    safeZone;                    // the safe zone's index + 1, or 0 for none (so a floor built by hand has none); read it with Floor_SafeZone
    int    markerCount;
    Marker markers[MARKERS_MAX];        // what the templates and the generator marked for the simulation
    uint32_t dataHash;                  // FgData_Hash of the recipe and the room templates the generator used
    Stack    stack;                     // the stacked zone (round R4); levels 0 when there is none
    uint8_t  stairMask;                 // round R5: bit c set when the stair bay of corner c (CORNER_*) holds a flight; 2 to 4 bits on a generated floor, 0 on one built by hand
    uint8_t  theme;                     // round R6: THEME_*, 0 (corporate) on a floor built by hand
    int      propCount;                 // round R6: cosmetic props, not part of the hash
    Prop     props[PROPS_MAX];

    // Generation report
    int   attempts;
    bool  usedFallback;
    int   partitions;
    int   pillars;
    int   coverTiles;                   // cover walls on the floor, and how many zones are cubicle farms and lounges (round R2)
    int   cubicleZones, loungeZones, officeZones, storageZones, themeZones;     // themeZones: the zones that got the theme's own fill (round R6)
    int   pathLength;                   // steps from arrival-below to the up pad
    int   openTiles;                    // tiles that are not walls, on the whole grid. The layout targets compare this
    float walkableFraction;             // openTiles over the hall area, for display. The layout never reads it
    uint32_t stageMicros[GEN_STAGE_COUNT]; // microseconds spent in each generation stage, summed over the attempts
    uint32_t genMicros;                 // microseconds for the whole GenerateFloorMap call
} FloorMap;

// Bounds of the 45 by 45 solo floor only. For a floor of any size use Floor_InBounds (floor_access.h).
static inline bool Tile_InBounds(int x, int z)
{
    return x >= 0 && x < MAP_WIDTH && z >= 0 && z < MAP_HEIGHT;
}

static inline bool Tile_IsSolid(const FloorMap *f, int x, int z)
{
    return x < 0 || z < 0 || x >= f->w || z >= f->h || f->grid[z][x].type == TILE_WALL;
}

static inline float Tile_ToWorld(int t) { return (float)t * TILE_SIZE; }

#endif
