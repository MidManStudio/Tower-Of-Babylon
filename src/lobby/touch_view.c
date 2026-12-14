// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net_shots.md, section "touch_view.h and touch_view.c"
// ============================================================================
#include "touch_view.h"

#include <stdio.h>

#include "../inventory/bag_rules.h"
#include "../flashlight/flashlight.h"
#include "../net/net_vitals.h"
#include "../ui/weapon_wheel.h"
#include "../weapons/pickups.h"
#include "../weapons/weapons.h"

void SessionBag_Fill(const NetClient *c, Inventory *out)
{
    Inventory_Init(out);
    for (int i = 0; i < INV_SLOTS; ++i) {
        const int item = c->bag.item[i];
        if (item <= ITEM_NONE || item >= ITEM_COUNT || c->bag.count[i] == 0) continue;
        out->slots[i].item = (ItemId)item;
        out->slots[i].count = c->bag.count[i];
    }
}

// The nearest listed thing within `reach` on the floor plane that is (`rounds`) a box of rounds or is not one; the list is nearest first.
static bool NearThing(const NetClient *c, float reach, bool rounds, NetClientItem *out)
{
    NetClientItem items[NET_ITEMS_SENT];
    const int n = NetClient_Items(c, items, NET_ITEMS_SENT);
    for (int i = 0; i < n; ++i) {
        const float dx = items[i].pos.x - c->player.position.x, dz = items[i].pos.z - c->player.position.z;
        if (dx * dx + dz * dz > reach * reach || Pickup_IsAmmo((PickupKind)items[i].kind) != rounds) continue;
        *out = items[i];
        return true;
    }
    return false;
}

bool SessionPickup_Near(const NetClient *c, NetClientItem *out, bool *full)
{
    *full = false;
    if (!NearThing(c, PICKUP_REACH, false, out)) return false;
    if (Pickup_Weapon((PickupKind)out->kind) != WEAPON_HANDS) return true;           // a weapon goes in the hands, not in the bag
    Inventory bag;
    SessionBag_Fill(c, &bag);
    const ItemId item = BagRules_ItemForPickup((PickupKind)out->kind);
    *full = !Inventory_CanAdd(&bag, item, item == ITEM_FLASHLIGHT ? 1 : out->count);
    return true;
}

ItemId SessionPickup_AmmoRefused(const NetClient *c)
{
    NetClientItem box;
    if (!NearThing(c, AMMO_AUTO_REACH, true, &box)) return ITEM_NONE;
    Inventory bag;
    SessionBag_Fill(c, &bag);
    const ItemId item = BagRules_ItemForPickup((PickupKind)box.kind);
    return Inventory_CanAdd(&bag, item, box.count) ? ITEM_NONE : item;
}

void SessionTouchView_Fill(const NetClient *c, double nowMs, QuickUse *q, bool bagOpen, HudView *hv)
{
    static char label[48];
    hv->alive = c->player.health.isAlive && c->vit.status == NETV_ALIVE;
    NetClientItem nearItem; uint8_t downedId; bool full;
    const bool item = SessionPickup_Near(c, &nearItem, &full);
    const bool downed = NetClient_NearestDowned(c, nowMs, VitalsConfig_Get()->reviveRange, &downedId);
    hv->useShown = hv->alive && (item || downed);
    if (downed) snprintf(label, sizeof label, "HOLD\nREVIVE");                      // holding USE beside a downed teammate heals them (the server's rule)
    else if (item && full) snprintf(label, sizeof label, "BAG\nFULL");
    else if (item) snprintf(label, sizeof label, "PICKUP\n%s", Pickup_Label((PickupKind)nearItem.kind));
    else label[0] = 0;
    hv->useLabel = label; hv->useLocked = false;
    hv->weaponsOwned = (c->gear.w0 != 0) + (c->gear.w1 != 0);
    {   // the weapon wheel: the fists and the weapons held, as the server's gear says (the same entries single play fills from its arsenal)
        WeaponWheel w;
        WeaponWheel_Fill(&w, c->gear.w0, c->gear.w1, c->gear.cur);
        hv->wheelShown = hv->alive && w.n > 1;
        hv->wheelCount = w.n; hv->wheelCurrent = w.current;
        for (int i = 0; i < WHEEL_MAX; ++i) hv->wheelWeapon[i] = w.weapon[i];
    }
    hv->dropShown = hv->alive && c->gear.cur != WEAPON_HANDS;                       // a weapon in hand can be put down (the hands cannot)
    const WeaponDef *d = Weapon_Def(c->gear.cur <= NET_GEAR_MAX_ID ? (WeaponId)c->gear.cur : WEAPON_HANDS);
    hv->reloadShown = hv->alive && d->kind == WEAPON_KIND_GUN && d->magSize > 0 && c->gear.mag < d->magSize && c->gear.ammo > 0;
    {   // the heal button, from the bag: the same answer single play's gets (a session's medkit gives EXTRA health, so that is what "full" means here)
        Inventory bag;
        SessionBag_Fill(c, &bag);
        QuickUseView qv;
        QuickUse_Fill(q, &qv, hv->alive && !bagOpen, Inventory_Count(&bag, ITEM_MEDKIT), Inventory_Count(&bag, ITEM_STIM), c->vit.extra >= 255, c->player.stimLeft > 0.0f);
        hv->healShown = hv->alive;
        hv->healItem = (int)qv.item; hv->healCount = qv.count; hv->healSwapShown = qv.canSwap; hv->healUseful = qv.useful; hv->healBusy = qv.busy;
        hv->stim01 = c->player.stimTotal > 0.0f ? c->player.stimLeft / c->player.stimTotal : 0.0f;
        const FlashlightConfig *fc = Flashlight_Config();                                    // the flashlight: in the bag, and its state as the server says
        hv->hasTorch = Inventory_Has(&bag, ITEM_FLASHLIGHT);
        hv->torchOn = c->torch.on; hv->torchSecs = c->torch.charge;
        hv->torchFraction = fc->capacitySecs > 0.0f ? c->torch.charge / fc->capacitySecs : 0.0f;
        hv->torchLow = hv->torchFraction < fc->lowFraction;
        hv->torchFlat = c->torch.charge <= 0.0f;
    }
}
