// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/quick_use.md
// ============================================================================
#ifndef QUICK_USE_H
#define QUICK_USE_H

#include <stdbool.h>

// The quick-use buttons of the HUD (docs/quick_use.md): when a medkit or a stim shot is carried, a button to use one, without opening the inventory. This is the ONE
// place that decides which of them are on the screen and what they say, from plain values, so single play (the GameSim's inventory) and a session (the server's bag,
// as the snapshot tells the client) answer the same way: the HUD draws from it and the touch controls ask it, as they do of lobby/touch_view.h.
typedef struct {
    bool medShown, stimShown;       // the button exists (an item is carried and the player can act)
    int  medCount, stimCount;       // how many are carried, 0 to 99 (the button says it)
    bool medUseful;                 // using a medkit now would do something (health or extra health is not already full): a button for a medkit that is not needed is drawn dim, not hidden
    bool stimBusy;                  // a stim shot is working: a second is refused until it is over (drawn dim, with its time running out)
} QuickUseView;

// `canAct`: alive, standing, with the inventory closed and nothing locking the controls. `healthFull`: nothing a medkit would give is missing. `stimWorking`: a stim shot is working now.
void QuickUse_Fill(QuickUseView *v, bool canAct, int medkits, int stims, bool healthFull, bool stimWorking);

#endif
