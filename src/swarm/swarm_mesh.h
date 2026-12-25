// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/swarm.md, section "swarm_mesh.h and swarm_mesh.c"
// ============================================================================
#ifndef SWARM_MESH_H
#define SWARM_MESH_H

#include "swarm.h"

// The worms' skin, as triangles handed to a function: no drawing calls here, so a headless test (and an offline preview) can build the very
// mesh the game draws. swarm_draw.c gives them to rlgl.
typedef void (*SwarmTriFn)(void *user, Vector3 a, Color ca, Vector3 b, Color cb, Vector3 c, Color cc);     // wound counter-clockwise seen from outside

#define SWARM_SKIN_SIDES_NEAR 7
#define SWARM_SKIN_SIDES_FAR  4

// The skin's radius (metres) at dot k (0 the head) of a worm: small at the head, thickest skin_peak of the way along, tapering to the tail, with
// each segment and each worm a little different (skin_vary). Drawing only: the dots push each other with dot_radius as before.
float Swarm_SkinRadius(const Swarm *s, int worm, int k);

// One worm's skin between the last step's positions (alpha 0) and the newest (1). near: ribbed, with a mouth and teeth; far: a plain
// four-sided tube. light (0 to 1) is how lit the place is, fade (0 to 1) shrinks the dead. Returns how many triangles were handed over.
int Swarm_BuildWorm(const Swarm *s, int worm, float alpha, bool near, float light, float fade, SwarmTriFn tri, void *user);

#endif
