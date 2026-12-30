// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/lobby.md, section "play_ui.h and play_ui.c"
// ============================================================================
#include "play_ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../dungeon/dungeon_renderer.h"
#include "../dungeon/staircase.h"
#include "../enemies/enemy_plan.h"
#include "../gvex/gvex_world.h"
#include "../hud/cheat_panel.h"
#include "../hud/hud.h"
#include "../input/input.h"
#include "../net/net_modes.h"
#include "../net/net_floor.h"
#include "../dungeon/floor_access.h"
#include "../net/net_spiders.h"
#include "../net/net_swarm.h"
#include "../net/net_vitals.h"
#include "../weapons/pickups.h"
#include "../weapons/weapons.h"
#include "../lighting/lighting.h"
#include "../platform/platform.h"
#include "../ui/highp_shader.h"
#include "../flashlight/flashlight.h"
#include "../ui/screen_fx.h"
#include "session_ui.h"
#include "touch_view.h"
#include "play_fx.h"

static Rectangle R(UiRect r) { return (Rectangle){ r.x, r.y, r.w, r.h }; }

Color PlayUI_PlayerColor(int id)
{
    static const Color c[NET_MAX_PLAYERS] = { { 232, 132, 48, 255 }, { 70, 160, 232, 255 }, { 112, 200, 100, 255 }, { 206, 92, 206, 255 } };
    return c[(id < 0 ? 0 : id) % NET_MAX_PLAYERS];
}

static NetFloorView g_floor;                // this screen's copy of the floor's stair clock (net_floor.h)
static int   g_litFloor;                    // the floor the lights were built for
static float g_floorFade;                   // black, 1 down to 0, as a floor climbed to appears
static char  g_toast[NET_FLOOR_TEXT];       // the floor's latest message
static float g_toastT;                      // seconds it stays up

void PlayUI_Begin(const NetSession *s)
{
    Lighting_BuildForFloor(&s->client.map, s->client.floorNumber);     // the session's floor, not the one solo play was on
    memset(&g_floor, 0, sizeof g_floor);
    g_litFloor = s->client.floorNumber; g_floorFade = 0.0f; g_toastT = 0.0f;
}

void PlayUI_Toast(const char *text)
{
    snprintf(g_toast, sizeof g_toast, "%s", text);
    g_toastT = 3.5f;
}

static bool StandingHere(const NetClient *c) { return c->vit.status == NETV_ALIVE && !NetClient_GoneUp(c); }

void PlayUI_FloorPrompt(const NetSession *s, HudView *hv)
{
    NetFloorView_Prompt(&g_floor, &s->client.map, s->client.player.position, StandingHere(&s->client), hv);
}

// The floor and its clock for this frame: the screen's copy told what the server says, the lights built again on a new floor.
static void FollowFloorView(const NetClient *c)
{
    SimEventQueue q;
    SimEvents_Clear(&q);
    if (NetFloorView_Update(&g_floor, &c->map, c->floorNumber, &c->floorNow, &q) && g_litFloor != c->floorNumber) {
        Lighting_BuildForFloor(&c->map, c->floorNumber);
        g_litFloor = c->floorNumber; g_floorFade = 1.0f;
        PlayFx_Reset();                                     // no tracers or bodies of the floor below
    }
    SimEvent ev;
    while (SimEvents_Pop(&q, &ev)) if (ev.kind == SIMEV_TOAST) PlayUI_Toast(ev.text);
}

static Color Lit(Color c, float light)
{
    const float k = 0.30f + 0.70f * (light < 0.0f ? 0.0f : (light > 1.0f ? 1.0f : light));
    return (Color){ (unsigned char)((float)c.r * k), (unsigned char)((float)c.g * k), (unsigned char)((float)c.b * k), 255 };
}

// One other player: a body, a head and a nose that shows which way they face; as dark as the place they stand in.
static float g_vitFlash;                    // drawing only: the red flash after the player lost health or extra health, 1 down to 0
static float g_vitLast = -1.0f;             // and the hp + extra the server last said, to see a loss

// A weapon lying on the floor (docs/items.md): a small bar that bobs and glows a little, in the colour of what it is. Lit like everything else.
static void DrawItem(const NetClientItem *it, double nowMs)
{
    Color col; Vector3 size = { 0.55f, 0.10f, 0.12f };
    switch (it->kind) {
        case PICKUP_PIPE:    col = (Color){ 150, 150, 165, 255 }; size = (Vector3){ 0.70f, 0.07f, 0.07f }; break;
        case PICKUP_PISTOL:  col = (Color){ 70, 75, 95, 255 };    size = (Vector3){ 0.30f, 0.12f, 0.08f }; break;
        case PICKUP_SHOTGUN: col = (Color){ 200, 115, 50, 255 };  size = (Vector3){ 0.75f, 0.10f, 0.10f }; break;
        case PICKUP_RIFLE:   col = (Color){ 95, 140, 75, 255 };   size = (Vector3){ 0.80f, 0.09f, 0.09f }; break;
        case PICKUP_MEDKIT:     col = (Color){ 225, 60, 60, 255 };   size = (Vector3){ 0.32f, 0.20f, 0.24f }; break;
        case PICKUP_STIM:       col = (Color){ 90, 220, 230, 255 };  size = (Vector3){ 0.28f, 0.07f, 0.07f }; break;
        case PICKUP_FLASHLIGHT: col = (Color){ 235, 220, 140, 255 }; size = (Vector3){ 0.30f, 0.09f, 0.09f }; break;
        case PICKUP_BATTERY:    col = (Color){ 70, 170, 90, 255 };   size = (Vector3){ 0.10f, 0.20f, 0.10f }; break;
        case PICKUP_AMMO: case PICKUP_SHELLS: case PICKUP_RIFLE_AMMO: col = (Color){ 190, 160, 70, 255 }; size = (Vector3){ 0.22f, 0.12f, 0.16f }; break;
        default:             col = (Color){ 200, 200, 200, 255 }; break;
    }
    const float t = (float)(nowMs / 1000.0), bob = 0.30f + 0.06f * sinf(t * 2.0f + (float)it->id);
    const Vector3 at = { it->pos.x, bob, it->pos.z };
    const Color lit = Lit(col, Lighting_AtPoint(at));
    DrawCube(at, size.x, size.y, size.z, lit);
    DrawCubeWires(at, size.x * 1.15f, size.y * 1.4f, size.z * 1.4f, Fade(WHITE, 0.35f + 0.2f * sinf(t * 3.0f)));
}

// What another player holds, from their right hand, as simple shapes in the direction they face: a pipe, a pistol, a shotgun, a rifle (docs/net_shots.md). Nothing for the hands.
static Vector3 Along(Vector3 o, float yaw, float fwd, float right, float up)
{
    return (Vector3){ o.x + sinf(yaw) * fwd - cosf(yaw) * right, o.y + up, o.z + cosf(yaw) * fwd + sinf(yaw) * right };
}
static void DrawHeld(Vector3 feet, float yaw, int weapon, uint8_t act)
{
    if (weapon <= 0) return;
    const float light = Lighting_AtPoint(feet);
    const Color steel = Lit((Color){ 70, 72, 80, 255 }, light), pipe = Lit((Color){ 150, 152, 160, 255 }, light), wood = Lit((Color){ 110, 74, 44, 255 }, light);
    const float u = (float)NET_ACT_PHASE(act) / 127.0f;                                   // how far along the blow is, or how fresh the kick
    const bool gun = weapon == WEAPON_PISTOL || weapon == WEAPON_SHOTGUN || weapon == WEAPON_RIFLE;
    const float kick = gun ? u : 0.0f;                                                     // a shot throws the gun back, and a flash shows at its mouth for the first moments
    const Vector3 hand = Along(feet, yaw, 0.10f - 0.07f * kick, 0.17f, 0.36f + 0.03f * kick);
    float tip = 0.0f;
    switch (weapon) {
    case WEAPON_PIPE: {                                                                    // at rest it points forward and up; a swing comes over the top and down in front
        const float a = act ? (75.0f - 115.0f * u) * 0.0174533f : 0.30f;
        const Vector3 base = Along(hand, yaw, -0.05f, 0, 0), end = Along(base, yaw, 0.45f * cosf(a), 0, 0.45f * sinf(a));
        DrawCylinderEx(base, end, 0.022f, 0.022f, 8, pipe);
        break; }
    case WEAPON_PISTOL:
        DrawCylinderEx(hand, Along(hand, yaw, 0.17f, 0, 0), 0.024f, 0.022f, 8, steel);
        DrawCylinderEx(Along(hand, yaw, 0.0f, 0, 0), Along(hand, yaw, -0.02f, 0, -0.09f), 0.02f, 0.02f, 6, wood);
        tip = 0.17f;
        break;
    case WEAPON_SHOTGUN:
        DrawCylinderEx(Along(hand, yaw, -0.05f, 0, 0), Along(hand, yaw, 0.50f, 0, 0.03f), 0.03f, 0.028f, 8, steel);
        DrawCylinderEx(Along(hand, yaw, -0.05f, 0, 0), Along(hand, yaw, -0.24f, 0, -0.05f), 0.034f, 0.026f, 8, wood);
        tip = 0.52f;
        break;
    case WEAPON_RIFLE:
        DrawCylinderEx(Along(hand, yaw, -0.08f, 0, 0), Along(hand, yaw, 0.58f, 0, 0.03f), 0.024f, 0.02f, 8, steel);
        DrawCylinderEx(Along(hand, yaw, -0.08f, 0, 0), Along(hand, yaw, -0.26f, 0, -0.05f), 0.032f, 0.024f, 8, wood);
        DrawCylinderEx(Along(hand, yaw, 0.10f, 0, -0.01f), Along(hand, yaw, 0.12f, 0, -0.11f), 0.022f, 0.022f, 6, steel);
        tip = 0.60f;
        break;
    default: break;
    }
    if (gun && u > 0.55f) {                                                                // the muzzle flash: a hot ball and a bright core, unlit
        const Vector3 m = Along(hand, yaw, tip, 0, 0.02f);
        const float k = (u - 0.55f) / 0.45f;
        DrawSphere(m, 0.05f + 0.05f * k, (Color){ 255, 190, 70, 255 });
        DrawSphere(m, 0.03f + 0.03f * k, (Color){ 255, 255, 220, 255 });
    }
}

// The fists, as spheres on short arms: at rest low at the sides, and in a punch the one that throws it goes out in front of the body and comes back (act: which one and how far).
static void DrawFists(Vector3 feet, float yaw, int weapon, uint8_t act, Color skin)
{
    const float u = (float)NET_ACT_PHASE(act) / 127.0f, e = act ? sinf(u * 3.14159265f) : 0.0f;       // out and back
    const bool punching = act != 0 && weapon == WEAPON_HANDS;
    for (int side = 0; side < 2; ++side) {                                                 // 0 the right fist, 1 the left
        if (side == 0 && weapon > 0) continue;                                              // the right hand holds the weapon
        const float lateral = side == 0 ? 0.19f : -0.19f;
        const bool thrown = punching && ((act & NET_ACT_LEFT) != 0) == (side == 1);
        const float out = thrown ? e : 0.0f;
        const Vector3 shoulder = Along(feet, yaw, 0.02f, lateral, 0.38f);
        const Vector3 fist = Along(feet, yaw, 0.12f + 0.44f * out, lateral * (1.0f - 0.55f * out), 0.27f + 0.08f * out);
        DrawCylinderEx(shoulder, fist, 0.034f, 0.03f, 6, skin);
        DrawSphere(fist, thrown && out > 0.5f ? 0.062f : 0.05f, thrown ? (Color){ (unsigned char)(skin.r / 2 + 128), (unsigned char)(skin.g / 2 + 128), (unsigned char)(skin.b / 2 + 128), 255 } : skin);
    }
}

// Another player. A downed one (docs/vitals.md) lies on the floor along the way they face, paler, so a teammate sees who to heal.
static void DrawFigure(Vector3 feet, float yaw, int id, bool downed, int weapon, uint8_t act, bool lamp, bool shielded)
{
    Color col = Lit(PlayUI_PlayerColor(id), Lighting_AtPoint(feet));
    if (downed) {
        col = (Color){ (unsigned char)(col.r / 2 + 70), (unsigned char)(col.g / 2 + 70), (unsigned char)(col.b / 2 + 70), 255 };
        const float lx = sinf(yaw), lz = cosf(yaw);
        const Vector3 a = { feet.x - lx * 0.32f, feet.y + 0.14f, feet.z - lz * 0.32f }, b = { feet.x + lx * 0.28f, feet.y + 0.14f, feet.z + lz * 0.28f };
        DrawCylinderEx(a, b, 0.16f, 0.14f, 10, col);
        DrawSphere((Vector3){ b.x + lx * 0.12f, b.y + 0.02f, b.z + lz * 0.12f }, 0.10f, col);
        return;
    }
    DrawCylinderEx((Vector3){ feet.x, feet.y + 0.05f, feet.z }, (Vector3){ feet.x, feet.y + 0.50f, feet.z }, 0.17f, 0.15f, 10, col);
    DrawSphere((Vector3){ feet.x, feet.y + 0.62f, feet.z }, 0.10f, col);
    const float fx = sinf(yaw), fz = cosf(yaw);
    DrawCube((Vector3){ feet.x + fx * 0.10f, feet.y + 0.62f, feet.z + fz * 0.10f }, 0.05f, 0.05f, 0.05f, Lit(WHITE, Lighting_AtPoint(feet)));
    if (lamp) {                                                                // their flashlight is on: a lit lamp held out in front, and a faint beam along where they look
        const Vector3 hold = { feet.x + fx * 0.28f - fz * 0.14f, feet.y + 0.42f, feet.z + fz * 0.28f + fx * 0.14f };
        DrawCube(hold, 0.09f, 0.07f, 0.09f, (Color){ 255, 244, 190, 255 });
        BeginBlendMode(BLEND_ADDITIVE);
        DrawCylinderEx(hold, (Vector3){ hold.x + fx * 2.6f, hold.y - 0.05f, hold.z + fz * 2.6f }, 0.03f, 0.40f, 8, (Color){ 120, 105, 55, 255 });
        EndBlendMode();
    }
    DrawFists(feet, yaw, weapon, act, Lit((Color){ 215, 175, 140, 255 }, Lighting_AtPoint(feet)));
    DrawHeld(feet, yaw, weapon, act);
    if (shielded) {                                                            // protected after a respawn (docs/spawn.md): a cool shell that pulses, light added to what is behind it
        const float pulse = 0.5f + 0.5f * sinf((float)GetTime() * 6.0f);
        BeginBlendMode(BLEND_ADDITIVE);
        DrawSphere((Vector3){ feet.x, feet.y + 0.36f, feet.z }, 0.42f, (Color){ (unsigned char)(20 + 30 * pulse), (unsigned char)(70 + 80 * pulse), (unsigned char)(110 + 90 * pulse), 255 });
        EndBlendMode();
    }
}

// One creature of the server's world (the G.V.E.X., docs/design/10-gvex-dossier.md). Its size and colour come from the same hash the single-player game uses for its
// cylinder enemies (enemy_plan.h: the floor map's seed and the creature's id, which both ends know), so the server only sends where it is and what it is doing.
// Before a blow it crouches and swells and turns warm, as the single-player cylinders do.
static float g_rear[NET_MAX_MONSTERS];      // drawing only: how far into its attack pose each creature is shown, 0 to 1, so a change of state eases instead of popping

static void DrawCreature(const NetMonsterView *m, uint32_t mapSeed, float dt)
{
    float height, radius; Color tint;
    EnemyLook(EnemyHash32(mapSeed + (uint32_t)m->id * 0x9e3779b1U), &height, &radius, &tint);
    float rear = m->state == GVEX_STATE_ATTACK ? 1.0f : 0.0f;
    if (m->id < NET_MAX_MONSTERS) {
        const float k = dt * 14.0f > 1.0f ? 1.0f : dt * 14.0f;                     // about 70 ms to cover two thirds of the way
        g_rear[m->id] += (rear - g_rear[m->id]) * k;
        rear = g_rear[m->id];
    }
    const float light = Lighting_AtPoint(m->pos);
    Color col = Lit(tint, light);
    // A blow or a shot that landed (anyone's: the screen sees the health fall, play_fx.c) makes it flash white-hot, then red as it fades, flinch back and lean away: the hurt strength
    // is 1 on the frame of the hit and gone in about a fifth of a second.
    const float hurt = PlayFx_Hurt(m->id);
    if (hurt > 0.0f) {
        const float red = hurt * 2.0f > 1.0f ? 1.0f : hurt * 2.0f, white = (hurt - 0.40f) / 0.60f > 0.0f ? (hurt - 0.40f) / 0.60f : 0.0f;
        const Color hit = (Color){ 255, 60, 40, 255 }, hot = (Color){ 255, 244, 214, 255 };                 // lit by nothing: a flash is its own light
        col = (Color){ (unsigned char)((float)col.r + ((float)hit.r - (float)col.r) * red), (unsigned char)((float)col.g + ((float)hit.g - (float)col.g) * red),
                       (unsigned char)((float)col.b + ((float)hit.b - (float)col.b) * red), 255 };
        col = (Color){ (unsigned char)((float)col.r + ((float)hot.r - (float)col.r) * white), (unsigned char)((float)col.g + ((float)hot.g - (float)col.g) * white),
                       (unsigned char)((float)col.b + ((float)hot.b - (float)col.b) * white), 255 };
    }
    if (rear > 0.0f) {
        const Color warm = Lit((Color){ 255, 140, 90, 255 }, light);
        col = (Color){ (unsigned char)(((int)col.r * 4 + (int)warm.r * 6) / 10), (unsigned char)(((int)col.g * 4 + (int)warm.g * 6) / 10), (unsigned char)(((int)col.b * 4 + (int)warm.b * 6) / 10), 255 };
    }
    const float r = radius * (1.0f + 0.22f * rear), h = height * (1.0f - 0.10f * rear);
    const Vector3 shift = PlayFx_HurtShift(m->id);                                          // the flinch: pushed back from the viewer, the top leaning further than the feet
    const Vector3 foot = { m->pos.x + shift.x, m->pos.y, m->pos.z + shift.z };
    const Vector3 top = { foot.x + shift.x * 0.6f, foot.y + h, foot.z + shift.z * 0.6f };
    DrawCylinderEx(foot, top, r, r * 0.98f, 8, col);
    DrawCylinderWiresEx(foot, top, r * 1.02f, r * 1.00f, 8, BLACK);                          // a little outside, so the lines are not in the surface's depth
    if (hurt > 0.0f) {                                                                       // and a glow round it that adds to what is behind (the hit flash)
        BeginBlendMode(BLEND_ADDITIVE);
        DrawCylinderEx((Vector3){ foot.x, foot.y - 0.03f, foot.z }, (Vector3){ top.x, top.y + 0.03f, top.z }, r * 1.22f, r * 1.16f, 8, (Color){ 255, 150, 70, (unsigned char)(150.0f * hurt) });
        EndBlendMode();
    }
}

static NetSpidersView g_spiders;     // this screen's copies of the Aracnids (net_spiders.h)

static void DrawSpiders(const NetClient *c, const Camera3D *cam, double nowMs, float dt)
{
    NetSpiderSeen seen[NET_SPIDERS_SENT];
    const int n = NetClient_SpidersSeen(c, nowMs, seen, NET_SPIDERS_SENT);
    NetSpidersView_Update(&g_spiders, &c->map, seen, n, dt);
    Spiders_DrawSet(g_spiders.s, MAX_SPIDERS, cam->position, 1.0f);
    Vector3 at[3 * MAX_SPIDERS]; float r[3 * MAX_SPIDERS];
    int m = 0;
    for (int k = 0; k < MAX_SPIDERS; ++k) if (g_spiders.s[k].active) { Spider_BodySpheres(&g_spiders.s[k], &at[m], &r[m]); m += 3; }
    PlayFx_SetSpheres(at, r, m);
}

static NetSwarmView g_swarm;        // this screen's copy of the worm swarm's dots (net_swarm.h); cleared whenever the server has none

// Crawls the copy on by the frame's time and draws it. The server says where the health box is, how hurt it is and whom it hunts.
static void DrawSwarm(const NetClient *c, const Camera3D *cam, double nowMs, float dt)
{
    NetSwarmSeen seen;
    const bool there = NetClient_SwarmSeen(c, nowMs, &seen);
    SwarmTarget prey;
    bool have = false;
    if (there && seen.target >= 0 && seen.target < NET_MAX_PLAYERS) {
        Vector3 pos = NetClient_ViewPos(c); float yaw;
        have = seen.target == c->id || NetClient_RemoteView(c, (uint8_t)seen.target, nowMs, &pos, &yaw);
        prey = (SwarmTarget){ pos, c->player.radius, c->player.height, true };
    }
    NetSwarmView_Update(&g_swarm, &c->map, c->floorNumber, there ? &seen : NULL, have ? &prey : NULL, dt);
    Swarm_Draw(&g_swarm.s, cam->position, NetSwarmView_Alpha(&g_swarm));
    PlayFx_SetSwarmBox(Swarm_Alive(&g_swarm.s), g_swarm.s.core, g_swarm.s.coreHalf);
}

void PlayUI_Draw3D(const NetSession *s, const Camera3D *cam, double nowMs, const Flashlight *torch)
{
    const NetClient *c = &s->client;
    const Vector3 look = { cam->target.x - cam->position.x, cam->target.y - cam->position.y, cam->target.z - cam->position.z };
    {   // the player's own flashlight: held a little to the right of and below the eye, as in single play (main.c); the beam shader lights what it reaches, or a glow stands in
        const AimFrame aim = Aim_FromCamera(cam);
        const Vector3 torchPos = { cam->position.x + aim.forward.x * 0.10f + aim.right.x * 0.12f - aim.up.x * 0.08f,
                                   cam->position.y + aim.forward.y * 0.10f + aim.right.y * 0.12f - aim.up.y * 0.08f,
                                   cam->position.z + aim.forward.z * 0.10f + aim.right.z * 0.12f - aim.up.z * 0.08f };
        if (torch && torch->level > 0.0f) {
            const FlashlightConfig *fc = Flashlight_Config();
            Highp_SetFlashlight(torchPos, torch->dir, cosf(fc->beamInnerDeg * DEG2RAD), cosf(fc->beamOuterDeg * DEG2RAD), fc->range, fc->strength * torch->level, fc->tint);
        }
        DrawFloorMapFlashlight(torch, torchPos, !Highp_FlashlightAvailable());
    }
    FollowFloorView(c);
    {   // where the collapse of the floor has got to
        float wx, wz, wr, holdX[4], holdZ[4];
        FloorGame_CollapseWave(&g_floor.game, &wx, &wz, &wr);
        const int holds = FloorGame_CollapseCentres(&g_floor.game, holdX, holdZ);
        DrawFloorMapCollapseMulti(holdX, holdZ, holds, wr);
    }
    DrawFloorMapView(&c->map, cam->position, look, 0.0f);
    float open[CORNERS];
    for (int k = 0; k < CORNERS; ++k) open[k] = FloorGame_PortalOpen(&g_floor.game) && Floor_StairActive(&c->map, k) ? 1.0f : 0.0f;
    DrawStairs(&c->map, open, c->player.position);
    FloorGame_Draw(&g_floor.game, c->player.position, (float)(nowMs / 1000.0));        // the console, the generator, the lift's button
    {
        NetClientItem items[NET_ITEMS_SENT];                                                           // the weapons on the floor near the player (the server lists the nearest few)
        const int ni = NetClient_Items(c, items, NET_ITEMS_SENT);
        for (int i = 0; i < ni; ++i) DrawItem(&items[i], nowMs);
    }
    for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
        if (id == c->id) continue;
        Vector3 pos; float yaw;
        const uint8_t flags = NetClient_RemoteFlags(c, (uint8_t)id);
        if (flags & NET_REM_AUDIENCE) continue;                                                     // out of the match: not in the world any more
        if (NetClient_RemoteView(c, (uint8_t)id, nowMs, &pos, &yaw)) DrawFigure(pos, yaw, id, (flags & NET_REM_DOWNED) != 0, NET_REM_WEAPON(flags), NetClient_RemoteAct(c, (uint8_t)id), NetClient_RemoteLamp(c, (uint8_t)id), NetClient_RemoteShield(c, (uint8_t)id) != 0);
    }
    static double lastMs = 0.0;                                          // the screen's frame time, for easing the attack pose
    float dt = (float)((nowMs - lastMs) / 1000.0);
    lastMs = nowMs;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;
    NetMonsterView creatures[NET_MAX_MONSTERS];                          // empty when the server has no world of creatures (a build without TOWER_GVEX)
    const int n = NetClient_MonsterViews(c, nowMs, creatures, NET_MAX_MONSTERS);
    for (int i = 0; i < n; ++i) {
        if (hypotf(creatures[i].pos.x - cam->position.x, creatures[i].pos.z - cam->position.z) > 40.0f) continue;
        DrawCreature(&creatures[i], c->map.seed, dt);
    }
    DrawSpiders(c, cam, nowMs, dt);
    DrawSwarm(c, cam, nowMs, dt);
}

void PlayUI_DrawTags(const NetSession *s, const Camera3D *cam, double nowMs)
{
    const NetClient *c = &s->client;
    const Vector3 fwd = { cam->target.x - cam->position.x, cam->target.y - cam->position.y, cam->target.z - cam->position.z };
    for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
        if (id == c->id) continue;
        Vector3 pos; float yaw;
        if (!NetClient_RemoteView(c, (uint8_t)id, nowMs, &pos, &yaw)) continue;
        const Vector3 head = { pos.x, pos.y + 0.85f, pos.z };
        const Vector3 d = { head.x - cam->position.x, head.y - cam->position.y, head.z - cam->position.z };
        if (d.x * fwd.x + d.y * fwd.y + d.z * fwd.z <= 0.0f) continue;      // behind the view
        if (d.x * d.x + d.y * d.y + d.z * d.z > 30.0f * 30.0f) continue;     // too far to read
        const Vector2 at = GetWorldToScreen(head, *cam);
        const char *tag = TextFormat("P%d", id + 1);
        const bool friendly = NetClient_IsFriend(c, (uint8_t)id);                                   // on this player's team: green; anyone else is a foe: red (docs/modes.md)
        DrawText(tag, (int)at.x - MeasureText(tag, 14) / 2, (int)at.y - 8, 14, friendly ? (Color){ 120, 255, 140, 255 } : (Color){ 255, 90, 80, 255 });
    }
    // A creature that has been hurt shows its health over its head, so a blow or a shot that did something can be seen to have (docs/net_shots.md): a bar and the percentage.
    // Not through a wall, not behind the view, and only inside 30 m; a creature at full health shows nothing.
    NetMonsterView creatures[NET_MAX_MONSTERS];
    const int n = NetClient_MonsterViews(c, nowMs, creatures, NET_MAX_MONSTERS);
    for (int i = 0; i < n; ++i) {
        const NetMonsterView *m = &creatures[i];
        if (m->health >= 0.995f || m->health <= 0.0f) continue;
        float height, radius; Color tint;
        EnemyLook(EnemyHash32(c->map.seed + (uint32_t)m->id * 0x9e3779b1U), &height, &radius, &tint);
        const Vector3 head = { m->pos.x, m->pos.y + height + 0.35f, m->pos.z };
        const Vector3 d = { head.x - cam->position.x, head.y - cam->position.y, head.z - cam->position.z };
        if (d.x * fwd.x + d.y * fwd.y + d.z * fwd.z <= 0.0f) continue;                                  // behind the view
        if (d.x * d.x + d.y * d.y + d.z * d.z > 30.0f * 30.0f) continue;                                  // too far to read
        if (!EnemyWalk_LineOfSight(&c->map, cam->position, head)) continue;                               // behind a wall
        const Vector2 at = GetWorldToScreen(head, *cam);
        const int w = 46, h = 6, x = (int)at.x - w / 2, y = (int)at.y - h;
        const float hp = m->health;
        DrawRectangle(x - 1, y - 1, w + 2, h + 2, (Color){ 0, 0, 0, 200 });
        DrawRectangle(x, y, (int)((float)w * hp), h, (Color){ (unsigned char)(255.0f * (1.0f - hp * 0.6f)), (unsigned char)(70.0f + 150.0f * hp), 60, 255 });
        const char *pct = TextFormat("%d%%", (int)(hp * 100.0f + 0.5f));
        DrawText(pct, (int)at.x - MeasureText(pct, 12) / 2, y - 14, 12, WHITE);
    }
}

// The cue for the protection after a respawn (docs/spawn.md): a cool frame round the screen that pulses, the word, and a bar that runs down with what is left (`shield` is 1 to 255 of the
// mode's protect_secs). Drawing only.
static void DrawProtection(uint8_t shield)
{
    const float f = (float)shield / 255.0f, pulse = 0.6f + 0.4f * sinf((float)GetTime() * 6.0f);
    const Color glow = (Color){ 90, 190, 255, 255 };
    DrawRectangle(0, 0, 800, 6, Fade(glow, 0.35f * pulse));
    DrawRectangle(0, 444, 800, 6, Fade(glow, 0.35f * pulse));
    DrawRectangle(0, 0, 6, 450, Fade(glow, 0.35f * pulse));
    DrawRectangle(794, 0, 6, 450, Fade(glow, 0.35f * pulse));
    const char *t = "PROTECTED";
    DrawText(t, 400 - MeasureText(t, 14) / 2, 262, 14, Fade(glow, 0.55f + 0.35f * pulse));
    DrawRectangle(340, 280, 120, 5, Fade(BLACK, 0.5f));
    DrawRectangle(341, 281, (int)(118.0f * f), 3, glow);
}

// The popup STATS shows, filled from what the screen knows (the same HudStats_Draw single play uses): health as the server says it, stamina, the weapon in hand, the creatures on the
// screen, the light, the floor and the game. Not the bag's contents (that is the inventory screen).
static void FillStatsView(const NetClient *c, const PlayerController *p, HudView *hv)
{
    const NetClientVitals *vt = &c->vit;
    const VitalsConfig *vc = VitalsConfig_Get();
    static char info[96];
    hv->alive = vt->status == NETV_ALIVE;
    hv->maxHp = vc->maxHealth; hv->hp = (float)vt->hp / 255.0f * vc->maxHealth;
    hv->stamina01 = p->stamina / PLAYER_STAMINA_MAX; hv->exhausted = p->exhausted; hv->exhaustRecover01 = STAMINA_EXHAUST_RECOVER / PLAYER_STAMINA_MAX;
    const NetClientGear *g = &c->gear;
    const WeaponDef *d = Weapon_Def(g->cur < WEAPON_COUNT ? (WeaponId)g->cur : WEAPON_HANDS);
    hv->weaponName = d->name; hv->weaponIsGun = d->kind == WEAPON_KIND_GUN; hv->weaponIsMelee = d->kind == WEAPON_KIND_MELEE;
    hv->magSize = d->magSize; hv->mag = g->mag; hv->ammo = g->ammo; hv->weaponDry = hv->weaponIsGun && g->mag == 0 && g->ammo == 0;
    hv->weaponWears = d->durability > 0; hv->durabilityLeft = (int)(((float)g->cond / 255.0f) * (float)d->durability + 0.5f);
    NetMonsterView seen[NET_MAX_MONSTERS];
    hv->enemies = NetClient_MonsterViews(c, GetTime() * 1000.0, seen, NET_MAX_MONSTERS);
    { NetSpiderSeen sp[NET_SPIDERS_SENT]; hv->enemies += NetClient_SpidersSeen(c, GetTime() * 1000.0, sp, NET_SPIDERS_SENT); }
    { NetSwarmSeen sw; if (NetClient_SwarmSeen(c, GetTime() * 1000.0, &sw) && sw.state != NET_SWARM_DEAD) ++hv->enemies; }     // a living swarm counts as one, as in single play
    for (int i = 0; i < INV_SLOTS; ++i) if (c->bag.item[i] == ITEM_FLASHLIGHT && c->bag.count[i] > 0) hv->hasTorch = true;
    hv->torchOn = c->torch.on; hv->torchSecs = c->torch.charge;
    hv->torchLow = c->torch.charge < Flashlight_Config()->lowFraction * Flashlight_Config()->capacitySecs;
    hv->floorNumber = c->floorNumber;
    snprintf(info, sizeof info, "%s   SEED %u   PING %d MS", NetModes_Get(c->mode)->name, (unsigned)c->floorSeed, (int)c->rttMs);
    hv->floorInfo = info;
    hv->noDiagnostics = true;
}

void PlayUI_DrawOverlay(const NetSession *s, bool showKeys, bool leaveArmed, QuickUse *quick, bool bagOpen, bool statsOpen)
{
    const NetClient *c = &s->client;
    const PlayerController *p = &c->player;
    const int players = NetSession_Players(s);
    const float frame = GetFrameTime();
    if (NetClient_GoneUp(c)) {                              // waiting at the top for the others
        int still = 0;
        for (int id = 0; id < NET_MAX_PLAYERS; ++id) {
            Vector3 at; float yaw;
            if (id != c->id && !(NetClient_RemoteFlags(c, (uint8_t)id) & (NET_REM_AUDIENCE | NET_REM_DOWNED)) && NetClient_RemoteView(c, (uint8_t)id, GetTime() * 1000.0, &at, &yaw)) ++still;
        }
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(BLACK, 0.88f));
        const char *l1 = "YOU WENT UP", *l2 = still > 0 ? TextFormat("WAITING FOR %d STILL ON THE FLOOR", still) : "THE NEXT FLOOR...";
        DrawText(l1, 400 - MeasureText(l1, 28) / 2, 170, 28, Fade(WHITE, 0.95f));
        DrawText(l2, 400 - MeasureText(l2, 14) / 2, 208, 14, Fade(WHITE, 0.7f));
    }
    if (g_floorFade > 0.0f) {
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(BLACK, g_floorFade));
        g_floorFade -= frame * 1.6f;
    }
    {   // the stair clock, as single play shows it
        HudView fv = { 0 };
        fv.stairPhase = FloorGame_Phase(&g_floor.game); fv.consoleProgress = FloorGame_ConsoleProgress(&g_floor.game); fv.consoleHeld = FloorGame_ConsoleHeld(&g_floor.game);
        fv.stairCountdown = FloorGame_CountdownLeft(&g_floor.game); fv.collapseLeft01 = FloorGame_CollapseLeft01(&g_floor.game);
        if (g_floor.made) HudRun_Draw(&fv);
    }
    if (g_toastT > 0.0f) {
        g_toastT -= frame;
        const float a = g_toastT < 0.5f ? g_toastT * 2.0f : 1.0f;
        DrawText(g_toast, 400 - MeasureText(g_toast, 16) / 2, 118, 16, Fade(WHITE, a < 0.0f ? 0.0f : a));
    }
    if (showKeys) {                                         // no button on a keyboard: say what E does here
        HudView kv = { 0 };
        PlayUI_FloorPrompt(s, &kv);
        if (kv.useShown) {
            char label[48]; snprintf(label, sizeof label, "E: %s", kv.useLabel);
            for (char *ch = label; *ch; ++ch) if (*ch == '\n') *ch = ' ';
            DrawText(label, 400 - MeasureText(label, 14) / 2, 310, 14, Fade(kv.useLocked ? GRAY : WHITE, 0.9f));
        }
    }
    DrawText(TextFormat("FLOOR %d", c->floorNumber), 10, 42, 12, Fade(WHITE, 0.7f));
    DrawText(TextFormat("P%d   %d / %d PLAYERS   PING %d MS", c->id + 1, players, NET_MAX_PLAYERS, (int)c->rttMs), 10, 8, 14, Fade(WHITE, 0.85f));
    DrawText(s->hosting ? TextFormat("HOSTING  %s", s->name) : TextFormat("JOINED  %s", s->name), 10, 26, 12, Fade(YELLOW, 0.8f));

    // NO SIGNAL: nothing heard from the other side for a second and a half. The game goes on (the player is predicted), and the link ends by itself at ten seconds.
    const uint32_t lost = NetSession_NoSignalMs(s);
    if (lost > 0) {
        const float pulse = 0.65f + 0.35f * sinf((float)GetTime() * 6.0f);
        const char *l1 = "NO SIGNAL", *l2 = TextFormat("NOTHING HEARD FOR %u.%u S", (unsigned)(lost / 1000), (unsigned)((lost % 1000) / 100));
        const int w = MeasureText(l1, 22), w2 = MeasureText(l2, 12), bw = (w > w2 ? w : w2) + 24;
        DrawRectangle(400 - bw / 2, 52, bw, 50, Fade(BLACK, 0.6f));
        DrawText(l1, 400 - w / 2, 58, 22, Fade(RED, pulse));
        DrawText(l2, 400 - w2 / 2, 84, 12, Fade(WHITE, 0.85f));
    }

    const UiRect lv = SessionUI_Leave();
    DrawRectangleRec(R(lv), Fade(BLACK, 0.55f));
    DrawRectangleLines((int)lv.x, (int)lv.y, (int)lv.w, (int)lv.h, leaveArmed ? RED : LIGHTGRAY);
    DrawText("LEAVE", (int)(lv.x + (lv.w - (float)MeasureText("LEAVE", 16)) / 2.0f), (int)lv.y + 7, 16, WHITE);
    if (showKeys) {
        const char *k = leaveArmed ? "PRESS BACKSPACE AGAIN TO LEAVE" : "TAB: BAG   BACKSPACE: LEAVE";
        DrawText(k, 790 - MeasureText(k, 12), 44, 12, leaveArmed ? RED : Fade(WHITE, 0.6f));
    }

    // The player's own health, as the server says it (docs/vitals.md). The regular health is never a bar: the screen's red edge and flash show it. The extra health is
    // a bar only while there is some. Downed, the player sees how long they have and who is healing them; in the audience, whom they are watching.
    const NetClientVitals *vt = &c->vit;
    {
        const float total = (float)vt->hp + (float)vt->extra, frame = GetFrameTime();
        if (g_vitLast >= 0.0f && total < g_vitLast - 1.0f) g_vitFlash = 1.0f;                       // lost some (regenerating is not a flash)
        g_vitLast = total;
        g_vitFlash = g_vitFlash - frame * 4.0f > 0.0f ? g_vitFlash - frame * 4.0f : 0.0f;
        if (vt->status != NETV_AUDIENCE) ScreenFx_DrawHealthEffects(800, 450, (float)vt->hp / 255.0f, g_vitFlash, (float)GetTime());
    }
    if (vt->status == NETV_DOWNED) {
        const float pulse = 0.7f + 0.3f * sinf((float)GetTime() * 5.0f);
        DrawRectangle(0, 0, 800, 450, Fade((Color){ 90, 0, 0, 255 }, 0.16f));
        const char *t1 = "YOU ARE DOWN", *t2 = vt->heal > 0 ? "BEING HEALED" : "BLEEDING OUT: A TEAMMATE CAN HEAL YOU";
        DrawText(t1, 400 - MeasureText(t1, 30) / 2, 128, 30, Fade(RED, pulse));
        DrawText(t2, 400 - MeasureText(t2, 12) / 2, 164, 12, Fade(WHITE, 0.9f));
        DrawRectangle(290, 182, 220, 8, Fade(BLACK, 0.6f));
        DrawRectangle(291, 183, (int)(218.0f * (float)vt->bleed / 255.0f), 6, ORANGE);
        if (vt->heal > 0) {
            DrawRectangle(290, 196, 220, 8, Fade(BLACK, 0.6f));
            DrawRectangle(291, 197, (int)(218.0f * (float)vt->heal / 255.0f), 6, GREEN);
        }
    } else if (vt->status == NETV_AUDIENCE) {
        DrawRectangle(0, 0, 800, 40, Fade(BLACK, 0.55f));
        const NetMode *mode = NetModes_Get(c->mode);
        const char *t = mode->respawnSecs > 0.0f ? TextFormat("YOU WERE KILLED: BACK IN %d", (int)ceilf(NetClient_RespawnLeft(c) * mode->respawnSecs)) : "YOU ARE OUT OF THE MATCH: WATCHING YOUR TEAM";
        const char *t2 = "TAP FIRE TO WATCH SOMEONE ELSE";
        DrawText(t, 400 - MeasureText(t, 16) / 2, 6, 16, Fade(WHITE, 0.9f));
        DrawText(t2, 400 - MeasureText(t2, 11) / 2, 25, 11, Fade(WHITE, 0.6f));
    } else {
        uint8_t downedId = 0;                                                                       // a teammate on the floor within reach: the prompt to heal
        if (NetClient_NearestDowned(c, GetTime() * 1000.0, VitalsConfig_Get()->reviveRange, &downedId)) {
            const char *t = TextFormat("HOLD USE TO HEAL P%d", downedId + 1);
            DrawText(t, 400 - MeasureText(t, 18) / 2, 300, 18, Fade(GREEN, 0.5f + 0.4f * sinf((float)GetTime() * 6.0f)));
        }
    }
    {   // the game mode, small and out of the way, so two phones can tell which game they are in
        const char *m = NetModes_Get(c->mode)->name;
        DrawText(m, 400 - MeasureText(m, 11) / 2, vt->status == NETV_AUDIENCE ? 44 : 4, 11, Fade(WHITE, 0.45f));
    }
    if (vt->status != NETV_AUDIENCE) HudExtra_Draw((float)vt->extra / 255.0f);
    if (vt->status == NETV_ALIVE) {                                                                 // what is in hand, and what could be picked up (docs/items.md)
        const NetClientGear *g = &c->gear;
        const WeaponDef *d = Weapon_Def(g->cur < WEAPON_COUNT ? (WeaponId)g->cur : WEAPON_HANDS);
        HudView wv = { 0 };
        wv.weaponName = d->name; wv.weaponIsGun = d->kind == WEAPON_KIND_GUN; wv.weaponIsMelee = d->kind == WEAPON_KIND_MELEE;
        wv.magSize = d->magSize; wv.mag = g->mag; wv.magEmpty = wv.weaponIsGun && g->mag == 0;
        wv.ammo = g->ammo;                                                                           // the reserve in the bag
        wv.weaponWears = d->durability > 0; wv.weaponCondition = (float)g->cond / 255.0f;
        HudWeapon_Draw(&wv);
        NetClientItem near; bool full;
        const bool here = SessionPickup_Near(c, &near, &full);
        const ItemId refused = SessionPickup_AmmoRefused(c);
        if (here || refused != ITEM_NONE) {
            const char *t = !here ? TextFormat("%s FULL", Item_Name(refused))
                                  : (full ? "BAG FULL" : TextFormat("USE: PICK UP %s", Pickup_Label((PickupKind)near.kind)));
            DrawText(t, 400 - MeasureText(t, 16) / 2, 326, 16, Fade(WHITE, 0.6f + 0.3f * sinf((float)GetTime() * 5.0f)));
        }
        uint8_t downedId;
        if (NetClient_NearestDowned(c, GetTime() * 1000.0, VitalsConfig_Get()->reviveRange, &downedId)) {
            const char *t = TextFormat("HOLD USE: REVIVE P%d", downedId + 1);
            DrawText(t, 400 - MeasureText(t, 16) / 2, 346, 16, Fade((Color){ 120, 255, 140, 255 }, 0.6f + 0.3f * sinf((float)GetTime() * 5.0f)));
        }
    }
    HudStamina_Draw(p->stamina / PLAYER_STAMINA_MAX, p->exhausted, STAMINA_EXHAUST_RECOVER / PLAYER_STAMINA_MAX);      // the same always-on bar the single-player HUD draws

#if TOWER_INPUT_TOUCH
    if (Input_Scheme() == INPUT_SCHEME_TOUCH) {
        HudView hv = { 0 };
        hv.alive = p->alive && vt->status == NETV_ALIVE; hv.sprinting = p->sprinting; hv.sliding = p->sliding; hv.exhausted = p->exhausted;
        hv.stamina01 = p->stamina / PLAYER_STAMINA_MAX;
        hv.slideShown = NetPlay_SlideShown(p); hv.diveShown = NetPlay_DiveShown(p);
        SessionTouchView_Fill(c, GetTime() * 1000.0, quick, bagOpen, &hv);        // USE (pick up / revive), the weapon button, RELOAD and the heal button: the same answer the touch input uses (touch_view.h)
        if (!bagOpen) PlayUI_FloorPrompt(s, &hv);                                  // and the floor's console, generator, elevator and portals
        hv.tooTiredToSlide = p->stamina < STAMINA_SLIDE_COST; hv.tooTiredToDive = p->exhausted || p->stamina < STAMINA_DIVE_COST;
        HudControls_Draw(&hv);
    }
#endif
    if (vt->status == NETV_ALIVE && c->shield > 0) DrawProtection(c->shield);
    if (!bagOpen && vt->status != NETV_AUDIENCE) {                                                  // the STATS button and its popup, as single play has them (the inventory screen covers them)
        const UiRect sb = SessionUI_Stats(c->cheats);
        DrawRectangleRec(R(sb), Fade(statsOpen ? DARKBLUE : DARKGRAY, 0.75f));
        DrawRectangleLines((int)sb.x, (int)sb.y, (int)sb.w, (int)sb.h, WHITE);
        DrawText("STATS", (int)sb.x + 14, (int)sb.y + 7, 14, WHITE);
        if (statsOpen) { HudView sv = { 0 }; FillStatsView(c, p, &sv); HudStats_Draw(&sv); }
    }
    if (c->cheats) CheatPanel_Draw(c->cheatFlags);                                                   // over everything: the cheat panel, when the server allows cheats (docs/cheats.md)
}
