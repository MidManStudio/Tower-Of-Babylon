// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net.md, section "net_move_sim.h and net_move_sim.c"
// ============================================================================
#ifndef NET_MOVE_SIM_H
#define NET_MOVE_SIM_H

#include "net_proto.h"
#include "../player/player_controller.h"
#include "../weapons/weapons.h"

// The part of the game the netcode runs so far: a player moving on a floor. Server and client both step a player with exactly this
// function from the same NetCmd, which is what makes prediction work: the client's guess is the server's answer unless something the
// client could not know got in the way. It is the same movement the single-player game uses (PlayerStep and the jump and slide rules).
// The rules now live in GameSim (src/sim/game_sim.h, docs/sim.md), for one player; when it takes several players it replaces this.
void NetSim_Spawn(PlayerController *p, float x, float z);
// Where a player appears (docs/spawn.md). `start` is where the floor says players begin. When nobody else is within NET_SPAWN_CROWD metres of it, that is the spot (false: not
// moved). Otherwise the spot is the one, among rings of 1.5, 3 and 4.5 m round the start, that is on clear floor (the body's width), can be walked to in a straight line and is
// FARTHEST from the nearest of the others (the start itself counts, so it is only left for a spot that is better); true when it moved. `others` are the (x, z) of the players
// in play. Always writes *x and *z.
#define NET_SPAWN_CROWD 3.0f
bool NetSim_SpawnSpot(const FloorMap *map, float startX, float startZ, const Vector2 *others, int n, float *x, float *z);
// What the weapon in hand allows, set before each step by the one who knows what is held (the server from its arsenal, the client from the weapon the server last said):
// leaning and aiming down the sights are for a gun in hand, on a player who is up (single play: game_sim.c). The gun's three ADS numbers are taken only while the player is
// at the hip, so swapping guns while aimed cannot jump the view. A step with no gun set (all the tests before docs/aim_lean.md) has neither.
void NetSim_SetGun(PlayerController *p, WeaponId held, bool up);
// The eye a shot leaves from: the standing eye, moved sideways and down by the lean exactly as the camera is (so a player who leans out from a corner shoots from where
// they see). The server plans every shot from it and the screen's own shot starts at the camera, which agree to a few centimetres.
Vector3 NetSim_ShotEye(const PlayerController *p);
void NetSim_Step(PlayerController *p, const NetCmd *cmd, const FloorMap *map);
// A command's NET_BTN_AIM (the fire pad held) starts the sights only if a gun is in hand (NetSim_SetGun); whether that gun is READY (Arsenal_AimReady) is decided by the caller,
// who takes the bit out of a command for a gun that is not: the client before it predicts and stores the command, the server before it steps, so a replay is the same run.
// The same step under the cheats that are on for the player (NET_CHEAT_*; docs/cheats.md): FAST doubles the walking and sprinting speed, INF_STAMINA keeps the stamina
// full and the player rested before and after the step. Both ends call this (the server for the player, the client to predict and to replay), with the flags the server
// last said, so a cheat never makes the screen run ahead of the server. With no flags it is NetSim_Step.
void NetSim_StepWith(PlayerController *p, const NetCmd *cmd, const FloorMap *map, uint8_t cheats);      // one fixed step of NET_TICK_SECS

void  NetSim_Capture(const PlayerController *p, NetOwnerState *out);                // the movement state, for the owner
void  NetSim_Apply(PlayerController *p, const NetOwnerState *s);                    // put it back (the view-only parts of the player are left as they are)
float NetSim_Error(const PlayerController *p, const NetOwnerState *s);              // how far apart they are: the position gap in metres, or a large number when anything else differs by enough to matter

void NetSim_Remote(const PlayerController *p, uint8_t id, NetRemote *out);         // what others are told

#endif
