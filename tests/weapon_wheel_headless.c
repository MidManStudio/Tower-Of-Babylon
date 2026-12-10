// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/testing.md, section "The C tests" (the weapon_wheel_headless.c row)
// ============================================================================
// The weapon wheel's pure part (docs/quick_use.md): which entries it has, where they sit round the button, and which one a finger that has slid points at. Inside a macro so
// mray's build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -g -fsanitize=address,undefined -fno-sanitize-recover=all -DWEAPON_WHEEL_HEADLESS_TEST -Isrc tests/weapon_wheel_headless.c src/ui/weapon_wheel.c -lm -o weapon_wheel_headless
#ifdef WEAPON_WHEEL_HEADLESS_TEST
#include <math.h>
#include <stdio.h>

#include "ui/weapon_wheel.h"

static int g_failures = 0;
static void Check(int ok, const char *what) { printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }
static int Near(float a, float b) { return fabsf(a - b) < 0.01f; }

int main(void)
{
    printf("weapon_wheel_headless: the weapon wheel\n");

    printf("\nThe entries\n");
    WeaponWheel w;
    WeaponWheel_Fill(&w, 0, 0, 0);
    Check(w.n == 0 && w.current == 0, "no weapon carried: no entries, so no wheel");
    WeaponWheel_Fill(&w, 2, 0, 2);
    Check(w.n == 2 && w.weapon[0] == 0 && w.weapon[1] == 2 && w.current == 1, "one weapon: the fists and it, and it is the one in hand");
    WeaponWheel_Fill(&w, 2, 5, 5);
    Check(w.n == 3 && w.weapon[0] == 0 && w.weapon[1] == 2 && w.weapon[2] == 5 && w.current == 2, "two weapons: the fists, then both in order, and the second is in hand");
    WeaponWheel_Fill(&w, 2, 5, 0);
    Check(w.n == 3 && w.current == 0, "the fists in hand: the first entry");
    WeaponWheel_Fill(&w, 2, 5, 9);
    Check(w.n == 3 && w.current == 0, "a weapon in hand that is not on the wheel (a stranger's state): the first entry, not past the end");
    WeaponWheel_Fill(&w, 2, 2, 2);
    Check(w.n == 2 && w.weapon[1] == 2, "the same weapon twice is one entry");
    WeaponWheel_Fill(&w, 0, 5, 5);
    Check(w.n == 2 && w.weapon[1] == 5 && w.current == 1, "a weapon in the second place only still gets an entry");
    WeaponWheel_Fill(&w, 2, 5, 2);
    WeaponWheel_Fill(&w, 2, 0, 2);
    Check(w.n == 2 && w.weapon[2] == 0 && w.weapon[WHEEL_MAX - 1] == 0, "the unused entries are 0, not left over from a fuller wheel before");

    printf("\nWhere the entries sit\n");
    float x, y;
    Wheel_EntryPos(3, 0, 100.0f, 200.0f, 80.0f, &x, &y);
    Check(Near(x, 100.0f) && Near(y, 120.0f), "the first entry is at the top (up the screen is smaller y)");
    Wheel_EntryPos(3, 1, 100.0f, 200.0f, 80.0f, &x, &y);
    Check(Near(x, 100.0f + 80.0f * 0.8660254f) && Near(y, 200.0f + 40.0f), "the second is a third of the way round, clockwise: right and down");
    Wheel_EntryPos(3, 2, 100.0f, 200.0f, 80.0f, &x, &y);
    Check(Near(x, 100.0f - 80.0f * 0.8660254f) && Near(y, 240.0f), "the third: left and down");
    Wheel_EntryPos(2, 1, 0.0f, 0.0f, 50.0f, &x, &y);
    Check(Near(x, 0.0f) && Near(y, 50.0f), "two entries: the top and the bottom");
    Wheel_EntryPos(1, 0, 10.0f, 10.0f, 30.0f, &x, &y);
    Check(Near(x, 10.0f) && Near(y, -20.0f), "one entry: the top");
    {
        int onRing = 1;
        for (int n = 1; n <= WHEEL_MAX; ++n) for (int i = 0; i < n; ++i) { Wheel_EntryPos(n, i, 40.0f, 60.0f, 70.0f, &x, &y); if (!Near(hypotf(x - 40.0f, y - 60.0f), 70.0f)) onRing = 0; }
        Check(onRing, "every entry of every size of wheel is on the ring");
    }

    printf("\nWhich one the finger points at\n");
    Check(Wheel_Pick(3, 0.0f, -50.0f, 22.0f) == 0, "slid straight up: the top entry");
    Check(Wheel_Pick(3, 45.0f, 26.0f, 22.0f) == 1, "right and down: the second");
    Check(Wheel_Pick(3, -45.0f, 26.0f, 22.0f) == 2, "left and down: the third");
    Check(Wheel_Pick(3, 0.0f, 50.0f, 22.0f) == 1 || Wheel_Pick(3, 0.0f, 50.0f, 22.0f) == 2, "straight down is between two entries: it is one of them, not nothing and not the top");
    Check(Wheel_Pick(3, 5.0f, -10.0f, 22.0f) == -1, "slid less than the least: nothing (a tap, or a finger that has not decided)");
    Check(Wheel_Pick(3, 0.0f, 0.0f, 22.0f) == -1, "not moved at all: nothing");
    Check(Wheel_Pick(3, 0.0f, -21.9f, 22.0f) == -1 && Wheel_Pick(3, 0.0f, -22.0f, 22.0f) == 0, "the least is exact: 21.9 px picks nothing, 22 picks");
    Check(Wheel_Pick(0, 0.0f, -50.0f, 22.0f) == -1, "no entries: nothing to pick");
    Check(Wheel_Pick(1, 30.0f, 30.0f, 22.0f) == 0 && Wheel_Pick(1, -30.0f, 0.0f, 22.0f) == 0, "one entry: any slide past the least picks it");
    Check(Wheel_Pick(4, 0.0f, -50.0f, 22.0f) == 0 && Wheel_Pick(4, 50.0f, 0.0f, 22.0f) == 1 && Wheel_Pick(4, 0.0f, 50.0f, 22.0f) == 2 && Wheel_Pick(4, -50.0f, 0.0f, 22.0f) == 3, "four entries: up, right, down, left");
    Check(Wheel_Pick(4, -8.0f, -50.0f, 22.0f) == 0 && Wheel_Pick(4, -50.0f, -8.0f, 22.0f) == 3, "a little off each way still picks the nearest (and the turn from left back to the top does not run off the end)");
    {
        int right = 1;
        for (int n = 1; n <= WHEEL_MAX; ++n) for (int i = 0; i < n; ++i) {
            Wheel_EntryPos(n, i, 0.0f, 0.0f, 90.0f, &x, &y);
            if (Wheel_Pick(n, x, y, 22.0f) != i) right = 0;
            if (Wheel_Pick(n, x * 0.5f, y * 0.5f, 22.0f) != i) right = 0;
        }
        Check(right, "for every size of wheel, sliding towards entry i (far or near) picks entry i");
    }
    Check(Wheel_Pick(3, 1000.0f, -3000.0f, 22.0f) >= 0 && Wheel_Pick(3, -1e6f, 1e6f, 22.0f) >= 0, "a finger a long way off still points somewhere");

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
