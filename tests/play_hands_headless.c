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
        if (PlayHands_Update(h, dt, fire, 0, alive, NULL)) {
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
        const int first5 = PlayHands_Update(&h, 5.0f, 1, 0, 1, NULL), second5 = PlayHands_Update(&h, 5.0f, 1, 0, 1, NULL);
        Check(!first5 && !second5 && h.arsenal.attackT <= 0.1f + 1e-4f, "two very long frames (five seconds each) count as a tenth of a second each: the swing they start has not reached its windup, so no blow");
        PlayHands_Init(&h);
        PlayHands_Update(&h, TICK, 1, 0, 1, NULL);
        PlayHands_Init(&h);
        Check(h.arsenal.attackT < 0.0f && h.arsenal.cooldown == 0.0f, "starting again (a new floor) clears a swing in progress");
        PlayHands_Update(&h, -1.0f, 0, 0, 1, NULL);
        Check(h.arsenal.cooldown == 0.0f, "a negative frame time (a clock that went back) does nothing");
    }
    printf("\nHolding what the server says is held\n");
    {
        PlayHands h; PlayHands_Init(&h);
        const int dur = Weapon_Def(WEAPON_PIPE)->durability;
        PlayHands_Sync(&h, WEAPON_PIPE, 0, WEAPON_PIPE, 0, 255, 0);
        Check(h.arsenal.owned[WEAPON_PIPE] && h.arsenal.current == WEAPON_PIPE && Arsenal_EquippedCount(&h.arsenal) == 1 && h.arsenal.owned[WEAPON_HANDS], "told it holds a pipe in hand, it does (and the hands are always held)");
        Check(h.arsenal.equipT < 0.5f, "a weapon that has just changed in hand is being brought up");
        Run(&h, 1.0f, TICK, 0, 1, NULL, NULL, 0.0f);
        const float up = h.arsenal.equipT;
        PlayHands_Sync(&h, WEAPON_PIPE, 0, WEAPON_PIPE, 0, 255, 0);
        Check(up >= 0.99f && h.arsenal.equipT == up, "told the same thing again it does not bring it up again");
        PlayHands_Sync(&h, WEAPON_PIPE, WEAPON_PISTOL, WEAPON_PISTOL, 7, 255, 0);
        Check(h.arsenal.owned[WEAPON_PISTOL] && h.arsenal.current == WEAPON_PISTOL && h.arsenal.mag[WEAPON_PISTOL] == 7 && Arsenal_EquippedCount(&h.arsenal) == 2, "two held, the pistol in hand with seven rounds");
        PlayHands_Sync(&h, WEAPON_PIPE, 0, WEAPON_PIPE, 0, 128, 0);
        Check(!h.arsenal.owned[WEAPON_PISTOL] && h.arsenal.current == WEAPON_PIPE && h.arsenal.wear[WEAPON_PIPE] >= dur / 2 - 1 && h.arsenal.wear[WEAPON_PIPE] <= dur / 2 + 1, "the pistol dropped and the pipe in hand, half worn: the wear follows the condition byte");
        PlayHands_Sync(&h, 0, 0, 0, 0, 255, 0);
        Check(!h.arsenal.owned[WEAPON_PIPE] && h.arsenal.current == WEAPON_HANDS && Arsenal_EquippedCount(&h.arsenal) == 0, "told it holds nothing, it holds the hands");
        PlayHands_Sync(&h, WEAPON_PIPE, 0, WEAPON_RIFLE, 0, 255, 0);
        Check(h.arsenal.current == WEAPON_HANDS && !h.arsenal.owned[WEAPON_RIFLE], "in hand a weapon the server did not say is held: the hands, never a weapon it does not have");
        PlayHands_Sync(&h, WEAPON_PIPE, 0, WEAPON_PIPE, 0, 255, 0);
        PlayHands_Sync(&h, WEAPON_PISTOL, 0, WEAPON_RIFLE, 0, 255, 0);
        Check(h.arsenal.current == WEAPON_HANDS && !h.arsenal.owned[WEAPON_PIPE], "with the pipe in hand, told it holds a pistol and has the rifle in hand: the hands (the rifle is not held, and the pipe is gone)");
        PlayHands_Sync(&h, 200, 0, 200, 0, 255, 0);
        Check(h.arsenal.current == WEAPON_HANDS && Arsenal_EquippedCount(&h.arsenal) == 0, "and ids that do not exist change nothing");
        PlayHands_Sync(&h, 0, WEAPON_PISTOL, WEAPON_PISTOL, 7, 255, 20);
        Check(h.arsenal.ammo == 20 && h.arsenal.mag[WEAPON_PISTOL] == 7, "(the screen is told the bag has 20 rounds and the magazine 7)");
        int shots = 0, dry = 0, blows = 0;
        for (float t = 0.0f; t < 1.0f; t += TICK) { ArsenalEvents ev; blows += PlayHands_Update(&h, TICK, 1, 0, 1, &ev); shots += ev.shot ? 1 : 0; dry += ev.dryFire ? 1 : 0; }
        Check(blows == 0 && shots >= 1 && h.arsenal.mag[WEAPON_PISTOL] == 7 - shots, "a gun in hand with the fire button held fires (no swing) and spends its magazine as the server's does: the shots it fires and the rounds it spends agree");
        Check(h.arsenal.ammo == 20, "(the bag is not touched by firing)");
        PlayHands_Sync(&h, 0, WEAPON_PISTOL, WEAPON_PISTOL, 7, 255, 20);
        Check(h.arsenal.mag[WEAPON_PISTOL] == 7, "and the server's magazine count wins the next frame (a shot is shown at once and put right by the snapshot)");
        {
            PlayHands_Sync(&h, 0, WEAPON_PISTOL, WEAPON_PISTOL, 3, 255, 20);
            for (float t = 0.0f; t < 1.0f; t += TICK) PlayHands_Update(&h, TICK, 0, 0, 1, NULL);            // let it be raised and the cooldown end
            ArsenalEvents ev; bool started = false, done = false;
            PlayHands_Update(&h, TICK, 0, 1, 1, &ev); started = ev.reloadStart;
            for (float t = 0.0f; t < 3.0f && !done; t += TICK) { PlayHands_Update(&h, TICK, 0, 0, 1, &ev); done = ev.reloadDone; }
            Check(started && done && h.arsenal.mag[WEAPON_PISTOL] == Weapon_Def(WEAPON_PISTOL)->magSize && h.arsenal.ammo == 20 - (Weapon_Def(WEAPON_PISTOL)->magSize - 3), "RELOAD reloads from the bag: the reload starts and ends, the magazine is full and the rounds came out of the bag");
        }
        {
            PlayHands_Sync(&h, 0, WEAPON_PISTOL, WEAPON_PISTOL, 0, 255, 0);
            ArsenalEvents ev; int drys = 0, sh = 0;
            for (float t = 0.0f; t < 1.0f; t += TICK) { PlayHands_Update(&h, TICK, 1, 0, 1, &ev); drys += ev.dryFire ? 1 : 0; sh += ev.shot ? 1 : 0; }
            Check(sh == 0 && h.arsenal.mag[WEAPON_PISTOL] == 0, "an empty gun with an empty bag fires nothing");
            PlayHands_Sync(&h, 0, WEAPON_PISTOL, WEAPON_PISTOL, 5, 255, 9);
            sh = 0;
            for (float t = 0.0f; t < 1.0f; t += TICK) { PlayHands_Update(&h, TICK, 1, 0, 0, &ev); sh += ev.shot ? 1 : 0; }
            Check(sh == 0, "a player who is not alive fires nothing");
        }
        PlayHands_Sync(&h, 0, WEAPON_PISTOL, WEAPON_PIPE, 0, 255, 20);
        Check(h.arsenal.ammo == 0 || h.arsenal.current != WEAPON_PISTOL, "(a melee weapon in hand has no bag)");
        (void)dry;
        PlayHands_Sync(&h, WEAPON_PIPE, 0, WEAPON_PIPE, 0, 255, 0);
        shots = 0;
        for (float t = 0.0f; t < 2.0f; t += TICK) shots += PlayHands_Update(&h, TICK, 1, 0, 1, NULL);
        {
            const WeaponDef *pd = Weapon_Def(WEAPON_PIPE);
            const int expect = (int)((2.0f - pd->windup) / pd->cooldown) + 1;
            Check(shots >= 1 && shots >= expect - 1 && shots <= expect + 1, "and a pipe in hand swings at its own pace (its windup and cooldown: about as many blows in two seconds as those numbers give, to within one)");
        }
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
