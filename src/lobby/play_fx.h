// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net_shots.md, section "play_fx.h and play_fx.c"
// ============================================================================
#ifndef PLAY_FX_H
#define PLAY_FX_H

#include <stdbool.h>
#include <stdint.h>

#include "../dungeon/dungeon_types.h"
#include "../net/net_client.h"
#include "../weapons/weapons.h"

// What a session's screen shows of shots and blows (docs/net_shots.md). It decides nothing: the server judges every shot and blow, and these are the pictures.
//   * Tracers: the pellets are real projectiles in the single-player game's pool (projectiles.h), drawn as glowing streaks, ended by a wall with a spark. The player's own shot is
//     planned and flown at once on their screen from their own camera (nothing waits for the network); another player's comes from the server's NET_MSG_FX with the origin,
//     directions and speeds the server planned. A tracer also ends on a creature's body, as the screen shows the creature, so it does not fly through one it hit.
//   * The hit marker: the server counts the player's own attacks that hurt a creature (and that killed one) in the owner state; when the count moves the marker shows.
// No file-scope state beyond the pool and the few numbers below; PlayFx_Reset starts everything over (a session begins or ends).

void PlayFx_Reset(void);

// The creatures as the screen is drawing them this frame (NetClient_MonsterViews), with the bodies EnemyLook gives them, for tracers to end on; `viewer` is the camera.
// It also watches their health: a creature whose health fell since the last frame has been hit (by anyone), and gets a burst of sparks and a flash on the side facing the viewer
// and a hurt strength (PlayFx_Hurt) the drawing uses; one that is gone after being hurt has died, and bursts hard where it stood.
void PlayFx_SetBodies(const NetMonsterView *views, int n, uint32_t mapSeed, Vector3 viewer);
// 0 to 1: 1 the frame a creature was hit, fading in about a fifth of a second (0 for an id that is not there). The drawing makes it white-hot, then red, with a glow and a lean.
float   PlayFx_Hurt(int monsterId);
// How far, as a horizontal vector, to draw a hurt creature pushed back this frame (away from the viewer; about 20 cm at the first instant, eased out): the flinch.
Vector3 PlayFx_HurtShift(int monsterId);
// The worm swarm's health box as the screen is drawing it (there false: none, or dead): a tracer ends on it too.
void PlayFx_SetSwarmBox(bool there, Vector3 core, float half);
// The Aracnids' body spheres as the screen is drawing them (at most 12; n 0: none).
void PlayFx_SetSpheres(const Vector3 *centers, const float *radii, int n);
// A ProjectileHitFn: true when the sphere is inside one of those bodies (it adds nothing: no damage is done on a screen).
bool PlayFx_BodyHit(Vector3 pos, float radius, float damage);

// The player's own shot: planned from `cam` (the view the player is looking through) exactly as single play plans it and put in the pool. Returns the pellets flown.
int  PlayFx_SpawnOwn(const WeaponDef *def, const Camera3D *cam, const FloorMap *map, float spreadDeg);
// Another player's shot from the wire (a bad weapon id or a weapon that is not a gun flies nothing). Returns the pellets flown.
int  PlayFx_SpawnRemote(const NetFxShot *shot);
// Flies the tracers for `dt` seconds and ends them on walls and bodies.
void PlayFx_Step(float dt, const FloorMap *map);

// The counters the server keeps (NetClient_HitCounts). True when one of the player's attacks hurt a creature since the last call (*kill: one died). The first call after a
// reset only learns the counters, so a count that was already running does not show a marker.
bool PlayFx_NoteHits(uint8_t hits, uint8_t kills, bool *kill);
// The marker's strengths, 1 on the frame of the hit and fading to 0 (a kill's lasts longer), for ScreenFx_DrawHitMarker.
void PlayFx_Marker(float dt, float *hit, float *kill);

#endif
