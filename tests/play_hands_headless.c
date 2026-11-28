// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/testing.md, section "The C tests" (the play_hands_headless.c row)
// ============================================================================
// The player's own hands on a session's screen: the same arsenal the server runs, worked by the fire button, so the punch on the screen has the timing of the
// blow the server judges. Inside a macro so mray's build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DPLAY_HANDS_HEADLESS_TEST -Isrc -Iraylib/src tests/play_hands_headless.c src/lobby/play_hands.c src/weapons/weapons.c src/config/game_config.c src/config/config_baked.c src/config/mdix_doc.c src/config/mdix_web.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/flashlight/flashlight.c -lm -o play_hands_headless
#ifdef PLAY_HANDS_HEADLESS_TEST
#include <math.h>
#include <stdio.h>

#include "config/game_config.h"
#include "lobby/play_hands.h"

static int g_failures = 0;
static void Check(int ok, const char *what) { printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }

#define TICK (1.0f / 30.0f)

// Runs for `secs` at `dt`; returns how many blows came to their impact and writes the time of the first and second.
static int Run(PlayHands *h, float secs, float dt, int fire, int alive, float *first, float *second, float t0)
{
    int n = 0;
    for (float t = 0.0f; t < secs - 1e-6f; t += dt) {
        if (PlayHands_Update(h, dt, fire, alive)) {
            if (n == 0 && first) *first = t0 + t + dt;
            if (n == 1 && second) *second = t0 + t + dt;
            ++n;
        }
    }
    return n;
}

int main(void)
{
    GameConfig_LoadBaked();
    const WeaponDef *hands = Weapon_Def(WEAPON_HANDS);

    printf("The player's own hands\n");
    {
        PlayHands h; PlayHands_Init(&h);
        Check(h.arsenal.current == WEAPON_HANDS && Arsenal_OwnedCount(&h.arsenal) == 1 && Arsenal_EquippedCount(&h.arsenal) == 0, "they start as hands, and nothing else");
        Check(Run(&h, 2.0f, TICK, 0, 1, NULL, NULL, 0.0f) == 0 && h.arsenal.attackT < 0.0f, "with the fire button up they never punch (two seconds)");

        float first = -1.0f, second = -1.0f;
        const int n = Run(&h, 2.0f, TICK, 1, 1, &first, &second, 0.0f);
        Check(n == 4, "held for two seconds at the server's 30 ticks a second: four blows (the cooldown is checked once a tick, so a blow every 14 ticks, 0.467 s: what the server does too)");
        Check(first >= hands->windup && first <= hands->windup + 2.0f * TICK, "the first blow reaches its impact after the hands' windup (the sound's moment), a tick or two after 0.12 s");
        Check(fabsf((second - first) - 14.0f * TICK) < 1e-3f, "and the next one fourteen ticks later");
        Check(h.arsenal.lastPunchHand != h.arsenal.punchHand, "the fists alternate");
    }
    printf("\nAt the screen's frame rate\n");
    {
        const float dts[4] = { 1.0f / 30.0f, 1.0f / 60.0f, 1.0f / 144.0f, 1.0f / 240.0f };
        int counts[4]; float firsts[4];
        for (int i = 0; i < 4; ++i) { PlayHands h; PlayHands_Init(&h); firsts[i] = -1.0f; counts[i] = Run(&h, 2.0f, dts[i], 1, 1, &firsts[i], NULL, 0.0f); }
        Check(counts[1] == 5 && counts[2] == 5 && counts[3] == 5, "at 60, 144 and 240 frames a second two seconds of held fire is five blows, one every 0.45 s as the weapon's cooldown says (the server's 30 ticks a second give four: its cooldown can only end on a tick)");
        Check(fabsf(firsts[2] - hands->windup) < 0.02f && fabsf(firsts[3] - hands->windup) < 0.02f && fabsf(firsts[1] - hands->windup) < 0.04f, "and the first lands at the windup, to within a frame");
    }
    printf("\nWhat stops them\n");
    {
        PlayHands h; PlayHands_Init(&h);
        Check(Run(&h, 2.0f, TICK, 1, 0, NULL, NULL, 0.0f) == 0, "a player who is not alive does not punch, whatever the finger does");
        PlayHands_Init(&h);
        const int first5 = PlayHands_Update(&h, 5.0f, 1, 1), second5 = PlayHands_Update(&h, 5.0f, 1, 1);
        Check(!first5 && !second5 && h.arsenal.attackT <= 0.1f + 1e-4f, "two very long frames (five seconds each) count as a tenth of a second each: the swing they start has not reached its windup, so no blow");
        PlayHands_Init(&h);
        PlayHands_Update(&h, TICK, 1, 1);
        PlayHands_Init(&h);
        Check(h.arsenal.attackT < 0.0f && h.arsenal.cooldown == 0.0f, "starting again (a new floor) clears a swing in progress");
        PlayHands_Update(&h, -1.0f, 0, 1);
        Check(h.arsenal.cooldown == 0.0f, "a negative frame time (a clock that went back) does nothing");
    }
    printf("\nThe bob of the walk\n");
    {
        Check(PlayHands_Walk01(0.0f, 4.5f, 1) == 0.0f && fabsf(PlayHands_Walk01(4.5f, 4.5f, 1) - 1.0f) < 1e-6f, "standing is 0, walking pace is 1");
        Check(fabsf(PlayHands_Walk01(9.0f, 4.5f, 1) - 1.5f) < 1e-6f && PlayHands_Walk01(30.0f, 4.5f, 1) == 1.5f, "faster than a sprint is held to 1.5");
        Check(PlayHands_Walk01(4.5f, 4.5f, 0) == 0.0f && PlayHands_Walk01(4.5f, 0.0f, 1) == 0.0f && PlayHands_Walk01(-3.0f, 4.5f, 1) == 0.0f, "in the air, with no walking speed given, or with a negative speed: 0");
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
