// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/enemies.md, section "monsters.mdix"
// ============================================================================
#include "monsters_config.h"

#include "enemy_manager.h"      // ENEMY_ALERT_SECS, ENEMY_WINDUP_SECS, ENEMY_COOLDOWN_SECS, CYLINDER_DAMAGE, ENEMY_SIGHT_RANGE, ENEMY_ATTACK_RANGE
#include "enemy_types.h"        // ENEMY_CHASE_SPEED_BASE, ENEMY_CHASE_SPEED_STEP, SPIDER_CHASE_SPEED
#include "spider.h"             // SPIDER_DAMAGE, SPIDER_WINDUP_SECS, SPIDER_COOLDOWN_SECS, SPIDER_REACH

// The built-in numbers: single play's, which the file ships with (tests/monsters_headless.c proves the two agree).
MonstersConfig MonstersConfig_Defaults(void)
{
    const MonstersConfig d = {
        .alertSecs = ENEMY_ALERT_SECS, .sightRange = ENEMY_SIGHT_RANGE, .attackRange = ENEMY_ATTACK_RANGE,
        .windupSecs = ENEMY_WINDUP_SECS, .cooldownSecs = ENEMY_COOLDOWN_SECS, .damage = CYLINDER_DAMAGE,
        .chaseSpeed = ENEMY_CHASE_SPEED_BASE, .chaseSpeedStep = ENEMY_CHASE_SPEED_STEP,
        .gradeSpeed = { 0.75f, 1.0f, 1.25f }, .hitSlack = 1.15f, .attackHold = 1.35f,
        .spiderDamage = SPIDER_DAMAGE, .spiderWindupSecs = SPIDER_WINDUP_SECS, .spiderCooldownSecs = SPIDER_COOLDOWN_SECS, .spiderReach = SPIDER_REACH,
        .spiderSpeed = SPIDER_CHASE_SPEED, .spiderHealth = 90.0f, .spiderHealthPerTier = 30.0f,
    };
    return d;
}

static MonstersConfig g_cfg;
static bool g_set = false;

const MonstersConfig *MonstersConfig_Get(void)
{
    if (!g_set) { g_cfg = MonstersConfig_Defaults(); g_set = true; }
    return &g_cfg;
}

void MonstersConfig_Set(const MonstersConfig *c)
{
    if (!c) return;
    g_cfg = *c;
    g_set = true;
}
