// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/audio.md, section "remote_audio_headless.c"
// ============================================================================
// Checks what the other players of a session sound like (audio/remote_audio.h) with no sound card: which sound, where, and when it is NOT made (the first sight of a player, a
// respawn, a player who is down or out of the match). Inside a macro so mray's build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O1 -g -std=c99 -fsanitize=address,undefined -fno-sanitize-recover=all -DREMOTE_AUDIO_HEADLESS_TEST -Isrc -Iraylib/src tests/remote_audio_headless.c src/audio/remote_audio.c src/audio/audio_core.c src/net/net_proto.c src/net/net_wire.c -lm -o remote_audio_headless
// Run:
//   ./remote_audio_headless
#ifdef REMOTE_AUDIO_HEADLESS_TEST

#include <math.h>
#include <stdio.h>

#include "audio/remote_audio.h"
#include "weapons/weapons.h"
#include <string.h>

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

static const float DT = 1.0f / 60.0f;
static const uint8_t GROUND = NET_REM_GROUNDED;

// Walks player `id` `metres` along x at `speed` with `flags`; returns how many sounds of `kind` were made.
static int Walk(RemoteAudio *ra, int id, float *x, float metres, float speed, uint8_t flags, RemoteSoundKind kind, float *lastVolume)
{
    int count = 0;
    for (float d = 0.0f; d < metres; d += speed * DT) {
        *x += speed * DT;
        RemoteSound out[RA_MAX_OUT];
        const int n = RemoteAudio_Frame(ra, id, true, (Vector3){ *x, 0.0f, 0.0f }, flags, 0, DT, out);
        for (int i = 0; i < n; ++i) if (out[i].kind == kind) { ++count; if (lastVolume) *lastVolume = out[i].volume; }
    }
    return count;
}

int main(void)
{
    RemoteAudio ra; RemoteAudio_Reset(&ra);
    RemoteSound out[RA_MAX_OUT];

    printf("when nothing is heard\n");
    {
        Check(RemoteAudio_Frame(&ra, 1, true, (Vector3){ 5, 0, 5 }, GROUND, 0, DT, out) == 0, "the first sight of a player makes no sound");
        {   // (near the start of the world too: the first frame is not a move from nowhere)
            RemoteAudio fresh; RemoteAudio_Reset(&fresh);
            Check(RemoteAudio_Frame(&fresh, 2, true, (Vector3){ 2.0f, 0, 0 }, (uint8_t)(GROUND | NET_REM_SPRINTING), 5, DT, out) == 0, "even close to where the world starts (a first frame is not a walk from the origin)");
        }
        Check(RemoteAudio_Frame(&ra, 1, true, (Vector3){ 5, 0, 5 }, GROUND, 0, DT, out) == 0, "and standing still makes none");
        Check(RemoteAudio_Frame(&ra, 1, true, (Vector3){ 5 + RA_TELEPORT_METRES + 0.5f, 0, 5 }, GROUND, 0, DT, out) == 0, "a move of more than 3 m in one frame (a respawn, a lag spike) is not walking");
        Check(RemoteAudio_Frame(&ra, 1, false, (Vector3){ 0, 0, 0 }, 0, 0, DT, out) == 0 && !ra.p[1].seen, "a player who is not there makes none and is forgotten");
        Check(RemoteAudio_Frame(&ra, 1, true, (Vector3){ 40, 0, 0 }, GROUND, 0, DT, out) == 0, "and when they come back, the first frame is silent again");
        Check(RemoteAudio_Frame(&ra, -1, true, (Vector3){ 0, 0, 0 }, GROUND, 0, DT, out) == 0 && RemoteAudio_Frame(&ra, NET_MAX_PLAYERS, true, (Vector3){ 0, 0, 0 }, GROUND, 0, DT, out) == 0, "a player id that does not exist makes none");
        Check(RemoteAudio_Frame(&ra, 1, true, (Vector3){ 40, 0, 0 }, GROUND, 0, 0.0f, out) == 0, "and a frame of no time makes none");
    }

    printf("footsteps\n");
    {
        RemoteAudio r; RemoteAudio_Reset(&r);
        float x = 0.0f, vol = 0.0f;
        RemoteAudio_Frame(&r, 2, true, (Vector3){ x, 0, 0 }, GROUND, 0, DT, out);
        const int walked = Walk(&r, 2, &x, 10.0f, 4.5f, GROUND, RSND_STEP, &vol);
        Check(walked == 5 && fabsf(vol - 0.65f) < 1e-4f, "walking 10 m is 5 steps (a stride of 1.7 m), quieter");
        RemoteAudio rs2; RemoteAudio_Reset(&rs2);
        float x2 = 0.0f;
        RemoteAudio_Frame(&rs2, 2, true, (Vector3){ x2, 0, 0 }, (uint8_t)(GROUND | NET_REM_SPRINTING), 0, DT, out);
        const int ran = Walk(&rs2, 2, &x2, 10.0f, 7.6f, (uint8_t)(GROUND | NET_REM_SPRINTING), RSND_STEP, &vol);
        Check(ran == 4 && fabsf(vol - 1.0f) < 1e-4f, "sprinting 10 m is 4 steps (a stride of 2.3 m), louder");
        Check(Walk(&r, 2, &x, 10.0f, 4.5f, 0, RSND_STEP, NULL) == 0, "in the air there are no steps");
        Check(Walk(&r, 2, &x, 10.0f, 4.5f, (uint8_t)(GROUND | NET_REM_SLIDING), RSND_STEP, NULL) == 0, "sliding makes none either");
        Check(Walk(&r, 2, &x, 10.0f, 0.4f, GROUND, RSND_STEP, NULL) == 0, "creeping (under 0.6 m/s) makes none");
        Check(Walk(&r, 2, &x, 10.0f, 4.5f, (uint8_t)(GROUND | NET_REM_DOWNED), RSND_STEP, NULL) == 0, "a player who is down makes none");
        Check(Walk(&r, 2, &x, 10.0f, 4.5f, (uint8_t)(GROUND | NET_REM_AUDIENCE), RSND_STEP, NULL) == 0, "and one who is out of the match makes none");
        RemoteAudio_Frame(&r, 2, true, (Vector3){ x, 0, 0 }, GROUND, 0, DT, out);
        for (int i = 0; i < 20; ++i) RemoteAudio_Frame(&r, 2, true, (Vector3){ x, 0, 0 }, GROUND, 0, DT, out);
        Check(r.p[2].steps.dist == 0.0f, "standing still starts the next step fresh");
        RemoteSound o2[RA_MAX_OUT]; x += 0.05f;
        int n = RemoteAudio_Frame(&r, 2, true, (Vector3){ x, 0, 0 }, GROUND, 0, DT, o2);
        Check(n == 0, "(and a first small step is not yet a footfall)");
        float px = 7.0f; RemoteAudio_Frame(&r, 3, true, (Vector3){ px, 0, 3 }, GROUND, 0, DT, out);
        int where = 0; float sx = px;
        for (int i = 0; i < 200 && !where; ++i) { sx += 4.5f * DT; RemoteSound o3[RA_MAX_OUT]; if (RemoteAudio_Frame(&r, 3, true, (Vector3){ sx, 0, 3 }, GROUND, 0, DT, o3) > 0 && o3[0].kind == RSND_STEP) where = fabsf(o3[0].at.x - sx) < 1e-4f && o3[0].at.z == 3.0f; }
        Check(where, "a step is heard where the player is (it is positional)");
    }

    printf("slide, jump and landing\n");
    {
        RemoteAudio r; RemoteAudio_Reset(&r);
        RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 0, 0 }, GROUND, 0, DT, out);
        int n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 0.07f, 0, 0 }, (uint8_t)(GROUND | NET_REM_SLIDING), 0, DT, out);
        Check(n == 1 && out[0].kind == RSND_SLIDE, "a slide begins with its sound");
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 0.14f, 0, 0 }, (uint8_t)(GROUND | NET_REM_SLIDING), 0, DT, out);
        Check(n == 0, "and not again while it goes on");
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 0.21f, 0.01f, 0 }, 0, 0, DT, out);
        Check(n == 0, "(leaving the ground slowly is not a jump: under 1 m/s up)");
        RemoteAudio_Reset(&r);
        RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 0, 0 }, GROUND, 0, DT, out);
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 0.1f, 0 }, 0, 0, DT, out);
        Check(n == 1 && out[0].kind == RSND_JUMP, "leaving the ground going up fast is a jump");
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 0.1f + 0.1f, 0 }, 0, 0, DT, out);
        Check(n == 0, "and the rise that follows is not another");
        RemoteAudio_Reset(&r);
        RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 2.0f, 0 }, 0, 0, DT, out);
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 1.9f, 0 }, 0, 0, DT, out);
        Check(n == 0, "(a fall is silent)");
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 1.8f, 0 }, GROUND, 0, DT, out);
        Check(n == 1 && out[0].kind == RSND_LAND && out[0].volume >= 0.55f && out[0].volume <= 1.0f, "coming down fast enough is a landing, 55% to full volume by how hard");
        RemoteAudio_Reset(&r);
        RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 0.5f, 0 }, 0, 0, DT, out);
        RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 0.5f - 0.02f, 0 }, 0, 0, DT, out);
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 0.46f, 0 }, GROUND, 0, DT, out);
        Check(n == 0, "a soft landing (under 3 m/s down) makes none");
        RemoteAudio_Reset(&r);
        RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 3.0f, 0 }, 0, 0, DT, out);
        RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 3.0f - 0.1f, 0 }, 0, 0, DT, out);
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 2.9f, 0 }, (uint8_t)(GROUND | NET_REM_DOWNED), 0, DT, out);
        Check(n == 0, "a player who lands down makes none");
        RemoteAudio_Reset(&r);
        RemoteAudio_Frame(&r, 1, true, (Vector3){ 0, 0, 0 }, GROUND, 0, DT, out);
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 0.07f, 0, 0 }, (uint8_t)(GROUND | NET_REM_SLIDING | NET_REM_AUDIENCE), 0, DT, out);
        Check(n == 0, "a slide of someone out of the match makes none");
    }

    printf("a swing\n");
    {
        RemoteAudio r; RemoteAudio_Reset(&r);
        RemoteAudio_Frame(&r, 1, true, (Vector3){ 2, 0, 2 }, GROUND, 0, DT, out);
        int n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 2, 0, 2 }, GROUND, 5, DT, out);
        Check(n == 1 && out[0].kind == RSND_MELEE && out[0].at.x == 2.0f, "the hands starting to swing make the swing's sound where they are");
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 2, 0, 2 }, GROUND, 30, DT, out);
        Check(n == 0, "and not again while the swing goes on");
        RemoteAudio_Frame(&r, 1, true, (Vector3){ 2, 0, 2 }, GROUND, 0, DT, out);
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 2, 0, 2 }, GROUND, (uint8_t)(NET_ACT_LEFT | 3), DT, out);
        Check(n == 1 && out[0].kind == RSND_MELEE, "the next one (the other fist: bit 7 is which hand) is another");
        RemoteAudio_Frame(&r, 1, true, (Vector3){ 2, 0, 2 }, GROUND, 0, DT, out);
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 2, 0, 2 }, GROUND, NET_ACT_LEFT, DT, out);
        Check(n == 0, "only the hand bit is not a swing");
        RemoteAudio_Frame(&r, 1, true, (Vector3){ 2, 0, 2 }, (uint8_t)(GROUND | NET_REM_DOWNED), 0, DT, out);
        n = RemoteAudio_Frame(&r, 1, true, (Vector3){ 2, 0, 2 }, (uint8_t)(GROUND | NET_REM_DOWNED), 9, DT, out);
        Check(n == 0, "a player who is down swings at nothing");
    }

    printf("a shot someone else fired\n");
    {
        NetFxShot s; memset(&s, 0, sizeof s);
        s.shooter = 2; s.weapon = WEAPON_PISTOL; s.n = 1;
        NetFx_SetOrigin(&s, 3.5f, 0.6f, -4.25f);
        RemoteSound o;
        Check(RemoteAudio_Shot(&s, &o) && o.kind == RSND_SHOT && o.weapon == WEAPON_PISTOL && fabsf(o.at.x - 3.5f) < 0.02f && fabsf(o.at.y - 0.6f) < 0.02f && fabsf(o.at.z + 4.25f) < 0.02f && o.volume == 1.0f, "it is the gun's sound where the muzzle was");
        s.weapon = 0;
        Check(!RemoteAudio_Shot(&s, &o), "a shot of the hands makes no gun sound");
        s.weapon = NET_GEAR_MAX_ID + 1;
        Check(!RemoteAudio_Shot(&s, &o), "nor does a weapon that does not exist");
        Check(!RemoteAudio_Shot(NULL, &o), "nor does no shot");
    }

    printf("the pump after another player's shotgun\n");
    {
        NetFxShot s; memset(&s, 0, sizeof s);
        s.shooter = 2; s.weapon = WEAPON_SHOTGUN; s.n = 6;
        NetFx_SetOrigin(&s, -2.0f, 0.7f, 9.5f);
        RemoteAudio ra; RemoteAudio_Reset(&ra);
        RemoteSound out[RA_MAX_OUT];
        Check(RemoteAudio_QueuePump(&ra, &s), "a shotgun's blast queues a pump");
        Check(RemoteAudio_Due(&ra, 0.549f, out) == 0, "which is not heard just short of 0.55 s");
        Check(RemoteAudio_Due(&ra, 0.001f, out) == 1 && out[0].kind == RSND_PUMP && out[0].volume == 1.0f && fabsf(out[0].at.x + 2.0f) < 0.02f && fabsf(out[0].at.y - 0.7f) < 0.02f && fabsf(out[0].at.z - 9.5f) < 0.02f, "but is at 0.55 s, where the muzzle was");
        Check(RemoteAudio_Due(&ra, 1.0f, out) == 0, "and only once");
        RemoteAudio_QueuePump(&ra, &s);
        Check(RemoteAudio_Due(&ra, RA_PUMP_DELAY_SECS, out) == 1, "(a frame as long as the whole wait brings it)");
        RemoteAudio_QueuePump(&ra, &s);
        Check(RemoteAudio_Due(&ra, 0.0f, out) == 0 && RemoteAudio_Due(&ra, -1.0f, out) == 0 && RemoteAudio_Due(&ra, NAN, out) == 0, "a frame of no time, or a negative one, or a NaN, moves nothing");
        Check(RemoteAudio_Due(&ra, 0.6f, out) == 1, "(and the pump was still waiting)");
        s.weapon = WEAPON_PISTOL;
        Check(!RemoteAudio_QueuePump(&ra, &s) && RemoteAudio_Due(&ra, 5.0f, out) == 0, "a pistol shot has no pump");
        s.weapon = 0;
        Check(!RemoteAudio_QueuePump(&ra, &s), "nor has a punch");
        Check(!RemoteAudio_QueuePump(&ra, NULL) && !RemoteAudio_QueuePump(NULL, &s), "nor no shot, nor no queue");
        s.weapon = WEAPON_SHOTGUN;
        for (int i = 0; i < RA_PUMPS; ++i) Check(RemoteAudio_QueuePump(&ra, &s), "(a pump queued)");
        Check(!RemoteAudio_QueuePump(&ra, &s), "a seventh, with six waiting, is dropped");
        const int first = RemoteAudio_Due(&ra, 1.0f, out), second = RemoteAudio_Due(&ra, 0.01f, out);
        Check(first == RA_MAX_OUT && second == RA_PUMPS - RA_MAX_OUT && RemoteAudio_Due(&ra, 1.0f, out) == 0, "six that fall due at once are heard four and two: the ones that do not fit the frame wait for the next");
        RemoteAudio_QueuePump(&ra, &s);
        RemoteAudio_Reset(&ra);
        Check(RemoteAudio_Due(&ra, 5.0f, out) == 0, "a new game forgets the pumps that were waiting");
        s.shooter = 1; RemoteAudio_QueuePump(&ra, &s);
        RemoteAudio_Due(&ra, 0.3f, out);
        s.shooter = 3; RemoteAudio_QueuePump(&ra, &s);
        Check(RemoteAudio_Due(&ra, 0.3f, out) == 1 && RemoteAudio_Due(&ra, 0.3f, out) == 1, "each pump keeps its own clock");
    }

    printf("another player being hurt\n");
    {
        RemoteAudio ra; RemoteAudio_Reset(&ra);
        RemoteSound o;
        const Vector3 at = { 4.0f, 0.2f, -6.0f };
        Check(!RemoteAudio_Hurt(&ra, 1, true, 5, at, &o), "the first reading of a player's counter makes no sound, whatever it says");
        Check(!RemoteAudio_Hurt(&ra, 1, true, 5, at, &o), "and the same number again makes none");
        Check(RemoteAudio_Hurt(&ra, 1, true, 6, at, &o) && o.kind == RSND_HURT && o.volume == 0.9f && fabsf(o.at.x - 4.0f) < 1e-5f && fabsf(o.at.y - 0.2f) < 1e-5f && fabsf(o.at.z + 6.0f) < 1e-5f, "a counter that moved by one is a grunt, where they are");
        Check(!RemoteAudio_Hurt(&ra, 1, true, 6, at, &o), "(once)");
        Check(RemoteAudio_Hurt(&ra, 1, true, 9, at, &o), "three blows between two frames are one grunt");
        Check(RemoteAudio_Hurt(&ra, 1, true, 8, at, &o), "a counter that went back is still a change");
        Check(RemoteAudio_Hurt(&ra, 1, true, 255, at, &o) && RemoteAudio_Hurt(&ra, 1, true, 0, at, &o), "and it wraps at 256 (255 to 0 is a blow)");
        Check(!RemoteAudio_Hurt(&ra, 1, false, 77, at, &o), "a player who is not there makes no sound");
        Check(!RemoteAudio_Hurt(&ra, 1, true, 78, at, &o), "and when they come back the first reading is silent again, though the number is not what it was");
        Check(RemoteAudio_Hurt(&ra, 1, true, 79, at, &o), "(then the next change is heard)");
        Check(!RemoteAudio_Hurt(&ra, 2, true, 40, at, &o) && RemoteAudio_Hurt(&ra, 2, true, 41, at, &o), "each player has their own counter");
        Check(!RemoteAudio_Hurt(&ra, 1, true, 79, at, &o), "(the first one's, unmoved, is silent)");
        Check(!RemoteAudio_Hurt(&ra, -1, true, 1, at, &o) && !RemoteAudio_Hurt(&ra, NET_MAX_PLAYERS, true, 1, at, &o) && !RemoteAudio_Hurt(NULL, 1, true, 1, at, &o), "an id that does not exist, or no state, makes none");
        RemoteAudio_Hurt(&ra, -1, true, 1, at, &o);
        Check(!RemoteAudio_Hurt(&ra, -1, true, 2, at, &o) && !RemoteAudio_Hurt(&ra, NET_MAX_PLAYERS, true, 1, at, &o) && !RemoteAudio_Hurt(&ra, NET_MAX_PLAYERS, true, 2, at, &o), "(and a change of the counter of an id that does not exist is not heard either: it is not mapped onto a real player)");
        RemoteAudio_Reset(&ra);
        RemoteAudio_Hurt(&ra, 1, true, 3, at, &o);
        RemoteAudio_Reset(&ra);
        Check(!RemoteAudio_Hurt(&ra, 1, true, 9, at, &o), "a new game forgets what the counters were");
    }

    printf("\n%s (%d failures)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures);
    return g_failures ? 1 : 0;
}

#endif // REMOTE_AUDIO_HEADLESS_TEST
