// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floor_run.md, section "net_floor.h and net_floor.c"
// ============================================================================
#include "net_floor.h"

#include <math.h>
#include <string.h>

#include "../dungeon/stair_collision.h"

static uint8_t Unit(float v) { return !(v > 0.0f) ? 0 : (v >= 1.0f ? 255 : (uint8_t)lroundf(v * 255.0f)); }
static uint16_t Hundredths(float v) { return !(v > 0.0f) ? 0 : (v >= 655.35f ? 65535 : (uint16_t)lroundf(v * 100.0f)); }

void NetFloor_Tell(const FloorGame *clock, int floorNumber, int tiles, bool up, NetFloorRec *out)
{
    FloorTold t;
    FloorGame_Tell(clock, &t);
    memset(out, 0, sizeof *out);
    out->floor = (uint16_t)(floorNumber < 0 ? 0 : floorNumber);
    out->tiles = (uint8_t)tiles;
    out->flags = (uint8_t)((t.phase & 3) | ((t.power & 3) << 2) | ((t.elev & 7) << 4) | (t.held ? 0x80 : 0));
    out->progress = Unit(t.progress); out->genProgress = Unit(t.genProgress); out->lift = Unit(t.liftOpen);
    out->you = (uint8_t)((up ? NET_FLOOR_UP : 0) | (t.live ? NET_FLOOR_CLOCK : 0));
    out->countdown = Hundredths(t.countdown); out->wave = Hundredths(t.wave); out->genLeft = Hundredths(t.genLeft);
}

void NetFloor_Read(const NetFloorRec *in, FloorTold *out)
{
    memset(out, 0, sizeof *out);
    out->live = (in->you & NET_FLOOR_CLOCK) != 0;
    out->phase = (uint8_t)(in->flags & 3); out->power = (uint8_t)((in->flags >> 2) & 3); out->elev = (uint8_t)((in->flags >> 4) & 7);
    out->held = (in->flags & 0x80) != 0;
    out->progress = (float)in->progress / 255.0f; out->genProgress = (float)in->genProgress / 255.0f; out->liftOpen = (float)in->lift / 255.0f;
    out->countdown = (float)in->countdown / 100.0f; out->wave = (float)in->wave / 100.0f; out->genLeft = (float)in->genLeft / 100.0f;
}

bool NetFloorView_Update(NetFloorView *v, const FloorMap *map, int floorNumber, const NetFloorRec *rec, SimEventQueue *events)
{
    bool fresh = false;
    if (!v->made || v->seed != map->seed || v->floorNumber != floorNumber || v->width != map->w) {
        memset(v, 0, sizeof *v);
        FloorGame_NewFloor(&v->game, map, floorNumber, false, false, events);
        v->made = true; v->seed = map->seed; v->floorNumber = floorNumber; v->width = map->w;
        fresh = true;
    }
    if (rec && rec->floor == (uint16_t)floorNumber) {
        FloorTold t;
        NetFloor_Read(rec, &t);
        FloorGame_Told(&v->game, &t);
    }
    return fresh;
}

void NetFloorView_Prompt(const NetFloorView *v, const FloorMap *map, Vector3 me, bool standing, HudView *hv)
{
    if (!v->made || !standing || hv->useShown) return;
    bool nearGen; int elev;
    FloorGame_Sites(&v->game, map, me, &nearGen, &elev);
    const char *label = NULL;
    bool locked = false;
    if (Stair_PortalNear(map, me) >= 0) { locked = !FloorGame_PortalOpen(&v->game); label = locked ? "LOCKED" : "PORTAL"; }
    else if (elev == 1) label = "OPEN\nELEVATOR";
    else if (elev == 2) label = "CLOSE\nDOOR";
    else if (elev == 3) { locked = true; label = "LOCKED"; }
    else if (nearGen) label = "HOLD\nGENERATOR";
    else if (FloorGame_NearConsole(&v->game, me)) label = "HOLD\nUNLOCK";
    if (!label) return;
    hv->useShown = true; hv->useLocked = locked; hv->useLabel = label;
}
