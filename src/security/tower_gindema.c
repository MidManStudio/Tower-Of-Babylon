// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/android.md, section "src/security/tower_gindema.h and .c"
// ============================================================================
#include "tower_gindema.h"

#include "../platform/platform.h"
#include "raylib.h"

#if TOWER_GINDEMA

#include <string.h>

static GindemaGuardState *s_state = NULL;
static bool               s_passed = false;

// A tiny, fixed, self-contained self-test -- not a real anti-tamper check
// on anything the game actually cares about (see the header's own note).
// Just enough real FFI calls, on real data, to prove libgindema is
// genuinely linked and runs correctly on this build and this device:
// checksum a buffer, watch it, confirm the watch matches; corrupt a copy,
// confirm the watch catches it and pollutes a (separate, throwaway) guard
// state; create a guarded value and confirm it reads the real value while
// clean and the decoy once polluted. Every check logs its own pass/fail
// rather than only an overall result, so a real device failure (as
// opposed to this sandbox's own inability to run the real NDK link step
// at all) says exactly which part of the FFI boundary broke.
static bool RunSelfTest(void)
{
    bool ok = true;

    static const uint8_t original[16] = "tower-of-babylon";
    uint8_t              tampered[16];
    memcpy(tampered, original, sizeof(original));
    tampered[0] ^= 0xFFu;

    GindemaGuardState *throwaway = gindema_guard_state_new();
    if (throwaway == NULL) {
        TraceLog(LOG_WARNING, "GINDEMA: guard_state_new returned NULL");
        return false;
    }

    GindemaWatch *watch = gindema_watch_new(original, sizeof(original));
    if (watch == NULL) {
        TraceLog(LOG_WARNING, "GINDEMA: watch_new returned NULL");
        ok = false;
    } else {
        const int matched = gindema_watch_check(watch, original, sizeof(original), throwaway);
        if (matched != 1 || gindema_guard_state_is_polluted(throwaway)) {
            TraceLog(LOG_WARNING, "GINDEMA: watch_check on unchanged data did not match cleanly (ret=%d)", matched);
            ok = false;
        }
        const int mismatched = gindema_watch_check(watch, tampered, sizeof(tampered), throwaway);
        if (mismatched != 0 || !gindema_guard_state_is_polluted(throwaway)) {
            TraceLog(LOG_WARNING, "GINDEMA: watch_check on tampered data did not catch it (ret=%d)", mismatched);
            ok = false;
        }
        gindema_watch_free(watch);
    }
    gindema_guard_state_free(throwaway);

    GindemaGuardedI64 *guarded = gindema_guarded_i64_new(111, 222);
    if (guarded == NULL) {
        TraceLog(LOG_WARNING, "GINDEMA: guarded_i64_new returned NULL");
        ok = false;
    } else {
        int64_t value = 0;
        if (gindema_guarded_i64_read(guarded, s_state, &value) != GINDEMA_OK || value != 111) {
            TraceLog(LOG_WARNING, "GINDEMA: guarded_i64_read while clean did not return the real value");
            ok = false;
        }
        gindema_guard_state_pollute(s_state);
        if (gindema_guarded_i64_read(guarded, s_state, &value) != GINDEMA_OK || value != 222) {
            TraceLog(LOG_WARNING, "GINDEMA: guarded_i64_read once polluted did not return the decoy");
            ok = false;
        }
        gindema_guarded_i64_free(guarded);
    }

    return ok;
}

void TowerGindema_Init(void)
{
    s_state = gindema_guard_state_new();
    if (s_state == NULL) {
        TraceLog(LOG_WARNING, "GINDEMA: guard_state_new returned NULL, self-test skipped");
        s_passed = false;
        return;
    }
    s_passed = RunSelfTest();
    // The self-test deliberately pollutes s_state as part of checking
    // GindemaGuardedI64's decoy fallback (see RunSelfTest). That pollution
    // is an artifact of the test, not a real tamper signal, so a fresh
    // state replaces it -- whatever future code attaches a real
    // Watch/Guarded to via TowerGindema_State() should start clean.
    gindema_guard_state_free(s_state);
    s_state = gindema_guard_state_new();
    TraceLog(s_passed ? LOG_INFO : LOG_WARNING, "GINDEMA: startup self-test %s", s_passed ? "passed" : "FAILED");
}

void TowerGindema_Shutdown(void)
{
    gindema_guard_state_free(s_state);
    s_state = NULL;
    s_passed = false;
}

bool TowerGindema_SelfTestPassed(void)
{
    return s_passed;
}

GindemaGuardState *TowerGindema_State(void)
{
    return s_state;
}

#else // !TOWER_GINDEMA

void TowerGindema_Init(void) { }
void TowerGindema_Shutdown(void) { }
bool TowerGindema_SelfTestPassed(void) { return false; }
GindemaGuardState *TowerGindema_State(void) { return NULL; }

#endif
