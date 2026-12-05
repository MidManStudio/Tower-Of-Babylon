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
static float    g_hit, g_kill;
static uint8_t  g_lastHits, g_lastKills;
static bool     g_haveCounts;
static uint32_t g_rng = 0x9e3779b9u;                       // the spread of the player's own pellets (the server's is its own: this is only the picture)

void PlayFx_Reset(void)
{
    Projectiles_Clear();
    g_nBody = 0; g_hit = g_kill = 0.0f; g_haveCounts = false;
}

void PlayFx_SetBodies(const NetMonsterView *views, int n, uint32_t mapSeed)
{
    g_nBody = 0;
    for (int i = 0; i < n && g_nBody < NET_MAX_MONSTERS; ++i) {
        float height, radius; Color tint;
        EnemyLook(EnemyHash32(mapSeed + (uint32_t)views[i].id * 0x9e3779b1U), &height, &radius, &tint);
        g_body[g_nBody++] = (FxBody){ views[i].pos, radius, height };
    }
}

bool PlayFx_BodyHit(Vector3 pos, float radius, float damage)
{
    (void)damage;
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
