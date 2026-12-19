// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/lobby.md, section "session_ui.h and session_ui.c"
// ============================================================================
#ifndef SESSION_UI_H
#define SESSION_UI_H

#include <stdbool.h>

#include "../input/ui_rect.h"
#include "../net/net_session.h"

// The screen of a networked game, for now: who is in it, how to reach it, and how the connection is doing. LEAVE is the one button (top right,
// where BACK is on the other screens).
static inline UiRect SessionUI_Leave(void) { return (UiRect){ 698.0f, 8.0f, 94.0f, 30.0f }; }
// The session's INV button: left of LEAVE (which stays where BACK is), clear of the heal button under it (docs/inventory.md).
static inline UiRect SessionUI_Inv(void) { return (UiRect){ 494.0f, 8.0f, 92.0f, 30.0f }; }

// The session's STATS button (the same popup single play has, docs/spawn.md and docs/hud.md): on the left under the two header lines, and under the CHEAT button when the server
// allows cheats. The popup itself is where single play puts it (HudLayout_StatsPanel), and shares its place with the cheat panel.
static inline UiRect SessionUI_Stats(bool cheatsOn) { return (UiRect){ 10.0f, cheatsOn ? 76.0f : 44.0f, 82.0f, 28.0f }; }

// Draws it (clearing the background itself), between BeginDrawing and EndDrawing.
void SessionUI_Draw(const NetSession *s, bool showKeys);

#endif
