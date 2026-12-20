// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/merge_scope.md, section "WP0: the local session and the differential test"
// ============================================================================
#ifndef LOCAL_SESSION_H
#define LOCAL_SESSION_H

#include <stdbool.h>
#include <stdint.h>

#include "net_client.h"
#include "net_loopback.h"
#include "net_server.h"

// A one-player session in one process: a NetServer, a NetClient and the in-process loopback between them (no sockets, no delay, no loss). This is
// the shape single play takes after the merge (docs/merge_scope.md, direction B). Today only the differential test (tests/sim_diff_headless.c)
// uses it, to play the same scripted commands through it and through GameSim and report where the two programs differ. It draws nothing, plays
// nothing and reads no clock: time is whatever the caller advances.
typedef struct {
    NetServer   server;
    NetLoopback link;
    NetClient   client;
    int         slot;              // the player's place in the server (-1: the server was full, which a one-player session never is)
    double      nowMs;             // the session's own clock, advanced 1 ms at a time
    double      nextTickMs;        // when the server runs its next tick
} LocalSession;

// Makes the floor the way a server does (seed and floor number), joins one player, and sends the Hello. The player is not in the game yet:
// LocalSession_NextTick runs the time that takes (the Welcome, the first command).
void LocalSession_Init(LocalSession *l, uint32_t floorSeed, int floorNumber, const char *character);
void LocalSession_Free(LocalSession *l);

// Runs time forward in 1 ms steps (the link, the server's poll, the client's poll, the server's tick when it is due, the client's ticks, which
// ask `fn` for each command) until the server has run one more tick. False if that did not happen within 200 ms of session time (the
// connection is not made, or the server is stuck): nothing is wrong with calling it again.
bool LocalSession_NextTick(LocalSession *l, NetCmdFn fn, void *user);

// The player as the server has it: the truth (the client's own copy is the prediction).
PlayerController *LocalSession_Player(LocalSession *l);
// Whether the player has been welcomed and the server runs their commands.
bool LocalSession_InGame(const LocalSession *l);

#endif
