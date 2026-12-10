// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/quick_use.md
// ============================================================================
#include "quick_use.h"

static int Clamp99(int n) { return n < 0 ? 0 : (n > 99 ? 99 : n); }

void QuickUse_Init(QuickUse *q) { q->selected = ITEM_MEDKIT; }

bool QuickUse_Swap(QuickUse *q, int medkits, int stims)
{
    if (medkits <= 0 || stims <= 0) return false;
    q->selected = q->selected == ITEM_MEDKIT ? ITEM_STIM : ITEM_MEDKIT;
    return true;
}

void QuickUse_Fill(QuickUse *q, QuickUseView *v, bool canAct, int medkits, int stims, bool healthFull, bool stimWorking)
{
    medkits = Clamp99(medkits); stims = Clamp99(stims);
    if (q->selected != ITEM_MEDKIT && q->selected != ITEM_STIM) q->selected = ITEM_MEDKIT;
    if (q->selected == ITEM_MEDKIT && medkits == 0 && stims > 0) q->selected = ITEM_STIM;      // all used up: the other kind steps in
    else if (q->selected == ITEM_STIM && stims == 0 && medkits > 0) q->selected = ITEM_MEDKIT;
    v->item = q->selected;
    v->count = v->item == ITEM_MEDKIT ? medkits : stims;
    v->other = v->item == ITEM_MEDKIT ? ITEM_STIM : ITEM_MEDKIT;
    v->canSwap = canAct && medkits > 0 && stims > 0;
    v->usable = canAct && v->count > 0;
    v->busy = v->item == ITEM_STIM && stimWorking;
    v->useful = v->item == ITEM_MEDKIT ? !healthFull : !stimWorking;
}
