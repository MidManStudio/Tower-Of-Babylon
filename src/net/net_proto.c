// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net.md, section "net_proto.h and net_proto.c"
// ============================================================================
#include "net_proto.h"
#include "../dungeon/dungeon_types.h"      // MAP_MAX
#include "net_modes.h"

#include <math.h>
#include <string.h>

#include "net_wire.h"

#define TWO_PI 6.28318530718f
#define PITCH_MAX 1.5533430f                 // 89 degrees

NetCmd NetCmd_Make(float moveX, float moveY, float yawRad, float pitchRad, uint16_t buttons)
{
    NetCmd c;
    if (!(moveX == moveX)) moveX = 0.0f;                                   // NaN to nothing
    if (!(moveY == moveY)) moveY = 0.0f;
    if (moveX > 1.0f) moveX = 1.0f;
    if (moveX < -1.0f) moveX = -1.0f;
    if (moveY > 1.0f) moveY = 1.0f;
    if (moveY < -1.0f) moveY = -1.0f;
    c.moveX = (int8_t)lroundf(moveX * 127.0f);
    c.moveY = (int8_t)lroundf(moveY * 127.0f);
    if (!(yawRad == yawRad) || !(pitchRad == pitchRad)) { yawRad = 0.0f; pitchRad = 0.0f; }
    float y = fmodf(yawRad, TWO_PI);
    if (y < 0.0f) y += TWO_PI;
    c.yaw = (uint16_t)((uint32_t)lroundf(y / TWO_PI * 65536.0f) & 0xffffu);
    if (pitchRad > PITCH_MAX) pitchRad = PITCH_MAX;
    if (pitchRad < -PITCH_MAX) pitchRad = -PITCH_MAX;
    c.pitch = (int16_t)lroundf(pitchRad / PITCH_MAX * 32767.0f);
    c.buttons = buttons;
    c.viewLag = 0;
    c.equip = c.useItem = c.dropSlot = 0;
    return c;
}

void NetCmd_Move(const NetCmd *c, float *x, float *y)
{
    float fx = (float)c->moveX / 127.0f, fy = (float)c->moveY / 127.0f;
    if (fx < -1.0f) fx = -1.0f;                                           // -128 is one step past -1
    if (fy < -1.0f) fy = -1.0f;
    const float l = sqrtf(fx * fx + fy * fy);
    if (l > 1.0f) { fx /= l; fy /= l; }
    *x = fx; *y = fy;
}
float NetCmd_Yaw(const NetCmd *c) { return (float)c->yaw / 65536.0f * TWO_PI; }
float NetCmd_Pitch(const NetCmd *c) { return (float)c->pitch / 32767.0f * PITCH_MAX; }

static void PutCmd(NetW *w, const NetCmd *c) { NetW_I8(w, c->moveX); NetW_I8(w, c->moveY); NetW_U16(w, c->yaw); NetW_I16(w, c->pitch); NetW_U16(w, c->buttons); NetW_U8(w, c->viewLag); NetW_U8(w, c->equip); NetW_U8(w, c->useItem); NetW_U8(w, c->dropSlot); }
static void GetCmd(NetR *r, NetCmd *c) { c->moveX = NetR_I8(r); c->moveY = NetR_I8(r); c->yaw = NetR_U16(r); c->pitch = NetR_I16(r); c->buttons = NetR_U16(r); c->viewLag = NetR_U8(r); c->equip = NetR_U8(r); c->useItem = NetR_U8(r); c->dropSlot = NetR_U8(r); }

static void PutOwner(NetW *w, const NetOwnerState *o)
{
    const float f[20] = { o->px, o->py, o->pz, o->velY, o->moveVx, o->moveVz, o->knockX, o->knockZ, o->stamina, o->staminaDelay,
                          o->slideT, o->slideSpeed0, o->slideCooldown, o->slideDirX, o->slideDirZ,
                          o->diveT, o->diveDirX, o->diveDirZ, o->lieStickX, o->lieStickY };
    for (int i = 0; i < 20; ++i) NetW_F32(w, f[i]);
    NetW_U8(w, o->flags);
    NetW_U8(w, o->hp); NetW_U8(w, o->extra); NetW_U8(w, o->status); NetW_U8(w, o->bleed); NetW_U8(w, o->heal);
    NetW_U8(w, o->w0); NetW_U8(w, o->w1); NetW_U8(w, o->cur); NetW_U8(w, o->mag); NetW_U8(w, o->cond);
    NetW_U8(w, o->cheat); NetW_U8(w, o->ammo); NetW_U8(w, o->hits); NetW_U8(w, o->kills);
    NetW_F32(w, o->stimLeft); NetW_F32(w, o->stimTotal); NetW_F32(w, o->stimStaminaRate);
    for (int i = 0; i < NET_BAG_SLOTS; ++i) { NetW_U8(w, o->bagItem[i]); NetW_U8(w, o->bagCount[i]); }
    NetW_U8(w, o->torchOn); NetW_F32(w, o->torchCharge);
    NetW_F32(w, o->aimBlend); NetW_F32(w, o->leanBlend); NetW_F32(w, o->leanDwell); NetW_I8(w, o->leanDir);
    NetW_U8(w, o->shield);
}
static bool GetOwner(NetR *r, NetOwnerState *o)
{
    float f[20];
    for (int i = 0; i < 20; ++i) { f[i] = NetR_F32(r); if (!isfinite(f[i])) return false; }
    o->px = f[0]; o->py = f[1]; o->pz = f[2]; o->velY = f[3]; o->moveVx = f[4]; o->moveVz = f[5]; o->knockX = f[6]; o->knockZ = f[7];
    o->stamina = f[8]; o->staminaDelay = f[9]; o->slideT = f[10]; o->slideSpeed0 = f[11]; o->slideCooldown = f[12]; o->slideDirX = f[13]; o->slideDirZ = f[14];
    o->diveT = f[15]; o->diveDirX = f[16]; o->diveDirZ = f[17]; o->lieStickX = f[18]; o->lieStickY = f[19];
    o->flags = NetR_U8(r);                                                 // all eight flag bits mean something
    o->hp = NetR_U8(r); o->extra = NetR_U8(r); o->status = NetR_U8(r); o->bleed = NetR_U8(r); o->heal = NetR_U8(r);
    o->w0 = NetR_U8(r); o->w1 = NetR_U8(r); o->cur = NetR_U8(r); o->mag = NetR_U8(r); o->cond = NetR_U8(r);
    o->cheat = NetR_U8(r); o->ammo = NetR_U8(r); o->hits = NetR_U8(r); o->kills = NetR_U8(r);
    o->stimLeft = NetR_F32(r); o->stimTotal = NetR_F32(r); o->stimStaminaRate = NetR_F32(r);
    if (!isfinite(o->stimLeft) || !isfinite(o->stimTotal) || !isfinite(o->stimStaminaRate) || o->stimLeft < 0.0f || o->stimTotal < 0.0f || o->stimStaminaRate < 0.0f) return false;
    for (int i = 0; i < NET_BAG_SLOTS; ++i) {
        o->bagItem[i] = NetR_U8(r); o->bagCount[i] = NetR_U8(r);
        if (o->bagItem[i] > NET_ITEM_ID_MAX || (o->bagItem[i] == 0) != (o->bagCount[i] == 0)) return false;   // an empty slot holds nothing; a held one holds some
    }
    o->torchOn = NetR_U8(r); o->torchCharge = NetR_F32(r);
    if (o->torchOn > 1 || !isfinite(o->torchCharge) || o->torchCharge < 0.0f) return false;
    o->aimBlend = NetR_F32(r); o->leanBlend = NetR_F32(r); o->leanDwell = NetR_F32(r); o->leanDir = NetR_I8(r); o->shield = NetR_U8(r);
    if (!isfinite(o->aimBlend) || o->aimBlend < 0.0f || o->aimBlend > 1.0f) return false;                       // a blend outside its range is not a state the controller can be in
    if (!isfinite(o->leanBlend) || o->leanBlend < -1.0f || o->leanBlend > 1.0f) return false;
    if (!isfinite(o->leanDwell) || o->leanDwell < 0.0f || o->leanDwell > 1.0f) return false;
    if (o->leanDir < -1 || o->leanDir > 1) return false;
    return o->status <= NET_STATUS_MAX && o->w0 <= NET_GEAR_MAX_ID && o->w1 <= NET_GEAR_MAX_ID && o->cur <= NET_GEAR_MAX_ID && !(o->cheat & ~NET_CHEAT_ALL);
}

void NetFx_SetOrigin(NetFxShot *s, float x, float y, float z)
{
    const float v[3] = { x, y, z };
    int16_t *o[3] = { &s->ox, &s->oy, &s->oz };
    for (int i = 0; i < 3; ++i) { float q = roundf(v[i] * 64.0f); if (!(q > -32768.0f)) q = -32768.0f; if (q > 32767.0f) q = 32767.0f; *o[i] = (int16_t)q; }
}
void NetFx_Origin(const NetFxShot *s, float out[3]) { out[0] = (float)s->ox / 64.0f; out[1] = (float)s->oy / 64.0f; out[2] = (float)s->oz / 64.0f; }
void NetFx_SetDir(NetFxShot *s, int i, float dx, float dy, float dz)
{
    float az = atan2f(dx, dz);
    if (az < 0.0f) az += 6.28318531f;
    float y = dy; if (y > 1.0f) y = 1.0f; if (y < -1.0f) y = -1.0f;
    s->az[i] = (uint16_t)((uint32_t)lroundf(az / 6.28318531f * 65536.0f) & 0xFFFFu);
    s->el[i] = (int16_t)lroundf(asinf(y) / 1.57079633f * 32767.0f);
}
void NetFx_Dir(const NetFxShot *s, int i, float out[3])
{
    const float az = (float)s->az[i] / 65536.0f * 6.28318531f, el = (float)s->el[i] / 32767.0f * 1.57079633f, c = cosf(el);
    out[0] = sinf(az) * c; out[1] = sinf(el); out[2] = cosf(az) * c;
}

static bool CharacterOk(const char *s, size_t n)                          // lowercase letters, digits and _ (a roster id), at most NET_CHARACTER_LEN - 1
{
    if (n > NET_CHARACTER_LEN - 1) return false;
    for (size_t i = 0; i < n; ++i) if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '_')) return false;
    return true;
}

size_t NetProto_Encode(const NetMsg *m, uint8_t *buf, size_t cap)
{
    NetW w; NetW_Init(&w, buf, cap);
    NetW_U8(&w, 'T'); NetW_U8(&w, 'B');
    switch (m->kind) {
    case NET_MSG_HELLO: {
        const NetHello *h = &m->u.hello;
        size_t n = 0;
        while (n < NET_CHARACTER_LEN && h->character[n]) ++n;
        if (n >= NET_CHARACTER_LEN || !CharacterOk(h->character, n)) return 0;
        NetW_U8(&w, 16); NetW_U8(&w, h->version); NetW_U8(&w, (uint8_t)n); NetW_Bytes(&w, h->character, n);
        break; }
    case NET_MSG_WELCOME: {
        const NetWelcome *v = &m->u.welcome;
        if (!isfinite(v->spawnX) || !isfinite(v->spawnZ)) return 0;
        NetW_U8(&w, 17); NetW_U8(&w, v->version); NetW_U8(&w, v->tickRate); NetW_U8(&w, v->playerId); NetW_U8(&w, v->maxPlayers);
        NetW_U32(&w, v->floorSeed); NetW_I32(&w, v->floorNumber); NetW_U32(&w, v->serverTick); NetW_F32(&w, v->spawnX); NetW_F32(&w, v->spawnZ);
        NetW_U8(&w, v->cheats);
        if (v->mode >= NET_MODE_MAX || v->team >= NET_TEAMS_MAX) return 0;
        NetW_U8(&w, v->mode); NetW_U8(&w, v->team);
        break; }
    case NET_MSG_CHEAT:
        if (m->u.cheat.op < 1 || m->u.cheat.op > NET_CHEAT_OPS) return 0;
        NetW_U8(&w, 19); NetW_U8(&w, m->u.cheat.op); NetW_I32(&w, m->u.cheat.arg);
        break;
    case NET_MSG_FX: {
        const NetFx *f = &m->u.fx;
        if (f->n < 1 || f->n > NET_FX_MAX_SHOTS) return 0;
        NetW_U8(&w, 20); NetW_U32(&w, f->serverTick); NetW_U8(&w, f->n);
        for (int i = 0; i < f->n; ++i) {
            const NetFxShot *t = &f->shot[i];
            if (t->n < 1 || t->n > NET_FX_MAX_PELLETS || t->shooter >= NET_MAX_PLAYERS || t->weapon > NET_GEAR_MAX_ID) return 0;
            NetW_U8(&w, t->shooter); NetW_U8(&w, t->weapon); NetW_U8(&w, t->n); NetW_I16(&w, t->ox); NetW_I16(&w, t->oy); NetW_I16(&w, t->oz);
            for (int k = 0; k < t->n; ++k) { NetW_U16(&w, t->az[k]); NetW_I16(&w, t->el[k]); NetW_U8(&w, t->sp[k]); }
        }
        break; }
    case NET_MSG_DISCONNECT:
        NetW_U8(&w, 18); NetW_U8(&w, m->u.disc.reason);
        break;
    case NET_MSG_FLOOR: {
        const NetFloorEvent *e = &m->u.floor;
        size_t len = 0;
        while (len < NET_FLOOR_TEXT && e->text[len]) ++len;
        if (e->kind > 1 || len >= NET_FLOOR_TEXT) return 0;
        NetW_U8(&w, 21); NetW_U8(&w, e->kind); NetW_U8(&w, e->sound); NetW_I16(&w, e->arg); NetW_U8(&w, (uint8_t)len); NetW_Bytes(&w, e->text, len);
        break; }
    case NET_MSG_INPUT: {
        const NetInputMsg *in = &m->u.input;
        if (in->count < 1 || in->count > NET_INPUT_REDUNDANCY) return 0;
        NetW_U8(&w, 1); NetW_U32(&w, in->tick); NetW_U32(&w, in->ackServerTick); NetW_U8(&w, in->count);
        for (int i = 0; i < in->count; ++i) PutCmd(&w, &in->cmds[i]);
        break; }
    case NET_MSG_SNAPSHOT: {
        const NetSnapshot *s = &m->u.snap;
        if (s->nRemote > NET_MAX_PLAYERS - 1) return 0;
        NetW_U8(&w, 2); NetW_U32(&w, s->serverTick); NetW_U8(&w, s->started ? 1 : 0); NetW_I8(&w, s->margin);
        PutOwner(&w, &s->owner);
        NetW_U8(&w, s->nRemote);
        for (int i = 0; i < s->nRemote; ++i) {
            const NetRemote *r = &s->remote[i];
            NetW_U8(&w, r->id); NetW_I32(&w, r->px); NetW_I32(&w, r->py); NetW_I32(&w, r->pz); NetW_U16(&w, r->yaw); NetW_I16(&w, r->pitch); NetW_U8(&w, r->flags); NetW_U8(&w, r->act); NetW_U8(&w, r->team); NetW_U8(&w, r->lamp); NetW_U8(&w, r->hurt); NetW_U8(&w, r->shield);
            if (r->team >= NET_TEAMS_MAX || r->lamp > 1) return 0;
        }
        if (s->nMonster > NET_MAX_MONSTERS) return 0;
        NetW_U8(&w, s->nMonster);
        for (int i = 0; i < s->nMonster; ++i) {
            const NetMonster *m2 = &s->monster[i];
            NetW_U16(&w, m2->id); NetW_U8(&w, m2->kind); NetW_U8(&w, m2->flags);
            NetW_I32(&w, m2->px); NetW_I32(&w, m2->py); NetW_I32(&w, m2->pz); NetW_U16(&w, m2->yaw); NetW_U8(&w, m2->health);
        }
        if (s->nItem > NET_ITEMS_SENT) return 0;
        NetW_U8(&w, s->nItem);
        for (int i = 0; i < s->nItem; ++i) {
            const NetItem *it = &s->item[i];
            NetW_U8(&w, it->id); NetW_U8(&w, it->kind); NetW_U8(&w, it->count); NetW_I32(&w, it->px); NetW_I32(&w, it->pz);
        }
        if (s->nSwarm > 1) return 0;
        NetW_U8(&w, s->nSwarm);
        if (s->nSwarm) {
            const NetSwarmRec *sw = &s->swarm;
            if (NET_SWARM_STATE(sw->flags) == 0 || NET_SWARM_TARGET(sw->flags) > NET_MAX_PLAYERS || (sw->flags & ~0x1F)) return 0;
            NetW_U8(&w, sw->flags); NetW_U8(&w, sw->health); NetW_I16(&w, sw->px); NetW_I16(&w, sw->py); NetW_I16(&w, sw->pz);
        }
        if (s->nSpider > NET_SPIDERS_SENT) return 0;
        NetW_U8(&w, s->nSpider);
        for (int i = 0; i < s->nSpider; ++i) {
            const NetSpiderRec *sp = &s->spider[i];
            if (sp->id >= NET_SPIDERS_SENT || (sp->flags & ~NET_SPIDER_HURT)) return 0;
            NetW_U8(&w, sp->id); NetW_U8(&w, sp->flags); NetW_U8(&w, sp->health); NetW_U8(&w, sp->rear); NetW_U8(&w, sp->lunge); NetW_U8(&w, sp->speed);
            NetW_I16(&w, sp->px); NetW_I16(&w, sp->py); NetW_I16(&w, sp->pz);
            NetW_U8(&w, (uint8_t)sp->ux); NetW_U8(&w, (uint8_t)sp->uy); NetW_U8(&w, (uint8_t)sp->uz);
            NetW_U8(&w, (uint8_t)sp->fx); NetW_U8(&w, (uint8_t)sp->fy); NetW_U8(&w, (uint8_t)sp->fz);
        }
        {
            const NetFloorRec *f = &s->floor;
            if ((f->you & ~(NET_FLOOR_UP | NET_FLOOR_CLOCK)) || ((f->flags >> 2) & 3) > 3 || (f->flags & 3) > 2) return 0;
            NetW_U16(&w, f->floor); NetW_U8(&w, f->flags); NetW_U8(&w, f->progress); NetW_U8(&w, f->genProgress); NetW_U8(&w, f->lift); NetW_U8(&w, f->you);
            NetW_U16(&w, f->countdown); NetW_U16(&w, f->wave); NetW_U16(&w, f->genLeft); NetW_U8(&w, f->tiles);
        }
        break; }
    default: return 0;
    }
    return w.err ? 0 : w.len;
}

bool NetProto_Decode(const uint8_t *buf, size_t len, NetMsg *out)
{
    memset(out, 0, sizeof *out);
    NetR r; NetR_Init(&r, buf, len);
    if (NetR_U8(&r) != 'T' || NetR_U8(&r) != 'B') return false;
    const uint8_t kind = NetR_U8(&r);
    switch (kind) {
    case 16: {
        NetHello *h = &out->u.hello;
        out->kind = NET_MSG_HELLO;
        h->version = NetR_U8(&r);
        const uint8_t n = NetR_U8(&r);
        if (n > NET_CHARACTER_LEN - 1) return false;
        NetR_Bytes(&r, h->character, n);
        if (!CharacterOk(h->character, n)) return false;
        break; }
    case 17: {
        NetWelcome *v = &out->u.welcome;
        out->kind = NET_MSG_WELCOME;
        v->version = NetR_U8(&r); v->tickRate = NetR_U8(&r); v->playerId = NetR_U8(&r); v->maxPlayers = NetR_U8(&r);
        v->floorSeed = NetR_U32(&r); v->floorNumber = NetR_I32(&r); v->serverTick = NetR_U32(&r); v->spawnX = NetR_F32(&r); v->spawnZ = NetR_F32(&r);
        v->cheats = NetR_U8(&r);
        v->mode = NetR_U8(&r); v->team = NetR_U8(&r);
        if (v->cheats > 1 || v->mode >= NET_MODE_MAX || v->team >= NET_TEAMS_MAX) return false;
        if (!isfinite(v->spawnX) || !isfinite(v->spawnZ)) return false;
        if (v->tickRate < 1 || v->maxPlayers < 1 || v->maxPlayers > NET_MAX_PLAYERS || v->playerId >= v->maxPlayers) return false;
        break; }
    case 19:
        out->kind = NET_MSG_CHEAT;
        out->u.cheat.op = NetR_U8(&r); out->u.cheat.arg = NetR_I32(&r);
        if (out->u.cheat.op < 1 || out->u.cheat.op > NET_CHEAT_OPS) return false;
        break;
    case 20: {
        out->kind = NET_MSG_FX;
        NetFx *f = &out->u.fx; memset(f, 0, sizeof *f);
        f->serverTick = NetR_U32(&r); f->n = NetR_U8(&r);
        if (f->n < 1 || f->n > NET_FX_MAX_SHOTS) return false;
        for (int i = 0; i < f->n; ++i) {
            NetFxShot *t = &f->shot[i];
            t->shooter = NetR_U8(&r); t->weapon = NetR_U8(&r); t->n = NetR_U8(&r); t->ox = NetR_I16(&r); t->oy = NetR_I16(&r); t->oz = NetR_I16(&r);
            if (t->n < 1 || t->n > NET_FX_MAX_PELLETS || t->shooter >= NET_MAX_PLAYERS || t->weapon > NET_GEAR_MAX_ID) return false;
            for (int k = 0; k < t->n; ++k) { t->az[k] = NetR_U16(&r); t->el[k] = NetR_I16(&r); t->sp[k] = NetR_U8(&r); }
        }
        break; }
    case 21: {
        NetFloorEvent *e = &out->u.floor;
        out->kind = NET_MSG_FLOOR;
        e->kind = NetR_U8(&r); e->sound = NetR_U8(&r); e->arg = NetR_I16(&r);
        const uint8_t len = NetR_U8(&r);
        if (e->kind > 1 || len >= NET_FLOOR_TEXT) return false;
        NetR_Bytes(&r, e->text, len);
        e->text[len] = 0;
        break; }
    case 18:
        out->kind = NET_MSG_DISCONNECT;
        out->u.disc.reason = NetR_U8(&r);
        if (out->u.disc.reason > NET_DISC_BAD) return false;
        break;
    case 1: {
        NetInputMsg *in = &out->u.input;
        out->kind = NET_MSG_INPUT;
        in->tick = NetR_U32(&r); in->ackServerTick = NetR_U32(&r); in->count = NetR_U8(&r);
        if (in->count < 1 || in->count > NET_INPUT_REDUNDANCY) return false;
        for (int i = 0; i < in->count; ++i) GetCmd(&r, &in->cmds[i]);
        break; }
    case 2: {
        NetSnapshot *s = &out->u.snap;
        out->kind = NET_MSG_SNAPSHOT;
        s->serverTick = NetR_U32(&r); s->started = NetR_U8(&r); s->margin = NetR_I8(&r);
        if (s->started > 1) return false;
        if (!GetOwner(&r, &s->owner)) return false;
        s->nRemote = NetR_U8(&r);
        if (s->nRemote > NET_MAX_PLAYERS - 1) return false;
        for (int i = 0; i < s->nRemote; ++i) {
            NetRemote *m = &s->remote[i];
            m->id = NetR_U8(&r); m->px = NetR_I32(&r); m->py = NetR_I32(&r); m->pz = NetR_I32(&r); m->yaw = NetR_U16(&r); m->pitch = NetR_I16(&r); m->flags = NetR_U8(&r); m->act = NetR_U8(&r); m->team = NetR_U8(&r); m->lamp = NetR_U8(&r); m->hurt = NetR_U8(&r); m->shield = NetR_U8(&r);
            if (m->team >= NET_TEAMS_MAX || m->lamp > 1 || m->id >= NET_MAX_PLAYERS || (m->flags & ~(NET_REM_SPRINTING | NET_REM_SLIDING | NET_REM_GROUNDED | NET_REM_DOWNED | NET_REM_AUDIENCE | (7 << NET_REM_WEAPON_SHIFT))) || NET_REM_WEAPON(m->flags) > NET_GEAR_MAX_ID || ((m->flags & NET_REM_DOWNED) && (m->flags & NET_REM_AUDIENCE))) return false;
        }
        s->nMonster = NetR_U8(&r);
        if (s->nMonster > NET_MAX_MONSTERS) return false;
        for (int i = 0; i < s->nMonster; ++i) {
            NetMonster *m2 = &s->monster[i];
            m2->id = NetR_U16(&r); m2->kind = NetR_U8(&r); m2->flags = NetR_U8(&r);
            m2->px = NetR_I32(&r); m2->py = NetR_I32(&r); m2->pz = NetR_I32(&r); m2->yaw = NetR_U16(&r); m2->health = NetR_U8(&r);
            if (m2->kind >= NET_MON_KINDS || NET_MON_STATE(m2->flags) > 2 || (m2->flags & ~0x0F)) return false;
        }
        s->nItem = NetR_U8(&r);
        if (s->nItem > NET_ITEMS_SENT) return false;
        for (int i = 0; i < s->nItem; ++i) {
            NetItem *it = &s->item[i];
            it->id = NetR_U8(&r); it->kind = NetR_U8(&r); it->count = NetR_U8(&r); it->px = NetR_I32(&r); it->pz = NetR_I32(&r);
            if (it->kind > NET_ITEM_KIND_MAX) return false;
        }
        s->nSwarm = NetR_U8(&r);
        if (s->nSwarm > 1) return false;
        if (s->nSwarm) {
            NetSwarmRec *sw = &s->swarm;
            sw->flags = NetR_U8(&r); sw->health = NetR_U8(&r); sw->px = NetR_I16(&r); sw->py = NetR_I16(&r); sw->pz = NetR_I16(&r);
            if (NET_SWARM_STATE(sw->flags) == 0 || NET_SWARM_TARGET(sw->flags) > NET_MAX_PLAYERS || (sw->flags & ~0x1F)) return false;
        }
        s->nSpider = NetR_U8(&r);
        if (s->nSpider > NET_SPIDERS_SENT) return false;
        for (int i = 0; i < s->nSpider; ++i) {
            NetSpiderRec *sp = &s->spider[i];
            sp->id = NetR_U8(&r); sp->flags = NetR_U8(&r); sp->health = NetR_U8(&r); sp->rear = NetR_U8(&r); sp->lunge = NetR_U8(&r); sp->speed = NetR_U8(&r);
            sp->px = NetR_I16(&r); sp->py = NetR_I16(&r); sp->pz = NetR_I16(&r);
            sp->ux = (int8_t)NetR_U8(&r); sp->uy = (int8_t)NetR_U8(&r); sp->uz = (int8_t)NetR_U8(&r);
            sp->fx = (int8_t)NetR_U8(&r); sp->fy = (int8_t)NetR_U8(&r); sp->fz = (int8_t)NetR_U8(&r);
            if (sp->id >= NET_SPIDERS_SENT || (sp->flags & ~NET_SPIDER_HURT)) return false;
        }
        {
            NetFloorRec *f = &s->floor;
            f->floor = NetR_U16(&r); f->flags = NetR_U8(&r); f->progress = NetR_U8(&r); f->genProgress = NetR_U8(&r); f->lift = NetR_U8(&r); f->you = NetR_U8(&r);
            f->countdown = NetR_U16(&r); f->wave = NetR_U16(&r); f->genLeft = NetR_U16(&r); f->tiles = NetR_U8(&r);
            if (f->tiles > MAP_MAX) return false;
            if ((f->you & ~(NET_FLOOR_UP | NET_FLOOR_CLOCK)) || (f->flags & 3) > 2) return false;
        }
        break; }
    default: return false;
    }
    return NetR_Done(&r);
}
