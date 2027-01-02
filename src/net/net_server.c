// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net.md, section "net_server.h and net_server.c"
// ============================================================================
#include "net_server.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../dungeon/dungeon_generator.h"
#include "../dungeon/floor_access.h"
#include "../dungeon/floor_elevator.h"
#include "../dungeon/stair_collision.h"
#include "net_floor.h"
#include "../floor/floor_places.h"
#include "../enemies/enemy_manager.h"      // ENEMY_HURT_SECS
#include "../enemies/enemy_plan.h"
#include "../inventory/bag_rules.h"
#include "../inventory/torch_rules.h"
#include "../gvex/gvex_world.h"
#include "net_gear.h"
#include "net_modes.h"
#include "net_note.h"
#include "net_shoot.h"
#include "net_shot.h"
#include "net_spiders.h"
#include "net_swarm.h"
#include "../weapons/gunfire.h"

// The wire's limits are written without the weapon and pickup headers (net_proto.h); these say they still match them.
typedef char NetGearIdMatchesWeapons[(WEAPON_COUNT - 1 == NET_GEAR_MAX_ID) ? 1 : -1];
typedef char NetBagMatchesInventory[(NET_BAG_SLOTS == INV_SLOTS && NET_ITEM_ID_MAX == ITEM_COUNT - 1) ? 1 : -1];
typedef char NetRemoteWeaponFits[(WEAPON_COUNT - 1 <= NET_GEAR_MAX_ID && NET_GEAR_MAX_ID <= 7) ? 1 : -1];     // the weapon id is three bits of a remote's flags
typedef char NetTeamsMatchPlayers[(NET_TEAMS_MAX == NET_MAX_PLAYERS && NET_MODE_MAX <= 8) ? 1 : -1];     // a team table has a place for every possible player (net_modes.h)
typedef char NetItemKindMatchesPickups[((int)PICKUP_STIM == NET_ITEM_KIND_MAX) ? 1 : -1];
#include "../platform/platform.h"
#include "net_driver.h"

// A floor's things for a session: the weapons, their rounds, and what goes in a bag (medkits, stims, a flashlight and batteries).
static void StockFloor(NetServer *s)
{
    PickupPool_Clear(&s->items);
    s->items.flashlightSecs = (int)Flashlight_Config()->startSecs;                   // what a flashlight found on the floor holds (flashlight.mdix)
    PickupPool_SpawnForFloor(&s->items, &s->map, s->floorNumber, 0u, PICKUPS_SESSION);     // where the single-player game would put them (a player starts with the hands only)
}

static void Send(NetTransport *tp, const NetMsg *m, bool reliable)
{
    uint8_t buf[NET_MTU];
    const size_t n = NetProto_Encode(m, buf, sizeof buf);
    if (n == 0) return;
    if (reliable) tp->sendReliable(tp->self, buf, n); else tp->sendDatagram(tp->self, buf, n);
}

// Floor `number` of the tower: the map, what lies on it, its creatures and its stair clock. viaLift: the players arrive in the elevator.
static void BuildFloor(NetServer *s, int number, bool viaLift)
{
    s->floorNumber = number;
    if (s->floorTiles) GenerateFloorMapSized(&s->map, number, s->floorSeed, s->floorTiles, s->floorTiles);
    else GenerateFloorMap(&s->map, number, s->floorSeed);
    StockFloor(s);
    FloorGame_NewFloor(&s->clock, &s->map, number, false, viaLift, NULL);      // (a screen shows the floor's opening message itself)
    Floor_ElevatorDoorSet(&s->map, viaLift);
#if TOWER_GVEX
    s->gvex = GvexWorld_Create(&s->map, number);                     // the creatures of the floor, where the single-player game would put its cylinders
    s->swarm = NetSwarm_Create(&s->map, number);                     // and its worm swarm, where single play would put it
    s->spiders = NetSpiders_Create(&s->map, number);                 // and its Aracnids
#endif
}

static void FreeFloor(NetServer *s)
{
#if TOWER_GVEX
    GvexWorld_Destroy(s->gvex);
    NetSwarm_Destroy(s->swarm);
    NetSpiders_Destroy(s->spiders);
#endif
    s->gvex = NULL;
    s->swarm = NULL;
    s->spiders = NULL;
}

void NetServer_Init(NetServer *s, uint32_t floorSeed, int floorNumber)
{
    memset(s, 0, sizeof *s);
    s->floorSeed = floorSeed;
    s->startFloor = floorNumber;
    BuildFloor(s, floorNumber, false);
}

void NetServer_Free(NetServer *s) { FreeFloor(s); }

bool NetServer_RewoundPose(const NetServer *s, uint8_t viewLag, int id, Vector3 *pos, float *yaw)
{
    return NetHistory_PoseAt(&s->hist, NetHistory_RewindTick(s->tick, viewLag), id, pos, yaw);
}

static void ChangeFloor(NetServer *s, int number, bool restart, bool jump);

// A tester's move to a place of the floor: the one who asks, and nobody else.
static bool CheatTo(NetServer *s, NetServerClient *cl, FloorPlaceKind kind, int n)
{
    if (cl->vit.status != NETV_ALIVE || cl->up) return false;
    const int stairs = FloorPlace_Stairs(&s->map);
    if ((kind == PLACE_BAY || kind == PLACE_PORTAL) && stairs > 0) n = (int)((unsigned)n % (unsigned)stairs);    // the panel counts up
    Vector3 pos; float yaw = cl->player.yaw;
    if (!FloorPlace(&s->map, &s->clock, kind, n, &pos, &yaw)) return false;
    TeleportPlayer(&cl->player, pos, yaw);
    return true;
}

// GIVE of a gun: loaded, with a box of its rounds in the bag, as single play gives. Without the rounds there is nothing to reload from.
static bool CheatGun(NetServerClient *cl, WeaponId w)
{
    if (!NetGear_Grant(&cl->arsenal, w)) return false;
    const AmmoType t = Weapon_Def(w)->ammo;
    Inventory_Add(&cl->inv, Item_ForAmmo(t), Ammo_BoxAmount(t));
    return true;
}

bool NetServer_Cheat(NetServer *s, int slot, CheatOp op) { return NetServer_CheatArg(s, slot, op, 0); }

bool NetServer_CheatArg(NetServer *s, int slot, CheatOp op, int32_t arg)
{
    if (!s->cheats || slot < 0 || slot >= NET_MAX_PLAYERS || op <= CHEAT_NONE || op >= CHEAT_COUNT) return false;
    NetServerClient *cl = &s->c[slot];
    if (!cl->used || !cl->welcomed) return false;
    const VitalsConfig *vc = VitalsConfig_Get();
    if (Cheat_IsSwitch(op)) { cl->cheat ^= Cheat_Flag(op); return true; }
    switch (op) {
    case CHEAT_HEAL:
        if (cl->vit.status != NETV_ALIVE) return false;
        cl->vit.hp = vc->maxHealth; cl->vit.extra = vc->maxExtra; cl->vit.sinceHit = 0.0f;
        return true;
    case CHEAT_EXTRA:      return NetVitals_GiveExtra(&cl->vit, vc, 25.0f);
    case CHEAT_DOWN:       return cl->vit.status == NETV_ALIVE && NetVitals_Damage(&cl->vit, vc, 100000.0f);
    case CHEAT_REVIVE:
        if (cl->vit.status == NETV_ALIVE) return false;
        cl->vit.status = NETV_ALIVE; cl->vit.hp = vc->maxHealth * vc->reviveHealth; cl->vit.sinceHit = 0.0f; cl->vit.bleed = 0.0f; cl->vit.heal = 0.0f;
        return true;
    case CHEAT_GIVE_PIPE:    return NetGear_Grant(&cl->arsenal, WEAPON_PIPE);
    case CHEAT_GIVE_PISTOL:  return CheatGun(cl, WEAPON_PISTOL);
    case CHEAT_GIVE_SHOTGUN: return CheatGun(cl, WEAPON_SHOTGUN);
    case CHEAT_GIVE_RIFLE:   return CheatGun(cl, WEAPON_RIFLE);
    case CHEAT_RESTOCK:
        StockFloor(s);
        return true;
#if TOWER_GVEX
    case CHEAT_KILL_ALL: {
        if (!s->gvex) return false;
        bool any = false;
        for (int i = 0; i < NET_MAX_MONSTERS; ++i) if (GvexWorld_Damage(s->gvex, i, 1000000.0f)) any = true;      // (true: that one died)
        if (s->swarm && NetSwarm_Damage(s->swarm, 1000000.0f)) any = true;                                          // and the swarm, as in single play
        for (int i = 0; s->spiders && i < MAX_SPIDERS; ++i) if (SpiderPack_Damage(&s->spiders->pack, i, 1000000.0f, 0.0f)) any = true;
        return any;
    }
    case CHEAT_TP_CREATURE: {
        if (!s->gvex) return false;
        GvexRecord recs[GVEX_MAX_CREATURES];
        const int n = GvexWorld_Records(s->gvex, recs, GVEX_MAX_CREATURES);
        int best = -1; float bd = 1e30f;
        for (int i = 0; i < n; ++i) {
            const float dx = recs[i].x - cl->player.position.x, dz = recs[i].z - cl->player.position.z, d = dx * dx + dz * dz;
            if (d < bd) { bd = d; best = i; }
        }
        if (best < 0) return false;
        static const float dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        for (int k = 0; k < 4; ++k) {                                                  // 2.2 m from it, on a side with clear floor and sight to it
            const float px = recs[best].x + dirs[k][0] * 2.2f, pz = recs[best].z + dirs[k][1] * 2.2f;
            if (EnemyWalk_Blocked(&s->map, px, pz, 0.4f) || !EnemyWalk_LineOfSight(&s->map, (Vector3){ recs[best].x, 0, recs[best].z }, (Vector3){ px, 0, pz })) continue;
            cl->player.position.x = px; cl->player.position.z = pz; cl->player.position.y = recs[best].y;
            cl->player.velocityY = 0.0f; cl->player.moveVel = (Vector3){ 0, 0, 0 }; cl->player.knock = (Vector3){ 0, 0, 0 };
            return true;
        }
        return false;
    }
#else
    case CHEAT_KILL_ALL: case CHEAT_TP_CREATURE: return false;
#endif
    case CHEAT_TO_CONSOLE:   return CheatTo(s, cl, PLACE_CONSOLE, 0);
    case CHEAT_TO_GENERATOR: return CheatTo(s, cl, PLACE_GENERATOR, 0);
    case CHEAT_TO_BAY:       return CheatTo(s, cl, PLACE_BAY, arg);
    case CHEAT_TO_PORTAL:    return CheatTo(s, cl, PLACE_PORTAL, arg);
    case CHEAT_TO_ELEVATOR:  return CheatTo(s, cl, PLACE_ELEVATOR, 0);
    case CHEAT_TO_STAIR:     return CheatTo(s, cl, PLACE_STAIR, 0);
    case CHEAT_TO_SPAWN:     return CheatTo(s, cl, PLACE_SPAWN, arg);
    case CHEAT_POWER_ON:
        FloorGame_CheatPowerOn(&s->clock);                  // the floor's power: everyone's
        return true;
    case CHEAT_GO_FLOOR: {
        int floorNumber = (int)(arg & 0xFFFF), tiles = (int)((arg >> 16) & 0x7FFF);
        if (floorNumber < 1) floorNumber = 1;
        if (floorNumber > 999) floorNumber = 999;
        if (tiles < FLOOR_TILES_MIN) tiles = FLOOR_TILES_MIN;
        if (tiles > FLOOR_TILES_MAX) tiles = FLOOR_TILES_MAX;
        s->floorTiles = tiles == MAP_WIDTH ? 0 : tiles;
        ChangeFloor(s, floorNumber, false, true);           // the whole game goes
        return true;
    }
    default: return false;
    }
}

int NetServer_MeleeTargets(const NetServer *s, uint8_t viewLag, Vector3 eye, float yaw, const WeaponDef *def, uint16_t *ids, int max)
{
#if TOWER_GVEX
    if (!s->gvex || !def || !ids || max < 1) return 0;
    GvexRecord recs[GVEX_MAX_CREATURES];
    const int n = GvexWorld_Records(s->gvex, recs, GVEX_MAX_CREATURES);
    const uint32_t when = NetHistory_RewindTick(s->tick, viewLag);
    const float fx = sinf(yaw), fz = cosf(yaw);                                       // forward is sin, cos, as for the players and the creatures
    int hits = 0;
    for (int i = 0; i < n && hits < max; ++i) {
        Vector3 pos = { recs[i].x, recs[i].y, recs[i].z };
        NetMonHistory_PosAt(&s->mhist, when, recs[i].id, &pos);                      // where the puncher saw it; where it is now when that tick is not kept
        float height, radius; Color tint;
        EnemyLook(EnemyHash32(s->map.seed + (uint32_t)recs[i].id * 0x9e3779b1U), &height, &radius, &tint);   // the body the screens draw
        if (EnemyMelee_Reaches(eye, fx, fz, def->reach, def->arcDeg, pos, radius, height)) ids[hits++] = recs[i].id;
    }
    return hits;
#else
    (void)s; (void)viewLag; (void)eye; (void)yaw; (void)def; (void)ids; (void)max;
    return 0;
#endif
}

void NetServer_SetMode(NetServer *s, int mode) { s->mode = (uint8_t)((mode >= 0 && mode < NetModes_Count()) ? mode : 0); }

bool NetServer_CanHurt(const NetServer *s, int a, int b)
{
    if (a < 0 || a >= NET_MAX_PLAYERS || b < 0 || b >= NET_MAX_PLAYERS) return false;
    const NetServerClient *x = &s->c[a], *y = &s->c[b];
    if (!x->used || !x->welcomed || !x->started || !y->used || !y->welcomed || !y->started) return false;
    if (y->vit.status == NETV_AUDIENCE || x->up || y->up) return false;            // already out, or off the floor
    return NetMode_CanHurt(x->team, y->team, a, b);
}

int NetServer_PlayerCount(const NetServer *s) { int n = 0; for (int i = 0; i < NET_MAX_PLAYERS; ++i) if (s->c[i].used && s->c[i].welcomed) ++n; return n; }

int NetServer_AddClient(NetServer *s, NetTransport tp, double nowMs)
{
    for (int i = 0; i < NET_MAX_PLAYERS; ++i)
        if (!s->c[i].used) {
            memset(&s->c[i], 0, sizeof s->c[i]);
            s->c[i].used = true; s->c[i].tp = tp; s->c[i].id = (uint8_t)i; s->c[i].lastHeardMs = nowMs; s->c[i].connectedMs = nowMs;
            return i;
        }
    NetMsg m; memset(&m, 0, sizeof m);
    m.kind = NET_MSG_DISCONNECT; m.u.disc.reason = NET_DISC_FULL;
    Send(&tp, &m, true);
    if (tp.close) tp.close(tp.self);
    return -1;
}

void NetServer_Drop(NetServer *s, int slot, uint8_t reason)
{
    if (slot < 0 || slot >= NET_MAX_PLAYERS || !s->c[slot].used) return;
    NetMsg m; memset(&m, 0, sizeof m);
    m.kind = NET_MSG_DISCONNECT; m.u.disc.reason = reason;
    Send(&s->c[slot].tp, &m, true);
    if (s->c[slot].tp.close) s->c[slot].tp.close(s->c[slot].tp.self);
    s->c[slot].used = false;
}

static void SpawnSpot(const NetServer *s, const NetServerClient *me, float *x, float *z, float *yaw);

static void OnHello(NetServer *s, NetServerClient *cl, const NetHello *h)
{
    if (cl->welcomed) return;                                                         // a second Hello changes nothing
    if (h->version != NET_PROTOCOL_VERSION) { NetServer_Drop(s, cl->id, NET_DISC_VERSION); return; }
    memcpy(cl->character, h->character, sizeof cl->character);
    float spawnX, spawnZ;
    SpawnSpot(s, cl, &spawnX, &spawnZ, NULL);                                          // where the floor starts players, or clear of the ones already there (docs/spawn.md)
    NetSim_Spawn(&cl->player, spawnX, spawnZ);
    cl->shieldT = 0.0f;                                                                // (joining gives no protection: only coming back does)
    cl->hurtCount = 0;
    Arsenal_Init(&cl->arsenal);                                                       // hands only: a player starts with nothing else
    NetVitals_Init(&cl->vit, VitalsConfig_Get());                                      // standing, at full health
    cl->hurtSeen = cl->vit.hp + cl->vit.extra;
    Inventory_Init(&cl->inv); Flashlight_Init(&cl->torch);                              // and an empty bag, and no light
    cl->gunNoiseT = cl->gunNoiseM = 0.0f;
    cl->cheat = 0;
    {
        uint8_t teamOf[NET_MAX_PLAYERS]; bool present[NET_MAX_PLAYERS];
        for (int i = 0; i < NET_MAX_PLAYERS; ++i) { teamOf[i] = s->c[i].team; present[i] = s->c[i].used && s->c[i].welcomed; }
        cl->team = (uint8_t)NetMode_Assign(NetModes_Get(s->mode), teamOf, present, cl->id);          // dealt to a team the moment they are welcomed
        cl->outT = 0.0f;
    }
    cl->welcomed = true;
    NetMsg m; memset(&m, 0, sizeof m);
    m.kind = NET_MSG_WELCOME;
    m.u.welcome.version = NET_PROTOCOL_VERSION; m.u.welcome.tickRate = NET_TICK_RATE; m.u.welcome.playerId = cl->id; m.u.welcome.maxPlayers = NET_MAX_PLAYERS;
    m.u.welcome.floorSeed = s->floorSeed; m.u.welcome.floorNumber = s->floorNumber; m.u.welcome.serverTick = s->tick;
    m.u.welcome.spawnX = spawnX; m.u.welcome.spawnZ = spawnZ;
    m.u.welcome.cheats = s->cheats ? 1 : 0;
    m.u.welcome.mode = s->mode; m.u.welcome.team = cl->team;
    Send(&cl->tp, &m, true);
}

static void OnCheat(NetServer *s, NetServerClient *cl, const NetCheat *c)
{
    if (!cl->welcomed) { ++cl->badPackets; return; }
    if (!s->cheats) { ++s->cheatsRefused; return; }
    NetServer_CheatArg(s, (int)(cl - s->c), (CheatOp)c->op, c->arg);
}

static void OnInput(NetServer *s, NetServerClient *cl, const NetInputMsg *in)
{
    if (!cl->welcomed) { ++cl->badPackets; return; }
    const uint32_t next = s->tick + 1;                                                // the tick about to be run
    {
        long m = (long)in->tick - (long)next;
        cl->margin = (int8_t)(m > 127 ? 127 : (m < -128 ? -128 : m));
    }
    uint32_t earliest = 0; bool any = false;
    for (int i = 0; i < in->count; ++i) {
        if (in->tick < (uint32_t)i) break;
        const uint32_t t = in->tick - (uint32_t)i;
        if (t < next) { if (i == 0) ++cl->cmdsLate; continue; }                         // too late for its tick; the copies of older ones in later packets are expected, so only the newest is counted
        if (t > next + NET_MAX_LEAD) { if (i == 0) ++cl->cmdsTooFar; continue; }
        const int slot = (int)(t % NET_INPUT_RING);
        if (cl->ringHave[slot] && cl->ringTick[slot] == t) { if (i == 0) ++cl->cmdsDuplicate; continue; }       // the first to arrive for a tick is the one used
        cl->ring[slot] = in->cmds[i]; cl->ringTick[slot] = t; cl->ringHave[slot] = true;
        ++cl->cmdsAccepted;
        if (!any || t < earliest) { earliest = t; any = true; }
    }
    if (any && cl->startTick == 0) cl->startTick = earliest;
}

static void Drain(NetServer *s, int slot, double nowMs)
{
    NetServerClient *cl = &s->c[slot];
    uint8_t buf[NET_MTU];
    NetMsg m;
    int n;
    for (int k = 0; k < NET_MAX_PACKETS_PER_POLL && cl->used && (n = cl->tp.recvReliable(cl->tp.self, buf, sizeof buf)) != 0; ++k) {
        if (n < 0 || !NetProto_Decode(buf, (size_t)n, &m)) { ++cl->badPackets; continue; }
        cl->lastHeardMs = nowMs;
        if (m.kind == NET_MSG_HELLO) OnHello(s, cl, &m.u.hello);
        else if (m.kind == NET_MSG_CHEAT) OnCheat(s, cl, &m.u.cheat);
        else if (m.kind == NET_MSG_DISCONNECT) { if (cl->tp.close) cl->tp.close(cl->tp.self); cl->used = false; }
        else ++cl->badPackets;                                                                    // a datagram kind on the reliable channel
    }
    for (int k = 0; k < NET_MAX_PACKETS_PER_POLL && cl->used && (n = cl->tp.recvDatagram(cl->tp.self, buf, sizeof buf)) != 0; ++k) {
        if (n < 0 || !NetProto_Decode(buf, (size_t)n, &m)) { ++cl->badPackets; continue; }
        cl->lastHeardMs = nowMs;
        if (m.kind == NET_MSG_INPUT) OnInput(s, cl, &m.u.input);
        else ++cl->badPackets;
    }
}

void NetServer_Poll(NetServer *s, double nowMs)
{
    s->nowMs = nowMs;
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        if (!s->c[i].used) continue;
        Drain(s, i, nowMs);
        if (!s->c[i].used) continue;
        NetLinkInfo li;
        if (s->c[i].tp.linkInfo && s->c[i].tp.linkInfo(s->c[i].tp.self, &li)) {
            // The transport watches its own connection (NO SIGNAL after a second and a half, the end after ten seconds or at the other side's
            // goodbye): the silence rule below is its business, not ours.
            if (li.state == NETLINK_ENDED) NetServer_Drop(s, i, NetDriver_EndToDisc(&li));
        } else if (nowMs - s->c[i].lastHeardMs > NET_TIMEOUT_MS) NetServer_Drop(s, i, NET_DISC_TIMEOUT);
        if (s->c[i].used && !s->c[i].welcomed && nowMs - s->c[i].connectedMs > NET_HELLO_TIMEOUT_MS) NetServer_Drop(s, i, NET_DISC_TIMEOUT);
    }
}

// The command for tick t, if it arrived. Takes it out of the ring.
static bool TakeCmd(NetServerClient *cl, uint32_t t, NetCmd *out)
{
    const int slot = (int)(t % NET_INPUT_RING);
    if (!cl->ringHave[slot] || cl->ringTick[slot] != t) return false;
    *out = cl->ring[slot];
    cl->ringHave[slot] = false;
    return true;
}

// What a player's hands are doing, for the others' screens (net_proto.h, NetRemote.act): how far along a punch or a swing is (the arsenal's attack time over the weapon's
// duration), which fist, or a gun's kick (the arsenal's recoil: 1 right after a shot, fading). 0 at rest.
uint8_t NetServer_Act(const Arsenal *a)
{
    const WeaponDef *d = Weapon_Def(a->current);
    float u = 0.0f;
    if (d->kind == WEAPON_KIND_GUN) u = a->recoil;
    else if (a->attackT >= 0.0f && d->duration > 0.0f) u = a->attackT / d->duration;
    if (u <= 0.0f && !(d->kind != WEAPON_KIND_GUN && a->attackT >= 0.0f)) return 0;
    if (u > 1.0f) u = 1.0f;
    int phase = 1 + (int)(u * 126.0f + 0.5f);
    if (phase > 127) phase = 127;
    return (uint8_t)(phase | (d->kind == WEAPON_KIND_UNARMED && a->lastPunchHand == 1 ? NET_ACT_LEFT : 0));
}

// How far the player can be heard: footsteps and breathing, and for a moment after a shot, the shot (each gun is as loud as its row in weapons.mdix says).
float NetServer_Noise(const NetServerClient *cl)
{
    const float steps = PlayerNoise(&cl->player);
    return cl->gunNoiseT > 0.0f && cl->gunNoiseM > steps ? cl->gunNoiseM : steps;
}

#if TOWER_GVEX
// A creature's blow on a player. God mode and a respawn's protection stop it. A player who is up takes it as single play's does (PlayerBlow):
// nothing during the grace after the last one or during a dive's, and the shove away from the creature. A downed player has no grace: the blow that
// ends them lands where they lie, with no shove. (Players hitting each other do not use the grace: every shot counts.)
static void CreatureBlow(NetServerClient *cl, Vector3 from, float damage)
{
    if (!cl->used || !cl->welcomed || !cl->started || cl->up) return;
    if ((cl->cheat & NET_CHEAT_GOD) || cl->shieldT > 0.0f) return;
    if (cl->vit.status == NETV_ALIVE && !PlayerBlow(&cl->player, from)) return;
    NetVitals_Damage(&cl->vit, VitalsConfig_Get(), damage);
}

// The Aracnids' tick: every player in the game is there to be hunted (the standing before the downed, as the ghouls have it), then the bites.
static void StepSpiders(NetServer *s)
{
    if (!s->spiders) return;
    SpiderPrey prey[SPIDER_PREY_MAX];
    memset(prey, 0, sizeof prey);
    for (int i = 0; i < NET_MAX_PLAYERS && i < SPIDER_PREY_MAX; ++i) {
        const NetServerClient *cl = &s->c[i];
        if (!cl->used || !cl->welcomed || !cl->started || cl->vit.status == NETV_AUDIENCE || cl->up) continue;
        prey[i] = (SpiderPrey){ cl->player.position, cl->player.height, NetServer_Noise(cl), true, cl->vit.status == NETV_DOWNED };
    }
    SpiderPack_Update(&s->spiders->pack, NET_TICK_SECS, &s->map, prey, SPIDER_PREY_MAX);
    SpiderBlow blows[SPIDER_PREY_MAX];
    SpiderPack_Attack(&s->spiders->pack, NET_TICK_SECS, prey, SPIDER_PREY_MAX, blows);
    for (int i = 0; i < NET_MAX_PLAYERS && i < SPIDER_PREY_MAX; ++i) if (blows[i].landed) CreatureBlow(&s->c[i], blows[i].from, blows[i].damage);
}

// The creatures' tick: they sense the players that are in the game (started, with the noise each makes) and move; what they are after it goes to the clients.
static int StepCreatures(NetServer *s, NetMonster *out)
{
    if (!s->gvex) return 0;
    GvexTarget targets[GVEX_MAX_TARGETS];
    float eyes[GVEX_MAX_TARGETS];
    memset(targets, 0, sizeof targets);
    for (int i = 0; i < GVEX_MAX_TARGETS; ++i) eyes[i] = ENEMY_EYE_STAND;
    for (int i = 0; i < NET_MAX_PLAYERS && i < GVEX_MAX_TARGETS; ++i) {
        const NetServerClient *cl = &s->c[i];
        if (!cl->used || !cl->welcomed || !cl->started || cl->vit.status == NETV_AUDIENCE || cl->up) continue;       // the audience is out of the game; one gone up is off the floor
        targets[i] = (GvexTarget){ true, cl->player.position.x, cl->player.position.y, cl->player.position.z, NetServer_Noise(cl), cl->vit.status == NETV_DOWNED };
        eyes[i] = cl->player.camera.position.y - cl->player.position.y;        // lying or diving, the player is lower and a low wall hides them (single play's rule)
    }
    GvexWorld_SetEyes(s->gvex, eyes, GVEX_MAX_TARGETS);
    GvexWorld_Step(s->gvex, targets, GVEX_MAX_TARGETS, NET_TICK_SECS);
    // The blows the creatures landed: the extra health takes them first, then the health; a player who is hit is shoved away from the creature (as in single play).
    GvexHit hits[GVEX_MAX_CREATURES];
    const int nHits = GvexWorld_Hits(s->gvex, hits, GVEX_MAX_CREATURES);
    for (int k = 0; k < nHits; ++k) {
        if (hits[k].target >= NET_MAX_PLAYERS) continue;
        NetServerClient *cl = &s->c[hits[k].target];
        CreatureBlow(cl, (Vector3){ hits[k].fromX, cl->player.position.y, hits[k].fromZ }, hits[k].damage);
    }
    GvexRecord recs[NET_MAX_MONSTERS];
    const int n = GvexWorld_Records(s->gvex, recs, NET_MAX_MONSTERS);
    for (int i = 0; i < n; ++i) {
        const GvexRecord *r = &recs[i];
        float yaw = fmodf(r->yaw, 6.28318531f); if (yaw < 0.0f) yaw += 6.28318531f;
        float hp = r->maxHealth > 0.0f ? r->health / r->maxHealth : 0.0f;
        if (hp < 0.0f) hp = 0.0f;
        if (hp > 1.0f) hp = 1.0f;
        out[i] = (NetMonster){ r->id, r->kind, NET_MON_FLAGS(r->state, r->variant),
                               (int32_t)lroundf(r->x * 1000.0f), (int32_t)lroundf(r->y * 1000.0f), (int32_t)lroundf(r->z * 1000.0f),
                               (uint16_t)((uint32_t)lroundf(yaw / 6.28318531f * 65536.0f) & 0xFFFFu), (uint8_t)lroundf(hp * 255.0f) };
    }
    return n;
}

// The worm swarm's tick: it hunts the nearest player who is up, then bites whoever its dots are on, through the same gates as any other blow.
static void StepSwarm(NetServer *s)
{
    if (!s->swarm) return;
    SwarmTarget targets[NET_MAX_PLAYERS];
    memset(targets, 0, sizeof targets);
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        const NetServerClient *cl = &s->c[i];
        if (!cl->used || !cl->welcomed || !cl->started) continue;
        const float body = cl->vit.status == NETV_AUDIENCE || cl->up ? 0.0f : cl->player.radius;       // the audience is not in the world, nor one gone up
        targets[i] = (SwarmTarget){ cl->player.position, body, cl->player.height, cl->vit.status == NETV_ALIVE && !cl->up };
    }
    NetSwarm_Step(s->swarm, NET_TICK_SECS, &s->map, targets);
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        NetServerClient *cl = &s->c[i];
        float damage; Vector3 from;
        if (!NetSwarm_Bite(s->swarm, i, NET_TICK_SECS, &targets[i], &damage, &from)) continue;     // (an empty slot is not alive: its clock starts over)
        if ((cl->cheat & NET_CHEAT_GOD) || cl->shieldT > 0.0f) continue;
        if (!PlayerBlow(&cl->player, from)) continue;
        NetVitals_Damage(&cl->vit, VitalsConfig_Get(), damage);
    }
}
#endif

// The player's hands for this tick: the fire button works the arsenal (the same timing as the single-player game: a windup, then the blow connects, then a
// cooldown), and when a blow connects it is judged against the creatures as the puncher's screen showed them and does its damage and knockback.
// Hands only for now; a player at the eye height of a standing one (height * 0.4, as the single-player camera starts).
// What one player is told (defined with the floor's messages below): a note (net_note.h), or a sound, for their screen only (`only` -1: everyone).
static void Note(NetServer *s, const NetServerClient *cl, NetNote note, int arg);
static void Ring(NetServer *s, int only, SimSound sound, int arg);

// What the torch rules said, as single play words it (the click and the battery's sound the screen makes itself from the owner state).
static void NoteTorch(NetServer *s, NetServerClient *cl, TorchResult r, float added)
{
    if (r == TORCH_NO_FLASHLIGHT)        Note(s, cl, NOTE_NO_FLASHLIGHT, 0);
    else if (r == TORCH_FULL)            Note(s, cl, NOTE_TORCH_FULL, 0);
    else if (r == TORCH_FLAT_NO_BATTERY) Note(s, cl, NOTE_TORCH_FLAT, 0);
    else if (r == TORCH_LOADED)        { Note(s, cl, NOTE_BATTERY_LOADED, (int)(added + 0.5f)); cl->torchLow = false; }
}

static void ToggleTorch(NetServer *s, NetServerClient *cl)
{
    float added = 0.0f;
    const TorchResult r = TorchRules_Toggle(&cl->inv, &cl->torch, cl->vit.status == NETV_ALIVE, &added);
    NoteTorch(s, cl, r, added);
}

// USE of something in the bag (NetCmd.useItem: the heal button, or USE in the inventory screen): the first slot that holds it, under single play's rules
// (inventory/bag_rules.h): a second stim shot while one works is refused and kept. A medkit gives EXTRA health here (a session's health, docs/vitals.md) and is kept when
// the extra health is full; the flashlight is switched and a battery loaded by the torch rules (inventory/torch_rules.h). A client that asks for what it does not carry gets nothing.
static void UseFromBag(NetServer *s, NetServerClient *cl, ItemId item)
{
    const int slot = BagRules_FirstSlot(&cl->inv, item);
    if (slot < 0) return;
    bool used = false;
    switch (BagRules_Use(item)) {
        case BAGUSE_TIMED: used = PlayerTryStim(&cl->player, Item_EffectSecs(item), Item_StaminaRate(item), Item_HealAmount(item)); break;
        case BAGUSE_HEAL:  used = NetVitals_GiveExtra(&cl->vit, VitalsConfig_Get(), Item_HealAmount(item)); break;
        case BAGUSE_TORCH:    ToggleTorch(s, cl); return;                                                             // (nothing is used up)
        case BAGUSE_BATTERY:  { float added = 0.0f; const TorchResult r = TorchRules_LoadBattery(&cl->inv, &cl->torch, &added); NoteTorch(s, cl, r, added); return; }   // (the rule takes the battery out)
        default: return;
    }
    if (used) { Inventory_RemoveAt(&cl->inv, slot, 1); Note(s, cl, NOTE_USED, (int)item); }
    else if (BagRules_Use(item) == BAGUSE_TIMED) Note(s, cl, NOTE_STILL_WORKING, (int)item);
    else Note(s, cl, NOTE_EXTRA_FULL, 0);
}

// What a player asks for with a button press (docs/items.md): USE takes the nearest weapon on the floor within reach, SWAP changes the weapon in hand, DROP puts it down.
// The server checks every one against the floor as it is; a client that asks for what is not there gets nothing.
static void RunGear(NetServer *s, NetServerClient *cl, const NetCmd *cmd)
{
    if (cmd->buttons & NET_BTN_USE) {
        if (!FloorGame_PortalOpen(&s->clock) && Stair_PortalNear(&s->map, cl->player.position) >= 0) Note(s, cl, NOTE_PORTAL_LOCKED, 0);
        const int i = PickupPool_NearestWeapon(&s->items, cl->player.position, PICKUP_REACH);          // the nearest thing that is not a box of rounds
        const Pickup *pk = i >= 0 ? PickupPool_Get(&s->items, i) : NULL;
        if (pk && Pickup_Weapon(pk->kind) == WEAPON_HANDS) {                                            // not a weapon: into the bag, when it fits
            ItemId item; int count;
            if (!BagRules_Take(&cl->inv, &s->items, i, &item, &count)) Note(s, cl, NOTE_INV_FULL, 0);
            else if (item == ITEM_FLASHLIGHT) { Flashlight_Give(&cl->torch, (float)count); cl->torchLow = false; Note(s, cl, NOTE_GOT_FLASHLIGHT, 0); }   // (with the charge it held)
        } else NetGear_Pickup(&cl->arsenal, &s->items, &s->map, cl->player.position, cl->player.yaw);
    }
    if (cmd->dropSlot) {                                                                               // DROP in the inventory screen: that slot onto the floor
        const int slot = (int)cmd->dropSlot - 1;
        const bool light = slot < INV_SLOTS && cl->inv.slots[slot].item == ITEM_FLASHLIGHT;
        const ItemId item = slot < INV_SLOTS ? cl->inv.slots[slot].item : ITEM_NONE;
        const BagDrop dropped = BagRules_Drop(&cl->inv, slot, &s->items, &s->map, cl->player.position, sinf(cl->player.yaw), cosf(cl->player.yaw), (int)(cl->torch.charge + 0.5f));
        if (dropped == BAGDROP_DONE) Note(s, cl, NOTE_DROPPED, (int)item);
        else if (dropped == BAGDROP_STAIRS) Note(s, cl, NOTE_CANNOT_DROP, 0);
        else if (dropped == BAGDROP_NO_ROOM) Note(s, cl, NOTE_NO_ROOM, 0);
        if (dropped == BAGDROP_DONE && light) Flashlight_Init(&cl->torch);                             // (it lies there with the charge it had; the player has none now)
    }
    if (cmd->buttons & NET_BTN_SWAP) Arsenal_Cycle(&cl->arsenal);
    if (cmd->equip) {                                                                                  // the weapon wheel: that weapon in hand, if it is held (the fists always are)
        const int w = (int)cmd->equip - 1;
        if (w < WEAPON_COUNT && (w == WEAPON_HANDS || cl->arsenal.owned[w])) Arsenal_Equip(&cl->arsenal, (WeaponId)w);
    }
    if (cmd->buttons & NET_BTN_DROP) NetGear_Drop(&cl->arsenal, &s->items, &s->map, cl->player.position, cl->player.yaw);
}

#if TOWER_GVEX
int NetServer_ShotTargets(const NetServer *s, uint8_t viewLag, NetShootTarget *out, int max)
{
    if (!s->gvex || max < 1) return 0;
    GvexRecord recs[GVEX_MAX_CREATURES];
    int n = GvexWorld_Records(s->gvex, recs, GVEX_MAX_CREATURES);
    if (n > max) n = max;
    const uint32_t when = NetHistory_RewindTick(s->tick, viewLag);
    for (int i = 0; i < n; ++i) {
        Vector3 pos = { recs[i].x, recs[i].y, recs[i].z };
        NetMonHistory_PosAt(&s->mhist, when, recs[i].id, &pos);                         // where the shooter saw it; where it is now when that tick is not kept
        float height, radius; Color tint;
        EnemyLook(EnemyHash32(s->map.seed + (uint32_t)recs[i].id * 0x9e3779b1U), &height, &radius, &tint);
        out[i] = (NetShootTarget){ recs[i].id, pos, radius, height };
    }
    return n;
}

// The ids of the other players in a shot's list of bodies (and in what it hit): above any creature's (a creature's id is its spawn index, a few hundred at the most).
#define NET_PVP_ID_BASE 0xFF00u
#define NET_SWARM_ID    0xFE00u    // the swarm's box in that list
#define NET_SPIDER_ID   0xFD00u    // + slot: an Aracnid (three shapes under one id)
#define NET_SHOT_SHAPES (GVEX_MAX_CREATURES + NET_MAX_PLAYERS + 1 + 3 * MAX_SPIDERS)

// What a blow or a shot of player `by` did to player `victim` (who NetServer_CanHurt said it can reach): the extra health takes it first, then the health; a player at 0
// health is downed, or out at once in a mode with no downed state (net_modes.h); one hit while downed is out. A god-mode victim takes nothing. A victim who was standing is
// shoved away from the attacker, as a creature's blow shoves them (`knockback` is the weapon's, with the fists' 0.4 as one blow of PLAYER_KNOCKBACK_SPEED).
// Returns 0 when it did nothing, 1 when it hurt, 2 when it put the victim out (downed or out).
static int HurtPlayer(NetServer *s, NetServerClient *by, int victim, float amount, float knockback)
{
    NetServerClient *v = &s->c[victim];
    if (v->cheat & NET_CHEAT_GOD) return 0;
    if (v->shieldT > 0.0f) return 0;                                                  // just respawned: protected (docs/spawn.md)
    const NetVitalStatus before = (NetVitalStatus)v->vit.status;
    if (!NetVitals_Damage(&v->vit, VitalsConfig_Get(), amount)) return 0;
    if (!NetModes_Get(s->mode)->downed && v->vit.status == NETV_DOWNED) NetVitals_Kill(&v->vit);
    if (before == NETV_ALIVE) {
        const float dx = v->player.position.x - by->player.position.x, dz = v->player.position.z - by->player.position.z, len = sqrtf(dx * dx + dz * dz);
        float k = knockback / 0.4f; if (k > 1.5f) k = 1.5f; if (k < 0.0f) k = 0.0f;
        if (len > 0.01f && k > 0.0f) v->player.knock = (Vector3){ dx / len * PLAYER_KNOCKBACK_SPEED * k, 0.0f, dz / len * PLAYER_KNOCKBACK_SPEED * k };
    }
    ++by->pvpHits;
    if (v->vit.status != NETV_ALIVE) { ++by->pvpKills; return 2; }
    return 1;
}

// The other players a shot of `shooter` can reach, as bodies: each where the shooter's screen had them (rewound by `viewLag`, as the creatures are; where they are now when that
// tick is not kept), a cylinder of vitals.mdix's body_radius and body_height standing on the floor. Teammates and players who are out are not in it: a shot goes through them.
int NetServer_PlayerTargets(const NetServer *s, int shooter, uint8_t viewLag, NetShootTarget *out)
{
    const VitalsConfig *vc = VitalsConfig_Get();
    int n = 0;
    for (int j = 0; j < NET_MAX_PLAYERS; ++j) {
        if (!NetServer_CanHurt(s, shooter, j)) continue;
        Vector3 pos = s->c[j].player.position; float yaw;
        NetServer_RewoundPose(s, viewLag, j, &pos, &yaw);
        out[n++] = (NetShootTarget){ (uint16_t)(NET_PVP_ID_BASE + (unsigned)j), pos, vc->bodyRadius, vc->bodyHeight };
    }
    return n;
}

int NetServer_MeleePlayers(const NetServer *s, int attacker, uint8_t viewLag, Vector3 eye, float yaw, const WeaponDef *def, uint8_t *slots, int max)
{
    const VitalsConfig *vc = VitalsConfig_Get();
    const float fx = sinf(yaw), fz = cosf(yaw);
    int n = 0;
    for (int j = 0; j < NET_MAX_PLAYERS && n < max; ++j) {
        if (!NetServer_CanHurt(s, attacker, j)) continue;
        Vector3 pos = s->c[j].player.position; float py;
        NetServer_RewoundPose(s, viewLag, j, &pos, &py);
        if (EnemyMelee_Reaches(eye, fx, fz, def->reach, def->arcDeg, pos, vc->bodyRadius, vc->bodyHeight)) slots[n++] = (uint8_t)j;
    }
    return n;
}

// A gun's shot (slice S3c, docs/net_shots.md): the shot is planned from the player's eye and aim exactly as the single-player game plans it (Gunfire_Plan, from a seed
// that both ends could work out: who, at which tick), and every pellet is a ray judged against the creatures where the shooter's screen showed them (NetMonHistory,
// rewound by the command's viewLag, as a punch is), the first body before a wall. Each body hit takes the damage of its pellets after the distance falloff.
// A player at the eye height of a standing one (height * 0.4), moved by the lean (NetSim_ShotEye; docs/aim_lean.md); the head bob and the sights' zoom do not move it (the shot still
// goes to the crosshair's point, only its start differs by centimetres). The other players are bodies in the same list (NetServer_PlayerTargets), so the nearest body wins whether it is a creature or a player. Returns the bodies hit.
static int FireGun(NetServer *s, NetServerClient *cl, const NetCmd *cmd, const WeaponDef *def, float spreadDeg, int *killed)
{
    *killed = 0;
    const ProjectileConfig *pcfg = ProjectileConfig_Get(def->projectile);
    if (!pcfg) return 0;
    const float yaw = cl->player.yaw, pitch = cl->player.pitch;
    Camera3D cam; memset(&cam, 0, sizeof cam);
    cam.position = NetSim_ShotEye(&cl->player);                                          // the standing eye, moved by the lean as the screen's camera is (a shot from round a corner leaves from where the player sees)
    cam.target = (Vector3){ cam.position.x + sinf(yaw) * cosf(pitch), cam.position.y + sinf(pitch), cam.position.z + cosf(yaw) * cosf(pitch) };
    const AimFrame aim = Aim_FromCamera(&cam);                                         // the frame the screen's own shot is made from
    uint32_t seed = NetShot_Seed(cl->id, s->tick, 0);
    ShotPlan plan;
    if (Gunfire_Plan(def, &aim, &s->map, spreadDeg, &seed, &plan) == 0) return 0;
    if (s->fxN < NET_FX_MAX_SHOTS) {                                                    // the other players' screens draw the tracers of this shot
        NetFxShot *f = &s->fx[s->fxN++];
        memset(f, 0, sizeof *f);
        f->shooter = cl->id; f->weapon = (uint8_t)def->id; f->n = (uint8_t)(plan.n > NET_FX_MAX_PELLETS ? NET_FX_MAX_PELLETS : plan.n);
        NetFx_SetOrigin(f, plan.origin.x, plan.origin.y, plan.origin.z);
        for (int i = 0; i < f->n; ++i) { NetFx_SetDir(f, i, plan.dir[i].x, plan.dir[i].y, plan.dir[i].z); f->sp[i] = NetShoot_SpeedByte(pcfg, plan.speed[i]); }
    }
    NetShootTarget targets[NET_SHOT_SHAPES];
    const int n = NetServer_ShotTargets(s, cmd->viewLag, targets, GVEX_MAX_CREATURES);
    int nt = n + NetServer_PlayerTargets(s, cl->id, cmd->viewLag, targets + n);                                         // the creatures and the other players are judged together: the nearest body wins
    if (s->swarm && Swarm_Alive(&s->swarm->s)) {                                                                        // and the swarm's health box, where the shooter saw it
        const Vector3 core = NetSwarm_CoreAt(s->swarm, NetHistory_RewindTick(s->tick, cmd->viewLag));
        const float half = s->swarm->s.coreHalf;
        targets[nt++] = (NetShootTarget){ NET_SWARM_ID, { core.x, core.y - half, core.z }, half, 2.0f * half };
    }
    if (s->spiders) nt += NetSpiders_ShotTargets(s->spiders, NetHistory_RewindTick(s->tick, cmd->viewLag), NET_SPIDER_ID, targets + nt, NET_SHOT_SHAPES - nt);
    NetShootHit hits[NET_SHOT_SHAPES];
    const int nh = NetShoot_Judge(&s->map, &plan, pcfg, def->damage, targets, nt, hits, NET_SHOT_SHAPES);
    int landed = 0;
    for (int i = 0; i < nh; ++i) {
        if (hits[i].id >= NET_PVP_ID_BASE) {
            const int victim = (int)(hits[i].id - NET_PVP_ID_BASE);
            if (victim >= NET_MAX_PLAYERS) continue;
            const int r = HurtPlayer(s, cl, victim, hits[i].damage, def->knockback);
            if (r > 0) ++landed;
            if (r == 2) *killed += 1;
            continue;
        }
        if (hits[i].id == NET_SWARM_ID) {
            ++landed;
            if (NetSwarm_Damage(s->swarm, hits[i].damage)) *killed += 1;
            continue;
        }
        if (hits[i].id >= NET_SPIDER_ID && hits[i].id < NET_SPIDER_ID + MAX_SPIDERS) {
            ++landed;
            if (SpiderPack_Damage(&s->spiders->pack, (int)(hits[i].id - NET_SPIDER_ID), hits[i].damage, SPIDER_HURT_SECS)) *killed += 1;
            continue;
        }
        if (!s->gvex) continue;
        ++landed;
        if (GvexWorld_Damage(s->gvex, hits[i].id, hits[i].damage)) { *killed += 1; continue; }              // (a creature at 0 health is gone)
        GvexWorld_Stagger(s->gvex, hits[i].id, ENEMY_HURT_SECS);
        GvexWorld_Knock(s->gvex, hits[i].id, cl->player.position.x, cl->player.position.z, def->knockback);    // a small push away from the shooter, once per body per shot (weapons.mdix)
    }
    return landed;
}
#else
int NetServer_ShotTargets(const NetServer *s, uint8_t viewLag, NetShootTarget *out, int max) { (void)s; (void)viewLag; (void)out; (void)max; return 0; }
#endif

// The player's hands for this tick: the fire button works the arsenal (the same timing as the single-player game: a windup, then the blow connects, then a
// cooldown; for a gun, a shot per pull or while held, spending the magazine), RELOAD reloads from the bag, and what the arsenal says happened is judged against the
// creatures as the shooter's screen showed them and does its damage and knockback.
static void RunHands(NetServer *s, NetServerClient *cl, const NetCmd *cmd)
{
    Arsenal *a = &cl->arsenal;
    const WeaponDef *held = Weapon_Def(a->current);
    const bool gun = held->kind == WEAPON_KIND_GUN;
    const WeaponId heldNow = a->current;
    const bool infinite = gun && (cl->cheat & NET_CHEAT_INF_AMMO) != 0;                             // the cheat panel's INFINITE AMMO (docs/cheats.md)
    a->ammo = BagRules_Reserve(&cl->inv, heldNow);                                                // the rounds in the bag of this gun's kind (0 for the hands and the pipe)
    if (infinite) { a->ammo = AMMO_MAX; if (held->magSize > 0) a->mag[a->current] = held->magSize; }
    const float spreadBefore = Weapon_AimedSpreadDeg(held, Arsenal_SpreadDeg(a), PlayerAimAmount(&cl->player));   // a shot uses the spread from before it heated the gun, narrowed by the sights (single play: GameSim_SpreadDeg)
    const int reserveBefore = a->ammo;
    if (gun && (cmd->buttons & NET_BTN_RELOAD)) Arsenal_StartReload(a);                            // (the bag is set just above: a reload draws on it)
    ArsenalEvents ev;
    Arsenal_Update(a, NET_TICK_SECS, (cmd->buttons & NET_BTN_FIRE) != 0, &ev);
    if (!infinite) BagRules_Spend(&cl->inv, heldNow, reserveBefore, a->ammo);                       // what the reload took out
    if (infinite && held->magSize > 0) a->mag[a->current] = held->magSize;                          // and what the shot spent comes back
    if (ev.shot && ev.def) {
        ++cl->shotsFired;
        cl->gunNoiseT = ev.def->noiseSecs; cl->gunNoiseM = ev.def->noiseMetres;
#if TOWER_GVEX
        {
            int killed = 0;
            const int bodies = FireGun(s, cl, cmd, ev.def, spreadBefore, &killed);
            cl->shotsHit += (unsigned)bodies;
            if (bodies > 0) { ++cl->hitSeq; if (killed > 0) ++cl->killSeq; }                    // the hit marker
        }
#else
        (void)spreadBefore;
#endif
    } else if (cl->gunNoiseT > 0.0f) cl->gunNoiseT -= NET_TICK_SECS;
#if TOWER_GVEX
    if (!ev.impact || !ev.def) return;
    const Vector3 eye = { cl->player.position.x, cl->player.position.y + cl->player.height * 0.4f, cl->player.position.z };
    uint16_t ids[NET_MAX_MONSTERS];
    const int nc = s->gvex ? NetServer_MeleeTargets(s, cmd->viewLag, eye, cl->player.yaw, ev.def, ids, NET_MAX_MONSTERS) : 0;
    int n = nc, killed = 0;
    for (int i = 0; i < nc; ++i) {
        if (GvexWorld_Damage(s->gvex, ids[i], ev.def->damage)) { ++killed; continue; }          // killed: gone
        GvexWorld_Stagger(s->gvex, ids[i], ENEMY_HURT_SECS * 1.6f);                           // single play's stagger after a blow
        GvexWorld_Knock(s->gvex, ids[i], eye.x, eye.z, ev.def->knockback);
    }
    if (s->spiders)   // the Aracnids, where the attacker saw them
        n += NetSpiders_Melee(s->spiders, NetHistory_RewindTick(s->tick, cmd->viewLag), eye, sinf(cl->player.yaw), cosf(cl->player.yaw), ev.def->reach, ev.def->arcDeg, ev.def->damage, &killed);
    if (s->swarm) {   // the swarm's box, where the attacker saw it
        const Vector3 seen = NetSwarm_CoreAt(s->swarm, NetHistory_RewindTick(s->tick, cmd->viewLag));
        const bool was = Swarm_Alive(&s->swarm->s);
        if (NetSwarm_Melee(s->swarm, seen, eye, sinf(cl->player.yaw), cosf(cl->player.yaw), ev.def->reach, ev.def->arcDeg, ev.def->damage)) {
            ++n;
            if (was && !Swarm_Alive(&s->swarm->s)) ++killed;
        }
    }
    {   // and the other players it reaches (not a teammate, not one who is out)
        uint8_t slots[NET_MAX_PLAYERS];
        const int np = NetServer_MeleePlayers(s, cl->id, cmd->viewLag, eye, cl->player.yaw, ev.def, slots, NET_MAX_PLAYERS);
        for (int i = 0; i < np; ++i) {
            const int r = HurtPlayer(s, cl, slots[i], ev.def->damage, ev.def->knockback);
            if (r > 0) ++n;
            if (r == 2) ++killed;
        }
    }
    if (n > 0) { ++cl->hitSeq; if (killed > 0) ++cl->killSeq; }                                  // the hit marker
    if (n > 0 && NetGear_Blows(&cl->arsenal, ev.def->id, 1)) Note(s, cl, NOTE_BROKE, (int)Item_ForWeapon(ev.def->id));   // a swing that lands wears a melee weapon, and it breaks (single play's rule)
#else
    (void)s; (void)ev;
#endif
}

// A player who is out comes back where the mode says (net_modes.h respawnSecs): at the start, at full health, with nothing but their fists, as a player who has just
// joined. The team stays.
static void SpawnSpot(const NetServer *s, const NetServerClient *me, float *x, float *z, float *yaw)
{
    float baseX = s->map.startX, baseZ = s->map.startZ, a = 0.0f;
    if (s->moved) {                                    // a floor climbed to: in front of its spawn room, as single play puts its player (round R5)
        const NetMode *mode = NetModes_Get(s->mode);
        float px, pz;
        if (Floor_SpawnPoint(&s->map, Floor_SpawnRoomFor(&s->map, mode->teams > 0 ? me->team : me->id, mode->teams > 0 ? mode->teams : NET_MAX_PLAYERS), &px, &pz, &a)
            || Floor_StartPoint(&s->map, 0, &px, &pz, &a)) { baseX = px; baseZ = pz; }
    }
    if (yaw) *yaw = a;
    Vector2 others[NET_MAX_PLAYERS]; int n = 0;
    for (int j = 0; j < NET_MAX_PLAYERS; ++j) {                                          // the players in play: not the one who spawns, not those who are out
        const NetServerClient *o = &s->c[j];
        if (o == me || !o->used || !o->welcomed || o->vit.status == NETV_AUDIENCE || o->up) continue;
        others[n++] = (Vector2){ o->player.position.x, o->player.position.z };
    }
    NetSim_SpawnSpot(&s->map, baseX, baseZ, others, n, x, z);
}

// A player as one who has just joined: at a spawn spot, at full health, with nothing but their fists. Team and cheats stay.
static void FreshPlayer(NetServer *s, NetServerClient *cl)
{
    float sx, sz;
    SpawnSpot(s, cl, &sx, &sz, NULL);                                                    // clear of the others (docs/spawn.md)
    NetSim_Spawn(&cl->player, sx, sz);
    Arsenal_Init(&cl->arsenal);
    NetVitals_Init(&cl->vit, VitalsConfig_Get());
    cl->hurtSeen = cl->vit.hp + cl->vit.extra;                                          // coming back at full health is not a fall of it
    Inventory_Init(&cl->inv); Flashlight_Init(&cl->torch);
    cl->torchLow = false;
    cl->gunNoiseT = cl->gunNoiseM = 0.0f;
    cl->outT = 0.0f;
}

static void Respawn(NetServer *s, NetServerClient *cl)
{
    FreshPlayer(s, cl);
    cl->shieldT = NetModes_Get(s->mode)->protectSecs;
}

// ---- floors (merge WP5, docs/floor_run.md "In a session") -------------------------------------------------------------------------
// The rules are single play's (floor_game.c). What is the server's own: several players on one floor. A player who steps into an open
// portal, or rides the elevator, has gone up and waits; when nobody standing is left on the floor the next one is built and everyone is put
// on it (the downed who were left behind die). In a mode with no respawn, when everyone is out the run starts again at its first floor.
static bool InGame(const NetServerClient *cl) { return cl->used && cl->welcomed && cl->started; }

static void Broadcast(NetServer *s, int only, const NetFloorEvent *e)          // only: a slot, or -1 for everyone
{
    NetMsg m; memset(&m, 0, sizeof m);
    m.kind = NET_MSG_FLOOR;
    m.u.floor = *e;
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) if ((only < 0 || only == i) && s->c[i].used && s->c[i].welcomed) Send(&s->c[i].tp, &m, true);
}

static void Tell(NetServer *s, int only, const char *text)
{
    NetFloorEvent e; memset(&e, 0, sizeof e);
    snprintf(e.text, sizeof e.text, "%s", text);
    Broadcast(s, only, &e);
}

static void Ring(NetServer *s, int only, SimSound sound, int arg)
{
    NetFloorEvent e; memset(&e, 0, sizeof e);
    e.kind = 1; e.sound = (uint8_t)sound; e.arg = (int16_t)arg;
    Broadcast(s, only, &e);
}

static void Note(NetServer *s, const NetServerClient *cl, NetNote note, int arg)
{
    NetFloorEvent e; memset(&e, 0, sizeof e);
    e.kind = 2; e.sound = (uint8_t)note; e.arg = (int16_t)arg;
    Broadcast(s, (int)(cl - s->c), &e);
}

// restart: everyone starts over, with nothing. jump: a tester's: the same gear, full health, up again.
static void ChangeFloor(NetServer *s, int number, bool restart, bool jump)
{
    bool lift = false;
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) lift = lift || (InGame(&s->c[i]) && s->c[i].up && s->c[i].upByLift);
    lift = lift && !restart && !jump;
    FreeFloor(s);
    s->moved = true;
    if (restart) s->floorTiles = 0;
    BuildFloor(s, number, lift);
    NetHistory_Init(&s->hist);                                                   // nothing of the old floor is judged against
    memset(&s->mhist, 0, sizeof s->mhist);
    s->goingUp = s->wipedSecs = 0.0f;
    s->fxN = 0;
    bool inCar[NET_MAX_PLAYERS] = { false };
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {                                  // those not riding up are taken off the floor first, so spots are dealt afresh
        NetServerClient *cl = &s->c[i];
        inCar[i] = lift && cl->up && cl->upByLift;
        if (!inCar[i]) cl->player.position = (Vector3){ -1000.0f, 0.0f, -1000.0f };
        cl->up = cl->upByLift = false;
    }
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        NetServerClient *cl = &s->c[i];
        if (!cl->used || !cl->welcomed) continue;
        if (restart) { FreshPlayer(s, cl); continue; }
        if (jump) { ResetPlayerHit(&cl->player); NetVitals_Init(&cl->vit, VitalsConfig_Get()); cl->outT = 0.0f; }
        float x = cl->player.position.x, z = cl->player.position.z, yaw = cl->player.yaw;
        if (!inCar[i]) SpawnSpot(s, cl, &x, &z, &yaw);                           // (the car is in the same place on every floor: a rider stays)
        TeleportPlayer(&cl->player, (Vector3){ x, 0.0f, z }, yaw);
    }
}

// Who has gone up this tick, and whether the floor is done with.
static void StepClimb(NetServer *s)
{
    const bool open = FloorGame_PortalOpen(&s->clock);
    bool standing = false, waiting = false;
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        NetServerClient *cl = &s->c[i];
        if (!InGame(cl)) continue;
        if (open && !cl->up && cl->vit.status == NETV_ALIVE && Stair_PortalNear(&s->map, cl->player.position) >= 0) {
            cl->up = true; cl->upByLift = false;
            Ring(s, -1, SIMSND_DOOR, 0);
            char text[NET_FLOOR_TEXT]; snprintf(text, sizeof text, "P%d WENT UP", i + 1);
            for (int j = 0; j < NET_MAX_PLAYERS; ++j) if (j != i && s->c[j].used && s->c[j].welcomed) Tell(s, j, text);
        }
        standing = standing || (!cl->up && cl->vit.status == NETV_ALIVE);
        waiting = waiting || cl->up;
    }
    if (!waiting || standing) { s->goingUp = 0.0f; return; }
    s->goingUp += NET_TICK_SECS / DOOR_FADE_SECS;                                // the screens fade, as single play's does
    if (s->goingUp < 1.0f) return;
    for (int i = 0; i < NET_MAX_PLAYERS; ++i)                                    // left behind: the downed die
        if (InGame(&s->c[i]) && !s->c[i].up && s->c[i].vit.status == NETV_DOWNED) NetVitals_Kill(&s->c[i].vit);
    ChangeFloor(s, s->floorNumber + 1, false, false);
}

// A mode with no respawn: when everyone is out, the run starts again, with nothing in hand.
static void StepWipe(NetServer *s)
{
    int players = 0, left = 0;
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        if (!InGame(&s->c[i])) continue;
        ++players;
        if (s->c[i].vit.status != NETV_AUDIENCE) ++left;
    }
    if (NetModes_Get(s->mode)->respawnSecs > 0.0f || players == 0 || left > 0) { s->wipedSecs = 0.0f; return; }
    s->wipedSecs += NET_TICK_SECS;
    if (s->wipedSecs < NET_WIPE_SECS) return;
    ChangeFloor(s, s->startFloor, true, false);
    Tell(s, -1, "EVERYONE IS OUT. THE TOWER STARTS AGAIN");
}

// The clock's tick, with every player on the floor, and what it asks for.
static void StepClock(NetServer *s)
{
    FloorPlayer players[NET_MAX_PLAYERS];
    memset(players, 0, sizeof players);
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        const NetServerClient *cl = &s->c[i];
        if (!InGame(cl)) continue;
        const bool held = (cl->buttons & NET_BTN_USEHELD) != 0;
        players[i] = (FloorPlayer){ cl->player.position, cl->vit.status == NETV_ALIVE && !cl->up, held, (cl->buttons & NET_BTN_USE) != 0, held };
    }
    SimEventQueue q;
    SimEvents_Clear(&q);
    FloorGameOut out;
    uint32_t fallen = 0;
    FloorGame_TickPlayers(&s->clock, &s->map, players, NET_MAX_PLAYERS, &q, &out, &fallen);
    SimEvent ev;
    while (SimEvents_Pop(&q, &ev)) {
        if (ev.kind == SIMEV_TOAST) Tell(s, -1, ev.text);
        else if (ev.kind == SIMEV_SOUND) Ring(s, -1, (SimSound)ev.sound, ev.arg);
    }
#if TOWER_GVEX
    for (int i = 0; i < out.monsterCount; ++i)                                   // the ones the console and the generator call, already hunting
        GvexWorld_SpawnAt(s->gvex, out.monsters[i].x, out.monsters[i].z, s->floorNumber, EnemyHash32(0xC0FFEEu + (s->clock.calls + (uint32_t)i) * 0x9e3779b1U));
    GvexWorld_SetRage(s->gvex, FloorGame_Rage(&s->clock));
#endif
    Floor_ElevatorDoorSet(&s->map, FloorGame_ElevatorPassable(&s->clock));       // the elevator's door is part of the map
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        NetServerClient *cl = &s->c[i];
        if (!InGame(cl) || cl->up) continue;
        if (out.elevatorArrived && cl->vit.status == NETV_ALIVE && Floor_ElevatorInside(&s->map, cl->player.position.x, cl->player.position.z, cl->player.position.y)) {
            cl->up = cl->upByLift = true;
            continue;
        }
        const bool gone = ((fallen >> i) & 1u) != 0
                       || (cl->vit.status == NETV_DOWNED && s->clock.live && FloorRun_Gone(&s->clock.run, cl->player.position.x, cl->player.position.z));
        if (gone) { NetVitals_Kill(&cl->vit); Tell(s, i, "THE FLOOR GAVE WAY"); }
    }
}

// Health comes back, the downed bleed, and a teammate heals: a downed player is being healed while another player of THEIR TEAM who is standing, within the revive range
// (and a step's height), holds USE. In a mode with no downed state a player at 0 health (a creature's blow can do it) is out at once; in one with a respawn, a player
// who has been out long enough comes back.
static void TickVitals(NetServer *s)
{
    const VitalsConfig *vc = VitalsConfig_Get();
    const NetMode *mode = NetModes_Get(s->mode);
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        NetServerClient *cl = &s->c[i];
        if (!cl->used || !cl->welcomed || !cl->started) continue;
        if (!mode->downed && cl->vit.status == NETV_DOWNED) NetVitals_Kill(&cl->vit);
        bool healed = false;
        if (cl->vit.status == NETV_DOWNED) {
            for (int j = 0; j < NET_MAX_PLAYERS && !healed; ++j) {
                const NetServerClient *o = &s->c[j];
                if (j == i || !o->used || !o->welcomed || !o->started || o->team != cl->team || o->vit.status != NETV_ALIVE || o->up || cl->up || !(o->buttons & NET_BTN_USEHELD)) continue;
                const float dx = o->player.position.x - cl->player.position.x, dz = o->player.position.z - cl->player.position.z, dy = o->player.position.y - cl->player.position.y;
                healed = dx * dx + dz * dz <= vc->reviveRange * vc->reviveRange && fabsf(dy) <= 1.5f;
            }
        }
        if (cl->shieldT > 0.0f) {                                                      // the protection of a respawn runs out, or ends the moment the player attacks
            cl->shieldT = (cl->buttons & NET_BTN_FIRE) ? 0.0f : cl->shieldT - NET_TICK_SECS;
            if (cl->shieldT < 0.0f) cl->shieldT = 0.0f;
        }
        NetVitals_Tick(&cl->vit, vc, NET_TICK_SECS, healed);
        {   // a fall of health (with the extra health) is a hurt: one count for the others' screens, however many blows made it. (Regeneration, healing, extra health given, coming back at full
            // health and bleeding while downed, where the health is already 0, are none of them a fall.)
            const float total = cl->vit.hp + cl->vit.extra;
            if (total < cl->hurtSeen - 0.01f) ++cl->hurtCount;
            cl->hurtSeen = total;
        }
        if (!mode->downed && cl->vit.status == NETV_DOWNED) NetVitals_Kill(&cl->vit);
        if (cl->vit.status == NETV_AUDIENCE && mode->respawnSecs > 0.0f) {
            cl->outT += NET_TICK_SECS;
            if (cl->outT >= mode->respawnSecs) Respawn(s, cl);
        } else cl->outT = 0.0f;
    }
}

void NetServer_Tick(NetServer *s, double nowMs)
{
    s->nowMs = nowMs;
    const uint32_t T = ++s->tick;
    s->fxN = 0;                                                                              // this tick's shots start over
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        NetServerClient *cl = &s->c[i];
        if (!cl->used || !cl->welcomed) continue;
        if (!cl->started && cl->startTick != 0 && T >= cl->startTick) cl->started = true;
        if (!cl->started) continue;
        NetCmd cmd;
        if (TakeCmd(cl, T, &cmd)) {
            cl->lastCmd = cmd; cl->repeats = 0; ++cl->ticksFed;
        } else if (cl->repeats < NET_MAX_REPEAT) {                                           // did not arrive: go on as before, minus one-off presses
            cmd = cl->lastCmd;
            cmd.buttons = (uint16_t)(cmd.buttons & ~(NET_BTN_JUMP | NET_BTN_USE | NET_BTN_SWAP | NET_BTN_LIGHT | NET_BTN_SLIDE | NET_BTN_DIVE | NET_BTN_RELOAD));
            cmd.equip = cmd.useItem = cmd.dropSlot = 0;                                      // (one-off presses: not repeated)
            ++cl->repeats; ++cl->ticksRepeated;
        } else {                                                                              // silent for too long: stop, keeping the aim
            cmd = cl->lastCmd; cmd.moveX = 0; cmd.moveY = 0; cmd.buttons = 0; cmd.equip = cmd.useItem = cmd.dropSlot = 0;
            ++cl->ticksNeutral;
        }
        cmd = NetVitals_Allow(cmd, cl->vit.status);                                         // a downed player crawls and presses nothing; the audience does neither
        if (cl->up) { cmd.moveX = cmd.moveY = 0; cmd.buttons = 0; cmd.equip = cmd.useItem = cmd.dropSlot = 0; }    // gone up: only looking is left
        cl->buttons = cmd.buttons;
        if (cmd.useItem) UseFromBag(s, cl, (ItemId)cmd.useItem);                               // before the step, as single play does it: a stim shot works from this tick on
        if (cmd.buttons & NET_BTN_LIGHT) ToggleTorch(s, cl);                                // the LIGHT button
        const float stimBefore = cl->player.stimLeft;
        if (!Arsenal_AimReady(&cl->arsenal)) cmd.buttons = (uint16_t)(cmd.buttons & ~NET_BTN_AIM);   // the sights are for a gun in hand that is ready (docs/aim_lean.md); the client takes the bit out the same way before it predicts
        NetSim_SetGun(&cl->player, cl->arsenal.current, cl->vit.status == NETV_ALIVE);              // and the lean is for a gun in hand too
        NetSim_StepWith(&cl->player, &cmd, &s->map, cl->cheat);                             // under the cheats that are on for this player (none unless the server allows them)
        if (cl->player.landedDrop > PLAYER_FALL_SAFE_DROP && cl->vit.status == NETV_ALIVE && !(cl->cheat & NET_CHEAT_GOD)) {     // a long fall (off a deck) costs health, as in single play
            NetVitals_Damage(&cl->vit, VitalsConfig_Get(), PlayerFallDamage(cl->player.landedDrop));
            cl->player.hitGrace = PLAYER_HIT_GRACE_SECS;
        }
        if (cl->player.stimLeft < stimBefore)                                               // a stim shot's health comes back to the session's health, not to the controller's
            NetVitals_Heal(&cl->vit, VitalsConfig_Get(), cl->player.stimHealRate * (stimBefore - cl->player.stimLeft));
        RunGear(s, cl, &cmd);
        if (cl->vit.status == NETV_ALIVE && !cl->up) BagRules_CollectAmmo(&cl->inv, &s->items, cl->player.position, NULL);   // rounds on the floor are picked up by walking over them
        RunHands(s, cl, &cmd);
    }
    StepClimb(s);                                                                            // a floor changes here, before anything of it is stepped
    StepWipe(s);
    TickVitals(s);
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        NetServerClient *c = &s->c[i];
        if (!c->used || !c->welcomed) continue;
        if (c->vit.status != NETV_ALIVE) { PlayerStopStim(&c->player); if (c->torch.on) Flashlight_Toggle(&c->torch); }    // a stim shot ends and the light goes out where its player goes down
        const Vector3 ahead = { sinf(c->player.yaw), 0.0f, cosf(c->player.yaw) };
        Flashlight_Update(&c->torch, NET_TICK_SECS, ahead);                                        // the charge drains while it is on, and the light goes out when it is flat
        if (c->torch.died) Note(s, c, NOTE_TORCH_DIED, Inventory_Has(&c->inv, ITEM_BATTERY) ? 1 : 0);
        c->torch.died = false;
        if (c->torch.on && Flashlight_IsLow(&c->torch) && !c->torchLow) { c->torchLow = true; Note(s, c, NOTE_TORCH_LOW, 0); }
    }
    PickupPool_Update(&s->items, NET_TICK_SECS);
#if TOWER_GVEX
    NetMonster mons[NET_MAX_MONSTERS];
    const int nMons = StepCreatures(s, mons);
    StepSpiders(s);
    if (s->spiders) NetSpiders_Remember(s->spiders, T);
    StepSwarm(s);
    if (s->swarm) NetSwarm_Remember(s->swarm, T);
#endif
    StepClock(s);
    NetHistory_Begin(&s->hist, T);                                                          // where everyone is after this tick, for the shots of the next ones
#if TOWER_GVEX
    NetMonHistory_Begin(&s->mhist, T);                                                      // and every creature, as the snapshot below says (millimetres)
    for (int i = 0; i < nMons; ++i) NetMonHistory_Set(&s->mhist, T, mons[i].id, (Vector3){ (float)mons[i].px / 1000.0f, (float)mons[i].py / 1000.0f, (float)mons[i].pz / 1000.0f });
#endif
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        const NetServerClient *cl = &s->c[i];
        if (cl->used && cl->welcomed && cl->started) NetHistory_Set(&s->hist, T, i, cl->player.position, cl->player.yaw);
    }
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) {
        NetServerClient *cl = &s->c[i];
        if (!cl->used || !cl->welcomed) continue;
        NetMsg m; memset(&m, 0, sizeof m);
        m.kind = NET_MSG_SNAPSHOT;
        m.u.snap.serverTick = T; m.u.snap.started = cl->started ? 1 : 0; m.u.snap.margin = cl->margin;
        NetSim_Capture(&cl->player, &m.u.snap.owner);
        {
            const VitalsConfig *vc = VitalsConfig_Get();
            NetOwnerState *o = &m.u.snap.owner;
            o->hp = NetVitals_Hp255(&cl->vit, vc); o->extra = NetVitals_Extra255(&cl->vit, vc); o->status = cl->vit.status;
            o->bleed = NetVitals_Bleed255(&cl->vit, vc); o->heal = NetVitals_Heal255(&cl->vit, vc);
            {   // out in a mode where a player comes back: the share of the time that is left (the bleed byte is not used by anyone who is out)
                const NetMode *md = NetModes_Get(s->mode);
                if (cl->vit.status == NETV_AUDIENCE) {
                    const float left = md->respawnSecs > 0.0f ? (md->respawnSecs - cl->outT) / md->respawnSecs : 0.0f;       // a mode with no respawn: no wait to show
                    o->bleed = left <= 0.0f ? 0 : (left >= 1.0f ? 255 : (uint8_t)lroundf(left * 255.0f));
                }
            }
            NetGear_Wire(&cl->arsenal, o);
            {
                const WeaponDef *hd = Weapon_Def(cl->arsenal.current);
                const bool infinite = hd->kind == WEAPON_KIND_GUN && hd->ammo != AMMO_NONE && (cl->cheat & NET_CHEAT_INF_AMMO) != 0;
                const int reserve = infinite ? AMMO_MAX : BagRules_Reserve(&cl->inv, cl->arsenal.current);
                o->ammo = (uint8_t)(reserve > 255 ? 255 : reserve);
            }
            for (int k = 0; k < NET_BAG_SLOTS; ++k) {                                             // and the whole bag, for their inventory screen and heal button
                const InvSlot *sl = &cl->inv.slots[k];
                o->bagItem[k] = (uint8_t)sl->item;
                o->bagCount[k] = (uint8_t)(sl->count > 255 ? 255 : sl->count);
            }
            o->shield = NetModes_ShieldByte(cl->shieldT, NetModes_Get(s->mode)->protectSecs);                  // the protection they have left (the screen draws the cue)
            o->torchOn = cl->torch.on ? 1 : 0; o->torchCharge = cl->torch.charge;                    // their light, for their screen: the beam, the LIGHT button, the charge
            o->cheat = cl->cheat;
            o->hits = cl->hitSeq; o->kills = cl->killSeq;
            m.u.snap.nItem = (uint8_t)NetGear_ItemsNear(&s->items, cl->player.position, 40.0f, m.u.snap.item, NET_ITEMS_SENT);   // what lies within the 40 m the screen draws, nearest first
        }
        NetFloor_Tell(&s->clock, s->floorNumber, s->floorTiles, cl->up, &m.u.snap.floor);
        for (int j = 0; j < NET_MAX_PLAYERS; ++j) {
            if (j == i || !s->c[j].used || !s->c[j].welcomed) continue;
            NetRemote *r = &m.u.snap.remote[m.u.snap.nRemote++];
            NetSim_Remote(&s->c[j].player, s->c[j].id, r);
            if (s->c[j].up || s->c[j].vit.status == NETV_AUDIENCE) r->flags |= NET_REM_AUDIENCE;        // not in the world: out, or gone up
            else if (s->c[j].vit.status == NETV_DOWNED) r->flags |= NET_REM_DOWNED;
            r->flags |= (uint8_t)((unsigned)s->c[j].arsenal.current << NET_REM_WEAPON_SHIFT);        // and what they hold, for the others' screens to draw
            r->act = NetServer_Act(&s->c[j].arsenal);                                                // and what their hands are doing
            r->lamp = s->c[j].torch.on ? 1 : 0;                                                      // and whether their light is on
            r->shield = NetModes_ShieldByte(s->c[j].shieldT, NetModes_Get(s->mode)->protectSecs);    // whether they are protected (their figure shows it)
            r->hurt = s->c[j].hurtCount;                                                             // and how many times they have been hurt (a screen plays the sound when it moves)
            r->team = s->c[j].team;                                                                  // and whose side they are on
        }
#if TOWER_GVEX
        memcpy(m.u.snap.monster, mons, sizeof(NetMonster) * (size_t)nMons);
        m.u.snap.nMonster = (uint8_t)nMons;
        m.u.snap.nSwarm = NetSwarm_Wire(s->swarm, &m.u.snap.swarm) ? 1 : 0;
        m.u.snap.nSpider = (uint8_t)NetSpiders_Wire(s->spiders, m.u.snap.spider, NET_SPIDERS_SENT);
#endif
        Send(&cl->tp, &m, false);
        ++s->snapshotsSent;
        if (s->fxN > 0) {                                                                   // the shots of this tick that were not this player's own (their screen has them already)
            NetMsg fm; memset(&fm, 0, sizeof fm);
            fm.kind = NET_MSG_FX; fm.u.fx.serverTick = T;
            for (int k = 0; k < s->fxN; ++k) if (s->fx[k].shooter != cl->id) fm.u.fx.shot[fm.u.fx.n++] = s->fx[k];
            if (fm.u.fx.n > 0) { Send(&cl->tp, &fm, false); ++s->fxSent; }
        }
    }
}
