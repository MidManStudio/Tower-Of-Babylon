// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "fg_hash.h"
// ============================================================================
#ifndef FG_HASH_H
#define FG_HASH_H

#include <stdint.h>

#include "../dungeon/dungeon_types.h"
#include "fg_rng.h"

// A 32 bit FNV-1a over what makes a floor what it is: the generator version, the size, the floor number and seed, every tile's
// type, variant, flags and cover class (not the discovered bit), and the counts of the generation report that are results (not the timings,
// not the float). Two builds that make the same floor give the same hash, on any platform; the tests keep golden values.
static inline uint32_t FgHashByte(uint32_t h, uint32_t b) { return (h ^ (b & 0xFFu)) * 16777619u; }
static inline uint32_t FgHashU32(uint32_t h, uint32_t v)
{
    h = FgHashByte(h, v);
    h = FgHashByte(h, v >> 8);
    h = FgHashByte(h, v >> 16);
    return FgHashByte(h, v >> 24);
}

static inline uint32_t FgFloorHash(const FloorMap *f)
{
    uint32_t h = 2166136261u;
    h = FgHashByte(h, 'F');
    h = FgHashByte(h, 'G');
    h = FgHashByte(h, FG_GEN_VERSION);
    h = FgHashByte(h, (uint32_t)f->w);
    h = FgHashByte(h, (uint32_t)f->h);
    h = FgHashU32(h, (uint32_t)f->floorNumber);
    h = FgHashU32(h, f->seed);
    for (int z = 0; z < f->h; ++z)
        for (int x = 0; x < f->w; ++x) {
            const MapCell *c = &f->grid[z][x];
            // The elevator's door tiles are shut and opened while a floor is played (floor_elevator.h): the hash sees them as generated, open.
            const bool door = (c->flags & CELL_DOOR) != 0;
            h = FgHashByte(h, (uint32_t)(door ? TILE_FLOOR : c->type));
            h = FgHashByte(h, door ? 0u : c->variant);
            h = FgHashByte(h, c->flags);
            h = FgHashByte(h, c->cover);
        }
    h = FgHashU32(h, (uint32_t)f->partitions);
    h = FgHashU32(h, (uint32_t)f->pillars);
    h = FgHashU32(h, (uint32_t)f->pathLength);
    h = FgHashU32(h, (uint32_t)f->attempts);
    h = FgHashByte(h, f->usedFallback ? 1u : 0u);
    // The skeleton: the zones, the portals, the sockets (the console and elevator points follow from them).
    h = FgHashByte(h, (uint32_t)f->zoneCount);
    h = FgHashByte(h, (uint32_t)f->portalCount);
    h = FgHashByte(h, (uint32_t)f->socketCount);
    h = FgHashByte(h, (uint32_t)f->startCount);
    h = FgHashByte(h, f->consoleSet ? 1u : 0u);
    for (int i = 0; i < f->zoneCount; ++i) {
        const Zone *q = &f->zones[i];
        h = FgHashByte(h, q->x0); h = FgHashByte(h, q->z0); h = FgHashByte(h, q->x1); h = FgHashByte(h, q->z1); h = FgHashByte(h, q->kind); h = FgHashByte(h, q->fill);
    }
    for (int i = 0; i < f->portalCount; ++i) {
        const Portal *q = &f->portals[i];
        h = FgHashByte(h, q->a); h = FgHashByte(h, q->b); h = FgHashByte(h, q->x0); h = FgHashByte(h, q->z0);
        h = FgHashByte(h, q->x1); h = FgHashByte(h, q->z1); h = FgHashByte(h, q->vertical);
    }
    for (int i = 0; i < f->socketCount; ++i) {
        const Socket *q = &f->sockets[i];
        h = FgHashByte(h, q->kind); h = FgHashByte(h, q->zone); h = FgHashByte(h, q->x0); h = FgHashByte(h, q->z0);
        h = FgHashByte(h, q->x1); h = FgHashByte(h, q->z1); h = FgHashByte(h, q->slot); h = FgHashByte(h, q->dir);
    }
    // Round R5: which corner bays hold a flight.
    h = FgHashByte(h, f->stairMask);
    h = FgHashByte(h, f->theme);                          // round R6: the theme; the props are cosmetic and are not hashed
    // Round R3: what kind of floor it is, its safe zone, the markers, and the data (recipe and room templates) it was built from.
    h = FgHashByte(h, (uint32_t)f->floorKind);
    h = FgHashByte(h, (uint32_t)f->safeZone);
    h = FgHashByte(h, (uint32_t)f->markerCount);
    for (int i = 0; i < f->markerCount; ++i) {
        const Marker *m = &f->markers[i];
        h = FgHashByte(h, m->kind); h = FgHashByte(h, m->socket); h = FgHashByte(h, m->x); h = FgHashByte(h, m->z);
    }
    h = FgHashU32(h, f->dataHash);
    // Round R4: the stacked zone, its connectors and every deck tile.
    const Stack *s = &f->stack;
    h = FgHashByte(h, s->levels);
    if (s->levels >= 2) {
        h = FgHashByte(h, s->zone); h = FgHashByte(h, s->connectorCount);
        h = FgHashByte(h, s->x0); h = FgHashByte(h, s->z0); h = FgHashByte(h, s->x1); h = FgHashByte(h, s->z1); h = FgHashByte(h, s->margin);   // a mezzanine is a rectangle inside its zone
        for (int i = 0; i < s->connectorCount; ++i) {
            const Connector *q = &s->conn[i];
            h = FgHashByte(h, q->x0); h = FgHashByte(h, q->z0); h = FgHashByte(h, q->x1); h = FgHashByte(h, q->z1);
            h = FgHashByte(h, q->dir); h = FgHashByte(h, q->side); h = FgHashByte(h, q->from);
        }
        for (int k = 1; k < s->levels; ++k)
            for (int z = s->z0; z <= s->z1; ++z)
                for (int x = s->x0; x <= s->x1; ++x) h = FgHashByte(h, s->deck[k - 1][(z - s->z0) * STACK_SIDE_MAX + (x - s->x0)]);
    }
    return h;
}

#endif
