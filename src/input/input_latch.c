// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/sim.md, section "input_latch.h and input_latch.c"
// ============================================================================
#include "input_latch.h"

#include <string.h>

void SimCmd_Init(SimCmd *c) { memset(c, 0, sizeof *c); }

void SimCmd_Add(SimCmd *c, const InputFrame *in)
{
    c->move = in->move;
    c->sprint = in->sprint;
    c->useHeld = in->useHeld;
    c->fireHeld = in->fire;
    c->jump  = c->jump  || in->jump;
    c->fire  = c->fire  || in->fire;
    c->use   = c->use   || in->use;
    c->swap  = c->swap  || in->swap;
    c->light = c->light || in->light;
    c->slide = c->slide || in->slide;
    c->reload = c->reload || in->reload;
    c->dive = c->dive || in->dive;
    c->drop = c->drop || in->drop;
    if (in->equip) c->equip = in->equip;                        // the newest ask wins (a second pick before the tick replaces the first)
    if (in->useItem) c->useItem = in->useItem;
}

SimCmd SimCmd_Take(SimCmd *c)
{
    SimCmd out = *c;
    out.fire = c->fire || c->fireHeld;                 // a tap that was over before the tick still fires once
    c->jump = c->fire = c->use = c->swap = c->light = c->slide = c->reload = c->dive = c->drop = false;
    c->equip = c->useItem = c->dropSlot = 0;
    return out;
}
