// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/android.md, section "src/security/tower_gindema.h and .c"
// ============================================================================
#ifndef TOWER_GINDEMA_H
#define TOWER_GINDEMA_H

#include <stdbool.h>

#include "gindema.h"

// Wraps gindema-ffi (gindema.h) under the game's own init/shutdown shape,
// the same way src/net/net_mid.h wraps mid_net_quic.h. Where TOWER_GINDEMA
// is 0 (platform.h: the build did not link libgindema) both functions exist
// and do nothing.
//
// IMPORTANT, read before adding real anti-tamper calls here: this file is
// deliberately NOT yet guarding any real gameplay value (player health,
// score, the floor seed, anything else a cheat would actually want to
// change). TowerGindema_Init() only proves the library genuinely linked
// and runs inside a real build of this game -- a handful of real
// gindema-guard calls at startup, checked once, logged, then torn back
// down. Deciding which specific values deserve a GindemaGuardState/Watch/
// Guarded wrapper, and what the game should actually do once one reports
// tampering, is real design work for later, not something to guess at
// here.

// Runs the startup self-test (if TOWER_GINDEMA) and logs the result via
// raylib's TraceLog. Always safe to call; never fails the game's own
// startup even if the self-test itself reports a problem.
void TowerGindema_Init(void);

// Releases whatever TowerGindema_Init() allocated. Safe to call even if
// TowerGindema_Init() was never called, or TOWER_GINDEMA is 0.
void TowerGindema_Shutdown(void);

// Whether the startup self-test ran and passed. False before
// TowerGindema_Init(), after TowerGindema_Shutdown(), or whenever
// TOWER_GINDEMA is 0.
bool TowerGindema_SelfTestPassed(void);

// The one GindemaGuardState that lives for the app's lifetime (from a
// successful TowerGindema_Init() to TowerGindema_Shutdown()), for future
// code to attach a real GindemaWatch/GindemaGuardedI64/GindemaGuardedF64
// to -- see the note above this file's includes for why none exists yet.
// NULL whenever TOWER_GINDEMA is 0 or the self-test failed to even create
// one (gindema_guard_state_new() itself never fails, so in practice this
// is only NULL before Init or after Shutdown).
GindemaGuardState *TowerGindema_State(void);

#endif
