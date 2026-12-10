// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/quick_use.md
// ============================================================================
#ifndef QUICK_USE_H
#define QUICK_USE_H

#include <stdbool.h>

#include "item_types.h"

// The heal button of the HUD (docs/quick_use.md): ONE button that is always there and uses the healing item that is selected, a medkit or a stim shot; when both are
// carried a small swap icon beside it changes which one it is, instantly. This is the ONE place that decides what the button says and does, from plain values, so single
// play (the GameSim's inventory) and a session (the server's bag, as the snapshot tells the client) answer the same way: the HUD draws from the view, the touch controls ask
// it, and the press becomes "use this item" (lobby/touch_view.h taught the lesson: a button that is drawn is a button that works).
typedef struct { ItemId selected; } QuickUse;          // what the button uses now: ITEM_MEDKIT or ITEM_STIM; the only state, and it belongs to the screen

typedef struct {
    ItemId item;                    // the selected one: what a press uses
    int    count;                   // how many of it are carried, 0 to 99
    bool   usable;                  // a press would use one: some are carried and the player can act
    bool   canSwap;                 // BOTH kinds are carried: the swap icon exists
    ItemId other;                   // what a swap would select (drawn on the icon)
    bool   useful;                  // using one now would do something (a medkit: health is not full; a stim shot: none is working): false is drawn dim
    bool   busy;                    // the selected item is a stim shot that is working: dim, with its time running out
} QuickUseView;

void QuickUse_Init(QuickUse *q);                                              // selects the medkit
// Changes which one is selected when both are carried (true); nothing otherwise (false).
bool QuickUse_Swap(QuickUse *q, int medkits, int stims);
// Fills `v` and tidies the selection: a selected kind that is all used up gives way to the other one when it is carried. `canAct`: alive, with the inventory closed and nothing
// locking the controls. `healthFull`: nothing a medkit would give is missing. `stimWorking`: a stim shot is working now.
void QuickUse_Fill(QuickUse *q, QuickUseView *v, bool canAct, int medkits, int stims, bool healthFull, bool stimWorking);

#endif
