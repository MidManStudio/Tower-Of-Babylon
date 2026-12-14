// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/flashlight.md, section "torch_rules_headless.c"
// ============================================================================
// Checks the flashlight switch and the battery with no game around them (inventory/torch_rules.h), the rules single play and a session share. Inside a macro so mray's
// build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DTORCH_RULES_HEADLESS_TEST -Isrc -Iraylib/src tests/torch_rules_headless.c src/inventory/torch_rules.c src/inventory/item_types.c src/inventory/item_load.c src/inventory/inventory.c src/weapons/weapons.c src/config/game_config.c src/config/config_baked.c src/config/mdix_doc.c src/config/mdix_web.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/flashlight/flashlight.c -lm -o torch_rules_headless
// Run:
//   ./torch_rules_headless
#ifdef TORCH_RULES_HEADLESS_TEST

#include <stdio.h>

#include "config/game_config.h"
#include "inventory/torch_rules.h"

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

int main(void)
{
    Items_Register();
    GameConfig_LoadBaked();
    const float cap = Flashlight_Config()->capacitySecs, bat = Flashlight_Config()->batterySecs;

    printf("the switch\n");
    {
        Inventory inv; Inventory_Init(&inv);
        Flashlight t; Flashlight_Init(&t);
        float added = -1.0f;
        Check(TorchRules_Toggle(&inv, &t, true, &added) == TORCH_NOTHING && !t.on && added == 0.0f, "with no flashlight in the bag the switch does nothing");
        Inventory_Add(&inv, ITEM_FLASHLIGHT, 1);
        Flashlight_Give(&t, 30.0f);
        Check(TorchRules_Toggle(&inv, &t, false, &added) == TORCH_NOTHING && !t.on, "and not for a player who is not up");
        Check(TorchRules_Toggle(&inv, &t, true, &added) == TORCH_SWITCHED && t.on, "with one it switches on");
        Check(TorchRules_Toggle(&inv, &t, true, &added) == TORCH_SWITCHED && !t.on, "and off");
        t.on = true;
        Check(TorchRules_Toggle(&inv, &t, false, NULL) == TORCH_NOTHING && t.on, "(it is not switched off for a player who is not up either: the caller does that)");
        t.on = false; t.charge = 0.0f;
        Check(TorchRules_Toggle(&inv, &t, true, &added) == TORCH_FLAT_NO_BATTERY && !t.on, "a flat light with no battery stays off, and says why");
        Inventory_Add(&inv, ITEM_BATTERY, 2);
        Check(TorchRules_Toggle(&inv, &t, true, &added) == TORCH_LOADED && t.on && added == bat && t.charge == bat && Inventory_Count(&inv, ITEM_BATTERY) == 1, "a flat light with a battery loads it, and comes on");
        t.on = false; t.charge = 0.0f; Flashlight_Toggle(&t);
        Check(!t.on, "(a flat light cannot be switched on by the light itself)");
        t.on = true; t.charge = 0.0f;
        Check(TorchRules_Toggle(&inv, &t, true, &added) == TORCH_SWITCHED && !t.on, "a light that is on is switched off whatever its charge (the flat rule is for one that is off)");
    }

    printf("a battery\n");
    {
        Inventory inv; Inventory_Init(&inv);
        Flashlight t; Flashlight_Init(&t);
        float added = -1.0f;
        Inventory_Add(&inv, ITEM_BATTERY, 1);
        Check(TorchRules_LoadBattery(&inv, &t, &added) == TORCH_NO_FLASHLIGHT && Inventory_Count(&inv, ITEM_BATTERY) == 1 && added == 0.0f, "a battery with no flashlight to put it in is kept");
        Inventory_Add(&inv, ITEM_FLASHLIGHT, 1);
        t.charge = 20.0f;
        Check(TorchRules_LoadBattery(&inv, &t, &added) == TORCH_LOADED && added == bat && t.charge == 20.0f + bat && Inventory_Count(&inv, ITEM_BATTERY) == 0, "with one it goes in whole (+battery_secs) and is used up");
        Check(TorchRules_LoadBattery(&inv, &t, &added) == TORCH_NOTHING && added == 0.0f, "none in the bag: nothing");
        Inventory_Add(&inv, ITEM_BATTERY, 1);
        t.charge = cap;
        Check(TorchRules_LoadBattery(&inv, &t, &added) == TORCH_FULL && Inventory_Count(&inv, ITEM_BATTERY) == 1 && t.charge == cap && added == 0.0f, "a full light takes none, and the battery is kept");
        t.charge = cap - bat * 0.5f + 0.5f;
        Check(TorchRules_LoadBattery(&inv, &t, &added) == TORCH_FULL && Inventory_Count(&inv, ITEM_BATTERY) == 1 && added == 0.0f, "one that is above capacity minus half a battery is refused (a battery is never half wasted)");
        t.charge = cap - bat * 0.5f;
        Check(TorchRules_LoadBattery(&inv, &t, &added) == TORCH_LOADED && added == bat * 0.5f && t.charge == cap && Inventory_Count(&inv, ITEM_BATTERY) == 0, "at exactly that it takes it, and is filled to the capacity, no further");
        t.on = false;
    }

    printf("\n%s (%d failures)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures);
    return g_failures ? 1 : 0;
}

#endif // TORCH_RULES_HEADLESS_TEST
