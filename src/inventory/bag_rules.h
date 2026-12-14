// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/inventory.md, section "bag_rules.h and bag_rules.c"
// ============================================================================
#ifndef BAG_RULES_H
#define BAG_RULES_H

#include <stdbool.h>

#include "inventory.h"
#include "../weapons/pickups.h"

// What the bag does with the world, the ONE place both games ask: single play (sim/game_sim.c, over the game's own pickup pool) and a session (net/net_server.c, over the
// server's pool and each player's bag). Pure rules over an Inventory and a PickupPool: what an item does when it is used, which item a thing on the floor is, how the
// reserve of rounds is read and spent, and picking up and putting down.

// What using an item does. Which one a consumable is comes from its row in items.mdix: effect_secs above 0 makes it a timed one (a stim shot), otherwise a heal makes it
// an instant one (a medkit).
typedef enum { BAGUSE_NONE = 0, BAGUSE_TORCH, BAGUSE_BATTERY, BAGUSE_TIMED, BAGUSE_HEAL } BagUse;
BagUse     BagRules_Use(ItemId item);

ItemId     BagRules_ItemForPickup(PickupKind kind);
PickupKind BagRules_PickupForItem(ItemId item);
int        BagRules_FirstSlot(const Inventory *inv, ItemId item);        // the first slot that holds it, or -1

// The reserve a reload draws on: every round in the bag of the kind `held` uses (0 for the hands and the pipe).
int        BagRules_Reserve(const Inventory *inv, WeaponId held);
// What the weapon took out of the reserve (`before` and `after` are Arsenal.ammo around the update) leaves the bag.
void       BagRules_Spend(Inventory *inv, WeaponId held, int before, int after);

// Walking over ammo boxes: every box within AMMO_AUTO_REACH of `pos` (and not one that was just dropped) goes into the bag when the WHOLE box fits; one that does not stays
// where it is, and the first such kind is written to `blocked` (ITEM_NONE when none was refused; may be NULL). Returns the rounds taken.
int        BagRules_CollectAmmo(Inventory *inv, PickupPool *pool, Vector3 pos, ItemId *blocked);

// USE on floor thing `i`: into the bag when the whole of it fits (a flashlight or a gun is one item: its pickup count is what it holds, the seconds of charge or the rounds in
// it, and is given back to the caller). Writes what it was and the count the floor held. False, with nothing changed, when it does not fit (the item is still written,
// for the message) or `i` is not there.
bool       BagRules_Take(Inventory *inv, PickupPool *pool, int i, ItemId *item, int *count);

// DROP: everything in `slot` onto the floor in front of the player, along (fx, fz). Pickups lie on the ground floor, so not from up the stairs. A flashlight or a gun puts
// `carried` in its pickup instead of its stack of 1: its charge in seconds, or the rounds in the gun (they stay with it: picking it up gives them back).
typedef enum { BAGDROP_DONE = 0, BAGDROP_NOTHING, BAGDROP_STAIRS, BAGDROP_NO_ROOM } BagDrop;
#define BAG_DROP_MAX_HEIGHT 0.3f
BagDrop    BagRules_Drop(Inventory *inv, int slot, PickupPool *pool, const FloorMap *map, Vector3 pos, float fx, float fz, int carried);

#endif
