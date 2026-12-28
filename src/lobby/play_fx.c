// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net_shots.md, section "play_fx.h and play_fx.c"
// ============================================================================
#include "play_fx.h"

#include <math.h>

#include "../enemies/enemy_plan.h"
#include "../net/net_shoot.h"
#include "../weapons/gunfire.h"
#include "../projectiles/projectiles.h"

#define PLAYFX_HIT_SECS  0.25f
#define PLAYFX_KILL_SECS 0.50f

typedef struct { Vector3 pos; float radius, height; } FxBody;
static FxBody   g_body[NET_MAX_MONSTERS];
static int      g_nBody;
static bool     g_box;              // the worm swarm's health box
static Vector3  g_boxAt;
static float    g_boxHalf;
static Vector3  g_ballAt[12];       // the Aracnids' body spheres
static float    g_ballR[12];
static int      g_nBall;
static float    g_lastHp[NET_MAX_MONSTERS], g_hurt[NET_MAX_MONSTERS], g_lastHeight[NET_MAX_MONSTERS], g_lastRadius[NET_MAX_MONSTERS];
static Vector3  g_lastPos[NET_MAX_MONSTERS], g_away[NET_MAX_MONSTERS];
static bool     g_was[NET_MAX_MONSTERS];
static float    g_hit, g_kill;
static uint8_t  g_lastHits, g_lastKills;
static bool     g_haveCounts;
static uint32_t g_rng = 0x9e3779b9u;                       // the spread of the player's own pellets (the server's is its own: this is only the picture)

void PlayFx_Reset(void)
{
    Projectiles_Clear();
    g_nBody = 0; g_box = false; g_nBall = 0; g_hit = g_kill = 0.0f; g_haveCounts = false;
    for (int i = 0; i < NET_MAX_MONSTERS; ++i) { g_was[i] = false; g_hurt[i] = 0.0f; g_lastHp[i] = 1.0f; }
}

void PlayFx_SetBodies(const NetMonsterView *views, int n, uint32_t mapSeed, Vector3 viewer)
{
    bool present[NET_MAX_MONSTERS] = { false };
    g_nBody = 0;
    for (int i = 0; i < n && g_nBody < NET_MAX_MONSTERS; ++i) {
        float height, radius; Color tint;
        EnemyLook(EnemyHash32(mapSeed + (uint32_t)views[i].id * 0x9e3779b1U), &height, &radius, &tint);
        g_body[g_nBody++] = (FxBody){ views[i].pos, radius, height };
        const int id = views[i].id;
        if (id < 0 || id >= NET_MAX_MONSTERS) continue;
        present[id] = true;
        float ax = views[i].pos.x - viewer.x, az = views[i].pos.z - viewer.z;
        const float al = sqrtf(ax * ax + az * az);
        if (al > 1e-4f) { ax /= al; az /= al; } else { ax = 0.0f; az = 1.0f; }
        g_away[id] = (Vector3){ ax, 0.0f, az };
        if (g_was[id] && views[i].health > 0.0f && views[i].health < g_lastHp[id] - 0.004f) {            // it has been hit: a burst on the side the viewer sees, and the flinch
            g_hurt[id] = 1.0f;
            const Vector3 at = { views[i].pos.x - ax * radius * 0.9f, views[i].pos.y + height * 0.62f, views[i].pos.z - az * radius * 0.9f };
            Impacts_Burst(at, (Vector3){ -ax * 0.9f, 0.35f, -az * 0.9f }, 0xFF7A3A, 1.9f);
        }
        g_lastHp[id] = views[i].health; g_lastPos[id] = views[i].pos; g_lastHeight[id] = height; g_lastRadius[id] = radius; g_was[id] = true;
    }
    for (int id = 0; id < NET_MAX_MONSTERS; ++id) {                                                         // one that was hurt and is gone has died: it bursts where it stood
        if (!g_was[id] || present[id]) continue;
        g_was[id] = false; g_hurt[id] = 0.0f;
        if (g_lastHp[id] >= 0.999f) continue;                                                              // (one never hurt that vanishes left the game, or the floor: no burst)
        const Vector3 p = g_lastPos[id];
        const float dx = p.x - viewer.x, dz = p.z - viewer.z;
        if (dx * dx + dz * dz > 60.0f * 60.0f) continue;
        Impacts_Burst((Vector3){ p.x, p.y + g_lastHeight[id] * 0.55f, p.z }, (Vector3){ 0.0f, 1.0f, 0.0f }, 0xFF3A20, 3.2f);
    }
}

float PlayFx_Hurt(int id) { return id >= 0 && id < NET_MAX_MONSTERS ? g_hurt[id] : 0.0f; }

Vector3 PlayFx_HurtShift(int id)
{
    if (id < 0 || id >= NET_MAX_MONSTERS) return (Vector3){ 0, 0, 0 };
    const float h = g_hurt[id], k = 0.22f * h * h;
    return (Vector3){ g_away[id].x * k, 0.0f, g_away[id].z * k };
}

void PlayFx_SetSpheres(const Vector3 *centers, const float *radii, int n)
{
    g_nBall = n < 0 ? 0 : (n > 12 ? 12 : n);
    for (int i = 0; i < g_nBall; ++i) { g_ballAt[i] = centers[i]; g_ballR[i] = radii[i]; }
}

void PlayFx_SetSwarmBox(bool there, Vector3 core, float half) { g_box = there; g_boxAt = core; g_boxHalf = half; }

bool PlayFx_BodyHit(Vector3 pos, float radius, float damage)
{
    (void)damage;
    for (int i = 0; i < g_nBall; ++i) {
        const float dx = pos.x - g_ballAt[i].x, dy = pos.y - g_ballAt[i].y, dz = pos.z - g_ballAt[i].z, reach = g_ballR[i] + radius;
        if (dx * dx + dy * dy + dz * dz <= reach * reach) return true;
    }
    if (g_box) {                                                        // a sphere against the box, as Swarm_Hit judges it
        const float h = g_boxHalf;
        const float nx = pos.x < g_boxAt.x - h ? g_boxAt.x - h : (pos.x > g_boxAt.x + h ? g_boxAt.x + h : pos.x);
        const float ny = pos.y < g_boxAt.y - h ? g_boxAt.y - h : (pos.y > g_boxAt.y + h ? g_boxAt.y + h : pos.y);
        const float nz = pos.z < g_boxAt.z - h ? g_boxAt.z - h : (pos.z > g_boxAt.z + h ? g_boxAt.z + h : pos.z);
        if ((pos.x - nx) * (pos.x - nx) + (pos.y - ny) * (pos.y - ny) + (pos.z - nz) * (pos.z - nz) <= radius * radius) return true;
    }
    for (int i = 0; i < g_nBody; ++i) {
        const FxBody *b = &g_body[i];
        const float dx = pos.x - b->pos.x, dz = pos.z - b->pos.z, reach = b->radius + radius;
        if (dx * dx + dz * dz <= reach * reach && pos.y >= b->pos.y - radius && pos.y <= b->pos.y + b->height + radius) return true;
    }
    return false;
}

int PlayFx_SpawnOwn(const WeaponDef *def, const Camera3D *cam, const FloorMap *map, float spreadDeg)
{
    if (!def || !cam || def->kind != WEAPON_KIND_GUN) return 0;
    const AimFrame aim = Aim_FromCamera(cam);
    return Gunfire_Shoot(def, &aim, map, spreadDeg, &g_rng);
}

int PlayFx_SpawnRemote(const NetFxShot *s)
{
    if (!s || s->weapon > NET_GEAR_MAX_ID || s->weapon == 0 || s->n < 1 || s->n > NET_FX_MAX_PELLETS) return 0;
    const WeaponDef *def = Weapon_Def((WeaponId)s->weapon);
    if (def->kind != WEAPON_KIND_GUN) return 0;
    const ProjectileConfig *cfg = ProjectileConfig_Get(def->projectile);
    if (!cfg) return 0;
    float o[3]; NetFx_Origin(s, o);
    int flown = 0;
    for (int i = 0; i < s->n; ++i) {
        float d[3]; NetFx_Dir(s, i, d);
        if (Projectiles_Spawn(def->projectile, (Vector3){ o[0], o[1], o[2] }, (Vector3){ d[0], d[1], d[2] }, NetShoot_SpeedFromByte(cfg, s->sp[i]), 0.0f)) ++flown;
    }
    return flown;
}

void PlayFx_Step(float dt, const FloorMap *map)
{
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;                                           // a long frame (the tab was away) is not a long flight
    for (int i = 0; i < NET_MAX_MONSTERS; ++i) { g_hurt[i] -= dt * 5.5f; if (g_hurt[i] < 0.0f) g_hurt[i] = 0.0f; }
    UpdateProjectilesSystem(dt);
    ResolveProjectileHits(map, PlayFx_BodyHit);
    Projectiles_SetRenderLag(0.0f);                                     // drawn where the last step left them: there is no fixed step on this screen
}

bool PlayFx_NoteHits(uint8_t hits, uint8_t kills, bool *kill)
{
    *kill = false;
    if (!g_haveCounts) { g_lastHits = hits; g_lastKills = kills; g_haveCounts = true; return false; }
    const uint8_t dh = (uint8_t)(hits - g_lastHits), dk = (uint8_t)(kills - g_lastKills);
    g_lastHits = hits; g_lastKills = kills;
    if (dh == 0 && dk == 0) return false;
    g_hit = 1.0f;
    if (dk != 0) { g_kill = 1.0f; *kill = true; }
    return true;
}

void PlayFx_Marker(float dt, float *hit, float *kill)
{
    if (dt < 0.0f) dt = 0.0f;
    g_hit -= dt / PLAYFX_HIT_SECS;   if (g_hit < 0.0f) g_hit = 0.0f;
    g_kill -= dt / PLAYFX_KILL_SECS; if (g_kill < 0.0f) g_kill = 0.0f;
    *hit = g_hit; *kill = g_kill;
}
