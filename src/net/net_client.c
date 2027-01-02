// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net.md, section "net_client.h and net_client.c"
// ============================================================================
#include "net_client.h"

#include <math.h>
#include <string.h>

#include "../dungeon/dungeon_generator.h"
#include "../dungeon/floor_elevator.h"
#include "net_driver.h"
#include "net_modes.h"
#include "../gvex/gvex_world.h"
#include "net_vitals.h"

#define TICK_MS (1000.0 / (double)NET_TICK_RATE)

static void Send(NetClient *c, const NetMsg *m, bool reliable)
{
    uint8_t buf[NET_MTU];
    const size_t n = NetProto_Encode(m, buf, sizeof buf);
    if (n == 0) return;
    if (reliable) c->tp.sendReliable(c->tp.self, buf, n); else c->tp.sendDatagram(c->tp.self, buf, n);
}

void NetClient_Init(NetClient *c, NetTransport tp, const char *character, double nowMs)
{
    memset(c, 0, sizeof *c);
    c->tp = tp;
    c->rate = 1.0f;
    {
        size_t n = 0;
        while (character && character[n] && n < NET_CHARACTER_LEN - 1) { c->character[n] = character[n]; ++n; }
    }
    NetMsg m; memset(&m, 0, sizeof m);
    m.kind = NET_MSG_HELLO; m.u.hello.version = NET_PROTOCOL_VERSION;
    memcpy(m.u.hello.character, c->character, sizeof m.u.hello.character);
    Send(c, &m, true);
    c->state = NETC_HELLO;
    c->helloSentMs = nowMs;
}

static void OnWelcome(NetClient *c, const NetWelcome *w, double nowMs)
{
    if (c->state != NETC_HELLO) return;
    if (w->version != NET_PROTOCOL_VERSION || w->tickRate != NET_TICK_RATE) { c->state = NETC_CLOSED; c->closedReason = NET_DISC_VERSION; return; }
    c->cheats = w->cheats != 0;
    c->mode = w->mode; c->team = w->team;
    c->id = w->playerId; c->maxPlayers = w->maxPlayers; c->floorSeed = w->floorSeed; c->floorNumber = w->floorNumber;
    GenerateFloorMap(&c->map, w->floorNumber, w->floorSeed);
    c->floorTick = w->serverTick; c->floorEvN = 0; c->floorTiles = 0;
    memset(&c->floorNow, 0, sizeof c->floorNow);
    NetSim_Spawn(&c->player, w->spawnX, w->spawnZ);
    c->rttMs = nowMs - c->helloSentMs;
    // The server is about rtt/ticks ahead of the Welcome by the time a command sent now reaches it; start that far plus a margin ahead.
    c->startTick = w->serverTick + (uint32_t)ceil(c->rttMs / TICK_MS) + 3;
    c->tick = c->startTick;
    c->lastUpdateMs = nowMs; c->accum = 0.0;
    c->lastSnapMs = nowMs;
    c->prevPos = c->player.position;
    c->state = NETC_PLAYING;
}

static void AddSnapshot(NetClient *c, const NetSnapshot *s, double nowMs)
{
    NetClientSnap e; e.serverTick = s->serverTick; e.arrivedMs = nowMs; e.n = s->nRemote;
    memcpy(e.r, s->remote, sizeof e.r);
    e.nm = s->nMonster;
    memcpy(e.m, s->monster, sizeof e.m);
    e.ni = s->nItem;
    memcpy(e.it, s->item, sizeof e.it);
    e.hasSwarm = s->nSwarm == 1; e.swarm = s->swarm;
    e.ns = s->nSpider; memcpy(e.spider, s->spider, sizeof e.spider);
    int at = 0;                                                         // newest first, by tick
    while (at < c->snapCount && c->snaps[at].serverTick > e.serverTick) ++at;
    if (at < c->snapCount && c->snaps[at].serverTick == e.serverTick) return;       // a doubled datagram
    if (c->snapCount < NET_SNAPS) ++c->snapCount;
    if (at >= NET_SNAPS) return;
    for (int i = c->snapCount - 1; i > at; --i) c->snaps[i] = c->snaps[i - 1];
    c->snaps[at] = e;
}

// Keeps the screen's floor the server's: a newer snapshot of another floor builds that floor (and forgets what was blended from the old one),
// and the elevator's door is shut or opened in the map as the server has it, which the prediction walks against. False for a stale packet of
// another floor.
static bool FollowFloor(NetClient *c, const NetSnapshot *s)
{
    const NetFloorRec *f = &s->floor;
    if (f->floor == 0) return true;                                                    // (a snapshot that says nothing of floors)
    if ((int)f->floor != c->floorNumber || (int)f->tiles != c->floorTiles) {
        if (s->serverTick <= c->floorTick) return false;
        c->floorNumber = (int)f->floor; c->floorTiles = (int)f->tiles;
        if (c->floorTiles) GenerateFloorMapSized(&c->map, c->floorNumber, c->floorSeed, c->floorTiles, c->floorTiles);
        else GenerateFloorMap(&c->map, c->floorNumber, c->floorSeed);
        c->snapCount = 0;
        c->errOffset = (Vector3){ 0 };
    }
    if (s->serverTick >= c->floorTick) {
        c->floorTick = s->serverTick;
        c->floorNow = *f;
        Floor_ElevatorDoorSet(&c->map, f->lift >= 77);                                 // past 0.3 open a body fits through (FloorGame_ElevatorPassable)
    }
    return true;
}

static void Reconcile(NetClient *c, const NetSnapshot *s)
{
    if (!s->started) return;
    const uint32_t T = s->serverTick;
    if (T <= c->lastReconciled) { ++c->snapshotsOld; return; }                      // a late or doubled snapshot: the newer one already did this
    c->lastReconciled = T;
    if (T < c->startTick) return;
    if (T >= c->tick || c->tick - T >= NET_HISTORY) {                               // far ahead of us or far behind: no tick to compare with. Take the server's word.
        NetSim_Apply(&c->player, &s->owner);
        c->prevAim = c->player.aimBlend; c->prevLean = c->player.leanBlend;
        for (int i = 0; i < NET_HISTORY; ++i) c->hist[i].valid = false;
        if (T >= c->tick) c->tick = T + 3;
        c->startTick = c->tick;
        c->errOffset = (Vector3){ 0 };
        c->prevPos = c->player.position;
        ++c->hardSnaps;
        return;
    }
    const int hi = (int)(T % NET_HISTORY);
    if (!c->hist[hi].valid || c->hist[hi].tick != T) return;
    const float err = NetSim_Error(&c->hist[hi].state, &s->owner);
    c->lastError = err;
    if (err > c->maxError) c->maxError = err;
    if (err <= NET_RECON_EPS) return;

    PlayerController st = c->hist[hi].state;                                        // the server's state at T, then our own commands since
    NetSim_Apply(&st, &s->owner);
    c->hist[hi].state = st;
    for (uint32_t t = T + 1; t < c->tick; ++t) {
        const int i = (int)(t % NET_HISTORY);
        if (!c->hist[i].valid || c->hist[i].tick != t) break;
        NetSim_SetGun(&st, (WeaponId)c->hist[i].gun, c->hist[i].up);
        NetSim_StepWith(&st, &c->hist[i].cmd, &c->map, c->cheatFlags);
        c->hist[i].state = st;
    }
    const Vector3 before = c->player.position;
    const float aimBefore = c->player.aimBlend, leanBefore = c->player.leanBlend;
    c->player = st;
    c->prevAim += st.aimBlend - aimBefore; c->prevLean += st.leanBlend - leanBefore;                    // the view's blend moves with the correction too
    if (c->prevAim < 0.0f) c->prevAim = 0.0f; else if (c->prevAim > 1.0f) c->prevAim = 1.0f;
    if (c->prevLean < -1.0f) c->prevLean = -1.0f; else if (c->prevLean > 1.0f) c->prevLean = 1.0f;
    c->errOffset.x += before.x - st.position.x; c->errOffset.y += before.y - st.position.y; c->errOffset.z += before.z - st.position.z;
    c->prevPos.x -= before.x - st.position.x; c->prevPos.y -= before.y - st.position.y; c->prevPos.z -= before.z - st.position.z;   // the blend between ticks moves with the correction, so the fading jump is the only change on screen
    if (c->errOffset.x * c->errOffset.x + c->errOffset.y * c->errOffset.y + c->errOffset.z * c->errOffset.z > 4.0f) c->errOffset = (Vector3){ 0 };   // over two metres: not worth smoothing
    ++c->corrections;
}

static void AdjustClock(NetClient *c, int8_t margin)
{
    const int n = (int)(sizeof c->marginWin / sizeof c->marginWin[0]);
    c->marginWin[c->marginN % n] = margin;
    ++c->marginN;
    if (c->marginN < n) return;                                                      // a window of snapshots first
    int lowest = 127;
    for (int i = 0; i < n; ++i) if (c->marginWin[i] < lowest) lowest = c->marginWin[i];
    // The worst margin lately: below 1 a command can be late, above 4 the lead is costing needless delay. A few percent faster or slower moves it.
    c->rate = lowest < 1 ? 1.05f : (lowest > 4 ? 0.95f : 1.0f);
}

void NetClient_Poll(NetClient *c, double nowMs)
{
    if (c->state == NETC_IDLE || c->state == NETC_CLOSED) return;
    uint8_t buf[NET_MTU];
    NetMsg m;
    int n;
    for (int k = 0; k < 64 && (n = c->tp.recvReliable(c->tp.self, buf, sizeof buf)) != 0; ++k) {
        if (n < 0 || !NetProto_Decode(buf, (size_t)n, &m)) continue;
        if (m.kind == NET_MSG_WELCOME) OnWelcome(c, &m.u.welcome, nowMs);
        else if (m.kind == NET_MSG_FLOOR && c->state == NETC_PLAYING) {                    // the floor's sounds and messages
            if (c->floorEvN == 16) { memmove(&c->floorEv[0], &c->floorEv[1], sizeof c->floorEv[0] * 15); c->floorEvN = 15; }
            c->floorEv[c->floorEvN++] = m.u.floor;
        }
        else if (m.kind == NET_MSG_DISCONNECT) { c->state = NETC_CLOSED; c->closedReason = m.u.disc.reason; return; }
    }
    for (int k = 0; k < 64 && (n = c->tp.recvDatagram(c->tp.self, buf, sizeof buf)) != 0; ++k) {
        if (n < 0 || !NetProto_Decode(buf, (size_t)n, &m) || c->state != NETC_PLAYING) continue;
        if (m.kind == NET_MSG_FX) {                                                   // other players' shots: kept for the screen to draw
            for (int i = 0; i < m.u.fx.n; ++i) {
                if (c->fxN == 16) { memmove(&c->fxq[0], &c->fxq[1], sizeof(NetFxShot) * 15); c->fxN = 15; }
                c->fxq[c->fxN++] = m.u.fx.shot[i];
            }
            continue;
        }
        if (m.kind != NET_MSG_SNAPSHOT) continue;
        ++c->snapshotsSeen;
        if (m.u.snap.serverTick > c->lastServerTick) { c->lastServerTick = m.u.snap.serverTick; c->lastSnapMs = nowMs; }
        if (!FollowFloor(c, &m.u.snap)) continue;                                      // a late packet of a floor already left
        AddSnapshot(c, &m.u.snap, nowMs);
        if (m.u.snap.started && m.u.snap.serverTick >= c->vitTick) {                   // the newest word on the player's own health
            c->vitTick = m.u.snap.serverTick;
            c->vit = (NetClientVitals){ m.u.snap.owner.hp, m.u.snap.owner.extra, m.u.snap.owner.status, m.u.snap.owner.bleed, m.u.snap.owner.heal };
            c->cheatFlags = m.u.snap.owner.cheat;
            c->hitCount = m.u.snap.owner.hits; c->killCount = m.u.snap.owner.kills;
            c->gear = (NetClientGear){ m.u.snap.owner.w0, m.u.snap.owner.w1, m.u.snap.owner.cur, m.u.snap.owner.mag, m.u.snap.owner.cond, m.u.snap.owner.ammo };
            memcpy(c->bag.item, m.u.snap.owner.bagItem, sizeof c->bag.item);
            memcpy(c->bag.count, m.u.snap.owner.bagCount, sizeof c->bag.count);
            c->torch.on = m.u.snap.owner.torchOn != 0; c->torch.charge = m.u.snap.owner.torchCharge;
            c->shield = m.u.snap.owner.shield;
        }
        Reconcile(c, &m.u.snap);
        AdjustClock(c, m.u.snap.margin);
    }
    // A transport that watches its own connection (NO SIGNAL after a second and a half, the end after ten seconds or at the server's goodbye) says
    // when it is over; the five seconds without a snapshot are then not ours to judge. Waiting for the Welcome is the game's own business either way.
    NetLinkInfo li;
    const bool watched = c->tp.linkInfo && c->tp.linkInfo(c->tp.self, &li);
    if (watched && li.state == NETLINK_ENDED) {
        c->state = NETC_CLOSED;
        c->closedReason = NetDriver_EndToDisc(&li);
    } else if ((c->state == NETC_PLAYING && !watched && nowMs - c->lastSnapMs > 5000.0) || (c->state == NETC_HELLO && nowMs - c->helloSentMs > 5000.0)) {
        c->state = NETC_CLOSED; c->closedReason = NET_DISC_TIMEOUT;
    }
}

static void RunTick(NetClient *c, NetCmd cmd)
{
    cmd = NetVitals_Allow(cmd, c->vit.status);                                  // a downed player crawls and presses nothing, as the server will have it
    if (NetClient_GoneUp(c)) { cmd.moveX = cmd.moveY = 0; cmd.buttons = 0; cmd.equip = cmd.useItem = cmd.dropSlot = 0; }     // gone up: the server takes these out too
    if (!c->aimReady) cmd.buttons = (uint16_t)(cmd.buttons & ~NET_BTN_AIM);     // a gun that is being reloaded or brought up is not aimed (the server takes the bit out the same way)
    const int i = (int)(c->tick % NET_HISTORY);
    c->prevPos = c->player.position;
    c->prevAim = c->player.aimBlend; c->prevLean = c->player.leanBlend;
    c->hist[i].gun = c->gear.cur; c->hist[i].up = c->vit.status == NETV_ALIVE;
    NetSim_SetGun(&c->player, (WeaponId)c->hist[i].gun, c->hist[i].up);
    NetSim_StepWith(&c->player, &cmd, &c->map, c->cheatFlags);
    c->hist[i].cmd = cmd; c->hist[i].state = c->player; c->hist[i].tick = c->tick; c->hist[i].valid = true;
    c->errOffset.x *= NET_SMOOTH_KEEP; c->errOffset.y *= NET_SMOOTH_KEEP; c->errOffset.z *= NET_SMOOTH_KEEP;

    NetMsg m; memset(&m, 0, sizeof m);
    m.kind = NET_MSG_INPUT; m.u.input.tick = c->tick; m.u.input.ackServerTick = c->lastServerTick;
    int count = 0;
    for (int k = 0; k < NET_INPUT_REDUNDANCY && c->tick >= c->startTick + (uint32_t)k; ++k) {
        const int j = (int)((c->tick - (uint32_t)k) % NET_HISTORY);
        if (!c->hist[j].valid || c->hist[j].tick != c->tick - (uint32_t)k) break;
        m.u.input.cmds[count++] = c->hist[j].cmd;
    }
    m.u.input.count = (uint8_t)count;
    if (count > 0) Send(c, &m, false);
    ++c->tick;
    ++c->ticksRun;
}

int NetClient_Update(NetClient *c, double nowMs, NetCmdFn fn, void *user)
{
    if (c->state != NETC_PLAYING) return 0;
    double dt = nowMs - c->lastUpdateMs;
    c->lastUpdateMs = nowMs;
    if (dt < 0.0) dt = 0.0;
    c->accum += dt * (double)c->rate;
    int ran = 0;
    while (c->accum >= TICK_MS) {
        c->accum -= TICK_MS;
        if (ran >= 5) { c->accum = 0.0; break; }                                     // a long stall: do not run a burst to catch up
        NetCmd cmd = fn(user, c->tick);
        cmd.viewLag = NetClient_ViewLag(c, nowMs, c->tick);
        RunTick(c, cmd);
        ++ran;
    }
    return ran;
}

bool NetClient_SendCheat(NetClient *c, uint8_t op) { return NetClient_SendCheatArg(c, op, 0); }

bool NetClient_SendCheatArg(NetClient *c, uint8_t op, int32_t arg)
{
    if (c->state != NETC_PLAYING) return false;
    NetMsg m; memset(&m, 0, sizeof m);
    m.kind = NET_MSG_CHEAT; m.u.cheat.op = op; m.u.cheat.arg = arg;
    Send(c, &m, true);
    return true;
}

void NetClient_Leave(NetClient *c)
{
    if (c->state == NETC_IDLE || c->tpClosed) return;
    if (c->state != NETC_CLOSED) {                                  // a connection already closed (timed out, or the server said goodbye) has no one to tell, but its transport still has to be freed
        NetMsg m; memset(&m, 0, sizeof m);
        m.kind = NET_MSG_DISCONNECT; m.u.disc.reason = NET_DISC_NORMAL;
        Send(c, &m, true);
    }
    if (c->tp.close) c->tp.close(c->tp.self);
    c->tpClosed = true;
    c->state = NETC_CLOSED;
}

Vector3 NetClient_ViewPos(const NetClient *c)
{
    return (Vector3){ c->player.position.x + c->errOffset.x, c->player.position.y + c->errOffset.y, c->player.position.z + c->errOffset.z };
}

int NetClient_TakeFloorEvents(NetClient *c, NetFloorEvent *out, int max)
{
    const int n = c->floorEvN < max ? c->floorEvN : (max < 0 ? 0 : max);
    if (n <= 0) return 0;
    memcpy(out, c->floorEv, sizeof out[0] * (size_t)n);
    memmove(&c->floorEv[0], &c->floorEv[n], sizeof c->floorEv[0] * (size_t)(c->floorEvN - n));
    c->floorEvN -= n;
    return n;
}

int NetClient_TakeFx(NetClient *c, NetFxShot *out, int max)
{
    int n = c->fxN < max ? c->fxN : max;
    if (n < 0) n = 0;
    if (n > 0) memcpy(out, c->fxq, sizeof(NetFxShot) * (size_t)n);
    if (n < c->fxN) memmove(&c->fxq[0], &c->fxq[n], sizeof(NetFxShot) * (size_t)(c->fxN - n));
    c->fxN -= n;
    return n;
}

void NetClient_HitCounts(const NetClient *c, uint8_t *hits, uint8_t *kills) { *hits = c->hitCount; *kills = c->killCount; }

uint8_t NetClient_ViewLag(const NetClient *c, double nowMs, uint32_t tick)
{
    if (c->snapCount == 0) return 0;
    const double est = (double)c->lastServerTick + (nowMs - c->lastSnapMs) / TICK_MS;       // the server's tick, about now (the same as NetClient_RemoteView)
    const double shown = est - (double)NET_INTERP_TICKS;                                     // the tick the others are drawn at
    double lag = (double)tick - shown + 0.5;
    if (lag < 0.0) lag = 0.0;
    if (lag > 255.0) lag = 255.0;
    return (uint8_t)lag;
}

float NetClient_Alpha(const NetClient *c)
{
    float a = (float)(c->accum / TICK_MS);
    if (a < 0.0f) a = 0.0f;
    if (a > 1.0f) a = 1.0f;
    return a;
}

Vector3 NetClient_ViewPosAt(const NetClient *c, float alpha)
{
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    return (Vector3){ c->prevPos.x + (c->player.position.x - c->prevPos.x) * alpha + c->errOffset.x,
                      c->prevPos.y + (c->player.position.y - c->prevPos.y) * alpha + c->errOffset.y,
                      c->prevPos.z + (c->player.position.z - c->prevPos.z) * alpha + c->errOffset.z };
}

void NetClient_BlendsAt(const NetClient *c, float alpha, float *aim, float *lean)
{
    if (!(alpha > 0.0f)) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    if (aim) *aim = c->prevAim + (c->player.aimBlend - c->prevAim) * alpha;
    if (lean) *lean = c->prevLean + (c->player.leanBlend - c->prevLean) * alpha;
}

static float LerpAngle(float a, float b, float u)                                    // the short way round a turn
{
    float d = b - a;
    while (d > 3.14159265f) d -= 6.28318531f;
    while (d < -3.14159265f) d += 6.28318531f;
    return a + d * u;
}

static const NetRemote *Find(const NetClientSnap *s, uint8_t id) { for (int i = 0; i < s->n; ++i) if (s->r[i].id == id) return &s->r[i]; return NULL; }
static Vector3 RemotePos(const NetRemote *r) { return (Vector3){ (float)r->px / 1000.0f, (float)r->py / 1000.0f, (float)r->pz / 1000.0f }; }
static float RemoteYaw(const NetRemote *r) { return (float)r->yaw / 65536.0f * 6.28318531f; }

bool NetClient_RemoteView(const NetClient *c, uint8_t id, double nowMs, Vector3 *pos, float *yaw)
{
    if (c->snapCount == 0) return false;
    const double est = (double)c->lastServerTick + (nowMs - c->lastSnapMs) / TICK_MS;       // the server's tick, about now
    const double want = est - (double)NET_INTERP_TICKS;
    const NetClientSnap *after = NULL, *before = NULL;                                      // the snapshots round `want` that have this player
    for (int i = 0; i < c->snapCount; ++i) {                                                // newest first
        if (!Find(&c->snaps[i], id)) continue;
        if ((double)c->snaps[i].serverTick > want) after = &c->snaps[i];
        else { before = &c->snaps[i]; break; }
    }
    if (before && after) {
        const NetRemote *a = Find(before, id), *b = Find(after, id);
        const double span = (double)after->serverTick - (double)before->serverTick;
        const float u = (float)(((double)want - (double)before->serverTick) / span);
        const Vector3 pa = RemotePos(a), pb = RemotePos(b);
        *pos = (Vector3){ pa.x + (pb.x - pa.x) * u, pa.y + (pb.y - pa.y) * u, pa.z + (pb.z - pa.z) * u };
        *yaw = LerpAngle(RemoteYaw(a), RemoteYaw(b), u);
        return true;
    }
    const NetClientSnap *hold = before ? before : after;                                   // nothing newer yet (or nothing older): hold what there is
    if (!hold) return false;
    const NetRemote *r = Find(hold, id);
    *pos = RemotePos(r); *yaw = RemoteYaw(r);
    return true;
}

uint8_t NetClient_RemoteWeapon(const NetClient *c, uint8_t id) { return (uint8_t)NET_REM_WEAPON(NetClient_RemoteFlags(c, id)); }

uint8_t NetClient_RemoteShield(const NetClient *c, uint8_t id)
{
    for (int i = 0; i < c->snapCount; ++i) {
        const NetRemote *r = Find(&c->snaps[i], id);
        if (r) return r->shield;
    }
    return 0;
}

uint8_t NetClient_RemoteHurt(const NetClient *c, uint8_t id)
{
    for (int i = 0; i < c->snapCount; ++i) {
        const NetRemote *r = Find(&c->snaps[i], id);
        if (r) return r->hurt;
    }
    return 0;
}

uint8_t NetClient_RemoteAct(const NetClient *c, uint8_t id)
{
    for (int i = 0; i < c->snapCount; ++i) {
        const NetRemote *r = Find(&c->snaps[i], id);
        if (r) return r->act;
    }
    return 0;
}

bool NetClient_RemoteLamp(const NetClient *c, uint8_t id)
{
    for (int i = 0; i < c->snapCount; ++i) {
        const NetRemote *r = Find(&c->snaps[i], id);
        if (r) return r->lamp != 0;
    }
    return false;
}

uint8_t NetClient_RemoteTeam(const NetClient *c, uint8_t id)
{
    for (int i = 0; i < c->snapCount; ++i) {
        const NetRemote *r = Find(&c->snaps[i], id);
        if (r) return r->team;
    }
    return 255;
}

bool NetClient_IsFriend(const NetClient *c, uint8_t id) { return NetClient_RemoteTeam(c, id) == c->team; }

float NetClient_RespawnLeft(const NetClient *c) { return (c->vit.status == NETV_AUDIENCE && NetModes_Get(c->mode)->respawnSecs > 0.0f) ? (float)c->vit.bleed / 255.0f : 0.0f; }

uint8_t NetClient_RemoteFlags(const NetClient *c, uint8_t id)
{
    for (int i = 0; i < c->snapCount; ++i) {                                                // newest first
        const NetRemote *r = Find(&c->snaps[i], id);
        if (r) return r->flags;
    }
    return 0;
}

bool NetClient_NearestDowned(const NetClient *c, double nowMs, float range, uint8_t *id)
{
    const Vector3 me = NetClient_ViewPos(c);
    float best = range * range; bool found = false;
    for (int j = 0; j < NET_MAX_PLAYERS; ++j) {
        if (j == c->id || !(NetClient_RemoteFlags(c, (uint8_t)j) & NET_REM_DOWNED) || !NetClient_IsFriend(c, (uint8_t)j)) continue;       // only a teammate is healed (an enemy lies where they are)
        Vector3 pos; float yaw;
        if (!NetClient_RemoteView(c, (uint8_t)j, nowMs, &pos, &yaw)) continue;
        const float dx = pos.x - me.x, dz = pos.z - me.z, d2 = dx * dx + dz * dz;
        if (d2 <= best && fabsf(pos.y - me.y) <= 1.5f) { best = d2; found = true; if (id) *id = (uint8_t)j; }
    }
    return found;
}

int NetClient_Items(const NetClient *c, NetClientItem *out, int max)
{
    if (c->snapCount < 1 || !out || max < 1) return 0;
    const NetClientSnap *s = &c->snaps[0];                                                   // the newest says what is on the floor now
    int n = 0;
    for (int i = 0; i < s->ni && n < max; ++i)
        out[n++] = (NetClientItem){ s->it[i].id, s->it[i].kind, s->it[i].count, (Vector3){ (float)s->it[i].px / 1000.0f, 0.0f, (float)s->it[i].pz / 1000.0f } };
    return n;
}

bool NetClient_ItemInReach(const NetClient *c, float reach, NetClientItem *out)
{
    NetClientItem it[NET_ITEMS_SENT];
    const int n = NetClient_Items(c, it, NET_ITEMS_SENT);
    const Vector3 me = NetClient_ViewPos(c);
    float best = reach * reach; bool found = false;
    for (int i = 0; i < n; ++i) {
        const float dx = it[i].pos.x - me.x, dz = it[i].pos.z - me.z, d2 = dx * dx + dz * dz;
        if (d2 <= best) { best = d2; found = true; if (out) *out = it[i]; }
    }
    return found;
}

bool NetClient_CanSpectate(const NetClient *c, int id)
{
    if (id < 0 || id >= NET_MAX_PLAYERS || id == c->id) return false;
    for (int i = 0; i < c->snapCount; ++i) {                                                // the newest snapshot that has them says
        const NetRemote *r = Find(&c->snaps[i], (uint8_t)id);
        if (r) return !(r->flags & NET_REM_AUDIENCE);
    }
    return false;
}

int NetClient_NextSpectatable(const NetClient *c, int afterId)
{
    for (int pass = 0; pass < 2; ++pass) {                                                  // standing players first (pass 0), then the downed
        for (int k = 1; k <= NET_MAX_PLAYERS; ++k) {
            const int j = (afterId + k + NET_MAX_PLAYERS * 2) % NET_MAX_PLAYERS;
            if (!NetClient_CanSpectate(c, j)) continue;
            if (pass == 0 && (NetClient_RemoteFlags(c, (uint8_t)j) & NET_REM_DOWNED)) continue;
            return j;
        }
    }
    return -1;
}

static const NetMonster *FindMon(const NetClientSnap *s, uint16_t id) { for (int i = 0; i < s->nm; ++i) if (s->m[i].id == id) return &s->m[i]; return NULL; }
static Vector3 MonPos(const NetMonster *m) { return (Vector3){ (float)m->px / 1000.0f, (float)m->py / 1000.0f, (float)m->pz / 1000.0f }; }
static float MonYaw(const NetMonster *m) { return (float)m->yaw / 65536.0f * 6.28318531f; }

int NetClient_MonsterViews(const NetClient *c, double nowMs, NetMonsterView *out, int max)
{
    if (c->snapCount == 0 || !out || max < 1) return 0;
    const double est = (double)c->lastServerTick + (nowMs - c->lastSnapMs) / TICK_MS;       // the server's tick, about now
    const double want = est - (double)NET_INTERP_TICKS;
    const NetClientSnap *after = NULL, *before = NULL;                                      // the snapshots round `want`
    for (int i = 0; i < c->snapCount; ++i) {                                                // newest first
        if ((double)c->snaps[i].serverTick > want) after = &c->snaps[i];
        else { before = &c->snaps[i]; break; }
    }
    const NetClientSnap *newest = &c->snaps[0];
    const NetClientSnap *base = before ? before : after;                                    // the one whose creatures are listed
    int n = 0;
    for (int i = 0; i < base->nm && n < max; ++i) {
        const NetMonster *a = &base->m[i];
        if (!FindMon(newest, a->id)) continue;                                              // gone from the newest: gone now (killed, or no longer told about)
        NetMonsterView v;
        v.id = a->id; v.kind = a->kind; v.state = (uint8_t)NET_MON_STATE(a->flags); v.variant = (uint8_t)NET_MON_VARIANT(a->flags);
        v.pos = MonPos(a); v.yaw = MonYaw(a); v.health = (float)a->health / 255.0f;
        const NetMonster *b = (before && after) ? FindMon(after, a->id) : NULL;
        if (b) {
            const double span = (double)after->serverTick - (double)before->serverTick;
            const float u = (float)(((double)want - (double)before->serverTick) / span);
            const Vector3 pb = MonPos(b);
            v.pos = (Vector3){ v.pos.x + (pb.x - v.pos.x) * u, v.pos.y + (pb.y - v.pos.y) * u, v.pos.z + (pb.z - v.pos.z) * u };
            v.yaw = LerpAngle(v.yaw, MonYaw(b), u);
            v.state = (uint8_t)NET_MON_STATE(b->flags);                                     // what it is doing in the later snapshot
            v.health = (float)b->health / 255.0f;
        }
        out[n++] = v;
    }
    return n;
}

bool NetClient_NearestAwake(const NetClient *c, double nowMs, Vector3 from, float maxDist, Vector3 *at, float *dist)
{
    NetMonsterView views[NET_MAX_MONSTERS];
    const int n = NetClient_MonsterViews(c, nowMs, views, NET_MAX_MONSTERS);
    float best = maxDist;
    int pick = -1;
    for (int i = 0; i < n; ++i) {
        if (views[i].state == GVEX_STATE_IDLE) continue;
        const float dx = views[i].pos.x - from.x, dz = views[i].pos.z - from.z, d = sqrtf(dx * dx + dz * dz);
        if (d < best) { best = d; pick = i; }
    }
    if (pick < 0) return false;
    if (at) *at = (Vector3){ views[pick].pos.x, views[pick].pos.y + 1.4f, views[pick].pos.z };     // about the middle of a ghoul
    if (dist) *dist = best;
    return true;
}

static Vector3 SwarmPos(const NetSwarmRec *r) { return (Vector3){ (float)r->px / 100.0f, (float)r->py / 100.0f, (float)r->pz / 100.0f }; }

bool NetClient_SwarmSeen(const NetClient *c, double nowMs, NetSwarmSeen *out)
{
    if (c->snapCount == 0 || !out || !c->snaps[0].hasSwarm) return false;
    const double est = (double)c->lastServerTick + (nowMs - c->lastSnapMs) / TICK_MS;
    const double want = est - (double)NET_INTERP_TICKS;
    const NetClientSnap *after = NULL, *before = NULL;
    for (int i = 0; i < c->snapCount; ++i) {
        if ((double)c->snaps[i].serverTick > want) after = &c->snaps[i];
        else { before = &c->snaps[i]; break; }
    }
    const NetClientSnap *a = before ? before : after;
    if (!a->hasSwarm) a = &c->snaps[0];
    const NetClientSnap *b = (before && after && a == before && after->hasSwarm) ? after : NULL;
    const NetSwarmRec *now = b ? &b->swarm : &a->swarm;       // what it is doing: the later of the two
    out->state = (uint8_t)NET_SWARM_STATE(now->flags);
    out->target = (int)NET_SWARM_TARGET(now->flags) - 1;
    out->health = (float)now->health / 255.0f;
    Vector3 core = SwarmPos(&a->swarm);
    if (b) {
        const float u = (float)((want - (double)a->serverTick) / ((double)b->serverTick - (double)a->serverTick));
        const Vector3 pb = SwarmPos(&b->swarm);
        core = (Vector3){ core.x + (pb.x - core.x) * u, core.y + (pb.y - core.y) * u, core.z + (pb.z - core.z) * u };
    }
    out->x = core.x; out->y = core.y; out->z = core.z;
    return true;
}

static const NetSpiderRec *SpiderIn(const NetClientSnap *s, uint8_t id)
{
    for (int i = 0; s && i < s->ns; ++i) if (s->spider[i].id == id) return &s->spider[i];
    return NULL;
}

int NetClient_SpidersSeen(const NetClient *c, double nowMs, NetSpiderSeen *out, int max)
{
    if (c->snapCount == 0 || !out) return 0;
    const double est = (double)c->lastServerTick + (nowMs - c->lastSnapMs) / TICK_MS;
    const double want = est - (double)NET_INTERP_TICKS;
    const NetClientSnap *after = NULL, *before = NULL;
    for (int i = 0; i < c->snapCount; ++i) {
        if ((double)c->snaps[i].serverTick > want) after = &c->snaps[i];
        else { before = &c->snaps[i]; break; }
    }
    int n = 0;
    const NetClientSnap *newest = &c->snaps[0];
    for (int i = 0; i < newest->ns && n < max; ++i) {
        const uint8_t id = newest->spider[i].id;
        const NetSpiderRec *a = SpiderIn(before, id), *b = SpiderIn(after, id);
        if (!a) a = b ? b : &newest->spider[i];
        if (!b || !before || a != SpiderIn(before, id)) b = a;
        float u = 0.0f;
        if (b != a) u = (float)((want - (double)before->serverTick) / ((double)after->serverTick - (double)before->serverTick));
        #define MIX(f, k) ((float)a->f / (k) + ((float)b->f / (k) - (float)a->f / (k)) * u)
        out[n++] = (NetSpiderSeen){ id, (b->flags & NET_SPIDER_HURT) != 0, (float)b->health / 255.0f, MIX(rear, 255.0f), (float)b->lunge / 255.0f, (float)b->speed / 32.0f,
                                    MIX(px, 100.0f), MIX(py, 100.0f), MIX(pz, 100.0f), MIX(ux, 127.0f), MIX(uy, 127.0f), MIX(uz, 127.0f), MIX(fx, 127.0f), MIX(fy, 127.0f), MIX(fz, 127.0f) };
        #undef MIX
    }
    return n;
}

bool NetClient_Link(const NetClient *c, NetLinkInfo *out)
{
    return !c->tpClosed && c->state != NETC_IDLE && c->tp.linkInfo && out && c->tp.linkInfo(c->tp.self, out);
}
