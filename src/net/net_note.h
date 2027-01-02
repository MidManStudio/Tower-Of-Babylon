// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net.md, section "net_note.h"
// ============================================================================
#ifndef NET_NOTE_H
#define NET_NOTE_H

#include <stdbool.h>
#include <stdio.h>

#include "../inventory/item_types.h"

// A note: something that happened to ONE player, sent as its number and one small argument (NetFloorEvent kind 2). The words and the sound are
// made by that player's own screen, so nothing but the trigger travels. The words are single play's (sim/game_sim.c).
typedef enum {
    NOTE_NONE = 0,
    NOTE_INV_FULL, NOTE_USED /* item */, NOTE_STILL_WORKING /* item */, NOTE_EXTRA_FULL,
    NOTE_DROPPED /* item */, NOTE_CANNOT_DROP, NOTE_NO_ROOM,
    NOTE_GOT_FLASHLIGHT, NOTE_NO_FLASHLIGHT, NOTE_TORCH_FULL, NOTE_TORCH_FLAT, NOTE_BATTERY_LOADED /* seconds */, NOTE_TORCH_LOW,
    NOTE_TORCH_DIED /* 1: a battery is carried */,
    NOTE_BROKE /* item */, NOTE_PORTAL_LOCKED,
    NOTE_MAG_FULL, NOTE_NO_AMMO, NOTE_TIRED_SLIDE, NOTE_TIRED_DIVE,      // a screen works these out itself: never sent
    NOTE_COUNT
} NetNote;

// The words of a note. False (and an empty string) for a number this build does not know.
static inline bool NetNote_Text(int note, int arg, char *out, size_t cap)
{
    static const char *const plain[NOTE_COUNT] = {
        [NOTE_INV_FULL] = "INVENTORY FULL", [NOTE_EXTRA_FULL] = "EXTRA HEALTH IS FULL", [NOTE_CANNOT_DROP] = "CANNOT DROP HERE", [NOTE_NO_ROOM] = "NO ROOM TO DROP",
        [NOTE_GOT_FLASHLIGHT] = "FLASHLIGHT. TAP LIGHT, OR PRESS L", [NOTE_NO_FLASHLIGHT] = "NO FLASHLIGHT TO LOAD IT INTO", [NOTE_TORCH_FULL] = "FLASHLIGHT IS FULL",
        [NOTE_TORCH_FLAT] = "FLASHLIGHT IS FLAT. NO BATTERY", [NOTE_TORCH_LOW] = "THE FLASHLIGHT IS FAILING", [NOTE_PORTAL_LOCKED] = "THE PORTAL IS LOCKED. DO THE TERMINAL",
        [NOTE_MAG_FULL] = "MAGAZINE FULL", [NOTE_NO_AMMO] = "NO SPARE AMMO", [NOTE_TIRED_SLIDE] = "TOO TIRED TO SLIDE", [NOTE_TIRED_DIVE] = "TOO TIRED TO DIVE",
    };
    if (cap == 0) return false;
    out[0] = 0;
    const bool item = arg > ITEM_NONE && arg < ITEM_COUNT;
    switch (note) {
        case NOTE_USED:           if (item) snprintf(out, cap, "USED %s", Item_Name((ItemId)arg)); break;
        case NOTE_STILL_WORKING:  if (item) snprintf(out, cap, "%s IS STILL WORKING", Item_Name((ItemId)arg)); break;
        case NOTE_DROPPED:        if (item) snprintf(out, cap, "DROPPED %s", Item_Name((ItemId)arg)); break;
        case NOTE_BROKE:          if (item) snprintf(out, cap, "%s BROKE", Item_Name((ItemId)arg)); break;
        case NOTE_BATTERY_LOADED: snprintf(out, cap, "BATTERY LOADED   +%d SECONDS", arg); break;
        case NOTE_TORCH_DIED:     snprintf(out, cap, "%s", arg ? "FLASHLIGHT DIED. TAP LIGHT FOR A NEW BATTERY" : "FLASHLIGHT DIED"); break;
        default:                  if (note > NOTE_NONE && note < NOTE_COUNT && plain[note]) snprintf(out, cap, "%s", plain[note]); break;
    }
    return out[0] != 0;
}

#endif
