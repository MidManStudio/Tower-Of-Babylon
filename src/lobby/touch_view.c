// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net_shots.md, section "touch_view.h and touch_view.c"
// ============================================================================
#include "touch_view.h"

#include <stdio.h>

#include "../net/net_vitals.h"
#include "../weapons/pickups.h"
#include "../weapons/weapons.h"

void SessionTouchView_Fill(const NetClient *c, double nowMs, HudView *hv)
{
    static char label[48];
    hv->alive = c->player.health.isAlive && c->vit.status == NETV_ALIVE;
    NetClientItem nearItem; uint8_t downedId;
    const bool item = NetClient_ItemInReach(c, PICKUP_REACH, &nearItem);
    const bool downed = NetClient_NearestDowned(c, nowMs, VitalsConfig_Get()->reviveRange, &downedId);
    hv->useShown = hv->alive && (item || downed);
    if (downed) snprintf(label, sizeof label, "HOLD\nREVIVE");                      // holding USE beside a downed teammate heals them (the server's rule)
    else if (item) snprintf(label, sizeof label, "PICKUP\n%s", Pickup_Label((PickupKind)nearItem.kind));
    else label[0] = 0;
    hv->useLabel = label; hv->useLocked = false;
    hv->weaponsOwned = (c->gear.w0 != 0) + (c->gear.w1 != 0);
    hv->dropShown = hv->alive && c->gear.cur != WEAPON_HANDS;                       // a weapon in hand can be put down (the hands cannot)
    const WeaponDef *d = Weapon_Def(c->gear.cur <= NET_GEAR_MAX_ID ? (WeaponId)c->gear.cur : WEAPON_HANDS);
    hv->reloadShown = hv->alive && d->kind == WEAPON_KIND_GUN && d->magSize > 0 && c->gear.mag < d->magSize && c->gear.ammo > 0;
}
