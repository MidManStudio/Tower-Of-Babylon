// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/enemies.md, section "spider_ai.c"
// ============================================================================
#include <math.h>
#include <string.h>

#include "spider.h"
#include "spider_math.h"
#include "../dungeon/dungeon_raycast.h"
#include "../dungeon/floor_access.h"
#include "enemy_types.h"
#include "monsters_config.h"

#define NEAR_RADIUS      9.0f    // closer than this (horizontally) a spider commits to coming down to the floor
#define FAR_RADIUS       15.0f   // it climbs again only after losing the player by this much
#define HUNT_BASE_TILES  12      // path distance at which a spider notices a silent player; every metre of noise adds a tile
#define HUNT_MAX_TILES   120
#define HOLD_TILES       2       // a spider stays after the prey it hunts until another is this many steps nearer
#define ATTACK_DIST      1.35f   // a spider closes to this distance from the player, then bites
#define SPIDER_SAFE_TILES 9.0f   // no spawns this close to a spawn room or the foot of a staircase (round R5: there are eight such places, so the radius is half what it was for two)
#define NAV_REFRESH_SECS 0.5f
#define MAX_CANDIDATES   1024             // 256 was enough for 45 by 45; a 128 by 128 floor has about 960 lattice points

static SpiderPack g_pack;              // single play's
static float      g_noise = 22.0f;     // until the game says otherwise, as loud as the old fixed range of 34 tiles was
void Spiders_SetNoise(float metres) { g_noise = metres < 0.0f ? 0.0f : metres; }
SpiderPack *Spiders_Pack(void) { return &g_pack; }

static int g_navQueue[MAP_MAX * MAP_MAX];   // scratch for NavCompute (one thread)

static int TileOf(float w) { return (int)floorf((w + TILE_SIZE * 0.5f) / TILE_SIZE); }

static void NavCompute(const FloorMap *f, int px, int pz, int16_t *nav)
{
    const int W = f->w;
    for (int i = 0; i < W * f->h; ++i) nav[i] = -1;
    if (Floor_GroundBlocked(f, px, pz)) return;

    static const int dxs[4] = { 1, -1, 0, 0 }, dzs[4] = { 0, 0, 1, -1 };
    int head = 0, tail = 0;
    nav[pz * W + px] = 0;
    g_navQueue[tail++] = pz * W + px;
    while (head < tail) {
        const int cur = g_navQueue[head++];
        const int cx = cur % W, cz = cur / W;
        for (int k = 0; k < 4; ++k) {
            const int nx = cx + dxs[k], nz = cz + dzs[k];
            if (Floor_GroundBlocked(f, nx, nz) || nav[nz * W + nx] >= 0) continue;
            nav[nz * W + nx] = (int16_t)(nav[cur] + 1);
            g_navQueue[tail++] = nz * W + nx;
        }
    }
}

// Centre of the neighbouring tile that is closest to the prey by path.
static bool NextWaypoint(const FloorMap *f, const int16_t *nav, int sx, int sz, Vector3 player, Vector3 *out)
{
    const int W = f->w;
    const int d0 = nav[sz * W + sx];
    if (d0 < 0) return false;
    if (d0 == 0) { *out = player; return true; }
    int best = d0, bx = sx, bz = sz;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
            if (!dx && !dz) continue;
            const int nx = sx + dx, nz = sz + dz;
            if (!Floor_InBounds(f, nx, nz) || nav[nz * W + nx] < 0) continue;
            if (dx && dz && (Floor_GroundBlocked(f, sx + dx, sz) || Floor_GroundBlocked(f, sx, sz + dz))) continue;  // no corner cutting
            if (nav[nz * W + nx] < best) { best = nav[nz * W + nx]; bx = nx; bz = nz; }
        }
    if (best == d0) return false;
    *out = V3((float)bx * TILE_SIZE, 0.0f, (float)bz * TILE_SIZE);
    return true;
}

// Horizontal direction toward the closest full wall within six tiles: the ceiling spider goes there to come down, and only a full wall reaches
// the ceiling (a cover wall is 0.45 or 0.85 m high, and a spider sent to one would stay up there).
static bool NearestWallDir(const FloorMap *f, Vector3 p, Vector3 *dir)
{
    const int cx = TileOf(p.x), cz = TileOf(p.z);
    float best = 1e30f;
    for (int z = cz - 6; z <= cz + 6; ++z)
        for (int x = cx - 6; x <= cx + 6; ++x) {
            if (!Floor_InBounds(f, x, z) || Floor_WallClass(f, 0, x, z) != WALL_CLASS_FULL) continue;
            const float dx = (float)x * TILE_SIZE - p.x, dz = (float)z * TILE_SIZE - p.z;
            const float d = dx * dx + dz * dz;
            if (d < best) { best = d; *dir = V3NormOr(V3(dx, 0.0f, dz), V3(1.0f, 0.0f, 0.0f)); }
        }
    return best < 1e29f;
}

static bool AnyStanding(const SpiderPrey *prey, int n)
{
    for (int k = 0; k < n; ++k) if (prey[k].present && !prey[k].downed) return true;
    return false;
}

// Whom the spider on tile (tx, tz) is after: the prey the fewest steps away among those near enough to notice (noise carries), the standing
// before the downed. -1 for none.
static int Choose(const SpiderPack *p, int held, const FloorMap *f, int tx, int tz, const SpiderPrey *prey, int n)
{
    if (!Floor_InBounds(f, tx, tz)) return -1;
    const bool standing = AnyStanding(prey, n);
    int best = -1, bestD = 0, heldD = -1;
    for (int k = 0; k < n; ++k) {
        if (!prey[k].present || (prey[k].downed && standing) || p->navTX[k] < 0) continue;
        const int d = p->nav[k][tz * f->w + tx];
        if (d < 0 || d > (int)fminf((float)HUNT_MAX_TILES, (float)HUNT_BASE_TILES + prey[k].noise)) continue;
        if (best < 0 || d < bestD) { best = k; bestD = d; }
        if (k == held) heldD = d;
    }
    return heldD >= 0 && heldD < bestD + HOLD_TILES ? held : best;
}

// What the spider wants to do this frame. The locomotion code turns this into
// motion across floors, walls and ceilings.
static void ComputeWant(SpiderPack *p, int index, const FloorMap *f, const SpiderPrey *prey, int n, Vector3 *want, float *speed)
{
    const Spider *s = &p->s[index];
    *want = s->heading;
    *speed = 0.0f;

    const Vector3 probe = V3Mad(s->anchor, s->normal, 0.7f);
    const int tx = TileOf(probe.x), tz = TileOf(probe.z);
    const int who = Choose(p, p->after[index], f, tx, tz, prey, n);
    p->after[index] = (int8_t)who;
    if (who < 0) return;
    const Vector3 player = prey[who].pos;
    if (V3Len(V3Sub(player, s->pos)) < ATTACK_DIST) return;

    Vector3 wp;
    if (!NextWaypoint(f, p->nav[who], tx, tz, player, &wp)) return;
    const Vector3 toWp = V3NormOr(V3(wp.x - s->anchor.x, 0.0f, wp.z - s->anchor.z), s->heading);
    // The distance test has hysteresis, otherwise a spider hovering around the
    // threshold would climb and descend over and over.
    const float hdist = hypotf(player.x - s->anchor.x, player.z - s->anchor.z);
    if (hdist < NEAR_RADIUS) p->descend[index] = true;
    else if (hdist > FAR_RADIUS && s->normal.y > 0.7f) p->descend[index] = false;
    bool near = p->descend[index];

    if (s->normal.y < -0.7f) {                       // ceiling: stalk from above, come down when close
        if (!Floor_HasCeiling(f, TileOf(wp.x), TileOf(wp.z))) near = true;   // the ceiling ends ahead
        Vector3 wd;
        *want = (near && NearestWallDir(f, probe, &wd)) ? wd : toWp;
    } else if (s->normal.y > 0.7f) {                 // floor: follow the path
        *want = toWp;
    } else {                                         // wall: climb while far, descend when near, drift along the path
        const Vector3 t = V3NormOr(V3Cross(V3(0.0f, 1.0f, 0.0f), s->normal), s->heading);
        const Vector3 vert = near ? V3(0.0f, -1.0f, 0.0f) : V3(0.0f, 1.0f, 0.0f);
        *want = V3NormOr(V3Add(vert, V3Scale(t, V3Dot(toWp, t) * 0.6f)), vert);
    }
    *speed = MonstersConfig_Get()->spiderSpeed;
}

void SpiderPack_Clear(SpiderPack *p)
{
    memset(p, 0, sizeof *p);
    for (int i = 0; i < MAX_SPIDERS; ++i) p->after[i] = p->biting[i] = -1;
    for (int k = 0; k < SPIDER_PREY_MAX; ++k) p->navTX[k] = p->navTZ[k] = -1;
}

void SpiderPack_Place(SpiderPack *p, const FloorMap *f, int k, Vector3 anchor, Vector3 normal, Vector3 heading, int tier)
{
    if (k < 0 || k >= MAX_SPIDERS) return;
    const MonstersConfig *mc = MonstersConfig_Get();
    Spider *s = &p->s[k];
    Spider_Init(s, f, anchor, normal, heading);
    s->id = (uint32_t)k;
    s->attackTimer = mc->spiderWindupSecs;   // a fresh spider winds up before its first bite
    InitHealth(&s->health, mc->spiderHealth + mc->spiderHealthPerTier * (float)(tier < 1 ? 1 : tier));
    s->tint = Spider_TintFor(f->seed, k);
    p->descend[k] = false;
    p->after[k] = p->biting[k] = -1;
}

void SpiderPack_Spawn(SpiderPack *p, const FloorMap *f, int tier)
{
    SpiderPack_Clear(p);
    if (!f) return;
    if (tier < 1) tier = 1;

    int cand[MAX_CANDIDATES], n = 0;
    const int W = f->w;
    for (int z = 4; z < f->h - 3 && n < MAX_CANDIDATES; z += 4)
        for (int x = 4; x < W - 3 && n < MAX_CANDIDATES; x += 4) {
            if (Floor_Reserved(f, x, z) || Floor_NoSpawn(f, x, z) || Floor_Solid(f, 0, x, z)) continue;
            if (Floor_NearArrival(f, x, z, (int)SPIDER_SAFE_TILES)) continue;               // nor near a spawn room or the foot of a staircase
            cand[n++] = z * W + x;
        }

    uint32_t rng = SpiderHash32(f->seed ^ 0x5B1DE7A9U);
    if (rng == 0) rng = 1;
    for (int i = n - 1; i > 0; --i) {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        const int j = (int)(rng % (uint32_t)(i + 1));
        const int t = cand[i]; cand[i] = cand[j]; cand[j] = t;
    }

    int count = 1 + tier / 4;
    if (count > MAX_SPIDERS) count = MAX_SPIDERS;
    if (count > n) count = n;

    for (int k = 0; k < count; ++k) {
        const int x = cand[k] % W, z = cand[k] / W;
        const uint32_t h = SpiderHash32(f->seed + (uint32_t)k * 0x9e3779b1U);
        const float a = (float)(h % 628) * 0.01f;
        const bool ceiling = (k % 2 == 0) && Floor_HasCeiling(f, x, z);
        const Vector3 anchor = V3((float)x * TILE_SIZE, ceiling ? Floor_CeilY(f, (float)x * TILE_SIZE, (float)z * TILE_SIZE, 0.0f) : 0.0f, (float)z * TILE_SIZE);
        const Vector3 normal = ceiling ? V3(0.0f, -1.0f, 0.0f) : V3(0.0f, 1.0f, 0.0f);
        SpiderPack_Place(p, f, k, anchor, normal, V3(cosf(a), 0.0f, sinf(a)), tier);
    }
}

void SpiderPack_Update(SpiderPack *p, float dt, const FloorMap *f, const SpiderPrey *prey, int n)
{
    if (!f || dt <= 0.0f) return;
    if (dt > 0.2f) dt = 0.2f;
    if (n > SPIDER_PREY_MAX) n = SPIDER_PREY_MAX;

    for (int k = 0; k < SPIDER_PREY_MAX; ++k) {
        if (k >= n || !prey[k].present) { p->navTX[k] = p->navTZ[k] = -1; continue; }
        p->navAge[k] += dt;
        const int ptx = TileOf(prey[k].pos.x), ptz = TileOf(prey[k].pos.z);
        if (Floor_InBounds(f, ptx, ptz) && (ptx != p->navTX[k] || ptz != p->navTZ[k] || p->navAge[k] > NAV_REFRESH_SECS)) {
            NavCompute(f, ptx, ptz, p->nav[k]);
            p->navTX[k] = ptx; p->navTZ[k] = ptz; p->navAge[k] = 0.0f;
        }
    }

    for (int i = 0; i < MAX_SPIDERS; ++i) {
        Spider *s = &p->s[i];
        if (!s->active) continue;
        UpdateHealthTimer(&s->health, dt);
        if (!s->health.isAlive) { s->active = false; continue; }

        if (s->hurtTimer > 0.0f) s->hurtTimer -= dt;

        Vector3 want; float speed;
        ComputeWant(p, i, f, prey, n, &want, &speed);
        if (s->hurtTimer > 0.0f) speed *= 0.2f;       // staggers when hit
        for (float left = dt; left > 1e-6f && s->active; ) {
            const float h = left < 0.05f ? left : 0.05f;
            Spider_Step(s, f, h, want, speed);
            left -= h;
        }
    }
}

bool SpiderPack_Damage(SpiderPack *p, int k, float damage, float hurtSecs)
{
    if (k < 0 || k >= MAX_SPIDERS || !p->s[k].active) return false;
    Spider *s = &p->s[k];
    ApplyDamage(&s->health, damage);
    if (damage > 0.0f) s->hurtTimer = hurtSecs;
    if (s->health.isAlive) return false;
    s->active = false;
    return true;
}

// Is any part of the spider within biting reach of a player standing at pos (the feet)?
static bool Touches(const Spider *s, Vector3 pos, float height, float reachBeyond)
{
    const float playerR = 0.35f;
    const float y0 = pos.y + 0.2f, y1 = pos.y + height - 0.2f;
    Vector3 c[3]; float r[3];
    Spider_BodySpheres(s, c, r);
    for (int k = 0; k < 3; ++k) {
        float cy = c[k].y;                                   // nearest point on the player's axis
        if (cy < y0) cy = y0;
        if (cy > y1) cy = y1;
        const float dx = c[k].x - pos.x, dy = c[k].y - cy, dz = c[k].z - pos.z;
        const float reach = r[k] + playerR + reachBeyond;
        if (dx * dx + dy * dy + dz * dz <= reach * reach) return true;
    }
    return false;
}

void SpiderPack_Attack(SpiderPack *p, float dt, const SpiderPrey *prey, int n, SpiderBlow *out)
{
    const MonstersConfig *mc = MonstersConfig_Get();
    if (n > SPIDER_PREY_MAX) n = SPIDER_PREY_MAX;
    memset(out, 0, sizeof *out * SPIDER_PREY_MAX);
    const bool standing = AnyStanding(prey, n);

    for (int i = 0; i < MAX_SPIDERS; ++i) {
        Spider *s = &p->s[i];
        if (!s->active) continue;

        int who = -1;                                        // the one it was winding up for while still in reach, else the nearest in reach
        float best = 1e30f;
        for (int k = 0; k < n; ++k) {
            if (!prey[k].present || (prey[k].downed && standing) || !Touches(s, prey[k].pos, prey[k].height, mc->spiderReach)) continue;
            const float d = k == p->biting[i] ? -1.0f : hypotf(s->pos.x - prey[k].pos.x, s->pos.z - prey[k].pos.z);
            if (d < best) { best = d; who = k; }
        }

        // Animation state: lunge fades on its own, rear follows the last part of the countdown.
        s->lunge -= dt / SPIDER_LUNGE_SECS;
        if (s->lunge < 0.0f) s->lunge = 0.0f;

        if (who < 0) {
            p->biting[i] = -1;
            s->attackTimer = mc->spiderWindupSecs;
            s->rear -= dt * 4.0f;
            if (s->rear < 0.0f) s->rear = 0.0f;
            continue;
        }
        if (p->biting[i] >= 0 && p->biting[i] != who) s->attackTimer = mc->spiderWindupSecs;    // turned to someone else: the swing starts again
        p->biting[i] = (int8_t)who;
        s->attackTimer -= dt;
        s->rear = s->attackTimer > mc->spiderWindupSecs ? 0.0f : 1.0f - s->attackTimer / mc->spiderWindupSecs;
        if (s->rear < 0.0f) s->rear = 0.0f;
        if (s->attackTimer > 0.0f) continue;
        s->attackTimer = mc->spiderCooldownSecs;
        s->lunge = 1.0f;
        s->rear = 0.0f;
        if (!out[who].landed) out[who] = (SpiderBlow){ true, mc->spiderDamage, s->pos };
    }
}

int SpiderPack_MeleeHit(SpiderPack *p, Vector3 eye, float fx, float fz, float reach, float arcDeg, float damage)
{
    const float cosArc = cosf(arcDeg * (PI / 180.0f));
    int hits = 0;
    for (int i = 0; i < MAX_SPIDERS; ++i) {
        Spider *s = &p->s[i];
        if (!s->active) continue;

        Vector3 c[3]; float r[3];
        Spider_BodySpheres(s, c, r);
        bool hit = false;
        for (int k = 0; k < 3 && !hit; ++k) {
            const float dx = c[k].x - eye.x, dy = c[k].y - eye.y, dz = c[k].z - eye.z;
            const float d3 = sqrtf(dx * dx + dy * dy + dz * dz);
            if (d3 - r[k] > reach) continue;
            const float dh = sqrtf(dx * dx + dz * dz);
            if (dh > 0.3f && d3 - r[k] > 0.5f && (dx * fx + dz * fz) / dh < cosArc) continue;   // outside the arc
            hit = true;
        }
        if (!hit) continue;

        SpiderPack_Damage(p, i, damage, 0.35f);
        ++hits;
    }
    return hits;
}

int SpiderPack_Count(const SpiderPack *p)
{
    int n = 0;
    for (int i = 0; i < MAX_SPIDERS; ++i) if (p->s[i].active) ++n;
    return n;
}

// ---- single play's pack ----------------------------------------------------
void Spiders_Init(void) { SpiderPack_Clear(&g_pack); }
void Spiders_SpawnForFloor(const FloorMap *f, int tier) { SpiderPack_Spawn(&g_pack, f, tier); }

void Spiders_BeginTick(void)
{
    for (int n = 0; n < MAX_SPIDERS; ++n) if (g_pack.s[n].active) g_pack.s[n].prevPos = g_pack.s[n].pos;
}

void Spiders_Update(float dt, Vector3 playerPos, const FloorMap *f)
{
    const SpiderPrey me = { playerPos, 0.0f, g_noise, true, false };
    SpiderPack_Update(&g_pack, dt, f, &me, 1);
}

void Spiders_Unload(void) { SpiderPack_Clear(&g_pack); }

bool Spiders_CheckDamage(Vector3 pos, float radius, float damage)
{
    for (int i = 0; i < MAX_SPIDERS; ++i) {
        const Spider *s = &g_pack.s[i];
        if (!s->active) continue;
        Vector3 c[3]; float r[3];
        Spider_BodySpheres(s, c, r);
        for (int k = 0; k < 3; ++k) {
            const Vector3 d = V3Sub(pos, c[k]);
            const float reach = r[k] + radius;
            if (V3Dot(d, d) > reach * reach) continue;
            SpiderPack_Damage(&g_pack, i, damage, SPIDER_HURT_SECS);
            return true;
        }
    }
    return false;
}

bool Spiders_AttackPlayer(float dt, Vector3 playerPos, float playerHeight, float *outDamage, Vector3 *outFrom)
{
    const SpiderPrey me = { playerPos, playerHeight, g_noise, true, false };
    SpiderBlow blow[SPIDER_PREY_MAX];
    SpiderPack_Attack(&g_pack, dt, &me, 1, blow);
    if (!blow[0].landed) return false;
    *outDamage = blow[0].damage;
    *outFrom = blow[0].from;
    return true;
}

int Spiders_MeleeHit(Vector3 eye, float fx, float fz, float reach, float arcDeg, float damage)
{
    return SpiderPack_MeleeHit(&g_pack, eye, fx, fz, reach, arcDeg, damage);
}

int Spiders_CountActive(void) { return SpiderPack_Count(&g_pack); }

const Spider *Spiders_Get(int index)
{
    return (index >= 0 && index < MAX_SPIDERS) ? &g_pack.s[index] : NULL;
}
