// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net.md, section "play_hands.h and play_hands.c"
// ============================================================================
#include "play_hands.h"

#include <math.h>

void PlayHands_Init(PlayHands *h) { Arsenal_Init(&h->arsenal); }

bool PlayHands_Update(PlayHands *h, float dt, bool fireHeld, bool reload, bool alive, ArsenalEvents *evOut)
{
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;                                                // a long frame (the tab was away) is not many swings
    ArsenalEvents ev;
    if (alive && reload) Arsenal_StartReload(&h->arsenal);                    // (false and nothing happens for anything that cannot reload)
    Arsenal_Update(&h->arsenal, dt, fireHeld && alive, &ev);
    if (evOut) *evOut = ev;
    return ev.impact;
}

void PlayHands_Sync(PlayHands *h, uint8_t w0, uint8_t w1, uint8_t cur, uint8_t mag, uint8_t cond, uint8_t ammo)
{
    Arsenal *a = &h->arsenal;
    for (int w = 1; w < WEAPON_COUNT; ++w) a->owned[w] = (w == w0 || w == w1);
    a->owned[WEAPON_HANDS] = true;
    const WeaponId want = cur < WEAPON_COUNT && a->owned[cur] ? (WeaponId)cur : WEAPON_HANDS;     // never a weapon the server did not say is held
    if (a->current != want) Arsenal_Equip(a, want);                                               // brought up again
    const WeaponDef *d = Weapon_Def(want);
    if (d->kind == WEAPON_KIND_GUN) { a->mag[want] = mag; a->ammo = ammo; }                  // the reserve a reload draws on
    else a->ammo = 0;
    if (d->durability > 0) a->wear[want] = (int)lroundf((1.0f - (float)cond / 255.0f) * (float)d->durability);
}

float PlayHands_Walk01(float speed, float walkSpeed, bool grounded)
{
    if (!grounded || walkSpeed <= 0.0f) return 0.0f;
    const float r = speed / walkSpeed;
    return r > 1.5f ? 1.5f : (r < 0.0f ? 0.0f : r);
}
