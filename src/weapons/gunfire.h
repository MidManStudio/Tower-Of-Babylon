// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "gunfire.h and gunfire.c"
// ============================================================================
#ifndef GUNFIRE_H
#define GUNFIRE_H

#include <stdint.h>

#include "weapons.h"
#include "../dungeon/dungeon_types.h"

// Turns one pull of the trigger into projectiles: where they start, which way each goes, how fast, and what each carries.
// The arsenal says a shot happened and spends the ammo; this fires it. Everything about the shot except the aim comes from
// the weapon's row in weapons.mdix and its projectile config in projectiles.mdix.
//
//   * The shot is aimed at the point the crosshair is on (the first wall along the view ray, at least 2.5 m and at most
//     40 m away), not parallel to it, so what is under the crosshair is what is hit even though the muzzle is off to the
//     side and below the eye.
//   * It starts at the weapon's own muzzle (Aim_MuzzleFor), unless a wall is between the eye and the muzzle (the player is pressed against it), in which
//     case it starts just in front of the wall, so a shot cannot be fired through it.
//   * Pellets are spread by pattern over spreadDeg degrees; `rng` is the random state (the caller owns it).
// map may be NULL (no walls to consider). Returns the number of projectiles fired.
int Gunfire_Shoot(const WeaponDef *def, const AimFrame *aim, const FloorMap *map, float spreadDeg, uint32_t *rng);

// The same shot as numbers, without flying it: where it leaves the gun and, for each pellet, its direction and its speed. Gunfire_Shoot is this followed by
// one Projectiles_Spawn per pellet (so the two cannot disagree: the single-player game flies the pellets, the server of a session judges them where they
// would go, net_shoot.h). `rng` is used in the same order as Gunfire_Shoot always did (the directions, then a speed per pellet), so a seed throws the same pellets.
// Returns the number of pellets (0: the weapon fires nothing: out->n is 0 too).
#define GUNFIRE_MAX_PELLETS 32
typedef struct { Vector3 origin; int n; Vector3 dir[GUNFIRE_MAX_PELLETS]; float speed[GUNFIRE_MAX_PELLETS]; } ShotPlan;
int Gunfire_Plan(const WeaponDef *def, const AimFrame *aim, const FloorMap *map, float spreadDeg, uint32_t *rng, ShotPlan *out);

#endif
