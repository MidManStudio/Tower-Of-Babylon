// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/enemies.md, section "monsters.mdix"
// ============================================================================
// Headless tests of the creatures' numbers (assets/config/monsters.mdix): the built-in numbers are the shipped file's, the file is checked when it is
// loaded, and a refused file changes nothing. What each system DOES with the numbers is tested with the system (enemies_headless.c, gvex_test.c).
// Build and run from the project root (the raylib sources are only read for their headers):
//   cc -O2 -std=c99 -DMONSTERS_HEADLESS_TEST -Isrc -Iraylib/src tests/monsters_headless.c src/enemies/monsters_config.c src/enemies/monsters_load.c src/config/game_config.c src/config/config_baked.c src/config/mdix_doc.c src/config/mdix_web.c src/weapons/weapons.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/flashlight/flashlight.c -lm -o monsters_headless
#ifdef MONSTERS_HEADLESS_TEST
#include <stdio.h>
#include <string.h>

#include "config/game_config.h"
#include "enemies/monsters_config.h"

extern const MdixBaked g_bakedMonsters;

static int g_failures = 0, g_checks = 0;
static void Check(int ok, const char *what) { ++g_checks; printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }

// A document made from the shipped table, with one value changed, removed or retyped.
static MdixBakedEntry g_e[64];
static int g_n = 0;
static void Reset(void) { g_n = g_bakedMonsters.count; memcpy(g_e, g_bakedMonsters.entries, sizeof(MdixBakedEntry) * (size_t)g_n); }
static void Put(const char *path, char type, const char *text) { for (int i = 0; i < g_n; ++i) if (strcmp(g_e[i].path, path) == 0) { g_e[i].type = type; g_e[i].text = text; return; } printf("  (test bug: no %s)\n", path); ++g_failures; }
static void Del(const char *path) { for (int i = 0; i < g_n; ++i) if (strcmp(g_e[i].path, path) == 0) { g_e[i] = g_e[--g_n]; return; } printf("  (test bug: no %s)\n", path); ++g_failures; }
static int Load(char *err, int cap)
{
    for (int i = 1; i < g_n; ++i) { MdixBakedEntry k = g_e[i]; int j = i - 1; while (j >= 0 && strcmp(g_e[j].path, k.path) > 0) { g_e[j + 1] = g_e[j]; --j; } g_e[j + 1] = k; }
    MdixBaked t = { "test.mdix", 0u, g_e, g_n };
    MdixDoc *d = MdixDoc_FromBaked(&t);
    const int ok = MonstersConfig_LoadFrom(d, err, cap);
    MdixDoc_Free(d);
    return ok;
}

static int Same(const MonstersConfig *a, const MonstersConfig *b)
{
    return a->alertSecs == b->alertSecs && a->sightRange == b->sightRange && a->attackRange == b->attackRange && a->windupSecs == b->windupSecs &&
           a->cooldownSecs == b->cooldownSecs && a->damage == b->damage && a->chaseSpeed == b->chaseSpeed && a->chaseSpeedStep == b->chaseSpeedStep &&
           a->gradeSpeed[0] == b->gradeSpeed[0] && a->gradeSpeed[1] == b->gradeSpeed[1] && a->gradeSpeed[2] == b->gradeSpeed[2] &&
           a->hitSlack == b->hitSlack && a->attackHold == b->attackHold &&
           a->spiderDamage == b->spiderDamage && a->spiderWindupSecs == b->spiderWindupSecs && a->spiderCooldownSecs == b->spiderCooldownSecs &&
           a->spiderReach == b->spiderReach && a->spiderSpeed == b->spiderSpeed && a->spiderHealth == b->spiderHealth && a->spiderHealthPerTier == b->spiderHealthPerTier;
}

int main(void)
{
    printf("monsters_headless: the creatures' numbers\n");
    char err[200] = { 0 };

    printf("\nThe built-in numbers and the shipped file\n");
    const MonstersConfig d = MonstersConfig_Defaults();
    Check(Same(MonstersConfig_Get(), &d), "before a file is loaded the built-in numbers are in use");
    Check(d.alertSecs == 3.0f && d.sightRange == 14.0f && d.attackRange == 1.8f && d.windupSecs == 0.35f && d.cooldownSecs == 1.10f && d.damage == 10.0f, "single play's numbers: 3 s alert, 14 m sight, 1.8 m reach, 0.35 s windup, a blow every 1.1 s, 10 damage");
    Check(d.chaseSpeed == 3.6f && d.chaseSpeedStep == 0.3f && d.gradeSpeed[0] == 0.75f && d.gradeSpeed[1] == 1.0f && d.gradeSpeed[2] == 1.25f && d.hitSlack == 1.15f && d.attackHold == 1.35f, "3.6 m/s and 0.3 a tier, grades 0.75 / 1 / 1.25, the session's slack 1.15 and hold 1.35");
    Reset();
    Check(Load(err, sizeof err), "the shipped file loads");
    Check(Same(MonstersConfig_Get(), &d), "and it is the built-in numbers (a program that has not loaded it plays the same game)");

    printf("\nA change is read\n");
    Reset(); Put("ghoul.damage", 'f', "25"); Put("ghoul.windup_secs", 'f', "1.0"); Put("ghoul.grade_runner", 'f', "2");
    Check(Load(err, sizeof err) && MonstersConfig_Get()->damage == 25.0f && MonstersConfig_Get()->windupSecs == 1.0f && MonstersConfig_Get()->gradeSpeed[2] == 2.0f, "the numbers in use are the file's");

    printf("\nRefusals (a refused file changes nothing)\n");
    static const char *const KEYS[] = { "alert_secs", "sight_range", "attack_range", "windup_secs", "cooldown_secs", "damage", "chase_speed", "chase_speed_step", "grade_slow", "grade_medium", "grade_runner", "hit_slack", "attack_hold" };
    Reset(); Check(Load(err, sizeof err), "(set up: the shipped numbers again)");
    int missingOk = 1, keptOk = 1;
    for (int k = 0; k < (int)(sizeof KEYS / sizeof KEYS[0]); ++k) {
        char path[64]; snprintf(path, sizeof path, "ghoul.%s", KEYS[k]);
        Reset(); Del(path);
        if (Load(err, sizeof err) || !strstr(err, KEYS[k])) missingOk = 0;
        if (!Same(MonstersConfig_Get(), &d)) keptOk = 0;
    }
    Check(missingOk, "each key is needed, and the message names it");
    Check(keptOk, "and the numbers in use stay as they were");
    static const struct { const char *key; char type; const char *text; const char *what; } BAD[] = {
        { "alert_secs", 'f', "-1", "an alert time below nothing" },       { "sight_range", 'f', "0.5", "a sight shorter than a metre" },
        { "attack_range", 'f', "20", "a reach of twenty metres" },        { "windup_secs", 'f', "0.01", "a windup shorter than a tick" },
        { "cooldown_secs", 'f', "0", "no time between blows" },           { "damage", 'f', "-5", "a blow that heals" },
        { "chase_speed", 'f', "0", "a creature that cannot move" },       { "chase_speed_step", 'f', "9", "a step of nine metres a second" },
        { "grade_slow", 'f', "0", "a grade that stands still" },          { "hit_slack", 'f', "0.5", "a slack below 1" },
        { "attack_hold", 'f', "0.5", "a hold below 1" },                  { "damage", 's', "ten", "a damage that is text" },
    };
    for (int i = 0; i < (int)(sizeof BAD / sizeof BAD[0]); ++i) {
        char path[64]; snprintf(path, sizeof path, "ghoul.%s", BAD[i].key);
        Reset(); Put(path, BAD[i].type, BAD[i].text);
        char what[160]; snprintf(what, sizeof what, "refused: %s", BAD[i].what);
        Check(!Load(err, sizeof err) && strstr(err, BAD[i].key) && Same(MonstersConfig_Get(), &d), what);
    }
    Reset(); Put("ghoul.grade_slow", 'f', "1.1"); Put("ghoul.grade_medium", 'f', "1.0");
    Check(!Load(err, sizeof err) && strstr(err, "grade") && Same(MonstersConfig_Get(), &d), "refused: a slow grade faster than the medium one");
    Check(!MonstersConfig_LoadFrom(NULL, err, sizeof err), "no document is refused");
    Reset(); Put("ghoul.damage", 'f', "-1");
    Check(!Load(NULL, 0) && Same(MonstersConfig_Get(), &d), "a caller that does not want the message is answered all the same");

    printf("\nThe Aracnid's table\n");
    Check(d.spiderDamage == 15.0f && d.spiderWindupSecs == 0.45f && d.spiderCooldownSecs == 1.20f && d.spiderReach == 0.60f && d.spiderSpeed == 4.4f && d.spiderHealth == 90.0f && d.spiderHealthPerTier == 30.0f,
          "single play's numbers: 15 damage, 0.45 s windup, 1.2 s between bites, 0.6 m reach, 4.4 m/s, 90 health and 30 a floor");
    static const char *const SPIDER_KEYS[] = { "damage", "windup_secs", "cooldown_secs", "reach", "chase_speed", "health", "health_per_tier" };
    static const char *const SPIDER_BAD[] = { "-1", "0", "0", "9", "0", "0", "-1" };
    int needed = 1, ranged = 1;
    for (int k = 0; k < 7; ++k) {
        char path[64]; snprintf(path, sizeof path, "aracnid.%s", SPIDER_KEYS[k]);
        Reset(); Del(path);
        if (Load(err, sizeof err) || !strstr(err, path) || !Same(MonstersConfig_Get(), &d)) needed = 0;
        Reset(); Put(path, 'f', SPIDER_BAD[k]);
        if (Load(err, sizeof err) || !strstr(err, path) || !Same(MonstersConfig_Get(), &d)) ranged = 0;
    }
    Check(needed, "each of its keys is needed, and the message names it");
    Check(ranged, "and each has a range");
    Reset(); Put("aracnid.damage", 'f', "40");
    Check(Load(err, sizeof err) && MonstersConfig_Get()->spiderDamage == 40.0f && MonstersConfig_Get()->damage == 10.0f, "a change to it is read, and the ghoul's stays");

    printf("\n%s (%d failure%s of %d checks)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s", g_checks);
    return g_failures ? 1 : 0;
}
#endif
