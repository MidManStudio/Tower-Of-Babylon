// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/flashlight.md, section "torch_rules.h and torch_rules.c"
// ============================================================================
#ifndef TORCH_RULES_H
#define TORCH_RULES_H

#include <stdbool.h>

#include "inventory.h"
#include "../flashlight/flashlight.h"

// What the flashlight switch and a battery do, the ONE place both games ask: single play (sim/game_sim.c) and a session (net/net_server.c, one torch per player). Pure rules
// over a player's bag and a Flashlight: who may switch it, what a flat one does, and a battery going in. The messages and the sounds are the callers'.

typedef enum {
    TORCH_NOTHING = 0,        // nothing happened: there is no flashlight in the bag, or the player is not up, or no battery to load
    TORCH_SWITCHED,           // switched on or off (the torch says which)
    TORCH_FLAT_NO_BATTERY,    // it is flat and there is no battery in the bag
    TORCH_LOADED,             // a battery went in (and was taken out of the bag); `added` is the seconds it gave. A flat light comes on with it
    TORCH_FULL,               // it holds more than the capacity less half a battery: refused, nothing changed (a battery is never half wasted)
    TORCH_NO_FLASHLIGHT       // a battery, and no flashlight to put it in
} TorchResult;

// Loads one battery from the bag (TORCH_LOADED, TORCH_FULL, TORCH_NO_FLASHLIGHT, or TORCH_NOTHING with no battery in the bag). `added` (may be NULL) gets the seconds.
TorchResult TorchRules_LoadBattery(Inventory *inv, Flashlight *torch, float *added);
// The switch (the LIGHT button, or USE on the flashlight in the inventory screen). A flat light with a battery in the bag loads it (TORCH_LOADED), without one stays off.
TorchResult TorchRules_Toggle(Inventory *inv, Flashlight *torch, bool alive, float *added);

#endif
