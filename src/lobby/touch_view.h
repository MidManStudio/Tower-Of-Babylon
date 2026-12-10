// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net_shots.md, section "touch_view.h and touch_view.c"
// ============================================================================
#ifndef TOUCH_VIEW_H
#define TOUCH_VIEW_H

#include "../hud/hud.h"
#include "../net/net_client.h"

// Which of a session's round touch buttons exist right now: USE (pick up what lies in reach, or hold it beside a downed teammate to revive them), SWAP (two weapons held) and
// RELOAD (the gun in hand has room in its magazine and rounds in the bag) and DROP (a weapon is in hand). ONE function, used both to draw the buttons (play_ui.c) and to decide which ones take a touch
// (main.c, InputContext), so that a button that is drawn can be pressed and one that can be pressed is drawn: the first session HUD had the input side and no picture, and
// the buttons were not there to be found. Fills only those fields of `hv` (alive, useShown, useLabel, weaponsOwned, the weapon wheel: wheelShown / wheelCount / wheelCurrent / wheelWeapon, reloadShown, dropShown); the rest is the caller's. The heal button is not here: a session has no bag to use from until it does (docs/parity.md). useLabel points at a
// buffer that is valid until the next call. `nowMs` is the clock the client's views run on (NetClient_NearestDowned).
void SessionTouchView_Fill(const NetClient *c, double nowMs, HudView *hv);

#endif
