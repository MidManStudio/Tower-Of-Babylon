// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net_shots.md, section "net_shoot.h and net_shoot.c"
// ============================================================================
#ifndef NET_SHOOT_H
#define NET_SHOOT_H

#include <stdbool.h>
#include <stdint.h>

#include "../dungeon/dungeon_types.h"
#include "../projectiles/projectile_config.h"
#include "../weapons/gunfire.h"

// How the server of a session judges a gun's shot (slice S3c of docs/gvex_session.md): no projectile flies. Each pellet of the plan (Gunfire_Plan: the same
// origin, directions and speeds the single-player game flies) is a ray, and the question is the first body it reaches before a wall or the end of its
// range. Pure arithmetic over the floor and a list of bodies: no pool, no creatures' world, nothing at file scope, so it is tested on its own.
//
// A body is a vertical cylinder with its feet at pos.y (the shape the creatures are drawn and hit with everywhere else: enemy_plan.h). The pellet's own radius
// (the projectile config's) is added to the body's, and to its top and bottom, exactly as the single-player hit test adds it.
typedef struct { uint16_t id; Vector3 pos; float radius, height; } NetShootTarget;
// What one shot did to one body: the damage summed over every pellet that reached it, and how many did.
typedef struct { uint16_t id; float damage; int pellets; } NetShootHit;

// The distance along the ray (origin, unit dir) at which it first touches the cylinder, within [0, maxT]; false when it does not. A ray that starts inside
// the cylinder touches it at 0. `grow` is added to the radius and to the height at both ends.
bool NetShoot_RayCylinder(Vector3 origin, Vector3 dir, float maxT, Vector3 pos, float radius, float height, float grow, float *t);

// Judges the shot. For each pellet: it flies `reach` metres (the config's maxRange or what its speed covers in its lifetime, the shorter) unless a wall of
// `map` (NULL: none) is nearer; it hits the nearest body on the way, or with a piercing config the nearest maxHits of them; a hit does `damage` after the
// config's falloff over the distance flown. Gravity and the flight time are ignored (the drop is a few centimetres at the ranges of these guns, and a
// hit lands in the tick of the shot). Returns the number of bodies hit and fills `out` (at most `max`, in the order they were first hit).
int NetShoot_Judge(const FloorMap *map, const ShotPlan *plan, const ProjectileConfig *cfg, float damage,
                   const NetShootTarget *targets, int nTargets, NetShootHit *out, int max);

// A pellet's speed on the wire (net_proto.h, NetFxShot): 0 to 255 from the config's slowest speed to its fastest, and back.
uint8_t NetShoot_SpeedByte(const ProjectileConfig *cfg, float speed);
float   NetShoot_SpeedFromByte(const ProjectileConfig *cfg, uint8_t b);

#endif
