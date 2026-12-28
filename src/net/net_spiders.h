// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/enemies.md, section "net_spiders.h and net_spiders.c"
// ============================================================================
#ifndef NET_SPIDERS_H
#define NET_SPIDERS_H

#include <stdbool.h>
#include <stdint.h>

#include "net_history.h"
#include "net_proto.h"
#include "net_shoot.h"
#include "../enemies/spider.h"

// The Aracnids in a session. The server owns the floor's SpiderPack (the same rules as single play: spider.c, spider_ai.c), gives it every
// player in the game to hunt, and takes bites, shots and blows. A snapshot says where each body is and how it stands (NetSpiderRec); every
// screen moves a copy's legs under the told body (Spider_Follow). No raylib calls.

// ---- the server's ----
typedef struct { Vector3 pos, up, fwd; bool there; } NetSpiderPose;

typedef struct NetSpiders {
    SpiderPack    pack;
    uint32_t      histTick[NET_HIST_FRAMES];                  // the bodies after each of the last ticks: shots and blows are judged against these
    NetSpiderPose hist[NET_HIST_FRAMES][MAX_SPIDERS];
} NetSpiders;

NetSpiders *NetSpiders_Create(const FloorMap *map, int floorNumber);     // NULL when the floor has none or there is no room
void        NetSpiders_Destroy(NetSpiders *w);                           // NULL is fine
void        NetSpiders_Remember(NetSpiders *w, uint32_t tick);
// The bodies of the living ones as a shooter's screen had them after `tick` (where they are now when that tick is not kept): three per spider,
// all under the id firstId + slot, so a pellet counts a spider once. Returns how many were written.
int         NetSpiders_ShotTargets(const NetSpiders *w, uint32_t tick, uint16_t firstId, NetShootTarget *out, int max);
// A melee blow judged against the bodies as they were after `tick`. Returns how many spiders it hit; *killed gets those that died of it.
int         NetSpiders_Melee(NetSpiders *w, uint32_t tick, Vector3 eye, float fx, float fz, float reach, float arcDeg, float damage, int *killed);
int         NetSpiders_Wire(const NetSpiders *w, NetSpiderRec *out, int max);      // the living; returns how many were written

// ---- a screen's ----
typedef struct {
    Spider   s[MAX_SPIDERS];       // this screen's copies, by the server's slot (drawn with Spiders_DrawSet)
    uint32_t seed;                 // the floor they were made for
} NetSpidersView;

// Once a frame: the copies of the spiders the server tells of, moved to where it says; the others are removed.
void NetSpidersView_Update(NetSpidersView *v, const FloorMap *map, const NetSpiderSeen *seen, int n, float dt);

#endif
