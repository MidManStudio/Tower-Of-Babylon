// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/swarm.md, section "net_swarm.h and net_swarm.c"
// ============================================================================
#ifndef NET_SWARM_H
#define NET_SWARM_H

#include <stdbool.h>
#include <stdint.h>

#include "net_history.h"
#include "net_proto.h"
#include "../swarm/swarm.h"

// The worm swarm in a session. The server owns the floor's one Swarm: it hunts the nearest player who is up, bites each on their own clock
// and takes blows and shots in its health box. A snapshot says only where the box is, how hurt it is, what it is doing and whom it hunts
// (NetSwarmRec); every screen crawls its own copy of the dots by the same rules (swarm.c) and pulls it onto the server's box. No raylib calls.
#define NET_SWARM_HOLD  1.5f    // metres: the swarm stays after the player it hunts until another is this much nearer (two players at the same distance do not flip it)
#define NET_SWARM_PULL  0.15f   // the share of the gap to the server's box that a screen's copy closes each tick
#define NET_SWARM_SNAP  4.0f    // metres: a copy further off than this (a player who joined late) is moved there at once

// ---- the server's ----
typedef struct NetSwarm {
    Swarm    s;
    int      target;                         // the slot it hunts, -1 none
    int      last;                           // the last one it hunted, -1 none yet
    float    bite[NET_MAX_PLAYERS];          // each player's own contact clock
    uint32_t histTick[NET_HIST_FRAMES];      // where the box was after each of the last ticks: what a shot or a blow is judged against
    Vector3  hist[NET_HIST_FRAMES];
} NetSwarm;

NetSwarm *NetSwarm_Create(const FloorMap *map, int floorNumber);      // NULL when this floor has none (swarm.mdix) or there is no room
void      NetSwarm_Destroy(NetSwarm *w);                              // NULL is fine
// One tick. players[slot].alive: in the game and standing. With nobody up, the dots are still kept out of the body of the last one it hunted
// (radius 0: no body), as single play does with a dead player.
void      NetSwarm_Step(NetSwarm *w, float dt, const FloorMap *map, const SwarmTarget players[NET_MAX_PLAYERS]);
bool      NetSwarm_Bite(NetSwarm *w, int slot, float dt, const SwarmTarget *player, float *damage, Vector3 *from);
void      NetSwarm_Remember(NetSwarm *w, uint32_t tick);
Vector3   NetSwarm_CoreAt(const NetSwarm *w, uint32_t tick);          // where the box was after that tick; where it is now when that tick is not kept
bool      NetSwarm_Damage(NetSwarm *w, float damage);                 // a shot that reached the box; true when this killed the swarm
// A melee blow judged against the box where the attacker's screen had it (`seen`). Returns the hits (0 or 1).
int       NetSwarm_Melee(NetSwarm *w, Vector3 seen, Vector3 eye, float fx, float fz, float reach, float arcDeg, float damage);
bool      NetSwarm_Wire(const NetSwarm *w, NetSwarmRec *out);         // false when there is nothing to tell (none, or dead and gone)

// ---- a screen's ----
typedef struct {
    Swarm    s;                              // this screen's copy of the dots (drawn with Swarm_Draw)
    float    accum;                          // time not yet stepped
    uint32_t seed;                           // the floor the copy was made for
    int      floorNumber;
    bool     made;
} NetSwarmView;

// Once a frame. seen: what the server says (NULL: no swarm, the copy is cleared). target: the player it hunts as this screen has them (NULL: none).
void  NetSwarmView_Update(NetSwarmView *v, const FloorMap *map, int floorNumber, const NetSwarmSeen *seen, const SwarmTarget *target, float dt);
float NetSwarmView_Alpha(const NetSwarmView *v);      // for Swarm_Draw: how far the next tick has got

#endif
