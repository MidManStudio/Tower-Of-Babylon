// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/swarm.md, section "net_swarm.h and net_swarm.c"
// ============================================================================
#include "net_swarm.h"

#include <math.h>
#include <stdlib.h>

// The wire's state numbers are the swarm's own (net_proto.h does not include swarm.h).
typedef char NetSwarmStatesMatch[((int)SWARM_ASLEEP == (int)NET_SWARM_ASLEEP && (int)SWARM_HUNTING == (int)NET_SWARM_HUNTING && (int)SWARM_DEAD == (int)NET_SWARM_DEAD) ? 1 : -1];

static float Flat(Vector3 a, Vector3 b) { return hypotf(a.x - b.x, a.z - b.z); }

// ---- the server's ----------------------------------------------------------------------------------------------------------
NetSwarm *NetSwarm_Create(const FloorMap *map, int floorNumber)
{
    NetSwarm *w = (NetSwarm *)calloc(1, sizeof *w);
    if (!w) return NULL;
    if (!Swarm_SpawnForFloor(&w->s, SwarmConfig_Get(), map, floorNumber)) { free(w); return NULL; }
    w->target = w->last = -1;
    for (int i = 0; i < NET_MAX_PLAYERS; ++i) w->bite[i] = w->s.cfg.biteWindup;
    return w;
}

void NetSwarm_Destroy(NetSwarm *w) { free(w); }

void NetSwarm_Step(NetSwarm *w, float dt, const FloorMap *map, const SwarmTarget players[NET_MAX_PLAYERS])
{
    int t = Swarm_NearestTarget(&w->s, players, NET_MAX_PLAYERS);
    const int held = w->target;
    if (t >= 0 && held >= 0 && held != t && players[held].alive && Flat(w->s.core, players[held].pos) < Flat(w->s.core, players[t].pos) + NET_SWARM_HOLD) t = held;
    w->target = t;
    if (t >= 0) w->last = t;
    Swarm_Step(&w->s, dt, map, w->last >= 0 ? &players[w->last] : NULL);     // (one who is not alive is no goal and wakes nothing, but has a body)
}

bool NetSwarm_Bite(NetSwarm *w, int slot, float dt, const SwarmTarget *player, float *damage, Vector3 *from)
{
    if (slot < 0 || slot >= NET_MAX_PLAYERS) return false;
    return Swarm_BiteFor(&w->s, dt, player, &w->bite[slot], damage, from);
}

void NetSwarm_Remember(NetSwarm *w, uint32_t tick)
{
    w->histTick[tick % NET_HIST_FRAMES] = tick;
    w->hist[tick % NET_HIST_FRAMES] = w->s.core;
}

Vector3 NetSwarm_CoreAt(const NetSwarm *w, uint32_t tick)
{
    return tick != 0 && w->histTick[tick % NET_HIST_FRAMES] == tick ? w->hist[tick % NET_HIST_FRAMES] : w->s.core;
}

bool NetSwarm_Damage(NetSwarm *w, float damage)
{
    const bool was = Swarm_Alive(&w->s);
    Swarm_Hit(&w->s, w->s.core, 0.0f, damage);             // the shot was judged already: this is the box taking it
    return was && !Swarm_Alive(&w->s);
}

int NetSwarm_Melee(NetSwarm *w, Vector3 seen, Vector3 eye, float fx, float fz, float reach, float arcDeg, float damage)
{
    const Vector3 now = w->s.core;
    w->s.core = seen;
    const int hits = Swarm_MeleeHit(&w->s, eye, fx, fz, reach, arcDeg, damage);
    w->s.core = now;
    return hits;
}

static int16_t Cm(float metres)
{
    float v = roundf(metres * 100.0f);
    if (!(v > -32767.0f)) v = -32767.0f;
    if (v > 32767.0f) v = 32767.0f;
    return (int16_t)v;
}

bool NetSwarm_Wire(const NetSwarm *w, NetSwarmRec *out)
{
    if (!w || !Swarm_Active(&w->s)) return false;
    float share = w->s.cfg.coreHealth > 0.0f ? w->s.health / w->s.cfg.coreHealth : 0.0f;
    if (share < 0.0f) share = 0.0f;
    if (share > 1.0f) share = 1.0f;
    out->flags = NET_SWARM_FLAGS(w->s.state, w->s.state == SWARM_HUNTING ? w->target + 1 : 0);   // (asleep or dead, it hunts nobody)
    out->health = (uint8_t)ceilf(share * 255.0f);          // up: a living swarm never reads as 0
    out->px = Cm(w->s.core.x); out->py = Cm(w->s.core.y); out->pz = Cm(w->s.core.z);
    return true;
}

// ---- a screen's ------------------------------------------------------------------------------------------------------------
// Moves the copy toward where the server says the box is. The motion is not given momentum (q goes with p).
static void Pull(Swarm *s, Vector3 told)
{
    if (s->count <= 0) return;
    float mx = 0.0f, mz = 0.0f;
    for (int i = 0; i < s->count; ++i) { mx += s->p[i].x; mz += s->p[i].z; }
    mx /= (float)s->count; mz /= (float)s->count;
    const float ex = told.x - mx, ez = told.z - mz;
    const bool far = hypotf(ex, ez) > NET_SWARM_SNAP;
    const float k = far ? 1.0f : NET_SWARM_PULL;
    for (int i = 0; i < s->count; ++i) {
        s->p[i].x += ex * k; s->p[i].z += ez * k;
        s->q[i].x += ex * k; s->q[i].z += ez * k;
        if (far) { s->r[i].x += ex * k; s->r[i].z += ez * k; }      // and it is not drawn sliding across the floor
    }
}

void NetSwarmView_Update(NetSwarmView *v, const FloorMap *map, int floorNumber, const NetSwarmSeen *seen, const SwarmTarget *target, float dt)
{
    if (!seen || !map) { if (v->made) { Swarm_Clear(&v->s); v->made = false; v->accum = 0.0f; } return; }
    const bool living = seen->state != NET_SWARM_DEAD;
    const Vector3 told = { seen->x, seen->y, seen->z };
    if (!v->made || v->seed != map->seed || v->floorNumber != floorNumber || (living && !Swarm_Alive(&v->s))) {
        const SwarmConfig *cfg = SwarmConfig_Get();
        if (!Swarm_SpawnForFloor(&v->s, cfg, map, floorNumber) && !Swarm_SpawnAt(&v->s, cfg, told.x, told.z, 1u)) return;
        v->made = true; v->seed = map->seed; v->floorNumber = floorNumber; v->accum = 0.0f;
        Pull(&v->s, told);                                  // someone who joins late: the server's has moved by now
    }
    const float health = seen->health * v->s.cfg.coreHealth;
    if (health < v->s.health - 0.5f) v->s.hurtT = 0.15f;    // the box flashes when anyone hurts it
    v->s.health = health;
    if (dt > 0.0f) v->accum += dt;
    if (v->accum > 4.0f * NET_TICK_SECS) v->accum = 4.0f * NET_TICK_SECS;
    while (v->accum >= NET_TICK_SECS) {
        v->accum -= NET_TICK_SECS;
        if (v->s.state == SWARM_NONE) continue;             // dead and gone on this screen, while the server still tells of it
        Swarm_BeginTick(&v->s);
        if (living) v->s.state = (SwarmState)seen->state;   // the server says when it wakes, not this copy
        else if (v->s.state != SWARM_DEAD) { v->s.state = SWARM_DEAD; v->s.deathT = 0.0f; }
        Swarm_Step(&v->s, NET_TICK_SECS, map, v->s.state == SWARM_HUNTING ? target : NULL);
        if (v->s.state != SWARM_NONE) Pull(&v->s, told);
    }
    if (v->s.state != SWARM_NONE) v->s.core = told;         // the box is drawn where the server judges it
}

float NetSwarmView_Alpha(const NetSwarmView *v) { return v->accum / NET_TICK_SECS; }
