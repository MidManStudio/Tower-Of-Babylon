// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/inventory.md, section "bag_rules_headless.c"
// ============================================================================
// Checks the rules single play and a session share (inventory/bag_rules.h) with no game around them: what an item does when it is used, which item a thing on the
// floor is (and back), the reserve of rounds a reload draws on, walking over ammo boxes, picking up, and putting down. Inside a macro so mray's build, which compiles
// every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DBAG_RULES_HEADLESS_TEST -Isrc -Iraylib/src tests/bag_rules_headless.c src/inventory/bag_rules.c src/inventory/item_types.c src/inventory/item_load.c src/inventory/inventory.c src/weapons/weapons.c src/weapons/pickups.c src/config/game_config.c src/config/config_baked.c src/config/mdix_doc.c src/config/mdix_web.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/flashlight/flashlight.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c src/dungeon/dungeon_raycast.c src/dungeon/stair_collision.c -lm -o bag_rules_headless
// Run:
//   ./bag_rules_headless
#ifdef BAG_RULES_HEADLESS_TEST

#include <stdio.h>
#include <string.h>

#include "config/game_config.h"
#include "dungeon/dungeon_generator.h"
#include "dungeon/dungeon_types.h"
#include "inventory/bag_rules.h"

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

static FloorMap g_map;
static Pickup Box(PickupKind kind, int count, Vector3 at) { return (Pickup){ .active = true, .kind = kind, .count = count, .pos = at }; }

int main(void)
{
    Items_Register();                 // the numbers of every item are items.mdix: load them the way the game does
    GameConfig_LoadBaked();
    GenerateFloorMap(&g_map, 1, 2026u);
    const Vector3 at = { g_map.startX, 0.0f, g_map.startZ };

    printf("what an item does when it is used (the data decides)\n");
    {
        Check(BagRules_Use(ITEM_FLASHLIGHT) == BAGUSE_TORCH && BagRules_Use(ITEM_BATTERY) == BAGUSE_BATTERY, "the flashlight is toggled and a battery is loaded");
        Check(BagRules_Use(ITEM_STIM) == BAGUSE_TIMED && Item_EffectSecs(ITEM_STIM) > 0.0f, "a stim shot is a timed one: it has seconds of effect");
        Check(BagRules_Use(ITEM_MEDKIT) == BAGUSE_HEAL && Item_EffectSecs(ITEM_MEDKIT) == 0.0f && Item_HealAmount(ITEM_MEDKIT) > 0.0f, "a medkit is an instant one: no seconds, a heal");
        Check(BagRules_Use(Item_ForAmmo(AMMO_PISTOL)) == BAGUSE_NONE && BagRules_Use(ITEM_NONE) == BAGUSE_NONE && BagRules_Use(Item_ForWeapon(WEAPON_PISTOL)) == BAGUSE_NONE, "rounds, a weapon and nothing do nothing when used");
        Check(BagRules_Use((ItemId)200) == BAGUSE_NONE, "an id that is no item does nothing");
    }

    printf("the thing on the floor and the item in the bag\n");
    {
        const PickupKind kinds[] = { PICKUP_PIPE, PICKUP_PISTOL, PICKUP_SHOTGUN, PICKUP_RIFLE, PICKUP_AMMO, PICKUP_SHELLS, PICKUP_RIFLE_AMMO, PICKUP_MEDKIT, PICKUP_FLASHLIGHT, PICKUP_BATTERY, PICKUP_STIM };
        int roundTrip = 1;
        for (int i = 0; i < (int)(sizeof kinds / sizeof kinds[0]); ++i) {
            const ItemId it = BagRules_ItemForPickup(kinds[i]);
            if (it == ITEM_NONE || BagRules_PickupForItem(it) != kinds[i]) roundTrip = 0;
        }
        Check(roundTrip, "every kind of pickup is an item, and that item puts the same kind back on the floor");
        Check(BagRules_ItemForPickup(PICKUP_MEDKIT) == ITEM_MEDKIT && BagRules_ItemForPickup(PICKUP_STIM) == ITEM_STIM && BagRules_ItemForPickup(PICKUP_FLASHLIGHT) == ITEM_FLASHLIGHT && BagRules_ItemForPickup(PICKUP_BATTERY) == ITEM_BATTERY, "the four bag things");
        Check(BagRules_ItemForPickup(PICKUP_SHELLS) == Item_ForAmmo(AMMO_SHELLS) && BagRules_ItemForPickup(PICKUP_RIFLE_AMMO) == Item_ForAmmo(AMMO_RIFLE) && BagRules_ItemForPickup(PICKUP_AMMO) == Item_ForAmmo(AMMO_PISTOL), "a box of each kind of rounds is that kind's item");
        Check(BagRules_ItemForPickup(PICKUP_SHOTGUN) == Item_ForWeapon(WEAPON_SHOTGUN) && BagRules_ItemForPickup(PICKUP_PIPE) == Item_ForWeapon(WEAPON_PIPE), "a weapon is its own item");
    }

    printf("finding things in the bag\n");
    {
        Inventory inv; Inventory_Init(&inv);
        inv.slots[2] = (InvSlot){ .item = ITEM_STIM, .count = 1 }; inv.slots[5] = (InvSlot){ .item = ITEM_STIM, .count = 3 }; inv.slots[7] = (InvSlot){ .item = ITEM_MEDKIT, .count = 2 };
        Check(BagRules_FirstSlot(&inv, ITEM_STIM) == 2 && BagRules_FirstSlot(&inv, ITEM_MEDKIT) == 7, "the first slot that holds the item");
        inv.slots[2].count = 0;
        Check(BagRules_FirstSlot(&inv, ITEM_STIM) == 5, "a slot with none in it does not count");
        Check(BagRules_FirstSlot(&inv, ITEM_BATTERY) == -1 && BagRules_FirstSlot(&inv, ITEM_NONE) == -1 && BagRules_FirstSlot(&inv, (ItemId)200) == -1 && BagRules_FirstSlot(&inv, (ItemId)-1) == -1, "an item that is not there, nothing, and ids that are no item: -1");
        inv.slots[11] = (InvSlot){ .item = ITEM_BATTERY, .count = 4 };
        Check(BagRules_FirstSlot(&inv, ITEM_BATTERY) == 11, "the last slot is looked at too");
    }

    printf("the reserve a reload draws on\n");
    {
        Inventory inv; Inventory_Init(&inv);
        const ItemId pistolAmmo = Item_ForAmmo(AMMO_PISTOL);
        Inventory_Add(&inv, pistolAmmo, 150);
        Inventory_Add(&inv, Item_ForAmmo(AMMO_SHELLS), 12);
        Check(BagRules_Reserve(&inv, WEAPON_PISTOL) == 150, "the reserve of a pistol is all the pistol rounds, over every stack that holds them");
        Check(BagRules_Reserve(&inv, WEAPON_SHOTGUN) == 12, "and of the shotgun, its own kind");
        Check(BagRules_Reserve(&inv, WEAPON_HANDS) == 0 && BagRules_Reserve(&inv, WEAPON_PIPE) == 0, "the hands and the pipe use no rounds");
        BagRules_Spend(&inv, WEAPON_PISTOL, 150, 142);
        Check(Inventory_Count(&inv, pistolAmmo) == 142 && Inventory_Count(&inv, Item_ForAmmo(AMMO_SHELLS)) == 12, "what a reload took leaves the bag, of that kind only");
        BagRules_Spend(&inv, WEAPON_PISTOL, 142, 22);
        Check(Inventory_Count(&inv, pistolAmmo) == 22, "even when it takes from more than one stack");
        BagRules_Spend(&inv, WEAPON_PISTOL, 22, 22);
        BagRules_Spend(&inv, WEAPON_PISTOL, 22, 30);
        Check(Inventory_Count(&inv, pistolAmmo) == 22, "nothing taken is nothing, and a reserve that grew takes nothing out");
        BagRules_Spend(&inv, WEAPON_HANDS, 22, 0);
        BagRules_Spend(&inv, WEAPON_PIPE, 22, 0);
        Check(Inventory_Count(&inv, pistolAmmo) == 22, "the hands and the pipe spend nothing");
    }

    printf("walking over ammo boxes\n");
    {
        Inventory inv; Inventory_Init(&inv);
        PickupPool pool; PickupPool_Clear(&pool);
        const float in = AMMO_AUTO_REACH - 0.05f, out = AMMO_AUTO_REACH + 0.05f;
        pool.p[0] = Box(PICKUP_AMMO, 8, (Vector3){ at.x + in, 0.0f, at.z });
        pool.p[1] = Box(PICKUP_SHELLS, 6, (Vector3){ at.x, 0.0f, at.z - in });
        pool.p[2] = Box(PICKUP_RIFLE_AMMO, 20, (Vector3){ at.x + out, 0.0f, at.z });
        pool.p[3] = Box(PICKUP_MEDKIT, 1, (Vector3){ at.x, 0.0f, at.z });
        pool.p[4] = Box(PICKUP_AMMO, 5, (Vector3){ at.x, 0.0f, at.z + 0.2f }); pool.p[4].ignoreT = 1.5f;
        pool.p[5] = Box(PICKUP_SHELLS, 9, (Vector3){ at.x, 0.0f, at.z + out });
        ItemId blocked = ITEM_STIM;
        const int took = BagRules_CollectAmmo(&inv, &pool, at, &blocked);
        Check(took == 14 && blocked == ITEM_NONE, "boxes within reach are taken and the rounds counted (a pistol box and a shells box)");
        Check(Inventory_Count(&inv, Item_ForAmmo(AMMO_PISTOL)) == 8 && Inventory_Count(&inv, Item_ForAmmo(AMMO_SHELLS)) == 6, "each into its own kind");
        Check(!pool.p[0].active && !pool.p[1].active, "the boxes taken are gone");
        Check(pool.p[2].active && Inventory_Count(&inv, Item_ForAmmo(AMMO_RIFLE)) == 0, "one just past the reach stays");
        Check(pool.p[5].active && Inventory_Count(&inv, Item_ForAmmo(AMMO_SHELLS)) == 6, "whichever way it lies from the player (along x or along z)");
        Check(pool.p[3].active && Inventory_Count(&inv, ITEM_MEDKIT) == 0, "a medkit is not walked over: it needs USE");
        Check(pool.p[4].active && pool.p[4].count == 5, "a box that was just put down is not taken until its time is up");
        pool.p[4].ignoreT = 0.0f;
        Check(BagRules_CollectAmmo(&inv, &pool, at, NULL) == 5 && !pool.p[4].active, "and then it is (and the blocked answer can be left out)");

        // a bag with no room: every box stays, whole, and the first kind refused is named; other kinds that do fit are still taken
        Inventory_Init(&inv);
        Inventory_Add(&inv, Item_ForAmmo(AMMO_PISTOL), 99);
        for (int k = 1; k < INV_SLOTS - 1; ++k) inv.slots[k] = (InvSlot){ .item = ITEM_BATTERY, .count = 6 };
        PickupPool_Clear(&pool);
        pool.p[0] = Box(PICKUP_RIFLE_AMMO, 20, (Vector3){ at.x - 0.3f, 0.0f, at.z });
        pool.p[1] = Box(PICKUP_AMMO, 8, (Vector3){ at.x + 0.3f, 0.0f, at.z });
        pool.p[2] = Box(PICKUP_SHELLS, 6, (Vector3){ at.x, 0.0f, at.z + 0.3f });
        blocked = ITEM_NONE;
        const int took2 = BagRules_CollectAmmo(&inv, &pool, at, &blocked);
        Check(took2 == 20 && !pool.p[0].active && pool.p[1].active && pool.p[1].count == 8 && pool.p[2].active && pool.p[2].count == 6 && blocked == Item_ForAmmo(AMMO_PISTOL), "with one slot left the first box takes it (even a kind other than a full stack's); the others stay whole, and the first refused is named");
        Check(Inventory_Count(&inv, Item_ForAmmo(AMMO_PISTOL)) == 99 && Inventory_UsedSlots(&inv) == INV_SLOTS, "(and the bag is as full as it can be)");
        Check(BagRules_CollectAmmo(&inv, &pool, at, &blocked) == 0 && blocked == Item_ForAmmo(AMMO_PISTOL) && pool.p[1].count == 8 && pool.p[2].count == 6, "a full bag takes nothing and a box is never cut");
    }

    printf("walking over ammo boxes: one that does not fit does not stop the ones after it\n");
    {
        Inventory inv; Inventory_Init(&inv);
        inv.slots[0] = (InvSlot){ .item = Item_ForAmmo(AMMO_PISTOL), .count = 50 };
        for (int k = 1; k < INV_SLOTS; ++k) inv.slots[k] = (InvSlot){ .item = ITEM_BATTERY, .count = 6 };       // no free slot at all: only the pistol stack has room (49)
        PickupPool pool; PickupPool_Clear(&pool);
        pool.p[0] = Box(PICKUP_SHELLS, 6, (Vector3){ at.x + 0.3f, 0.0f, at.z });
        pool.p[1] = Box(PICKUP_AMMO, 10, (Vector3){ at.x - 0.3f, 0.0f, at.z });
        ItemId blocked = ITEM_NONE;
        const int took = BagRules_CollectAmmo(&inv, &pool, at, &blocked);
        Check(took == 10 && pool.p[0].active && !pool.p[1].active && Inventory_Count(&inv, Item_ForAmmo(AMMO_PISTOL)) == 60 && blocked == Item_ForAmmo(AMMO_SHELLS), "a box with no room (shells) stays and is named, and the pistol box after it still tops up its stack");
    }

    printf("USE on something that goes in the bag\n");
    {
        Inventory inv; Inventory_Init(&inv);
        PickupPool pool; PickupPool_Clear(&pool);
        pool.p[3] = Box(PICKUP_MEDKIT, 1, at);
        pool.p[4] = Box(PICKUP_FLASHLIGHT, 90, at);
        ItemId item = ITEM_NONE; int count = 0;
        Check(BagRules_Take(&inv, &pool, 3, &item, &count) && item == ITEM_MEDKIT && count == 1 && !pool.p[3].active && Inventory_Count(&inv, ITEM_MEDKIT) == 1, "a medkit goes in the bag and off the floor");
        Check(BagRules_Take(&inv, &pool, 4, &item, &count) && item == ITEM_FLASHLIGHT && count == 90 && Inventory_Count(&inv, ITEM_FLASHLIGHT) == 1, "a flashlight is one item, and the count it held (seconds of charge) is given back to the caller");
        Check(!BagRules_Take(&inv, &pool, 3, &item, &count) && item == ITEM_NONE && count == 0, "a thing that is gone is not taken, and nothing is named");
        Check(!BagRules_Take(&inv, &pool, -1, &item, &count) && !BagRules_Take(&inv, &pool, MAX_PICKUPS, &item, &count), "and an index that is no place on the floor");
        for (int k = 0; k < INV_SLOTS; ++k) if (inv.slots[k].item == ITEM_NONE) inv.slots[k] = (InvSlot){ .item = ITEM_BATTERY, .count = 6 };
        pool.p[5] = Box(PICKUP_STIM, 1, at);
        pool.p[6] = Box(PICKUP_FLASHLIGHT, 60, at);
        Check(!BagRules_Take(&inv, &pool, 5, &item, &count) && item == ITEM_STIM && pool.p[5].active && Inventory_Count(&inv, ITEM_STIM) == 0, "a full bag keeps it on the floor, and the item is still named for the message");
        Check(!BagRules_Take(&inv, &pool, 6, &item, &count) && item == ITEM_FLASHLIGHT && count == 60 && pool.p[6].active, "(a flashlight too)");
        Inventory_RemoveAt(&inv, 5, 6);
        Check(BagRules_Take(&inv, &pool, 5, &item, &count) && Inventory_Count(&inv, ITEM_STIM) == 1, "and with one slot free it goes in");
    }

    printf("a gun in the bag is one item and holds its rounds\n");
    {
        Inventory inv; Inventory_Init(&inv);
        PickupPool pool; PickupPool_Clear(&pool);
        pool.p[0] = Box(PICKUP_PISTOL, 9, at);
        pool.p[1] = Box(PICKUP_PIPE, 1, at);
        ItemId item = ITEM_NONE; int count = 0;
        Check(BagRules_Take(&inv, &pool, 0, &item, &count) && item == Item_ForWeapon(WEAPON_PISTOL) && count == 9 && Inventory_Count(&inv, item) == 1, "a pistol with 9 rounds in it goes in as ONE pistol (a stack of 1), and the 9 are given back to the caller");
        Check(BagRules_Take(&inv, &pool, 0, &item, &count) == false, "(and it is gone from the floor)");
        Check(BagRules_Take(&inv, &pool, 1, &item, &count) && item == Item_ForWeapon(WEAPON_PIPE) && Inventory_Count(&inv, item) == 1, "so does the pipe");
        PickupPool_Clear(&pool);
        const int slot = BagRules_FirstSlot(&inv, Item_ForWeapon(WEAPON_PISTOL));
        Check(BagRules_Drop(&inv, slot, &pool, &g_map, at, 1.0f, 0.0f, 5) == BAGDROP_DONE, "put down with 5 rounds left in it");
        int pk = -1; for (int i = 0; i < MAX_PICKUPS; ++i) if (pool.p[i].active && pool.p[i].kind == PICKUP_PISTOL) pk = i;
        Check(pk >= 0 && pool.p[pk].count == 5, "the pistol on the floor holds the 5, not its stack of 1");
        Check(BagRules_Take(&inv, &pool, pk, &item, &count) && count == 5 && Inventory_Count(&inv, item) == 1, "and picked up again it gives the 5 back");
    }

    printf("DROP: a slot onto the floor\n");
    {
        Inventory inv; Inventory_Init(&inv);
        PickupPool pool; PickupPool_Clear(&pool);
        inv.slots[3] = (InvSlot){ .item = ITEM_MEDKIT, .count = 3 }; inv.slots[6] = (InvSlot){ .item = ITEM_FLASHLIGHT, .count = 1 };
        Check(BagRules_Drop(&inv, 3, &pool, &g_map, at, 1.0f, 0.0f, 77) == BAGDROP_DONE && inv.slots[3].item == ITEM_NONE && PickupPool_Count(&pool) == 1, "a slot's whole stack goes down, and the slot is empty");
        int at0 = -1; for (int i = 0; i < MAX_PICKUPS; ++i) if (pool.p[i].active) at0 = i;
        Check(at0 >= 0 && pool.p[at0].kind == PICKUP_MEDKIT && pool.p[at0].count == 3, "as the same kind, with the whole count");
        Check(BagRules_Drop(&inv, 6, &pool, &g_map, at, 1.0f, 0.0f, 77) == BAGDROP_DONE, "a flashlight goes down too");
        int fl = -1; for (int i = 0; i < MAX_PICKUPS; ++i) if (pool.p[i].active && pool.p[i].kind == PICKUP_FLASHLIGHT) fl = i;
        Check(fl >= 0 && pool.p[fl].count == 77, "holding its charge, not its stack of 1");
        Check(BagRules_Drop(&inv, 3, &pool, &g_map, at, 1.0f, 0.0f, 0) == BAGDROP_NOTHING && BagRules_Drop(&inv, -1, &pool, &g_map, at, 1.0f, 0.0f, 0) == BAGDROP_NOTHING && BagRules_Drop(&inv, INV_SLOTS, &pool, &g_map, at, 1.0f, 0.0f, 0) == BAGDROP_NOTHING && PickupPool_Count(&pool) == 2, "an empty slot, and slots that do not exist, put nothing down");
        inv.slots[0] = (InvSlot){ .item = ITEM_BATTERY, .count = 2 };
        Vector3 up = at; up.y = BAG_DROP_MAX_HEIGHT + 0.01f;
        Check(BagRules_Drop(&inv, 0, &pool, &g_map, up, 1.0f, 0.0f, 0) == BAGDROP_STAIRS && inv.slots[0].item == ITEM_BATTERY && PickupPool_Count(&pool) == 2, "not from up the stairs");
        up.y = BAG_DROP_MAX_HEIGHT - 0.01f;
        Check(BagRules_Drop(&inv, 0, &pool, &g_map, up, 1.0f, 0.0f, 0) == BAGDROP_DONE, "but from the foot of them");
        inv.slots[1] = (InvSlot){ .item = ITEM_STIM, .count = 2 };
        for (int i = 0; i < MAX_PICKUPS; ++i) if (!pool.p[i].active) pool.p[i] = Box(PICKUP_AMMO, 1, (Vector3){ at.x + 40.0f, 0.0f, at.z });
        Check(BagRules_Drop(&inv, 1, &pool, &g_map, at, 1.0f, 0.0f, 0) == BAGDROP_NO_ROOM && inv.slots[1].item == ITEM_STIM && inv.slots[1].count == 2, "a floor with no room for one more keeps it in the bag");
    }

    printf("\n%s (%d failures)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures);
    return g_failures ? 1 : 0;
}

#endif // BAG_RULES_HEADLESS_TEST
