// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net.md, section "net_play.h and net_play.c"
// ============================================================================
#include "net_play.h"
#include "net_vitals.h"

#include <math.h>

void NetPlay_Init(NetPlay *n, float yaw)
{
    SimCmd_Init(&n->latch);
    InitPlayerController(&n->look, 0.0f, 0.0f);
    n->look.yaw = yaw;
    n->spectateId = -1;
}

void NetPlay_Input(NetPlay *n, const InputFrame *in, float maxLookPx)
{
    Vector2 look = in->look;
    const float raw = sqrtf(look.x * look.x + look.y * look.y);
    if (maxLookPx > 0.0f && raw > maxLookPx) { look.x *= maxLookPx / raw; look.y *= maxLookPx / raw; }
    PlayerApplyLook(&n->look, look);
    SimCmd_Add(&n->latch, in);
}

void NetPlay_SetSights(NetPlay *n, float adsFov, float aimBlend)
{
    n->look.adsFov = adsFov;                                      // the view turns less per pixel the further into the sights the player is (PlayerApplyLook): the predicted player's numbers
    n->look.aimBlend = aimBlend;
}

void NetPlay_UseItem(NetPlay *n, int item) { if (item > 0) n->latch.useItem = item; }
void NetPlay_DropSlot(NetPlay *n, int slot) { if (slot >= 0 && slot < NET_BAG_SLOTS) n->latch.dropSlot = slot + 1; }

uint16_t NetPlay_Buttons(const SimCmd *s)
{
    uint16_t b = 0;
    if (s->sprint)  b |= NET_BTN_SPRINT;
    if (s->useHeld) b |= NET_BTN_USEHELD;
    if (s->jump)    b |= NET_BTN_JUMP;
    if (s->fire)    b |= NET_BTN_FIRE;
    if (s->use)     b |= NET_BTN_USE;
    if (s->swap)    b |= NET_BTN_SWAP;
    if (s->drop)    b |= NET_BTN_DROP;
    if (s->light)   b |= NET_BTN_LIGHT;
    if (s->slide)   b |= NET_BTN_SLIDE;
    if (s->dive)    b |= NET_BTN_DIVE;
    if (s->reload)  b |= NET_BTN_RELOAD;
    if (s->fireHeld) b |= NET_BTN_AIM;                 // the fire pad is HELD (a tap is only a shot): the sights, if a gun is in hand that is ready (net_client.c takes the bit out when it is not)
    return b;
}

NetCmd NetPlay_Take(NetPlay *n)
{
    const SimCmd s = SimCmd_Take(&n->latch);
    NetCmd c = NetCmd_Make(s.move.x, s.move.y, n->look.yaw, n->look.pitch, NetPlay_Buttons(&s));
    c.equip = (uint8_t)(s.equip > 0 && s.equip < 256 ? s.equip : 0);                 // the wheel's pick and the heal button's item ride in the command, once (the latch clears them)
    c.useItem = (uint8_t)(s.useItem > 0 && s.useItem < 256 ? s.useItem : 0);
    c.dropSlot = (uint8_t)(s.dropSlot > 0 && s.dropSlot <= NET_BAG_SLOTS ? s.dropSlot : 0);
    return c;
}

NetCmd NetPlay_CmdFn(void *user, uint32_t tick)
{
    (void)tick;
    return NetPlay_Take((NetPlay *)user);
}

void NetPlay_Camera(const NetPlay *n, const NetClient *c, Camera3D *out)
{
    PlayerController v = c->player;                              // a copy: the client's own player is the prediction and stays as it is
    const float alpha = NetClient_Alpha(c);
    v.position = NetClient_ViewPosAt(c, alpha);
    v.yaw = n->look.yaw;
    v.pitch = n->look.pitch;
    float aimView, leanView;
    NetClient_BlendsAt(c, alpha, &aimView, &leanView);            // the sights and the lean, blended between ticks like the eye (single play: main.c)
    v.aimBlend = aimView; v.leanBlend = leanView;
    PlayerSyncCamera(&v);
    *out = v.camera;
    out->fovy = PlayerViewFov(&v, aimView);
    if (c->vit.status == NETV_DOWNED) { out->position.y -= 0.9f; out->target.y -= 0.9f; }   // down on the floor: the eye is near it (a drop of 0.9 m from a standing eye)
}

bool NetPlay_SpectateCamera(NetPlay *n, const NetClient *c, double nowMs, Camera3D *out)
{
    if (!NetClient_CanSpectate(c, n->spectateId)) n->spectateId = NetClient_NextSpectatable(c, -1);
    if (n->spectateId < 0) return false;
    Vector3 pos; float yaw;
    if (!NetClient_RemoteView(c, (uint8_t)n->spectateId, nowMs, &pos, &yaw)) return false;
    PlayerController v = c->player;
    v.position = pos; v.yaw = yaw; v.pitch = 0.0f;
    v.aimBlend = 0.0f; v.leanBlend = 0.0f;                         // a teammate's eyes are level and at the hip (their lean is not on the wire)
    PlayerSyncCamera(&v);
    *out = v.camera;
    out->fovy = PlayerViewFov(&v, 0.0f);
    return true;
}

void NetPlay_SpectateNext(NetPlay *n, const NetClient *c)
{
    const int next = NetClient_NextSpectatable(c, n->spectateId);
    if (next >= 0) n->spectateId = next;
}

bool NetPlay_SlideShown(const PlayerController *p) { return p->health.isAlive && (PlayerSprintingForward(p) || p->sliding); }
bool NetPlay_DiveShown(const PlayerController *p) { return PlayerDiveAvailable(p); }
