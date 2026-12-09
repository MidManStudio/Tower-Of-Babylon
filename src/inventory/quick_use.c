// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/quick_use.md
// ============================================================================
#include "quick_use.h"

static int Clamp99(int n) { return n < 0 ? 0 : (n > 99 ? 99 : n); }

void QuickUse_Fill(QuickUseView *v, bool canAct, int medkits, int stims, bool healthFull, bool stimWorking)
{
    v->medCount = Clamp99(medkits);
    v->stimCount = Clamp99(stims);
    v->medShown = canAct && v->medCount > 0;
    v->stimShown = canAct && v->stimCount > 0;
    v->medUseful = !healthFull;
    v->stimBusy = stimWorking;
}
