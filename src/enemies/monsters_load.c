// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/enemies.md, section "monsters.mdix"
// ============================================================================
// The loader of assets/config/monsters.mdix and its registration, apart from monsters_config.c so that code which only reads the numbers does not have to
// link the whole config layer.
#include "monsters_config.h"

#include <stdio.h>

#include "../config/game_config.h"

extern const MdixBaked g_bakedMonsters;          // config_baked.c, written by tools/mdix_bake.mjs

typedef struct { const MdixDoc *doc; char *err; int cap; bool ok; const char *section; } Reader;

static float F(Reader *r, const char *key, float lo, float hi)
{
    char path[64]; float v = 0.0f;
    snprintf(path, sizeof path, "%s.%s", r->section, key);
    if (!MdixDoc_Float(r->doc, path, &v)) { if (r->ok) snprintf(r->err, (size_t)r->cap, "%s: missing, or not a number", path); r->ok = false; return lo; }
    if (!(v >= lo && v <= hi)) { if (r->ok) snprintf(r->err, (size_t)r->cap, "%s: %g is outside %g to %g", path, (double)v, (double)lo, (double)hi); r->ok = false; return lo; }
    return v;
}

bool MonstersConfig_LoadFrom(const MdixDoc *doc, char *err, int errCap)
{
    if (err && errCap > 0) err[0] = 0;
    if (!doc) { if (err && errCap > 0) snprintf(err, (size_t)errCap, "no document"); return false; }
    char scratch[160] = { 0 };
    Reader r = { doc, err && errCap > 0 ? err : scratch, err && errCap > 0 ? errCap : (int)sizeof scratch, true, "ghoul" };
    MonstersConfig c;
    c.alertSecs      = F(&r, "alert_secs", 0.0f, 60.0f);
    c.sightRange     = F(&r, "sight_range", 1.0f, 100.0f);
    c.attackRange    = F(&r, "attack_range", 0.5f, 10.0f);
    c.windupSecs     = F(&r, "windup_secs", 0.05f, 10.0f);     // (more than a tick: the windup is how a blow is timed)
    c.cooldownSecs   = F(&r, "cooldown_secs", 0.05f, 30.0f);
    c.damage         = F(&r, "damage", 0.0f, 1000.0f);
    c.chaseSpeed     = F(&r, "chase_speed", 0.1f, 20.0f);
    c.chaseSpeedStep = F(&r, "chase_speed_step", 0.0f, 5.0f);
    c.gradeSpeed[0]  = F(&r, "grade_slow", 0.1f, 5.0f);
    c.gradeSpeed[1]  = F(&r, "grade_medium", 0.1f, 5.0f);
    c.gradeSpeed[2]  = F(&r, "grade_runner", 0.1f, 5.0f);
    c.hitSlack       = F(&r, "hit_slack", 1.0f, 3.0f);
    c.attackHold     = F(&r, "attack_hold", 1.0f, 5.0f);
    r.section = "aracnid";
    c.spiderDamage        = F(&r, "damage", 0.0f, 1000.0f);
    c.spiderWindupSecs    = F(&r, "windup_secs", 0.05f, 10.0f);
    c.spiderCooldownSecs  = F(&r, "cooldown_secs", 0.05f, 30.0f);
    c.spiderReach         = F(&r, "reach", 0.0f, 5.0f);
    c.spiderSpeed         = F(&r, "chase_speed", 0.1f, 20.0f);
    c.spiderHealth        = F(&r, "health", 1.0f, 100000.0f);
    c.spiderHealthPerTier = F(&r, "health_per_tier", 0.0f, 10000.0f);
    if (!r.ok) return false;
    if (!(c.gradeSpeed[0] <= c.gradeSpeed[1] && c.gradeSpeed[1] <= c.gradeSpeed[2])) {
        if (err && errCap > 0) snprintf(err, (size_t)errCap, "ghoul: the grades must not get slower (grade_slow <= grade_medium <= grade_runner)");
        return false;
    }
    MonstersConfig_Set(&c);
    return true;
}

void Monsters_Register(void) { GameConfig_RegisterExtra("assets/config/monsters.mdix", &g_bakedMonsters, MonstersConfig_LoadFrom); }
