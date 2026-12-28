// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/enemies.md, section "monsters.mdix"
// ============================================================================
#ifndef MONSTERS_CONFIG_H
#define MONSTERS_CONFIG_H

#include <stdbool.h>

#include "../config/mdix_doc.h"

// The creatures' numbers (assets/config/monsters.mdix), one table for both creature systems: single play's cylinder enemy (enemy_manager.c) and a
// session's ghoul (gvex_world.c). Before a file is loaded the built-in numbers are in use (the same ones the file ships with).
typedef struct {
    float alertSecs, sightRange, attackRange, windupSecs, cooldownSecs, damage;
    float chaseSpeed, chaseSpeedStep;
    float gradeSpeed[3];            // slow, medium, runner: times the chase speed
    float hitSlack, attackHold;     // the session's: how far past attack_range a blow still lands, and how far it takes to make it leave the attack
    // The Aracnid (spider_ai.c), the same in single play and in a session.
    float spiderDamage, spiderWindupSecs, spiderCooldownSecs, spiderReach, spiderSpeed, spiderHealth, spiderHealthPerTier;
} MonstersConfig;

const MonstersConfig *MonstersConfig_Get(void);
void MonstersConfig_Set(const MonstersConfig *c);
MonstersConfig MonstersConfig_Defaults(void);

// monsters_load.c, which needs the config layer: the loader of the file and its registration (call before GameConfig_Init).
bool MonstersConfig_LoadFrom(const MdixDoc *doc, char *err, int errCap);
void Monsters_Register(void);

#endif
