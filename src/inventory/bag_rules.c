// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/inventory.md, section "bag_rules.h and bag_rules.c"
// ============================================================================
#include "bag_rules.h"

#include <stddef.h>

BagUse BagRules_Use(ItemId item)
{
    if (item == ITEM_FLASHLIGHT) return BAGUSE_TORCH;
    if (item == ITEM_BATTERY) return BAGUSE_BATTERY;
    if (Item_EffectSecs(item) > 0.0f) return BAGUSE_TIMED;
    if (Item_HealAmount(item) > 0.0f) return BAGUSE_HEAL;
    return BAGUSE_NONE;
}

ItemId BagRules_ItemForPickup(PickupKind k)
{
    if (k == PICKUP_FLASHLIGHT) return ITEM_FLASHLIGHT;
    if (k == PICKUP_BATTERY) return ITEM_BATTERY;
    if (k == PICKUP_STIM) return ITEM_STIM;
    if (Pickup_IsAmmo(k)) return Item_ForAmmo(Pickup_AmmoType(k));
    if (k == PICKUP_MEDKIT) return ITEM_MEDKIT;
    return Item_ForWeapon(Pickup_Weapon(k));          // the pipe and the guns
}

PickupKind BagRules_PickupForItem(ItemId it)
{
    if (it == ITEM_MEDKIT) return PICKUP_MEDKIT;
    if (it == ITEM_FLASHLIGHT) return PICKUP_FLASHLIGHT;
    if (it == ITEM_BATTERY) return PICKUP_BATTERY;
    if (it == ITEM_STIM) return PICKUP_STIM;
    if (Item_AmmoType(it) != AMMO_NONE) return Pickup_ForAmmo(Item_AmmoType(it));
    if (Item_Equippable(it)) return Pickup_ForWeapon(Item_Weapon(it));
    return PICKUP_AMMO;
}

int BagRules_FirstSlot(const Inventory *inv, ItemId item)
{
    if (item <= ITEM_NONE || item >= ITEM_COUNT) return -1;
    for (int i = 0; i < INV_SLOTS; ++i) if (inv->slots[i].item == item && inv->slots[i].count > 0) return i;
    return -1;
}

static ItemId AmmoItemOf(WeaponId held) { return Item_ForAmmo(Weapon_Def(held)->ammo); }     // ITEM_NONE for the hands and the pipe

int BagRules_Reserve(const Inventory *inv, WeaponId held)
{
    const ItemId ammo = AmmoItemOf(held);
    return ammo != ITEM_NONE ? Inventory_Count(inv, ammo) : 0;
}

void BagRules_Spend(Inventory *inv, WeaponId held, int before, int after)
{
    const ItemId ammo = AmmoItemOf(held);
    if (ammo != ITEM_NONE && after < before) Inventory_Remove(inv, ammo, before - after);
}

int BagRules_CollectAmmo(Inventory *inv, PickupPool *pool, Vector3 pos, ItemId *blocked)
{
    int took = 0;
    if (blocked) *blocked = ITEM_NONE;
    for (int i = 0; i < MAX_PICKUPS; ++i) {
        const Pickup *p = PickupPool_Get(pool, i);
        if (!p->active || !Pickup_IsAmmo(p->kind) || p->ignoreT > 0.0f) continue;
        const float dx = pos.x - p->pos.x, dz = pos.z - p->pos.z;
        if (dx * dx + dz * dz > AMMO_AUTO_REACH * AMMO_AUTO_REACH) continue;
        const ItemId item = Item_ForAmmo(Pickup_AmmoType(p->kind));
        const int rounds = p->count;
        if (!Inventory_CanAdd(inv, item, rounds)) {                       // a full stack of one kind does not stop the other kinds being picked up
            if (blocked && *blocked == ITEM_NONE) *blocked = item;
            continue;
        }
        Inventory_Add(inv, item, rounds);
        PickupPool_Take(pool, i, NULL);
        took += rounds;
    }
    return took;
}

// A flashlight holds its charge and a gun its rounds: its pickup's count is that, not how many of it there are (always one).
static bool HoldsSomething(ItemId item) { return item == ITEM_FLASHLIGHT || Item_Equippable(item); }

bool BagRules_Take(Inventory *inv, PickupPool *pool, int i, ItemId *item, int *count)
{
    *item = ITEM_NONE;
    *count = 0;
    const Pickup *p = PickupPool_Get(pool, i);
    if (!p || !p->active) return false;
    *item = BagRules_ItemForPickup(p->kind);
    *count = p->count;
    const int add = HoldsSomething(*item) ? 1 : p->count;          // a flashlight's count is the seconds of charge it holds, a gun's the rounds in it: one item
    if (!Inventory_CanAdd(inv, *item, add)) return false;
    PickupPool_Take(pool, i, NULL);
    Inventory_Add(inv, *item, add);
    return true;
}

BagDrop BagRules_Drop(Inventory *inv, int slot, PickupPool *pool, const FloorMap *map, Vector3 pos, float fx, float fz, int carried)
{
    if (slot < 0 || slot >= INV_SLOTS || inv->slots[slot].item == ITEM_NONE) return BAGDROP_NOTHING;
    const ItemId item = inv->slots[slot].item;
    const int count = inv->slots[slot].count;
    if (pos.y > BAG_DROP_MAX_HEIGHT) return BAGDROP_STAIRS;
    if (!PickupPool_Drop(pool, map, pos, fx, fz, BagRules_PickupForItem(item), HoldsSomething(item) ? carried : count)) return BAGDROP_NO_ROOM;
    Inventory_RemoveAt(inv, slot, count);
    return BAGDROP_DONE;
}
