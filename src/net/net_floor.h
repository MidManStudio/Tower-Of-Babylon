// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floor_run.md, section "net_floor.h and net_floor.c"
// ============================================================================
#ifndef NET_FLOOR_H
#define NET_FLOOR_H

#include <stdbool.h>
#include <stdint.h>

#include "net_proto.h"
#include "../floor/floor_game.h"
#include "../hud/hud.h"

// The stair clock of a session, the part both ends share: the clock as a snapshot tells it, and the screen's own copy of it. The server runs
// the clock itself (net_server.c, "floors"); the rules are floor_game.c's, the same single play runs.

// What the server tells: the clock of floor `floorNumber` of `tiles` on a side (0: the usual), for a player who has (up) or has not gone up.
void NetFloor_Tell(const FloorGame *clock, int floorNumber, int tiles, bool up, NetFloorRec *out);
// The same back as the clock's own terms.
void NetFloor_Read(const NetFloorRec *in, FloorTold *out);

// ---- a screen's ----
typedef struct { FloorGame game; uint32_t seed; int floorNumber, width; bool made; } NetFloorView;

// Once a frame: makes the screen's clock for the floor when that changes (the console, the portals and the rest stand where the server's do)
// and writes what the server last said into it. rec NULL: nothing heard yet. True when a new floor was made: the screen builds its lights
// again. events: where the new floor's opening message goes (NULL: nowhere).
bool NetFloorView_Update(NetFloorView *v, const FloorMap *map, int floorNumber, const NetFloorRec *rec, SimEventQueue *events);
// What USE offers a standing player at `me` on this floor: sets the USE button and its label in hv, unless it already has one (a pickup or a
// teammate comes first). The same labels single play shows.
void NetFloorView_Prompt(const NetFloorView *v, const FloorMap *map, Vector3 me, bool standing, HudView *hv);

#endif
