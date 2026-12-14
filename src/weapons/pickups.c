// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "pickups.h and pickups.c"
// ============================================================================
#include "pickups.h"

#include "../dungeon/floor_access.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "weapons.h"


bool Pickup_IsAmmo(PickupKind k) { return k == PICKUP_AMMO || k == PICKUP_SHELLS || k == PICKUP_RIFLE_AMMO; }

AmmoType Pickup_AmmoType(PickupKind k)
{
    switch (k) {
        case PICKUP_AMMO:       return AMMO_PISTOL;
        case PICKUP_SHELLS:     return AMMO_SHELLS;
        case PICKUP_RIFLE_AMMO: return AMMO_RIFLE;
        default:                return AMMO_NONE;
    }
}

PickupKind Pickup_ForAmmo(AmmoType t)
{
    switch (t) {
        case AMMO_SHELLS: return PICKUP_SHELLS;
        case AMMO_RIFLE:  return PICKUP_RIFLE_AMMO;
        default:          return PICKUP_AMMO;
    }
}

PickupKind Pickup_ForWeapon(WeaponId id)
{
    switch (id) {
        case WEAPON_PISTOL:  return PICKUP_PISTOL;
        case WEAPON_SHOTGUN: return PICKUP_SHOTGUN;
        case WEAPON_RIFLE:   return PICKUP_RIFLE;
        default:             return PICKUP_PIPE;
    }
}

WeaponId Pickup_Weapon(PickupKind k)
{
    switch (k) {
        case PICKUP_PIPE:    return WEAPON_PIPE;
        case PICKUP_PISTOL:  return WEAPON_PISTOL;
        case PICKUP_SHOTGUN: return WEAPON_SHOTGUN;
        case PICKUP_RIFLE:   return WEAPON_RIFLE;
        default:             return WEAPON_HANDS;
    }
}

static uint32_t Rand(PickupPool *pool)
{
    pool->rng ^= pool->rng << 13; pool->rng ^= pool->rng >> 17; pool->rng ^= pool->rng << 5;
    return pool->rng;
}

void PickupPool_Clear(PickupPool *pool)
{
    for (int i = 0; i < MAX_PICKUPS; ++i) pool->p[i].active = false;
}

int PickupPool_Count(const PickupPool *pool)
{
    int n = 0;
    for (int i = 0; i < MAX_PICKUPS; ++i) n += pool->p[i].active ? 1 : 0;
    return n;
}

const Pickup *PickupPool_Get(const PickupPool *pool, int i) { return (i >= 0 && i < MAX_PICKUPS) ? &pool->p[i] : NULL; }

int Pickup_LoadedRounds(PickupKind kind)
{
    const WeaponId w = Pickup_Weapon(kind);
    if (w == WEAPON_HANDS) return 1;
    const WeaponDef *d = Weapon_Def(w);
    return d->kind == WEAPON_KIND_GUN ? d->pickupAmmo : 1;
}

static void Place(PickupPool *pool, PickupKind kind, int tx, int tz)
{
    for (int i = 0; i < MAX_PICKUPS; ++i) {
        if (pool->p[i].active) continue;
        pool->p[i].active = true;
        pool->p[i].kind = kind;
        pool->p[i].pos = (Vector3){ (float)tx * TILE_SIZE, 0.0f, (float)tz * TILE_SIZE };
        pool->p[i].phase = (float)(Rand(pool) % 628) / 100.0f;
        pool->p[i].count = Pickup_IsAmmo(kind) ? Ammo_BoxAmount(Pickup_AmmoType(kind)) : (kind == PICKUP_FLASHLIGHT ? pool->flashlightSecs : Pickup_LoadedRounds(kind));
        pool->p[i].ignoreT = 0.0f;
        return;
    }
}

void PickupPool_SpawnForFloor(PickupPool *pool, const FloorMap *f, int floorNumber, unsigned owned, int mode)
{
    PickupPool_Clear(pool);
    pool->rng = (f->seed ^ ((uint32_t)floorNumber * 2654435761u)) | 1u;

    // Walking distance from the arrival point over open tiles.
    static int dist[MAP_MAX][MAP_MAX];
    static int queue[MAP_MAX * MAP_MAX];
    const int W = f->w, H = f->h;
    for (int z = 0; z < H; ++z) for (int x = 0; x < W; ++x) dist[z][x] = -1;
    const int sx = (int)(f->startX / TILE_SIZE + 0.5f), sz = (int)(f->startZ / TILE_SIZE + 0.5f);
    int head = 0, tail = 0;
    if (!Floor_Solid(f, 0, sx, sz)) { dist[sz][sx] = 0; queue[tail++] = sz * W + sx; }
    while (head < tail) {
        const int cz = queue[head] / W, cx = queue[head] % W;
        ++head;
        const int dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
        for (int k = 0; k < 4; ++k) {
            const int nx = cx + dx[k], nz = cz + dz[k];
            if (Floor_Solid(f, 0, nx, nz) || dist[nz][nx] >= 0) continue;
            dist[nz][nx] = dist[cz][cx] + 1;
            queue[tail++] = nz * W + nx;
        }
    }

    // What this floor holds.
    PickupKind list[MAX_PICKUPS];
    int n = 0;
    if (floorNumber <= 1) {
        list[n++] = PICKUP_PIPE;
        list[n++] = PICKUP_PISTOL;
    } else {
        WeaponId w;
        if (floorNumber == 2 && !(owned & WEAPON_BIT(WEAPON_SHOTGUN))) w = WEAPON_SHOTGUN;       // a new gun each of the first floors
        else if (floorNumber == 3 && !(owned & WEAPON_BIT(WEAPON_RIFLE))) w = WEAPON_RIFLE;
        else {
            static const WeaponId choices[4] = { WEAPON_PIPE, WEAPON_PISTOL, WEAPON_SHOTGUN, WEAPON_RIFLE };
            w = choices[Rand(pool) & 3u];
        }
        if (owned & WEAPON_BIT(w)) list[n++] = (w == WEAPON_PIPE) ? PICKUP_AMMO : Pickup_ForAmmo(Weapon_Def(w)->ammo);
        else list[n++] = Pickup_ForWeapon(w);
    }
    list[n++] = PICKUP_AMMO;
    if (floorNumber <= 1) {
        list[n++] = PICKUP_AMMO;
    } else {
        const int kinds = floorNumber >= 3 ? 3 : 2;        // pistol, shells and, from floor 3, rifle rounds
        static const AmmoType types[3] = { AMMO_PISTOL, AMMO_SHELLS, AMMO_RIFLE };
        list[n++] = Pickup_ForAmmo(types[Rand(pool) % (uint32_t)kinds]);
    }
    list[n++] = PICKUP_MEDKIT;
    list[n++] = PICKUP_STIM;
    if (!(owned & OWNED_FLASHLIGHT)) list[n++] = PICKUP_FLASHLIGHT;
    list[n++] = PICKUP_BATTERY;
    if (floorNumber <= 1 || Rand(pool) % 10u < 4u) list[n++] = PICKUP_BATTERY;

    if (mode != PICKUPS_ALL) {                                                  // a session's floor (docs/gvex_session.md, S3b): the weapons only (the rest of the items come with the inventory),
        n = 0;                                                          // and one of each that single play would have handed out by this floor, because a session's players arrive
        list[n++] = PICKUP_PIPE; list[n++] = PICKUP_PISTOL;             // with their hands and nothing carried over: the pipe and pistol, the shotgun from floor 2, the rifle from floor 3
        if (floorNumber >= 2) list[n++] = PICKUP_SHOTGUN;
        if (floorNumber >= 3) list[n++] = PICKUP_RIFLE;
        if (mode == PICKUPS_WEAPONS_AND_AMMO || mode == PICKUPS_SESSION) {   // and the rounds for them, two boxes of each kind (a team of four shares them)
            list[n++] = PICKUP_AMMO; list[n++] = PICKUP_AMMO;
            if (floorNumber >= 2) { list[n++] = PICKUP_SHELLS; list[n++] = PICKUP_SHELLS; }
            if (floorNumber >= 3) { list[n++] = PICKUP_RIFLE_AMMO; list[n++] = PICKUP_RIFLE_AMMO; }
        }
        if (mode == PICKUPS_SESSION) {                                  // and what goes in a bag, placed last so the weapons and rounds stay where they were
            list[n++] = PICKUP_MEDKIT; list[n++] = PICKUP_MEDKIT; list[n++] = PICKUP_STIM; list[n++] = PICKUP_STIM;
            list[n++] = PICKUP_FLASHLIGHT; list[n++] = PICKUP_BATTERY; list[n++] = PICKUP_BATTERY;
        }
    }
    int placedX[MAX_PICKUPS], placedZ[MAX_PICKUPS], placed = 0;
    for (int i = 0; i < n; ++i) {
        for (int tries = 0; tries < 400; ++tries) {
            const int tx = 1 + (int)(Rand(pool) % (uint32_t)(W - 2)), tz = 1 + (int)(Rand(pool) % (uint32_t)(H - 2));
            if (dist[tz][tx] < 10) continue;
            if (Floor_Reserved(f, tx, tz)) continue;
            bool apart = true;
            for (int k = 0; k < placed; ++k)
                if (abs(placedX[k] - tx) + abs(placedZ[k] - tz) < 6) { apart = false; break; }
            if (!apart) continue;
            Place(pool, list[i], tx, tz);
            placedX[placed] = tx; placedZ[placed] = tz; ++placed;
            break;
        }
    }
}

void PickupPool_Update(PickupPool *pool, float dt)
{
    for (int i = 0; i < MAX_PICKUPS; ++i)
        if (pool->p[i].active && pool->p[i].ignoreT > 0.0f) pool->p[i].ignoreT -= dt;
}

bool PickupPool_Drop(PickupPool *pool, const FloorMap *f, Vector3 from, float fx, float fz, PickupKind kind, int count)
{
    static const float steps[4] = { 1.4f, 1.0f, 0.6f, 0.0f };
    for (int s = 0; s < 4; ++s) {
        const float x = from.x + fx * steps[s], z = from.z + fz * steps[s];
        const int tx = (int)floorf(x / TILE_SIZE + 0.5f), tz = (int)floorf(z / TILE_SIZE + 0.5f);
        if (Floor_GroundBlocked(f, tx, tz)) continue;
        for (int i = 0; i < MAX_PICKUPS; ++i) {
            if (pool->p[i].active) continue;
            pool->p[i].active = true;
            pool->p[i].kind = kind;
            pool->p[i].pos = (Vector3){ x, 0.0f, z };   // pickups lie on the ground floor; the caller refuses a drop on the stairs
            pool->p[i].phase = (float)(Rand(pool) % 628) / 100.0f;
            pool->p[i].count = count;
            pool->p[i].ignoreT = Pickup_IsAmmo(kind) ? 2.0f : 0.0f;
            return true;
        }
        return false;
    }
    return false;
}

#define PICKUP_REACH_UP 1.5f      // how high the feet may be and still pick something up off the floor

int PickupPool_NearestAmmo(const PickupPool *pool, Vector3 p, float reach)
{
    if (p.y > PICKUP_REACH_UP) return -1;                // from a deck (round R4) nothing on the ground is in reach
    int best = -1;
    float bestD = reach * reach;
    for (int i = 0; i < MAX_PICKUPS; ++i) {
        if (!pool->p[i].active || !Pickup_IsAmmo(pool->p[i].kind) || pool->p[i].ignoreT > 0.0f) continue;
        const float dx = p.x - pool->p[i].pos.x, dz = p.z - pool->p[i].pos.z;
        const float d = dx * dx + dz * dz;
        if (d <= bestD) { bestD = d; best = i; }
    }
    return best;
}

int PickupPool_Nearest(const PickupPool *pool, Vector3 p, float reach)
{
    if (p.y > PICKUP_REACH_UP) return -1;                // from a deck (round R4) nothing on the ground is in reach
    int best = -1;
    float bestD = reach * reach;
    for (int i = 0; i < MAX_PICKUPS; ++i) {
        if (!pool->p[i].active) continue;
        const float dx = p.x - pool->p[i].pos.x, dz = p.z - pool->p[i].pos.z;
        const float d = dx * dx + dz * dz;
        if (d <= bestD) { bestD = d; best = i; }
    }
    return best;
}

int PickupPool_NearestWeapon(const PickupPool *pool, Vector3 p, float reach)
{
    if (p.y > PICKUP_REACH_UP) return -1;                // from a deck (round R4) nothing on the ground is in reach
    int best = -1;
    float bestD = reach * reach;
    for (int i = 0; i < MAX_PICKUPS; ++i) {
        if (!pool->p[i].active || Pickup_IsAmmo(pool->p[i].kind)) continue;
        const float dx = p.x - pool->p[i].pos.x, dz = p.z - pool->p[i].pos.z;
        const float d = dx * dx + dz * dz;
        if (d <= bestD) { bestD = d; best = i; }
    }
    return best;
}

int PickupPool_CollectAmmoNear(PickupPool *pool, Vector3 p, float reach)
{
    if (p.y > PICKUP_REACH_UP) return 0;
    int n = 0;
    for (int i = 0; i < MAX_PICKUPS; ++i) {
        if (!pool->p[i].active || !Pickup_IsAmmo(pool->p[i].kind)) continue;
        const float dx = p.x - pool->p[i].pos.x, dz = p.z - pool->p[i].pos.z;
        if (pool->p[i].ignoreT > 0.0f) continue;
        if (dx * dx + dz * dz <= reach * reach) { pool->p[i].active = false; n += pool->p[i].count; }
    }
    return n;
}

bool PickupPool_Take(PickupPool *pool, int i, PickupKind *kind)
{
    if (i < 0 || i >= MAX_PICKUPS || !pool->p[i].active) return false;
    if (kind) *kind = pool->p[i].kind;
    pool->p[i].active = false;
    return true;
}

const char *Pickup_Label(PickupKind kind)
{
    switch (kind) {
        case PICKUP_PIPE:       return "PIPE";
        case PICKUP_PISTOL:     return "PISTOL";
        case PICKUP_SHOTGUN:    return "SHOTGUN";
        case PICKUP_RIFLE:      return "RIFLE";
        case PICKUP_MEDKIT:     return "MEDKIT";
        case PICKUP_SHELLS:     return "SHELLS";
        case PICKUP_RIFLE_AMMO: return "RIFLE AMMO";
        case PICKUP_FLASHLIGHT: return "FLASHLIGHT";
        case PICKUP_BATTERY:    return "BATTERY";
        case PICKUP_STIM:       return "STIM SHOT";
        default:                return "PISTOL AMMO";
    }
}

