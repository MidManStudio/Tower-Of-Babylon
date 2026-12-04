// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "gunfire.h and gunfire.c"
// ============================================================================
#include "gunfire.h"

#include "../projectiles/projectiles.h"

// The planning is gunfire_plan.c (it needs no projectile pool); this flies it.
int Gunfire_Shoot(const WeaponDef *def, const AimFrame *aim, const FloorMap *map, float spreadDeg, uint32_t *rng)
{
    ShotPlan plan;
    if (Gunfire_Plan(def, aim, map, spreadDeg, rng, &plan) == 0) return 0;
    int fired = 0;
    for (int i = 0; i < plan.n; ++i)
        if (Projectiles_Spawn(def->projectile, plan.origin, plan.dir[i], plan.speed[i], def->damage)) ++fired;
    return fired;
}
