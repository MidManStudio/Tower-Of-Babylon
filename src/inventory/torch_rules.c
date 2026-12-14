// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/flashlight.md, section "torch_rules.h and torch_rules.c"
// ============================================================================
#include "torch_rules.h"

#include <stddef.h>

TorchResult TorchRules_LoadBattery(Inventory *inv, Flashlight *torch, float *added)
{
    if (added) *added = 0.0f;
    if (!Inventory_Has(inv, ITEM_FLASHLIGHT)) return TORCH_NO_FLASHLIGHT;
    if (!Inventory_Has(inv, ITEM_BATTERY)) return TORCH_NOTHING;
    const float gave = Flashlight_AddBattery(torch);
    if (gave <= 0.0f) return TORCH_FULL;
    Inventory_Remove(inv, ITEM_BATTERY, 1);
    if (added) *added = gave;
    return TORCH_LOADED;
}

TorchResult TorchRules_Toggle(Inventory *inv, Flashlight *torch, bool alive, float *added)
{
    if (added) *added = 0.0f;
    if (!Inventory_Has(inv, ITEM_FLASHLIGHT) || !alive) return TORCH_NOTHING;
    if (!torch->on && torch->charge <= 0.0f) {
        if (Inventory_Has(inv, ITEM_BATTERY)) return TorchRules_LoadBattery(inv, torch, added);     // loading into a flat light also switches it on
        return TORCH_FLAT_NO_BATTERY;
    }
    Flashlight_Toggle(torch);
    return TORCH_SWITCHED;
}
