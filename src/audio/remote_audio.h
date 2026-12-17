// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/audio.md, section "remote_audio.h and remote_audio.c"
// ============================================================================
#ifndef REMOTE_AUDIO_H
#define REMOTE_AUDIO_H

#include <stdbool.h>
#include <stdint.h>

#include "raylib.h"
#include "audio_core.h"
#include "../net/net_proto.h"

// What the other players of a session sound like: the sounds are worked out from what the screen already knows of them (where they are, their flags, their hands) and the
// shots the server tells about, so no byte of the wire is spent on sound. Pure (no sound card): this module only says WHICH sound happens WHERE; audio_events.c plays it with
// Audio_PlayAt, so the distance and the side come from the listener.

typedef enum { RSND_NONE = 0, RSND_STEP, RSND_SLIDE, RSND_JUMP, RSND_LAND, RSND_MELEE, RSND_SHOT, RSND_PUMP, RSND_HURT } RemoteSoundKind;

typedef struct { RemoteSoundKind kind; Vector3 at; int weapon; float volume; } RemoteSound;    // weapon: for RSND_SHOT, the WeaponId

typedef struct {
    bool       seen;            // the player was there last frame (the first frame, and a jump of position, make no sound)
    Vector3    last;
    uint8_t    flags, act;
    float      vy;              // vertical speed last frame
    bool       hurtKnown;       // the hurt counter was read last frame (the first reading, and one after they were not there, make no sound)
    uint8_t    hurt;
    Footsteps  steps;
} RemoteAudioPlayer;

#define RA_PUMPS 6                 // pumps waiting for their moment (a shotgun is fired about once a second, and the sound is heard from a few metres)
#define RA_PUMP_DELAY_SECS 0.55f   // the pump comes this long after the blast: the same as the player's own (audio_events.c PUMP_DELAY_SECS)

typedef struct { bool used; Vector3 at; float left; } RemotePump;

typedef struct { RemoteAudioPlayer p[NET_MAX_PLAYERS]; RemotePump pump[RA_PUMPS]; } RemoteAudio;

#define RA_MAX_OUT 4            // sounds one player can make in one frame
#define RA_TELEPORT_METRES 3.0f // a move this far in one frame is a respawn or a lag spike, not walking

void RemoteAudio_Reset(RemoteAudio *ra);
// One frame of one other player. `present`: the screen has them (interpolated position `pos`, NET_REM_* `flags`, what their hands do `act`, `dt` seconds since the last frame).
// Writes up to RA_MAX_OUT sounds and returns how many. A player who is out of the match (audience) or down makes no sound of movement.
int  RemoteAudio_Frame(RemoteAudio *ra, int id, bool present, Vector3 pos, uint8_t flags, uint8_t act, float dt, RemoteSound out[RA_MAX_OUT]);
// A shot the server told about (another player's): the gun's sound where the muzzle is. False for a shot with no gun sound (not a gun, or out of range of WeaponId).
bool RemoteAudio_Shot(const NetFxShot *shot, RemoteSound *out);
// The shotgun's pump after another player's blast (docs/audio.md): a shot of a shotgun queues one, at the muzzle, RA_PUMP_DELAY_SECS ahead; any other shot, or none, queues nothing.
// A full queue drops the new one. True when one was queued. RemoteAudio_Due moves the clocks on by `dt` and returns (up to RA_MAX_OUT) the pumps whose time has come, as RSND_PUMP.
bool RemoteAudio_QueuePump(RemoteAudio *ra, const NetFxShot *shot);
// Another player being hurt (NetRemote.hurt: a counter the server moves each time their health falls, docs/audio.md): when the counter has moved since the last frame, one RSND_HURT
// where they are, however far it moved (blows between two frames are one grunt). The first reading of a player, and the first after they were away, make none.
bool RemoteAudio_Hurt(RemoteAudio *ra, int id, bool present, uint8_t count, Vector3 pos, RemoteSound *out);
int  RemoteAudio_Due(RemoteAudio *ra, float dt, RemoteSound out[RA_MAX_OUT]);

#endif
