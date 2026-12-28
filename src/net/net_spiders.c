// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/enemies.md, section "net_spiders.h and net_spiders.c"
// ============================================================================
#include "net_spiders.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

// (net_proto.h does not include spider.h: the two counts must agree.)
typedef char NetSpiderCountsMatch[(NET_SPIDERS_SENT == MAX_SPIDERS) ? 1 : -1];

#define NET_SPIDER_JUMP 1.5f        // metres: a copy further than this from where the server says is made again, not dragged there

NetSpiders *NetSpiders_Create(const FloorMap *map, int floorNumber)
{
    NetSpiders *w = (NetSpiders *)calloc(1, sizeof *w);
    if (!w) return NULL;
    SpiderPack_Spawn(&w->pack, map, floorNumber);           // the tier single play would use
    if (SpiderPack_Count(&w->pack) == 0) { free(w); return NULL; }
    return w;
}

void NetSpiders_Destroy(NetSpiders *w) { free(w); }

void NetSpiders_Remember(NetSpiders *w, uint32_t tick)
{
    const int f = (int)(tick % NET_HIST_FRAMES);
    w->histTick[f] = tick;
    for (int k = 0; k < MAX_SPIDERS; ++k) {
        const Spider *s = &w->pack.s[k];
        w->hist[f][k] = (NetSpiderPose){ s->pos, s->up, s->fwd, s->active };
    }
}

// The body of slot k after `tick`, or as it is now.
static Spider Posed(const NetSpiders *w, int k, uint32_t tick)
{
    Spider s = w->pack.s[k];
    const int f = (int)(tick % NET_HIST_FRAMES);
    if (tick != 0 && w->histTick[f] == tick && w->hist[f][k].there) { s.pos = w->hist[f][k].pos; s.up = w->hist[f][k].up; s.fwd = w->hist[f][k].fwd; }
    return s;
}

int NetSpiders_ShotTargets(const NetSpiders *w, uint32_t tick, uint16_t firstId, NetShootTarget *out, int max)
{
    int n = 0;
    for (int k = 0; k < MAX_SPIDERS; ++k) {
        if (!w->pack.s[k].active) continue;
        const Spider s = Posed(w, k, tick);
        Vector3 c[3]; float r[3];
        Spider_BodySpheres(&s, c, r);
        for (int b = 0; b < 3 && n < max; ++b)
            out[n++] = (NetShootTarget){ (uint16_t)(firstId + k), { c[b].x, c[b].y - r[b], c[b].z }, r[b], 2.0f * r[b] };
    }
    return n;
}

int NetSpiders_Melee(NetSpiders *w, uint32_t tick, Vector3 eye, float fx, float fz, float reach, float arcDeg, float damage, int *killed)
{
    Vector3 pos[MAX_SPIDERS], up[MAX_SPIDERS], fwd[MAX_SPIDERS];
    const int before = SpiderPack_Count(&w->pack);
    for (int k = 0; k < MAX_SPIDERS; ++k) {              // the bodies as the attacker saw them, for the blow only
        Spider *s = &w->pack.s[k];
        const Spider then = Posed(w, k, tick);
        pos[k] = s->pos; up[k] = s->up; fwd[k] = s->fwd;
        s->pos = then.pos; s->up = then.up; s->fwd = then.fwd;
    }
    const int hits = SpiderPack_MeleeHit(&w->pack, eye, fx, fz, reach, arcDeg, damage);
    for (int k = 0; k < MAX_SPIDERS; ++k) { w->pack.s[k].pos = pos[k]; w->pack.s[k].up = up[k]; w->pack.s[k].fwd = fwd[k]; }
    if (killed) *killed += before - SpiderPack_Count(&w->pack);
    return hits;
}

static int16_t Cm(float metres)
{
    float v = roundf(metres * 100.0f);
    if (!(v > -32767.0f)) v = -32767.0f;
    if (v > 32767.0f) v = 32767.0f;
    return (int16_t)v;
}
static uint8_t Unit(float v)        // 0..1 in a byte
{
    if (!(v > 0.0f)) return 0;
    return v >= 1.0f ? 255 : (uint8_t)lroundf(v * 255.0f);
}
static int8_t Dir(float v)
{
    if (!(v > -1.0f)) v = -1.0f;
    if (v > 1.0f) v = 1.0f;
    return (int8_t)lroundf(v * 127.0f);
}

int NetSpiders_Wire(const NetSpiders *w, NetSpiderRec *out, int max)
{
    if (!w) return 0;
    int n = 0;
    for (int k = 0; k < MAX_SPIDERS && n < max; ++k) {
        const Spider *s = &w->pack.s[k];
        if (!s->active) continue;
        NetSpiderRec *r = &out[n++];
        float speed = roundf(s->speed * 32.0f);
        r->id = (uint8_t)k;
        r->flags = s->hurtTimer > 0.0f ? NET_SPIDER_HURT : 0;
        r->health = (uint8_t)ceilf(255.0f * (s->health.maxHp > 0.0f ? fminf(1.0f, s->health.hp / s->health.maxHp) : 0.0f));   // up: a living one never reads 0
        r->rear = Unit(s->rear);
        r->lunge = Unit(s->lunge);
        r->speed = (uint8_t)(speed < 0.0f ? 0.0f : (speed > 255.0f ? 255.0f : speed));
        r->px = Cm(s->pos.x); r->py = Cm(s->pos.y); r->pz = Cm(s->pos.z);
        r->ux = Dir(s->up.x);  r->uy = Dir(s->up.y);  r->uz = Dir(s->up.z);
        r->fx = Dir(s->fwd.x); r->fy = Dir(s->fwd.y); r->fz = Dir(s->fwd.z);
    }
    return n;
}

void NetSpidersView_Update(NetSpidersView *v, const FloorMap *map, const NetSpiderSeen *seen, int n, float dt)
{
    bool told[MAX_SPIDERS] = { false };
    if (map && v->seed != map->seed) { memset(v, 0, sizeof *v); v->seed = map->seed; }
    for (int i = 0; map && seen && i < n; ++i) {
        const NetSpiderSeen *t = &seen[i];
        if (t->id >= MAX_SPIDERS) continue;
        Spider *s = &v->s[t->id];
        const Vector3 pos = { t->x, t->y, t->z }, up = { t->ux, t->uy, t->uz }, fwd = { t->fx, t->fy, t->fz };
        const float dx = pos.x - s->pos.x, dy = pos.y - s->pos.y, dz = pos.z - s->pos.z;
        if (!s->active || dx * dx + dy * dy + dz * dz > NET_SPIDER_JUMP * NET_SPIDER_JUMP) {
            // standing on whatever is under it (its up), legs planted afresh
            Spider_Init(s, map, (Vector3){ pos.x - up.x * 0.5f, pos.y - up.y * 0.5f, pos.z - up.z * 0.5f }, up, fwd);
            s->tint = Spider_TintFor(map->seed, t->id);
            s->pos = pos;
        }
        told[t->id] = true;
        Spider_Follow(s, map, dt, pos, up, fwd, t->speed);
        s->prevPos = s->pos;                                  // drawn where the server said, every frame
        s->rear = t->rear;
        s->lunge = t->lunge;
        s->hurtTimer = t->hurt ? SPIDER_HURT_SECS : 0.0f;
        s->health.hp = t->health * s->health.maxHp;
    }
    for (int k = 0; k < MAX_SPIDERS; ++k) if (!told[k]) v->s[k].active = false;
}
