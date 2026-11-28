// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net.md, section "play_hands.h and play_hands.c"
// ============================================================================
#ifndef PLAY_HANDS_H
#define PLAY_HANDS_H

#include <stdbool.h>

#include "../weapons/weapons.h"

// The player's own hands on a session's screen (slice S3a of docs/gvex_session.md). The server runs the real ones (net_server.c, RunHands) and judges the
// blows; what the player SEES is the same arsenal run on their own machine from the same fire button and the same weapon numbers, so a punch starts on the
// frame the finger goes down (nothing waits for the network) and has the same windup and cooldown the server uses. It decides nothing: it claims no hit, and
// a creature's health, shove and flash come from the snapshots like everyone else's. The single-player viewmodel (weapons/viewmodel.h) draws it.
typedef struct { Arsenal arsenal; } PlayHands;

void PlayHands_Init(PlayHands *h);                                           // hands only, as the server starts every player
// Once per frame. fireHeld is the fire button held; a player who is not alive does not punch. True on the frame a blow reaches the end of its windup: where
// the swing's sound belongs.
bool PlayHands_Update(PlayHands *h, float dt, bool fireHeld, bool alive);
// How fast the hands bob with the walk: speed over the walking speed, up to 1.5 (a sprint), and 0 in the air.
float PlayHands_Walk01(float speed, float walkSpeed, bool grounded);

#endif
