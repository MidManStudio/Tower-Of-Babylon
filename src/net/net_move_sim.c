// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/net.md, section "net_move_sim.h and net_move_sim.c"
// ============================================================================
#include "net_move_sim.h"

#include <math.h>

#include "../dungeon/floor_access.h"
#include "../weapons/weapons.h"

void NetSim_Spawn(PlayerController *p, float x, float z) { InitPlayerController(p, x, z); }

void NetSim_Step(PlayerController *p, const NetCmd *cmd, const FloorMap *map)
{
    p->yaw = NetCmd_Yaw(cmd);
    p->pitch = NetCmd_Pitch(cmd);
    PlayerSyncCamera(p);
    float mx, my;
    NetCmd_Move(cmd, &mx, &my);
    if (cmd->buttons & NET_BTN_SLIDE) PlayerTrySlide(p);                  // the order of GameSim_Step (src/sim/game_sim.c): slide, dive, sprint, step, jump
    if (cmd->buttons & NET_BTN_DIVE) PlayerTryDive(p, (Vector2){ mx, my });
    p->wantSprint = (cmd->buttons & NET_BTN_SPRINT) != 0;
    p->wantAim = (cmd->buttons & NET_BTN_AIM) != 0 && p->leanAllowed;         // the sights are for a gun in hand, like the lean (NetSim_SetGun)
    PlayerStep(p, (Vector2){ mx, my }, NET_TICK_SECS, map);
    if (cmd->buttons & NET_BTN_JUMP) PlayerTryJump(p);
}

static bool SpotClear(const FloorMap *m, float x, float z)                                // the body's width (0.6 m each way) is all floor
{
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
            if (Floor_Solid(m, 0, Floor_TileOfWorld(x + (float)dx * 0.6f), Floor_TileOfWorld(z + (float)dz * 0.6f))) return false;
    return true;
}

static bool SpotWalkable(const FloorMap *m, float x0, float z0, float x1, float z1)         // a straight walk with no wall in the way
{
    const float len = hypotf(x1 - x0, z1 - z0);
    const int steps = (int)ceilf(len / 0.4f);
    for (int i = 1; i <= steps; ++i) {
        const float u = (float)i / (float)steps;
        if (!SpotClear(m, x0 + (x1 - x0) * u, z0 + (z1 - z0) * u)) return false;
    }
    return true;
}

static float NearestOther(const Vector2 *others, int n, float x, float z)
{
    float best = 1e30f;
    for (int i = 0; i < n; ++i) {
        if (!isfinite(others[i].x) || !isfinite(others[i].y)) continue;
        const float d = hypotf(others[i].x - x, others[i].y - z);
        if (d < best) best = d;
    }
    return best;
}

bool NetSim_SpawnSpot(const FloorMap *map, float startX, float startZ, const Vector2 *others, int n, float *x, float *z)
{
    *x = startX; *z = startZ;
    float bestScore = NearestOther(others, n, startX, startZ);
    if (n <= 0 || bestScore >= NET_SPAWN_CROWD) return false;                                // nobody close: where the floor says
    static const float ring[3] = { 1.5f, 3.0f, 4.5f };
    bool moved = false;
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 8; ++k) {
            const float a = (float)k * 0.78539816f + (float)r * 0.39269908f;                 // eight round, each ring turned half a step from the one inside
            const float cx = startX + cosf(a) * ring[r], cz = startZ + sinf(a) * ring[r];
            if (!SpotClear(map, cx, cz) || !SpotWalkable(map, startX, startZ, cx, cz)) continue;
            const float score = NearestOther(others, n, cx, cz);
            if (score > bestScore + 0.01f) { bestScore = score; *x = cx; *z = cz; moved = true; }
        }
    return moved;
}

void NetSim_SetGun(PlayerController *p, WeaponId held, bool up)
{
    const WeaponDef *d = Weapon_Def(held);
    const bool gun = up && d->kind == WEAPON_KIND_GUN;
    p->leanAllowed = gun;
    if (gun && p->aimBlend <= 0.0f) { p->adsFov = d->adsFov; p->adsSecs = d->adsSecs; p->adsMoveMul = d->adsMoveMul; }
}

Vector3 NetSim_ShotEye(const PlayerController *p)
{
    Vector3 e = { p->position.x, p->position.y + p->height * 0.4f, p->position.z };
    const float b = p->leanBlend;
    if (b > 0.0005f || b < -0.0005f) {                                       // the camera's own lean (player_controller.c, SyncPlayerCamera)
        const float room = b > 0.0f ? p->leanRoom[1] : p->leanRoom[0];
        const float shift = b * fminf(PLAYER_LEAN_SHIFT, room);
        e.x += sinf(p->yaw - 1.5708f) * shift;
        e.z += cosf(p->yaw - 1.5708f) * shift;
        e.y -= PLAYER_LEAN_DIP * fabsf(b);
    }
    return e;
}

void NetSim_StepWith(PlayerController *p, const NetCmd *cmd, const FloorMap *map, uint8_t cheats)
{
    p->speedMul = (cheats & NET_CHEAT_FAST) ? 2.0f : 0.0f;                   // 0 is the ordinary speed
    if (cheats & NET_CHEAT_INF_STAMINA) { p->stamina = PLAYER_STAMINA_MAX; p->staminaDelay = 0.0f; p->exhausted = false; }
    NetSim_Step(p, cmd, map);
    if (cheats & NET_CHEAT_INF_STAMINA) { p->stamina = PLAYER_STAMINA_MAX; p->staminaDelay = 0.0f; p->exhausted = false; }
}

void NetSim_Capture(const PlayerController *p, NetOwnerState *o)
{
    o->px = p->position.x; o->py = p->position.y; o->pz = p->position.z; o->velY = p->velocityY;
    o->moveVx = p->moveVel.x; o->moveVz = p->moveVel.z; o->knockX = p->knock.x; o->knockZ = p->knock.z;
    o->stamina = p->stamina; o->staminaDelay = p->staminaDelay;
    o->slideT = p->slideT; o->slideSpeed0 = p->slideSpeed0; o->slideCooldown = p->slideCooldown; o->slideDirX = p->slideDir.x; o->slideDirZ = p->slideDir.z;
    o->diveT = p->diveT; o->diveDirX = p->diveDir.x; o->diveDirZ = p->diveDir.z; o->lieStickX = p->lieStick.x; o->lieStickY = p->lieStick.y;
    o->stimLeft = p->stimLeft; o->stimTotal = p->stimTotal; o->stimStaminaRate = p->stimStaminaRate;
    o->aimBlend = p->aimBlend; o->leanBlend = p->leanBlend; o->leanDwell = p->leanDwell; o->leanDir = (int8_t)p->leanDir;
    o->flags = (uint8_t)((p->isGrounded ? NET_OWN_GROUNDED : 0) | (p->exhausted ? NET_OWN_EXHAUSTED : 0) | (p->sprinting ? NET_OWN_SPRINTING : 0) | (p->sliding ? NET_OWN_SLIDING : 0) |
                         (p->diving ? NET_OWN_DIVING : 0) | (p->rolling ? NET_OWN_ROLLING : 0) | (p->lying ? NET_OWN_LYING : 0) | (p->jumpedSprinting ? NET_OWN_JUMPED_SPRINTING : 0));
}

void NetSim_Apply(PlayerController *p, const NetOwnerState *o)
{
    p->position = (Vector3){ o->px, o->py, o->pz }; p->velocityY = o->velY;
    p->moveVel = (Vector3){ o->moveVx, 0.0f, o->moveVz }; p->knock = (Vector3){ o->knockX, 0.0f, o->knockZ };
    p->stamina = o->stamina; p->staminaDelay = o->staminaDelay;
    p->slideT = o->slideT; p->slideSpeed0 = o->slideSpeed0; p->slideCooldown = o->slideCooldown; p->slideDir = (Vector3){ o->slideDirX, 0.0f, o->slideDirZ };
    p->isGrounded = (o->flags & NET_OWN_GROUNDED) != 0; p->exhausted = (o->flags & NET_OWN_EXHAUSTED) != 0;
    p->sprinting = (o->flags & NET_OWN_SPRINTING) != 0; p->sliding = (o->flags & NET_OWN_SLIDING) != 0;
    p->diveT = o->diveT; p->diveDir = (Vector3){ o->diveDirX, 0.0f, o->diveDirZ }; p->lieStick = (Vector2){ o->lieStickX, o->lieStickY };
    p->stimLeft = o->stimLeft; p->stimTotal = o->stimTotal; p->stimStaminaRate = o->stimStaminaRate;
    p->aimBlend = o->aimBlend; p->leanBlend = o->leanBlend; p->leanDwell = o->leanDwell; p->leanDir = o->leanDir;
    p->stimHealRate = 0.0f;                                                 // the session's health is the server's alone: the prediction only runs the stamina
    p->diving = (o->flags & NET_OWN_DIVING) != 0; p->rolling = (o->flags & NET_OWN_ROLLING) != 0; p->lying = (o->flags & NET_OWN_LYING) != 0;
    p->jumpedSprinting = (o->flags & NET_OWN_JUMPED_SPRINTING) != 0;
}

float NetSim_Error(const PlayerController *p, const NetOwnerState *o)
{
    const float dx = p->position.x - o->px, dy = p->position.y - o->py, dz = p->position.z - o->pz;
    float err = sqrtf(dx * dx + dy * dy + dz * dz);
    NetOwnerState mine; NetSim_Capture(p, &mine);
    if (fabsf(mine.stamina - o->stamina) > 1.0f) err += 10.0f;                            // a gap here grows into a different sprint a second from now
    if (fabsf(mine.stimLeft - o->stimLeft) > 0.05f) err += 10.0f;                         // a stim shot one side has and the other has not (or a different one): the stamina will part
    if (fabsf(mine.moveVx - o->moveVx) > 0.1f || fabsf(mine.moveVz - o->moveVz) > 0.1f) err += 10.0f;
    if (fabsf(mine.aimBlend - o->aimBlend) > 0.05f || fabsf(mine.leanBlend - o->leanBlend) > 0.05f || mine.leanDir != o->leanDir) err += 10.0f;   // the sights and the lean slow the walk and move the eye: a gap here is a different second from now
    const uint8_t mask = NET_OWN_EXHAUSTED | NET_OWN_SLIDING | NET_OWN_DIVING | NET_OWN_ROLLING | NET_OWN_LYING | NET_OWN_JUMPED_SPRINTING;
    if ((mine.flags & mask) != (o->flags & mask)) err += 10.0f;                           // a different dive, a different roll or a different jump is a different second from now
    return err;
}

void NetSim_Remote(const PlayerController *p, uint8_t id, NetRemote *r)
{
    r->id = id;
    r->px = (int32_t)lroundf(p->position.x * 1000.0f); r->py = (int32_t)lroundf(p->position.y * 1000.0f); r->pz = (int32_t)lroundf(p->position.z * 1000.0f);
    const NetCmd c = NetCmd_Make(0.0f, 0.0f, p->yaw, p->pitch, 0);
    r->yaw = c.yaw; r->pitch = c.pitch;
    r->flags = (uint8_t)((p->sprinting ? NET_REM_SPRINTING : 0) | (p->sliding ? NET_REM_SLIDING : 0) | (p->isGrounded ? NET_REM_GROUNDED : 0));
}
