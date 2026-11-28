// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net.md, section "play_hands.h and play_hands.c"
// ============================================================================
#include "play_hands.h"

void PlayHands_Init(PlayHands *h) { Arsenal_Init(&h->arsenal); }

bool PlayHands_Update(PlayHands *h, float dt, bool fireHeld, bool alive)
{
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;                                                // a long frame (the tab was away) is not many swings
    ArsenalEvents ev;
    Arsenal_Update(&h->arsenal, dt, fireHeld && alive, &ev);
    return ev.impact;
}

float PlayHands_Walk01(float speed, float walkSpeed, bool grounded)
{
    if (!grounded || walkSpeed <= 0.0f) return 0.0f;
    const float r = speed / walkSpeed;
    return r > 1.5f ? 1.5f : (r < 0.0f ? 0.0f : r);
}
