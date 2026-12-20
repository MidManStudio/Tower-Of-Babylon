// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/merge_scope.md, section "WP0: the local session and the differential test"
// ============================================================================
#include "local_session.h"

#include <string.h>

#define LS_TICK_MS (1000.0 * (double)NET_TICK_SECS)

void LocalSession_Init(LocalSession *l, uint32_t floorSeed, int floorNumber, const char *character)
{
    memset(l, 0, sizeof *l);
    l->nowMs = 1000.0;
    l->nextTickMs = l->nowMs + LS_TICK_MS;
    NetServer_Init(&l->server, floorSeed, floorNumber);
    NetLoopback_Init(&l->link, 90u);
    NetLoopback_Advance(&l->link, l->nowMs);
    l->slot = NetServer_AddClient(&l->server, NetLoopback_End(&l->link, 1), l->nowMs);
    NetClient_Init(&l->client, NetLoopback_End(&l->link, 0), character, l->nowMs);
}

void LocalSession_Free(LocalSession *l) { NetServer_Free(&l->server); }

bool LocalSession_NextTick(LocalSession *l, NetCmdFn fn, void *user)
{
    const uint32_t before = l->server.tick;
    for (int guard = 0; guard < 200 && l->server.tick == before; ++guard) {
        l->nowMs += 1.0;
        NetLoopback_Advance(&l->link, l->nowMs);
        NetServer_Poll(&l->server, l->nowMs);
        NetClient_Poll(&l->client, l->nowMs);
        if (l->nowMs >= l->nextTickMs) { l->nextTickMs += LS_TICK_MS; NetServer_Tick(&l->server, l->nowMs); }
        NetClient_Update(&l->client, l->nowMs, fn, user);
    }
    return l->server.tick != before;
}

PlayerController *LocalSession_Player(LocalSession *l) { return &l->server.c[l->slot].player; }

bool LocalSession_InGame(const LocalSession *l)
{
    return l->slot >= 0 && l->server.c[l->slot].welcomed && l->server.c[l->slot].started;
}
