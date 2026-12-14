// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net_shots.md, section "touch_view.h and touch_view.c"
// ============================================================================
#ifndef TOUCH_VIEW_H
#define TOUCH_VIEW_H

#include "../hud/hud.h"
#include "../inventory/inventory.h"
#include "../inventory/quick_use.h"
#include "../net/net_client.h"

// Which of a session's round touch buttons exist right now: USE (pick up what lies in reach, or hold it beside a downed teammate to revive them), SWAP (two weapons held) and
// RELOAD (the gun in hand has room in its magazine and rounds in the bag) and DROP (a weapon is in hand). ONE function, used both to draw the buttons (play_ui.c) and to decide which ones take a touch
// (main.c, InputContext), so that a button that is drawn can be pressed and one that can be pressed is drawn: the first session HUD had the input side and no picture, and
// the buttons were not there to be found. Fills only those fields of `hv` (alive, useShown, useLabel, weaponsOwned, the weapon wheel: wheelShown / wheelCount / wheelCurrent /
// wheelWeapon, reloadShown, dropShown, and the heal button: healShown / healItem / healCount / healSwapShown / healUseful / healBusy / stim01, and the flashlight: hasTorch / torchOn / torchLow / torchFlat / torchFraction / torchSecs; torchLevel is the caller's); the rest is the caller's.
// The heal button is the one single play has (inventory/quick_use.h), filled from the bag the server says; `q` is the screen's own pick of medkit or stim shot, and
// `bagOpen` (the inventory screen is up) makes it unusable. useLabel points at a buffer that is valid until the next call. `nowMs` is the clock the client's views run
// on (NetClient_NearestDowned).
void SessionTouchView_Fill(const NetClient *c, double nowMs, QuickUse *q, bool bagOpen, HudView *hv);

// The bag the server says this player has (NetClient.bag), as the Inventory the screen and the rules read; nothing is selected.
void SessionBag_Fill(const NetClient *c, Inventory *out);
// The nearest thing on the floor within reach that USE would pick up (a box of rounds is walked over, not picked up). `full` is set when it goes in the bag and the bag has
// no room for it. False when there is none.
bool SessionPickup_Near(const NetClient *c, NetClientItem *out, bool *full);
// A box of rounds underfoot that does not fit in the bag: which kind, or ITEM_NONE.
ItemId SessionPickup_AmmoRefused(const NetClient *c);

#endif
