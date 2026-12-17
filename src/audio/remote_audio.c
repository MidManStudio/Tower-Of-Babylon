// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/audio.md, section "remote_audio.h and remote_audio.c"
// ============================================================================
#include "remote_audio.h"

#include <math.h>
#include <string.h>

#include "../weapons/weapons.h"

#define WALK_STRIDE    1.70f      // metres per footstep walking and sprinting: the same as the player's own (audio_events.c)
#define SPRINT_STRIDE  2.30f
#define MIN_SPEED      0.6f       // below this they are standing (no steps)
#define HARD_LAND_VY  -3.0f       // the vertical speed above which a landing is heard

void RemoteAudio_Reset(RemoteAudio *ra) { memset(ra, 0, sizeof *ra); }

static void Add(RemoteSound out[RA_MAX_OUT], int *n, RemoteSoundKind kind, Vector3 at, float volume)
{
    if (*n >= RA_MAX_OUT) return;
    out[*n] = (RemoteSound){ .kind = kind, .at = at, .weapon = 0, .volume = volume };
    ++*n;
}

int RemoteAudio_Frame(RemoteAudio *ra, int id, bool present, Vector3 pos, uint8_t flags, uint8_t act, float dt, RemoteSound out[RA_MAX_OUT])
{
    if (id < 0 || id >= NET_MAX_PLAYERS) return 0;
    RemoteAudioPlayer *p = &ra->p[id];
    int n = 0;
    if (!present) { p->seen = false; return 0; }

    const float dx = pos.x - p->last.x, dz = pos.z - p->last.z;
    const float flat = sqrtf(dx * dx + dz * dz);
    if (!p->seen || flat > RA_TELEPORT_METRES || !(dt > 0.0f)) {            // first sight, or they were moved: start from here, silently
        p->seen = true; p->last = pos; p->flags = flags; p->act = act; p->vy = 0.0f; p->steps.dist = 0.0f;
        return 0;
    }
    const float speed = flat / dt, vy = (pos.y - p->last.y) / dt;
    const bool up = !(flags & (NET_REM_AUDIENCE | NET_REM_DOWNED));          // out of the match or down: no sound of moving
    const bool grounded = (flags & NET_REM_GROUNDED) != 0, wasGrounded = (p->flags & NET_REM_GROUNDED) != 0;
    const bool sliding = (flags & NET_REM_SLIDING) != 0, wasSliding = (p->flags & NET_REM_SLIDING) != 0;
    const bool sprinting = (flags & NET_REM_SPRINTING) != 0;

    if (up) {
        if (sliding && !wasSliding) Add(out, &n, RSND_SLIDE, pos, 1.0f);
        if (!grounded && wasGrounded && vy > 1.0f) Add(out, &n, RSND_JUMP, pos, 1.0f);                       // left the ground going up (a fall is silent)
        if (grounded && !wasGrounded && p->vy < HARD_LAND_VY) {                                              // came down fast enough to be heard
            const float hard = (-p->vy + HARD_LAND_VY) / 9.0f;
            Add(out, &n, RSND_LAND, pos, 0.55f + (hard > 0.45f ? 0.45f : hard));
        }
        if (grounded && !sliding && speed > MIN_SPEED) {
            if (Footsteps_Advance(&p->steps, speed * dt, sprinting ? SPRINT_STRIDE : WALK_STRIDE)) Add(out, &n, RSND_STEP, pos, sprinting ? 1.0f : 0.65f);
        } else if (speed < 0.3f) {
            p->steps.dist = 0.0f;                                                                            // standing still: the next step starts fresh
        }
        if (NET_ACT_PHASE(act) != 0 && NET_ACT_PHASE(p->act) == 0) Add(out, &n, RSND_MELEE, pos, 1.0f);   // a swing or a punch begins
    }
    p->last = pos; p->flags = flags; p->act = act; p->vy = vy;
    return n;
}

bool RemoteAudio_Shot(const NetFxShot *shot, RemoteSound *out)
{
    if (!shot || shot->weapon == 0 || shot->weapon > NET_GEAR_MAX_ID) return false;
    float o[3];
    NetFx_Origin(shot, o);
    *out = (RemoteSound){ .kind = RSND_SHOT, .at = { o[0], o[1], o[2] }, .weapon = shot->weapon, .volume = 1.0f };
    return true;
}

bool RemoteAudio_QueuePump(RemoteAudio *ra, const NetFxShot *shot)
{
    if (!ra || !shot || shot->weapon != WEAPON_SHOTGUN) return false;
    float o[3];
    NetFx_Origin(shot, o);
    for (int i = 0; i < RA_PUMPS; ++i)
        if (!ra->pump[i].used) { ra->pump[i] = (RemotePump){ .used = true, .at = { o[0], o[1], o[2] }, .left = RA_PUMP_DELAY_SECS }; return true; }
    return false;
}

int RemoteAudio_Due(RemoteAudio *ra, float dt, RemoteSound out[RA_MAX_OUT])
{
    int n = 0;
    if (!ra || !(dt > 0.0f)) return 0;
    for (int i = 0; i < RA_PUMPS; ++i) {
        RemotePump *p = &ra->pump[i];
        if (!p->used) continue;
        p->left -= dt;
        if (p->left > 0.0f) continue;
        if (n < RA_MAX_OUT) { Add(out, &n, RSND_PUMP, p->at, 1.0f); p->used = false; }          // (one that does not fit this frame waits for the next)
    }
    return n;
}

bool RemoteAudio_Hurt(RemoteAudio *ra, int id, bool present, uint8_t count, Vector3 pos, RemoteSound *out)
{
    if (!ra || id < 0 || id >= NET_MAX_PLAYERS) return false;
    RemoteAudioPlayer *p = &ra->p[id];
    if (!present) { p->hurtKnown = false; return false; }
    const bool known = p->hurtKnown, moved = p->hurt != count;
    p->hurtKnown = true; p->hurt = count;
    if (!known || !moved) return false;
    *out = (RemoteSound){ .kind = RSND_HURT, .at = pos, .weapon = 0, .volume = 0.9f };
    return true;
}
