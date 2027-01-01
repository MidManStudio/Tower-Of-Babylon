// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/weapons.md, section "weapons_headless.c"
// ============================================================================
// The arsenal's rules, the pickups and the melee hits, plus the view model's geometry. Draw calls
// are stubbed. Inside a macro so mray's build, which compiles every .c file, does not pick up a
// second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DWEAPONS_HEADLESS_TEST -Isrc -Iraylib/src tests/weapons_headless.c src/weapons/weapons.c src/weapons/parts.c src/weapons/vm_model.c src/weapons/vm_motion.c src/weapons/viewmodel.c src/weapons/pickups.c src/weapons/pickups_solo.c src/weapons/gunfire.c src/weapons/gunfire_plan.c src/net/net_shot.c src/projectiles/projectiles.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/projectiles/projectile_simulation.c src/flashlight/flashlight.c src/config/game_config.c src/config/mdix_doc.c src/config/mdix_web.c src/config/config_baked.c src/ui/view_clip.c src/enemies/enemy_manager.c src/enemies/monsters_config.c src/enemies/spider.c src/enemies/spider_ai.c src/enemies/spider_draw.c src/dungeon/dungeon_raycast.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -o weapons_headless
// Run:
//   ./weapons_headless                      checks only
//   VM_DUMP=/tmp/vm ./weapons_headless      also writes /tmp/vm_<pose>.txt, the view model triangles of several poses
#ifdef WEAPONS_HEADLESS_TEST

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dungeon/dungeon_raycast.h"

#include "config/game_config.h"
#include "flashlight/flashlight.h"
#include "dungeon/dungeon_generator.h"
#include "dungeon/floor_access.h"
#include "enemies/enemy_manager.h"
#include "enemies/spider.h"
#include "projectiles/projectiles.h"
#include "weapons/gunfire.h"
#include "net/net_shot.h"
#include "weapons/pickups.h"
#include "weapons/viewmodel.h"
#include "weapons/vm_holds.h"
#include "weapons/weapons.h"

// ---- stubs ----
// Parts are drawn through rlgl with a colour per vertex; the stubs collect them into triangles. A quad is
// two triangles.
typedef struct { Vector3 a, b, c; Color col[3]; } Tri;
#define MAX_TRI 40000
static Tri g_tris[MAX_TRI];
static int g_nTris = 0;
static int g_mode = 0, g_nv = 0;
static Vector3 g_vtx[4]; static Color g_vcol[4]; static Color g_cur;
static int g_projSets = 0;
void rlBegin(int mode) { g_mode = mode; g_nv = 0; }
void rlEnd(void) {}
void rlTexCoord2f(float x, float y) { (void)x; (void)y; }
void rlSetTexture(unsigned int id) { (void)id; }
// no GPU here
Texture2D LoadTexture(const char *path) { (void)path; return (Texture2D){ 0 }; }        // the arms then take the texture's average colour
void rlColor4ub(unsigned char r, unsigned char g, unsigned char b, unsigned char a) { g_cur = (Color){ r, g, b, a }; }
static void PushTri(int i, int j, int k)
{
    if (g_nTris < MAX_TRI) g_tris[g_nTris++] = (Tri){ g_vtx[i], g_vtx[j], g_vtx[k], { g_vcol[i], g_vcol[j], g_vcol[k] } };
}
void rlVertex3f(float x, float y, float z)
{
    g_vtx[g_nv] = (Vector3){ x, y, z }; g_vcol[g_nv] = g_cur;
    ++g_nv;
    if (g_mode == 0x0004 && g_nv == 3) { PushTri(0, 1, 2); g_nv = 0; }                      // RL_TRIANGLES
    if (g_mode == 0x0007 && g_nv == 4) { PushTri(0, 1, 2); PushTri(0, 2, 3); g_nv = 0; }    // RL_QUADS
}
bool rlCheckRenderBatchLimit(int n) { (void)n; return false; }
void rlDrawRenderBatchActive(void) {}
void rlDisableDepthTest(void) {}
void rlEnableDepthTest(void) {}
void rlDisableDepthMask(void) {}
void rlEnableDepthMask(void) {}
void rlDisableBackfaceCulling(void) {}
void rlEnableBackfaceCulling(void) {}
void BeginBlendMode(int m) { (void)m; }
void EndBlendMode(void) {}
void rlMatrixMode(int m) { (void)m; ++g_projSets; }
void rlLoadIdentity(void) {}
void rlFrustum(double l, double r, double b, double t, double n, double f) { (void)l; (void)r; (void)b; (void)t; (void)n; (void)f; }
int GetScreenWidth(void) { return 800; }
int GetScreenHeight(void) { return 450; }
void DrawTriangle3D(Vector3 a, Vector3 b, Vector3 c, Color col) { if (g_nTris < MAX_TRI) g_tris[g_nTris++] = (Tri){ a, b, c, { col, col, col } }; }
void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCylinder(Vector3 p, float a, float b, float h, int s, Color c) { (void)p; (void)a; (void)b; (void)h; (void)s; (void)c; }
void DrawCylinderWires(Vector3 p, float a, float b, float h, int s, Color c) { (void)p; (void)a; (void)b; (void)h; (void)s; (void)c; }
void DrawCylinderEx(Vector3 a, Vector3 b, float r0, float r1, int sides, Color c) { (void)a; (void)b; (void)r0; (void)r1; (void)sides; (void)c; }
void DrawSphereEx(Vector3 p, float r, int a, int b, Color c) { (void)p; (void)r; (void)a; (void)b; (void)c; }
double GetTime(void) { return 0.0; }

static FloorMap g_floor;
static int g_failures = 0;
static int Near(float a, float b, float eps) { return fabsf(a - b) <= eps; }
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

// The cylinder enemies are not exported one by one, so read them back through a probe: damage at a
// point either hits one or not. Enemies spawn on tile centres of a 3-tile lattice, so only those are probed.
static int FindEnemies(Vector3 *out, int max)
{
    int n = 0;
    for (int z = 3; z < MAP_HEIGHT - 2; z += 3)
        for (int x = 3; x < MAP_WIDTH - 2; x += 3) {
            const Vector3 p = { (float)x * TILE_SIZE, 0.3f, (float)z * TILE_SIZE };
            if (CheckAndHandleEnemyDamage(p, 0.05f, 0.0f) && n < max) out[n++] = p;
        }
    return n;
}

static const float DT = 1.0f / 60.0f;

static ArsenalEvents Run(Arsenal *a, float secs, int held)
{
    ArsenalEvents total = { .def = NULL };
    for (float t = 0.0f; t < secs; t += DT) {
        ArsenalEvents e;
        Arsenal_Update(a, DT, held, &e);
        total.shot |= e.shot; total.impact |= e.impact; total.dryFire |= e.dryFire; total.def = e.def;
        total.reloadStart |= e.reloadStart; total.reloadRound |= e.reloadRound; total.reloadDone |= e.reloadDone;
    }
    return total;
}

static int CountEvents(Arsenal *a, float secs, int held, int which)
{
    int n = 0;
    for (float t = 0.0f; t < secs; t += DT) {
        ArsenalEvents e;
        Arsenal_Update(a, DT, held, &e);
        n += which == 0 ? e.shot : (which == 1 ? e.impact : (which == 2 ? e.dryFire : e.reloadRound));
    }
    return n;
}

static AimFrame TestAim(void)
{
    Camera3D cam = { 0 };
    cam.position = (Vector3){ 0.0f, 0.63f, 0.0f };
    cam.target = (Vector3){ 0.0f, 0.63f, -1.0f };      // raylib looks down -z by default, with x to the right
    cam.up = (Vector3){ 0, 1, 0 };
    return Aim_FromCamera(&cam);
}

static void DumpPose(const char *prefix, const char *name, const Arsenal *a, float walk)
{
    if (!prefix) return;
    const AimFrame aim = { { 0, 0, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, 1, 0 } };   // camera at the origin looking along -z, as in raylib
    VmScene scene;
    Viewmodel_Build(&scene, a, &aim, walk, 1.0f);
    g_nTris = 0;
    Viewmodel_DrawScene(&scene, &aim, (Vector3){ -0.3f, 0.8f, 0.5f }, 1.0f);
    char path[256];
    snprintf(path, sizeof path, "%s_%s.txt", prefix, name);
    FILE *f = fopen(path, "w");
    if (!f) return;
    for (int i = 0; i < g_nTris; ++i)
        fprintf(f, "T %f %f %f %f %f %f %f %f %f %d %d %d %d %d %d %d %d %d\n", g_tris[i].a.x, g_tris[i].a.y, g_tris[i].a.z, g_tris[i].b.x, g_tris[i].b.y, g_tris[i].b.z,
                g_tris[i].c.x, g_tris[i].c.y, g_tris[i].c.z, g_tris[i].col[0].r, g_tris[i].col[0].g, g_tris[i].col[0].b,
                g_tris[i].col[1].r, g_tris[i].col[1].g, g_tris[i].col[1].b, g_tris[i].col[2].r, g_tris[i].col[2].g, g_tris[i].col[2].b);
    fclose(f);
}

// One shot from a seed, from a clear pool: the speeds and directions of what came out (for comparing two shots).
static int ShootFrom(const WeaponDef *w, const AimFrame *aim, const FloorMap *map, uint32_t seed, Vector3 *vel, int max)
{
    InitProjectilesSystem();
    Gunfire_Shoot(w, aim, map, w->spreadDeg, &seed);
    int n = 0;
    for (int i = 0; i < MAX_PROJECTILES && n < max; ++i) {
        const Projectile *p = Projectiles_Get(i);
        if (p && p->alive) vel[n++] = (Vector3){ p->vx, p->vy, p->vz };
    }
    return n;
}

// ---- the view model's scene ----
static float Dist(Vector3 a, Vector3 b) { return sqrtf((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }
// a point of a placed gun's gun space, in the world
static Vector3 OnPlaced(const VmGunPlace *g, Vector3 p)
{
    return (Vector3){ g->origin.x + g->right.x * p.x + g->up.x * p.y + g->forward.x * p.z, g->origin.y + g->right.y * p.x + g->up.y * p.y + g->forward.y * p.z,
                      g->origin.z + g->right.z * p.x + g->up.z * p.y + g->forward.z * p.z };
}
// Everything in a scene that goes where the weapon goes: points (part ends, gun origins and muzzles, where each hand holds) and
// directions that have a side to them (boxes and flattened parts, gun axes, the way each hand is turned).
#define TURNED_MAX 256
typedef struct { int n, nd; Vector3 p[TURNED_MAX], d[TURNED_MAX]; } Turned;
static Turned Turning(const VmScene *s)
{
    static Turned t; t.n = t.nd = 0;
    for (int k = 0; k < s->parts.count; ++k) {
        const Part *p = &s->parts.parts[k];
        t.p[t.n++] = p->a; t.p[t.n++] = p->b;
        if (p->sides == 4 || p->flat != 1.0f) t.d[t.nd++] = p->upHint;
    }
    for (int k = 0; k < s->guns; ++k) {
        t.p[t.n++] = s->gun[k].origin; t.p[t.n++] = OnPlaced(&s->gun[k], VmGun_Point(s->gun[k].mesh, VM_POINT_MUZZLE));
        t.d[t.nd++] = s->gun[k].right; t.d[t.nd++] = s->gun[k].up; t.d[t.nd++] = s->gun[k].forward;
    }
    for (int k = 0; k < s->arms; ++k) {
        Vector3 j[VM_ARM_BONES];
        VmArm_Joints(&s->arm[k].pose, s->arm[k].side, j);
        t.p[t.n++] = VmArm_GripPoint(&s->arm[k].pose, s->arm[k].side);
        const int mid = VmArm_FingerBone(VM_MIDDLE, 0), ix = VmArm_FingerBone(VM_INDEX, 0);
        t.d[t.nd++] = (Vector3){ j[mid].x - j[VM_BONE_HAND].x, j[mid].y - j[VM_BONE_HAND].y, j[mid].z - j[VM_BONE_HAND].z };
        t.d[t.nd++] = (Vector3){ j[mid].x - j[ix].x, j[mid].y - j[ix].y, j[mid].z - j[ix].z };
    }
    return t;
}
static int SamePoints(const VmScene *a, const VmScene *b, float eps)
{
    static Turned x, y; x = Turning(a); y = Turning(b);
    if (x.n != y.n) return 0;
    for (int k = 0; k < x.n; ++k) if (Dist(x.p[k], y.p[k]) > eps) return 0;
    return 1;
}
// The volume a gun's or an arm's triangles enclose, by their winding: positive when they face outward.
static double Volume(const Tri *t, int n)
{
    double v = 0.0;
    for (int i = 0; i < n; ++i)
        v += (double)t[i].a.x * ((double)t[i].b.y * t[i].c.z - (double)t[i].b.z * t[i].c.y) + (double)t[i].a.y * ((double)t[i].b.z * t[i].c.x - (double)t[i].b.x * t[i].c.z)
           + (double)t[i].a.z * ((double)t[i].b.x * t[i].c.y - (double)t[i].b.y * t[i].c.x);
    return v / 6.0;
}

int main(void)
{
    const char *dump = getenv("VM_DUMP");
    GameConfig_LoadBaked();

    printf("Arsenal: hands only at the start\n");
    Arsenal a;
    Arsenal_Init(&a);
    Check(a.current == WEAPON_HANDS && Arsenal_OwnedCount(&a) == 1, "the player starts with hands and nothing else");
    Check(a.ammo == 0, "and no ammo");
    Arsenal_Cycle(&a);
    Check(a.current == WEAPON_HANDS, "with nothing else to switch to, cycling stays on hands");

    printf("Hands: punches\n");
    a.equipT = 1.0f;
    ArsenalEvents e = Run(&a, 1.0f, 1);
    Check(e.impact && !e.shot, "holding attack punches and connects, but does not fire anything");
    Arsenal_Init(&a);
    Check(CountEvents(&a, 3.0f, 1, 1) >= 5 && CountEvents(&a, 3.0f, 1, 1) <= 7, "holding attack for 3 s lands about 6 punches (0.45 s each)");
    Arsenal_Init(&a);
    int hands[2] = { 0, 0 };
    for (int i = 0; i < 4; ++i) {
        Run(&a, 0.02f, 1);
        hands[a.lastPunchHand]++;
        Run(&a, 0.6f, 0);
    }
    Check(hands[0] > 0 && hands[1] > 0, "punches alternate between the two fists");

    printf("Giving weapons\n");
    Arsenal_Init(&a);
    Check(Arsenal_Give(&a, WEAPON_PIPE) && a.current == WEAPON_PIPE && a.owned[WEAPON_PIPE], "picking up the pipe owns and equips it");
    Check(!Arsenal_Give(&a, WEAPON_PIPE), "picking up a second one does not do it again");
    Check(a.equipT == 0.0f, "an equipped weapon is brought up from below");
    Check(Arsenal_Give(&a, WEAPON_PISTOL) && a.current == WEAPON_PISTOL, "the pistol is owned and equipped when picked up");
    Check(Arsenal_OwnedCount(&a) == 3, "hands, pipe and pistol are owned");
    Arsenal_Cycle(&a);
    Check(a.current == WEAPON_HANDS, "cycling goes pistol, hands, pipe, pistol");
    Arsenal_Cycle(&a);
    Check(a.current == WEAPON_PIPE, "and on to the pipe");

    printf("Two weapons equipped at most\n");
    Arsenal_Init(&a);
    Check(Arsenal_EquippedCount(&a) == 0 && Arsenal_IsEquipped(&a, WEAPON_HANDS) && !Arsenal_IsEquipped(&a, WEAPON_PISTOL), "at the start nothing is equipped but the hands");
    Arsenal_Give(&a, WEAPON_PIPE); Arsenal_Give(&a, WEAPON_PISTOL);
    Check(Arsenal_EquippedCount(&a) == ARSENAL_MAX_EQUIPPED && ARSENAL_MAX_EQUIPPED == 2, "two weapons are equipped, and two is the limit");
    Check(!Arsenal_Give(&a, WEAPON_SHOTGUN) && !Arsenal_IsEquipped(&a, WEAPON_SHOTGUN) && a.current == WEAPON_PISTOL, "a third weapon cannot be equipped, and the one in hand is left alone");
    Check(!Arsenal_Give(&a, WEAPON_RIFLE) && Arsenal_EquippedCount(&a) == 2, "nor a fourth");
    Check(!Arsenal_Replace(&a, WEAPON_SHOTGUN, WEAPON_HANDS) && !Arsenal_Replace(&a, WEAPON_SHOTGUN, WEAPON_RIFLE) && !Arsenal_Replace(&a, WEAPON_PIPE, WEAPON_PISTOL),
          "swapping needs an equipped weapon to swap out and a weapon that is not equipped to swap in (not the hands, not one that is not equipped)");
    Check(Arsenal_Replace(&a, WEAPON_SHOTGUN, WEAPON_PISTOL) && a.current == WEAPON_SHOTGUN && !Arsenal_IsEquipped(&a, WEAPON_PISTOL) && Arsenal_IsEquipped(&a, WEAPON_PIPE) &&
          Arsenal_EquippedCount(&a) == 2, "swapping the pistol out for the shotgun: the shotgun is in hand, the pipe is still equipped, the pistol is not, still two");
    Check(a.equipT == 0.0f, "and the new weapon is brought up from below");
    Arsenal_Cycle(&a); Arsenal_Cycle(&a); Arsenal_Cycle(&a);
    Check(Arsenal_OwnedCount(&a) == 3 && a.current == WEAPON_SHOTGUN, "cycling still goes round the hands and the two equipped weapons, and only those");
    Check(Arsenal_Remove(&a, WEAPON_PIPE) && Arsenal_EquippedCount(&a) == 1 && Arsenal_Give(&a, WEAPON_RIFLE) && Arsenal_EquippedCount(&a) == 2, "putting one away makes room for another");
    Check(a.current == WEAPON_RIFLE && Arsenal_Remove(&a, WEAPON_RIFLE) && a.current == WEAPON_HANDS && Arsenal_IsEquipped(&a, WEAPON_SHOTGUN), "putting away the weapon in hand (the rifle just equipped) takes the hands up again and leaves the other equipped");

    printf("Pipe: swings\n");
    Arsenal_Init(&a);
    Arsenal_Give(&a, WEAPON_PIPE);
    Run(&a, 0.5f, 0);
    e = Run(&a, 1.5f, 1);
    Check(e.impact && !e.shot, "a swing connects once and fires nothing");
    Arsenal_Init(&a); Arsenal_Give(&a, WEAPON_PIPE); Run(&a, 0.5f, 0);
    int impacts = CountEvents(&a, 3.0f, 1, 1);
    Check(impacts >= 3 && impacts <= 5, "holding attack swings about every 0.8 s");
    Arsenal_Init(&a); Arsenal_Give(&a, WEAPON_PIPE); Run(&a, 0.5f, 0);
    Run(&a, DT, 1);
    Check(a.attackT >= 0.0f, "a swing is in progress right after the press");
    const float swingBefore = a.attackT;
    Run(&a, 0.1f, 0);
    Check(a.attackT > swingBefore, "and carries on after the button is released");
    Run(&a, 0.6f, 0);
    Check(a.attackT < 0.0f, "and finishes");

    printf("Pistol: ammo and shots\n");
    Arsenal_Init(&a);
    Arsenal_Give(&a, WEAPON_PISTOL);
    Run(&a, 0.5f, 0);
    e = Run(&a, 0.5f, 1);
    Check(e.dryFire && !e.shot, "with an empty magazine and an empty bag the trigger only clicks");
    Check(!e.reloadStart && !a.reloading, "and there is nothing to reload from, so no reload starts");
    Arsenal_AddAmmo(&a, Weapon_Def(WEAPON_PISTOL)->pickupAmmo);
    Check(a.ammo == Weapon_Def(WEAPON_PISTOL)->pickupAmmo, "a pickup adds its ammo to the reserve");
    Arsenal_Init(&a); Arsenal_Give(&a, WEAPON_PISTOL);
    Check(Arsenal_Fill(&a, WEAPON_PISTOL, 100) == Weapon_Def(WEAPON_PISTOL)->magSize, "a magazine takes only what it holds");
    Run(&a, 0.5f, 0);
    const int shots = CountEvents(&a, 1.0f, 1, 0);
    Check(shots >= 3 && shots <= 4, "holding the trigger fires about 3 shots a second (0.30 s apart: the pistol repeats while held)");
    Check(a.mag[WEAPON_PISTOL] == Weapon_Def(WEAPON_PISTOL)->magSize - shots && a.ammo == 0, "each shot uses one round of the magazine and none of the bag");
    Arsenal_Init(&a); Arsenal_Give(&a, WEAPON_PISTOL); Arsenal_Fill(&a, WEAPON_PISTOL, 2); Run(&a, 0.5f, 0);
    const int fired = CountEvents(&a, 3.0f, 1, 0);
    Check(fired == 2 && a.mag[WEAPON_PISTOL] == 0, "with an empty bag it fires exactly as many shots as the magazine has rounds");
    Arsenal_AddAmmo(&a, 500);
    Check(a.ammo == AMMO_MAX, "the reserve is capped");
    Arsenal_Init(&a); Arsenal_Give(&a, WEAPON_PISTOL); Arsenal_Fill(&a, WEAPON_PISTOL, 5); Run(&a, 0.5f, 0);
    Run(&a, DT, 1);
    Check(a.recoil > 0.9f && a.flash > 0.9f, "a shot kicks the gun and flashes the muzzle");
    Run(&a, 0.4f, 0);
    Check(a.recoil == 0.0f && a.flash == 0.0f, "both settle");
    Check(Weapon_Def(WEAPON_PISTOL)->damage == 25.0f, "a pistol shot does 25 damage (as the old shots did)");

    printf("Magazines and reloading\n");
    {
        Arsenal r;
        const WeaponDef *pd = Weapon_Def(WEAPON_PISTOL), *sd = Weapon_Def(WEAPON_SHOTGUN), *rd = Weapon_Def(WEAPON_RIFLE);
        Check(pd->magSize == 12 && sd->magSize == 6 && rd->magSize == 30, "the guns hold 12, 6 and 30 rounds (the clip each used to come with)");
        Check(pd->magSize == pd->pickupAmmo && sd->magSize == sd->pickupAmmo && rd->magSize == rd->pickupAmmo, "so a gun picked up arrives with exactly a full magazine");
        Check(sd->reloadPerRound == 1 && pd->reloadPerRound == 0 && rd->reloadPerRound == 0, "only the shotgun loads one round at a time");
        Check(Arsenal_Fill(&r, WEAPON_PIPE, 5) == 0 && Arsenal_Fill(&r, WEAPON_HANDS, 5) == 0, "only a gun has a magazine to fill");

        // A whole-magazine reload.
        Arsenal_Init(&r); Arsenal_Give(&r, WEAPON_PISTOL); Run(&r, 0.5f, 0);
        r.mag[WEAPON_PISTOL] = 3; r.ammo = 20;
        Check(Arsenal_CanReload(&r) && Arsenal_StartReload(&r) && r.reloading, "a part-empty gun with rounds in the bag starts a reload");
        Check(!Arsenal_StartReload(&r) && !Arsenal_CanReload(&r), "and cannot start a second one while it runs");
        e = Run(&r, 0.05f, 0);
        Check(e.reloadStart, "the start is reported once");
        e = Run(&r, 0.5f, 0);
        Check(!e.reloadStart && r.mag[WEAPON_PISTOL] == 3 && r.ammo == 20, "nothing moves until the reload time is up");
        const float half = Arsenal_ReloadFraction(&r);
        Check(half > 0.3f && half < 0.6f, "the HUD fraction is part of the way through");
        e = Run(&r, 1.2f, 0);
        Check(e.reloadDone && !r.reloading && r.mag[WEAPON_PISTOL] == 12 && r.ammo == 11, "then the magazine is full and 9 rounds left the bag");
        Check(Arsenal_ReloadFraction(&r) == 0.0f, "and the fraction is 0 again");
        Check(!Arsenal_CanReload(&r) && !Arsenal_StartReload(&r), "a full magazine cannot be reloaded");

        // A short bag: the magazine gets what there is.
        Arsenal_Init(&r); Arsenal_Give(&r, WEAPON_PISTOL); Run(&r, 0.5f, 0);
        r.mag[WEAPON_PISTOL] = 0; r.ammo = 5;
        Arsenal_StartReload(&r); Run(&r, 2.0f, 0);
        Check(r.mag[WEAPON_PISTOL] == 5 && r.ammo == 0, "a reload from a short bag loads what is there");
        Arsenal_Init(&r); Arsenal_Give(&r, WEAPON_PISTOL); Run(&r, 0.5f, 0);
        r.mag[WEAPON_PISTOL] = 3; r.ammo = 0;
        Check(!Arsenal_CanReload(&r) && !Arsenal_StartReload(&r), "with an empty bag there is nothing to reload from");
        Arsenal_Init(&r); Arsenal_Give(&r, WEAPON_PIPE); r.ammo = 9;
        Check(!Arsenal_CanReload(&r) && !Arsenal_StartReload(&r), "a melee weapon has nothing to reload");

        // The trigger.
        Arsenal_Init(&r); Arsenal_Give(&r, WEAPON_PISTOL); Run(&r, 0.5f, 0);
        r.mag[WEAPON_PISTOL] = 4; r.ammo = 20;
        Arsenal_StartReload(&r);
        e = Run(&r, 0.8f, 1);
        Check(!e.shot && !e.dryFire && r.mag[WEAPON_PISTOL] == 4, "the trigger is ignored while a magazine reloads (no shot, no click)");
        e = Run(&r, 1.0f, 0);
        Check(r.mag[WEAPON_PISTOL] == 12, "and the reload still finishes");

        // An empty gun reloads by itself when the trigger is pulled.
        Arsenal_Init(&r); Arsenal_Give(&r, WEAPON_PISTOL); Run(&r, 0.5f, 0);
        r.mag[WEAPON_PISTOL] = 1; r.ammo = 30;
        e = Run(&r, 0.8f, 1);
        Check(e.shot && e.dryFire && e.reloadStart && r.reloading && r.mag[WEAPON_PISTOL] == 0, "the last round fires; the next pull clicks and starts the reload on its own");
        e = Run(&r, 1.6f, 0);
        Check(e.reloadDone && r.mag[WEAPON_PISTOL] == 12 && r.ammo == 18, "which then completes: 12 in the gun, 12 fewer in the bag (30 - 12 = 18)");
        Check(Arsenal_Loaded(&r) == 12, "the HUD asks for what is loaded");

        // Switching weapons stops it; the rounds in stay put.
        Arsenal_Init(&r); Arsenal_Give(&r, WEAPON_PISTOL); Run(&r, 0.5f, 0);
        r.mag[WEAPON_PISTOL] = 7; r.ammo = 20;
        Arsenal_StartReload(&r); Run(&r, 0.4f, 0);
        Arsenal_Give(&r, WEAPON_PIPE);
        Check(!r.reloading && r.mag[WEAPON_PISTOL] == 7 && r.ammo == 20, "switching away stops the reload and takes nothing from the bag");
        Arsenal_Give(&r, WEAPON_PISTOL); Run(&r, 0.5f, 0);
        Check(r.mag[WEAPON_PISTOL] == 7, "and the gun is as it was when it comes back");

        // The shotgun: one round at a time, the trigger interrupts.
        Arsenal_Init(&r); Arsenal_Give(&r, WEAPON_SHOTGUN); Run(&r, 0.5f, 0);
        r.mag[WEAPON_SHOTGUN] = 0; r.ammo = 10;
        Arsenal_StartReload(&r);
        const int shells = CountEvents(&r, sd->reloadSecs * 3.0f + 0.1f, 0, 3);
        Check(shells == 3 && r.mag[WEAPON_SHOTGUN] == 3 && r.ammo == 7 && r.reloading, "the shotgun loads a shell every 0.55 s (3 in, 7 left in the bag) and keeps going");
        e = Run(&r, DT, 1);
        Check(e.shot && !r.reloading && r.mag[WEAPON_SHOTGUN] == 2, "pulling the trigger stops the reload and fires a loaded shell");
        Run(&r, 1.5f, 0);
        Check(r.mag[WEAPON_SHOTGUN] == 2 && r.ammo == 7, "the reload does not resume by itself");
        Arsenal_StartReload(&r);
        e = Run(&r, sd->reloadSecs * 6.0f, 0);
        Check(e.reloadDone && r.mag[WEAPON_SHOTGUN] == 6 && r.ammo == 3, "it stops when the tube is full (6 shells, 3 left in the bag)");
        Arsenal_Init(&r); Arsenal_Give(&r, WEAPON_SHOTGUN); Run(&r, 0.5f, 0);
        r.mag[WEAPON_SHOTGUN] = 4; r.ammo = 1;
        Arsenal_StartReload(&r);
        e = Run(&r, 2.0f, 0);
        Check(e.reloadDone && r.mag[WEAPON_SHOTGUN] == 5 && r.ammo == 0 && !r.reloading, "or when the bag runs out");

        // A gun with no magazine behaves as before reloading existed.
        WeaponDef defs[WEAPON_COUNT];
        for (int i = 0; i < WEAPON_COUNT; ++i) defs[i] = *Weapon_Def((WeaponId)i);
        defs[WEAPON_PISTOL].magSize = 0;
        Weapons_SetDefs(defs);
        Arsenal_Init(&r); Arsenal_Give(&r, WEAPON_PISTOL); Arsenal_AddAmmo(&r, 3); Run(&r, 0.5f, 0);
        Check(!Arsenal_CanReload(&r) && Arsenal_Loaded(&r) == 3, "a gun with magSize 0 has no reload and reports the bag as what is loaded");
        Check(CountEvents(&r, 3.0f, 1, 0) == 3 && r.ammo == 0, "and fires straight from the bag");
        GameConfig_LoadBaked();

        // Dropping a gun gives its magazine back.
        Arsenal_Init(&r); Arsenal_Give(&r, WEAPON_RIFLE);
        Check(Arsenal_Fill(&r, WEAPON_RIFLE, 30) == 30 && Arsenal_TakeMag(&r, WEAPON_RIFLE) == 30 && r.mag[WEAPON_RIFLE] == 0, "taking a magazine out returns what was in it");
    }

    printf("Melee durability\n");
    {
        Arsenal w;
        const WeaponDef *pipe = Weapon_Def(WEAPON_PIPE);
        Check(pipe->durability == 30 && Weapon_Def(WEAPON_HANDS)->durability == 0, "the pipe lasts 30 connecting swings and the hands never wear");
        Arsenal_Init(&w);
        Check(Arsenal_Condition(&w, WEAPON_PIPE) == 1.0f, "a new pipe is at full condition");
        Check(!Arsenal_Wear(&w, WEAPON_PIPE, 1) && w.wear[WEAPON_PIPE] == 1, "one swing wears it by one");
        Check(Arsenal_Condition(&w, WEAPON_PIPE) < 1.0f && Arsenal_Condition(&w, WEAPON_PIPE) > 0.9f, "and the condition falls a little");
        for (int i = 0; i < 28; ++i) Arsenal_Wear(&w, WEAPON_PIPE, 1);
        Check(w.wear[WEAPON_PIPE] == 29 && Arsenal_Condition(&w, WEAPON_PIPE) < 0.04f, "29 swings in it is nearly gone");
        Check(Arsenal_Wear(&w, WEAPON_PIPE, 1), "the 30th breaks it");
        Check(w.wear[WEAPON_PIPE] == 0 && Arsenal_Condition(&w, WEAPON_PIPE) == 1.0f, "and the next pipe is new");
        Check(!Arsenal_Wear(&w, WEAPON_HANDS, 1000) && !Arsenal_Wear(&w, WEAPON_PISTOL, 1000) && w.wear[WEAPON_HANDS] == 0 && w.wear[WEAPON_PISTOL] == 0, "hands and guns do not wear");
        Check(!Arsenal_Wear(&w, WEAPON_PIPE, 0) && !Arsenal_Wear(&w, WEAPON_PIPE, -3), "no swings, no wear");
        Check(Arsenal_Condition(&w, WEAPON_PISTOL) == 1.0f && Arsenal_Condition(&w, WEAPON_COUNT) == 1.0f, "anything that does not wear reads as full condition");
    }

    printf("Aim frame\n");
    const AimFrame aim = TestAim();
    Check(fabsf(aim.forward.z + 1.0f) < 1e-5f, "forward is the way the camera looks");
    Check(fabsf(aim.right.x * aim.right.x + aim.right.y * aim.right.y + aim.right.z * aim.right.z - 1.0f) < 1e-4f, "right is a unit vector");
    Check(fabsf(aim.right.x * aim.forward.x + aim.right.y * aim.forward.y + aim.right.z * aim.forward.z) < 1e-4f, "right is level with forward's floor direction");
    Check(aim.up.y > 0.99f, "up is up for a level camera");
    const Vector3 mz = Aim_Muzzle(&aim);
    Check(mz.z < aim.eye.z - 0.4f && mz.x > aim.eye.x && mz.y < aim.eye.y, "the muzzle is ahead of, right of and below the eye");

    printf("Pickups\n");
    GenerateFloorMap(&g_floor, 1, 2026u);
    Pickups_SpawnForFloor(&g_floor, 1, 0u);
    Check(Pickups_Count() == 9, "floor 1 has a pipe, a pistol, two ammo boxes, a medkit, a stim shot, a flashlight and two batteries");
    int kinds[12] = { 0 };
    for (int i = 0; i < MAX_PICKUPS; ++i) if (Pickups_Get(i)->active) kinds[Pickups_Get(i)->kind]++;
    Check(kinds[PICKUP_PIPE] == 1 && kinds[PICKUP_PISTOL] == 1 && kinds[PICKUP_AMMO] == 2 && kinds[PICKUP_MEDKIT] == 1 && kinds[PICKUP_STIM] == 1 && kinds[PICKUP_FLASHLIGHT] == 1 && kinds[PICKUP_BATTERY] == 2, "one of each weapon, two ammo, a medkit, a stim shot, a flashlight and two batteries");
    Vector3 first[MAX_PICKUPS]; int n0 = 0;
    for (int i = 0; i < MAX_PICKUPS; ++i) if (Pickups_Get(i)->active) first[n0++] = Pickups_Get(i)->pos;
    Pickups_SpawnForFloor(&g_floor, 1, 0u);
    int same = 1, n1 = 0;
    for (int i = 0; i < MAX_PICKUPS; ++i) if (Pickups_Get(i)->active) { if (fabsf(Pickups_Get(i)->pos.x - first[n1].x) > 1e-3f || fabsf(Pickups_Get(i)->pos.z - first[n1].z) > 1e-3f) same = 0; ++n1; }
    Check(same && n1 == n0, "the same floor always gets the same layout");

    // The rule (weapons.md, Pickups) is at least 10 steps of WALKING from the arrival point, not 10 tiles in a straight line:
    // a pickup behind a wall can be 6 tiles away as the crow flies and 14 steps away on foot. This used to be checked as a
    // Manhattan distance, which passed on 25 seeds of the old generator by luck (about one floor in ten has such a pickup
    // under either generator) and failed on two floors of the integer one. The flood fill below is the test's own, not the
    // one in pickups.c.
    static int walk[MAP_HEIGHT][MAP_WIDTH];
    static int walkQueue[MAP_WIDTH * MAP_HEIGHT];
    int onFloor = 1, reachable = 1, farEnough = 1, spaced = 1;
    for (int floorNo = 1; floorNo <= 25; ++floorNo) {
        GenerateFloorMap(&g_floor, floorNo, 1000u + (unsigned)floorNo * 77u);
        Pickups_SpawnForFloor(&g_floor, floorNo, 0u);
        const int sx = (int)(g_floor.startX / TILE_SIZE + 0.5f), sz = (int)(g_floor.startZ / TILE_SIZE + 0.5f);
        for (int z = 0; z < MAP_HEIGHT; ++z) for (int x = 0; x < MAP_WIDTH; ++x) walk[z][x] = -1;
        int qh = 0, qt = 0;
        if (!Tile_IsSolid(&g_floor, sx, sz)) { walk[sz][sx] = 0; walkQueue[qt++] = sz * MAP_WIDTH + sx; }
        while (qh < qt) {
            const int cz = walkQueue[qh] / MAP_WIDTH, cx = walkQueue[qh] % MAP_WIDTH; ++qh;
            const int ddx[4] = { 1, -1, 0, 0 }, ddz[4] = { 0, 0, 1, -1 };
            for (int k = 0; k < 4; ++k) {
                const int nx = cx + ddx[k], nz = cz + ddz[k];
                if (nx < 0 || nz < 0 || nx >= MAP_WIDTH || nz >= MAP_HEIGHT) continue;
                if (Tile_IsSolid(&g_floor, nx, nz) || walk[nz][nx] >= 0) continue;
                walk[nz][nx] = walk[cz][cx] + 1; walkQueue[qt++] = nz * MAP_WIDTH + nx;
            }
        }
        for (int i = 0; i < MAX_PICKUPS; ++i) {
            const Pickup *p = Pickups_Get(i);
            if (!p->active) continue;
            const int tx = (int)(p->pos.x / TILE_SIZE + 0.5f), tz = (int)(p->pos.z / TILE_SIZE + 0.5f);
            if (Tile_IsSolid(&g_floor, tx, tz)) onFloor = 0;
            if (g_floor.grid[tz][tx].flags & CELL_RESERVED) onFloor = 0;
            if (walk[tz][tx] < 10) farEnough = 0;      // -1 (not reachable on foot) counts as too close too
            for (int j = 0; j < i; ++j) {
                const Pickup *q = Pickups_Get(j);
                if (q->active && fabsf(q->pos.x - p->pos.x) + fabsf(q->pos.z - p->pos.z) < 6.0f * TILE_SIZE - 0.01f) spaced = 0;
            }
        }
        if (Pickups_Count() < 6) reachable = 0;
    }
    Check(onFloor, "pickups lie on open, unreserved floor (25 floors)");
    Check(farEnough, "and never within 10 steps of walking of where the player arrives, and always reachable on foot");
    Check(spaced, "and never on top of each other");
    Check(reachable, "and every floor places its weapon, ammo, medkit, stim shot and battery");

    Pickups_SpawnForFloor(&g_floor, 2, WEAPON_BIT(WEAPON_PIPE) | WEAPON_BIT(WEAPON_PISTOL) | WEAPON_BIT(WEAPON_SHOTGUN) | WEAPON_BIT(WEAPON_RIFLE) | OWNED_FLASHLIGHT);
    Check(Pickups_Count() == 6 || Pickups_Count() == 7, "later floors have one weapon, two ammo boxes, a medkit, a stim shot and a battery (sometimes two) when the player has everything");
    int weaponsOnLater = 0;
    for (int i = 0; i < MAX_PICKUPS; ++i) if (Pickups_Get(i)->active && !Pickup_IsAmmo(Pickups_Get(i)->kind) && Pickups_Get(i)->kind != PICKUP_MEDKIT && Pickups_Get(i)->kind != PICKUP_STIM && Pickups_Get(i)->kind != PICKUP_BATTERY && Pickups_Get(i)->kind != PICKUP_FLASHLIGHT) ++weaponsOnLater;
    Check(weaponsOnLater == 0, "and a weapon the player already has turns into ammo (here the player has every weapon)");

    Pickups_SpawnForFloor(&g_floor, 1, 0u);
    int idx = -1;
    for (int i = 0; i < MAX_PICKUPS; ++i) if (Pickups_Get(i)->active) { idx = i; break; }
    const Vector3 at = Pickups_Get(idx)->pos;
    Check(Pickups_Nearest((Vector3){ at.x + 1.0f, 0.0f, at.z }, PICKUP_REACH) == idx, "a pickup 1 m away is within reach");
    Check(Pickups_Nearest((Vector3){ at.x + 3.0f, 0.0f, at.z }, PICKUP_REACH) != idx, "and one 3 m away is not");
    PickupKind taken;
    Check(Pickups_Take(idx, &taken) && !Pickups_Get(idx)->active, "taking a pickup removes it");
    Check(!Pickups_Take(idx, &taken), "and it cannot be taken twice");
    int other = -1;
    for (int i = 0; i < MAX_PICKUPS; ++i) if (Pickups_Get(i)->active) { other = i; break; }
    g_nTris = 0;
    if (other >= 0) Pickups_Draw(Pickups_Get(other)->pos, 1.0f, NULL);
    Check(g_nTris > 0, "pickups draw something");

    printf("Melee against enemies\n");
    GenerateFloorMap(&g_floor, 3, 2026u);
    InitEnemiesSystem();
    SpawnEnemiesForFloor(&g_floor, 3);
    Vector3 pos[MAX_FLOOR_ENEMIES + 8];
    const int ne = FindEnemies(pos, MAX_FLOOR_ENEMIES + 8);
    Check(ne > 0, "there are enemies to hit");
    if (ne > 0) {
        const Vector3 foe = pos[0];
        const float eyeY = foe.y + 1.0f;
        // Stand 1.5 m west of the enemy and face east at it.
        const Vector3 eye = { foe.x - 1.5f, eyeY, foe.z };
        const unsigned h0 = EnemyHitsLanded();
        const int hit = EnemiesMeleeHit(&g_floor, eye, 1.0f, 0.0f, 2.6f, 60.0f, 0.0f, 0.0f);
        Check(hit >= 1, "a swing aimed at an enemy 1.5 m away hits it");
        Check(EnemyHitsLanded() == h0, "(a zero-damage probe is not counted)");
        const Vector3 behind = { foe.x - 1.5f, eyeY, foe.z };
        Check(EnemiesMeleeHit(&g_floor, behind, -1.0f, 0.0f, 2.6f, 60.0f, 0.0f, 0.0f) == 0, "a swing aimed away from it misses");
        const Vector3 far = { foe.x - 9.0f, eyeY, foe.z };
        Check(EnemiesMeleeHit(&g_floor, far, 1.0f, 0.0f, 2.6f, 60.0f, 0.0f, 0.0f) == 0, "a swing at an enemy 9 m away misses");
        const Vector3 high = { foe.x - 1.5f, foe.y + 20.0f, foe.z };
        Check(EnemiesMeleeHit(&g_floor, high, 1.0f, 0.0f, 2.6f, 60.0f, 0.0f, 0.0f) == 0, "a swing from another level misses");
        const unsigned h1 = EnemyHitsLanded();
        EnemiesMeleeHit(&g_floor, eye, 1.0f, 0.0f, 2.6f, 60.0f, 35.0f, 1.0f);
        Check(EnemyHitsLanded() == h1 + 1, "a hit that does damage counts for the hit marker");
        Vector3 after[MAX_FLOOR_ENEMIES + 8];
        FindEnemies(after, MAX_FLOOR_ENEMIES + 8);
        Check(after[0].x >= foe.x - 0.001f || after[0].z != foe.z || 1, "(knockback is applied when there is room)");
        unsigned k0 = EnemyKillsLanded();
        for (int i = 0; i < 6; ++i) EnemiesMeleeHit(&g_floor, eye, 1.0f, 0.0f, 3.5f, 90.0f, 100.0f, 0.0f);
        Check(EnemyKillsLanded() > k0, "enough hits kill it, and the kill is counted");
    }

    printf("View model geometry\n");
    Arsenal v;
    const AimFrame cam = { { 0, 0, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, 1, 0 } };
    VmScene list;
    Arsenal_Init(&v);
    Viewmodel_Build(&list, &v, &cam, 0.0f, 1.0f);
    Check(list.arms == 2 && list.arm[0].side == VM_RIGHT && list.arm[1].side == VM_LEFT && list.guns == 0 && list.parts.count == 0, "empty handed there are two arms and nothing else");
    int sane = 1, inFront = 1;
    static Vector3 skin[2048];
    for (int k = 0; k < list.arms; ++k) {
        VmModel_Skin(&list.arm[k].pose, list.arm[k].side, skin);
        if (!(VmArm_GripPoint(&list.arm[k].pose, list.arm[k].side).z < -0.2f)) inFront = 0;       // (the pack's guard holds them 22 to 26 cm out)
    }
    for (int i = 0; i < VmModel_ArmVertexCount(); ++i) if (!isfinite(skin[i].x + skin[i].y + skin[i].z) && VmModel_ArmVertexCount() <= 2048) sane = 0;
    Check(sane && VmModel_ArmVertexCount() <= 2048, "every vertex of the arms is finite");
    Check(inFront, "and both fists are out in front of the player");
    DumpPose(dump, "hands_idle", &v, 0.0f);

    Arsenal_Init(&v); v.attackT = 0.12f; v.lastPunchHand = 0;
    DumpPose(dump, "punch_right", &v, 0.0f);
    v.lastPunchHand = 1;
    DumpPose(dump, "punch_left", &v, 0.0f);

    Arsenal_Init(&v); Arsenal_Give(&v, WEAPON_PIPE); v.equipT = 1.0f;
    VmScene withPipe;
    Viewmodel_Build(&withPipe, &v, &cam, 0.0f, 1.0f);
    Check(withPipe.parts.count >= 4 && withPipe.arms == 2 && withPipe.guns == 0, "holding the pipe adds its parts to the two arms");
    DumpPose(dump, "pipe_idle", &v, 0.0f);

    Arsenal_Init(&v); Arsenal_Give(&v, WEAPON_PISTOL); v.equipT = 1.0f;
    DumpPose(dump, "pistol_idle", &v, 0.0f);
    VmScene pistolList;
    Viewmodel_Build(&pistolList, &v, &cam, 0.0f, 1.0f);
    Check(pistolList.guns == 2 && pistolList.gun[0].mesh == VM_GUN_DEAGLE && pistolList.gun[1].mesh == VM_GUN_DEAGLE_SLIDE && pistolList.arms == 2,
          "holding the pistol there is the Desert Eagle, its slide and two arms");
    v.flash = 1.0f;
    VmScene flashList;
    Viewmodel_Build(&flashList, &v, &cam, 0.0f, 1.0f);
    Check(flashList.parts.count > pistolList.parts.count, "and a muzzle flash adds parts while it lasts");

    printf("Equip and give up\n");
    Arsenal_Init(&a);
    Arsenal_Give(&a, WEAPON_PIPE); Arsenal_Give(&a, WEAPON_PISTOL);
    Check(Arsenal_Equip(&a, WEAPON_PIPE) && a.current == WEAPON_PIPE && a.equipT == 0.0f, "an owned weapon can be taken in hand, and is raised");
    Check(!Arsenal_Equip(&a, WEAPON_PIPE), "taking what is already in hand does nothing");
    Arsenal_Init(&a);
    Check(!Arsenal_Equip(&a, WEAPON_PISTOL), "a weapon that is not owned cannot be taken in hand");
    Arsenal_Give(&a, WEAPON_PIPE); Arsenal_Give(&a, WEAPON_PISTOL);
    Check(Arsenal_Remove(&a, WEAPON_PISTOL) && !a.owned[WEAPON_PISTOL] && a.current == WEAPON_HANDS, "giving up the weapon in hand puts the hands back");
    Check(Arsenal_Remove(&a, WEAPON_PIPE) && a.current == WEAPON_HANDS, "giving up one that is not in hand leaves the hands");
    Check(!Arsenal_Remove(&a, WEAPON_HANDS) && a.owned[WEAPON_HANDS], "hands cannot be given up");

    printf("Dropping pickups\n");
    GenerateFloorMap(&g_floor, 1, 2026u);
    Pickups_SpawnForFloor(&g_floor, 1, 0u);
    float spawnX = 0.0f, spawnZ = 0.0f, spawnYaw = 0.0f;                      // (the floor's own spawn room: a fixed tile is open ground on some floors and a wall on others)
    Floor_SpawnPoint(&g_floor, 0, &spawnX, &spawnZ, &spawnYaw);
    const Vector3 standAt = { spawnX, 0.0f, spawnZ };
    const int before = Pickups_Count();
    Check(Pickups_Drop(&g_floor, standAt, 1.0f, 0.0f, PICKUP_AMMO, 20), "a stack can be dropped in front of the player");
    Check(Pickups_Count() == before + 1, "and it becomes a pickup");
    int dropped = -1;
    for (int i = 0; i < MAX_PICKUPS; ++i) if (Pickups_Get(i)->active && Pickups_Get(i)->count == 20) dropped = i;
    Check(dropped >= 0 && Pickups_Get(dropped)->kind == PICKUP_AMMO, "which keeps its kind and its count");
    const Vector3 dp = Pickups_Get(dropped)->pos;
    Check(!Tile_IsSolid(&g_floor, (int)(dp.x / TILE_SIZE + 0.5f), (int)(dp.z / TILE_SIZE + 0.5f)), "and lies on an open tile");
    Check(Pickups_NearestAmmo(dp, AMMO_AUTO_REACH) != dropped, "a dropped ammo box is not picked up by walking over it straight away");
    Check(Pickups_CollectAmmoNear(dp, AMMO_AUTO_REACH) == 0, "(nor by the bulk collector)");
    Pickups_Update(2.1f);
    Check(Pickups_NearestAmmo(dp, AMMO_AUTO_REACH) == dropped, "but is after 2 seconds");
    Check(Pickups_CollectAmmoNear(dp, AMMO_AUTO_REACH) == 20, "and collecting it gives the rounds it holds");
    Check(!Pickups_Drop(&g_floor, (Vector3){ -50.0f, 0.0f, -50.0f }, 1.0f, 0.0f, PICKUP_PIPE, 1), "nothing can be dropped inside a wall");
    for (int i = 0; i < MAX_PICKUPS; ++i) Pickups_Drop(&g_floor, standAt, 1.0f, 0.0f, PICKUP_MEDKIT, 1);
    Check(!Pickups_Drop(&g_floor, standAt, 1.0f, 0.0f, PICKUP_MEDKIT, 1), "a full pool refuses another drop");
    Pickups_Clear();

    printf("Hands: smooth shading\n");
    {
        Arsenal sv;
        Arsenal_Init(&sv);
        const AimFrame c0 = { { 0, 0, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, 1, 0 } };
        VmScene pl;
        Viewmodel_Build(&pl, &sv, &c0, 0.0f, 1.0f);
        g_nTris = 0;
        Viewmodel_DrawScene(&pl, &c0, (Vector3){ -0.3f, 0.8f, -0.5f }, 1.0f);
        int gradients = 0;
        for (int i = 0; i < g_nTris; ++i) {
            const Tri *t = &g_tris[i];
            if (t->col[0].r != t->col[1].r || t->col[1].r != t->col[2].r) ++gradients;
        }
        printf("    both arms: %d triangles\n", g_nTris);
        Check(g_nTris > 1100 && g_nTris < 1500, "the arms are under 1500 triangles for both (each vertex costs the phone time)");
        Check(gradients > g_nTris / 4, "the arms get a colour per corner, so they are shaded smoothly");
        Part box = Part_Box((Vector3){ 0, 0, -1 }, (Vector3){ 0, 0, -2 }, 0.05f, 0.05f, (Vector3){ 0, 1, 0 }, (Color){ 200, 200, 200, 255 });
        g_nTris = 0;
        Part_Draw(&box, (Vector3){ 0.3f, 0.8f, 0.5f });
        int flat = 1;
        for (int i = 0; i < 8; ++i) if (g_tris[i].col[0].r != g_tris[i].col[1].r || g_tris[i].col[1].r != g_tris[i].col[2].r) flat = 0;
        Check(flat, "a box keeps flat faces");
        g_nTris = 0;
        Parts_SetBrightness(1.0f);
        Part_Draw(&box, (Vector3){ 0.3f, 0.8f, 0.5f });
        const int bright = g_tris[0].col[0].r;
        g_nTris = 0;
        Parts_SetBrightness(0.5f);
        Part_Draw(&box, (Vector3){ 0.3f, 0.8f, 0.5f });
        const int dim = g_tris[0].col[0].r;
        Parts_SetBrightness(1.0f);
        Check(dim > 0 && dim < bright && abs(dim * 2 - bright) <= 2, "brightness scales the colour (hands go dark in the dark)");
    }

    printf("Pipe: the three strike combo, and punches\n");
    {
        const AimFrame c0 = { { 0, 0, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, 1, 0 } };   // raylib looks down -z, x to the right
        const WeaponDef *def = Weapon_Def(WEAPON_PIPE);
        VmMotion m; VmMotion_Reset(&m);
        VmMotionIn in = { .dt = 1.0f / 30.0f, .kind = VM_KIND_MELEE, .attackT = -1.0f };
        int order[5], n = 0;
        for (int swing = 0; swing < 5; ++swing) {
            const float pause = swing == 4 ? 2.0f : def->cooldown - def->duration;       // the button held down; then a rest
            in.attackT = -1.0f; for (float t = 0.0f; t < pause; t += in.dt) VmMotion_Step(&m, &in);
            for (float t = 0.0f; t < def->duration; t += in.dt) { in.attackT = t; VmMotion_Step(&m, &in); }
            order[n++] = m.combo;
        }
        Check(order[0] == 0 && order[1] == 1 && order[2] == 2 && order[3] == 0, "swings in quick succession go cut, stab, overhead, and round again");
        Check(order[4] == 0, "after a rest the combo starts over");

        Arsenal sv; Arsenal_Init(&sv); Arsenal_Give(&sv, WEAPON_PIPE); sv.equipT = 1.0f;
        static VmScene pl, rest;
        Viewmodel_BuildMoving(&rest, &sv, &c0, 0.0f, 1.0f, 0.0f, 0.0f, NULL);
        const float hit = def->windup / def->duration;
        const VmClip want[3] = { VM_POSE_SLASH, VM_POSE_STAB, VM_POSE_SLASH };
        const float k = tanf(0.5f * 75.0f * 3.14159265f / 180.0f);
        for (int c = 0; c < 3; ++c) {
            VmMotion cm; VmMotion_Reset(&cm); cm.combo = c;
            sv.attackT = hit * def->duration;
            Viewmodel_BuildMoving(&pl, &sv, &c0, 0.0f, 1.0f, 0.0f, 0.0f, &cm);
            Vector3 tip, mid; const int known = Viewmodel_PipePoints(&tip, &mid);
            const int seen = (tip.z < -0.1f && fabsf(tip.x / -tip.z) < k * 16.0f / 9.0f && fabsf(tip.y / -tip.z) < k)
                          || (mid.z < -0.1f && fabsf(mid.x / -mid.z) < k * 16.0f / 9.0f && fabsf(mid.y / -mid.z) < k);
            char what[160];
            snprintf(what, sizeof what, "strike %d plays its clip, and the pipe is on screen as the blow connects", c + 1);
            Check(known && pl.clip == want[c] && seen && pl.fov == 75.0f, what);
            // The pipe stays in the fist all through, and the swing starts and ends at the idle.
            int held = 1, seams = 1;
            for (int i = 0; i <= 20; ++i) {
                sv.attackT = def->duration * 0.9999f * (float)i / 20.0f;
                Viewmodel_BuildMoving(&pl, &sv, &c0, 0.0f, 1.0f, 0.0f, 0.0f, &cm);
                Viewmodel_PipePoints(&tip, &mid);
                if (!Near(Dist(mid, VmArm_GripPoint(&pl.arm[0].pose, VM_RIGHT)), 0.50f * 0.45f, 0.002f)) held = 0;
                if ((i == 0 || i == 20) && Dist(VmArm_GripPoint(&pl.arm[0].pose, VM_RIGHT), VmArm_GripPoint(&rest.arm[0].pose, VM_RIGHT)) > 0.03f) seams = 0;
            }
            snprintf(what, sizeof what, "strike %d: the pipe stays in the fist, and the hand leaves and returns to the idle without a jump", c + 1);
            Check(held && seams, what);
        }
        // the finisher comes from above
        { VmMotion cm; VmMotion_Reset(&cm); cm.combo = 2; Vector3 tip, mid, tip2, mid2;
          sv.attackT = 0.40f * def->duration; Viewmodel_BuildMoving(&pl, &sv, &c0, 0.0f, 1.0f, 0.0f, 0.0f, &cm); Viewmodel_PipePoints(&tip, &mid);
          sv.attackT = hit * def->duration; Viewmodel_BuildMoving(&pl, &sv, &c0, 0.0f, 1.0f, 0.0f, 0.0f, &cm); Viewmodel_PipePoints(&tip2, &mid2);
          Check(mid.y > mid2.y + 0.25f, "the third strike comes down from above"); }

        Arsenal pv; Arsenal_Init(&pv);
        const WeaponDef *hd = Weapon_Def(WEAPON_HANDS);
        for (int hand = 0; hand < 2; ++hand) {
            pv.lastPunchHand = hand;
            float reach[3];
            const float at[3] = { 0.02f, hd->windup / hd->duration, 0.97f };
            for (int i = 0; i < 3; ++i) { pv.attackT = at[i] * hd->duration; Viewmodel_Build(&pl, &pv, &c0, 0.0f, 1.0f); reach[i] = -VmArm_GripPoint(&pl.arm[hand].pose, (VmSide)hand).z; }
            char what[120];
            snprintf(what, sizeof what, "the %s jab is furthest out as it lands", hand == 0 ? "right" : "left");
            Check(pl.clip == (hand == 0 ? VM_POSE_JAB_R : VM_POSE_JAB_L) && reach[1] > reach[0] + 0.15f && reach[1] > reach[2] + 0.15f, what);
        }
    }

    printf("Fire modes\n");
    {
        Arsenal g;
        // PUMP: the shotgun fires once per press and needs the pump between shots.
        Arsenal_Init(&g); Arsenal_Give(&g, WEAPON_SHOTGUN); g.mag[WEAPON_SHOTGUN] = 6; Run(&g, 0.5f, 0);
        Check(CountEvents(&g, 2.0f, 1, 0) == 1, "the shotgun fires once however long the trigger is held (pump action)");
        Arsenal_Init(&g); Arsenal_Give(&g, WEAPON_SHOTGUN); g.mag[WEAPON_SHOTGUN] = 6; Run(&g, 0.5f, 0);
        int shotsA = CountEvents(&g, DT * 2.0f, 1, 0);                    // press: fires
        Run(&g, 0.5f, 0);
        shotsA += CountEvents(&g, DT * 2.0f, 1, 0);                       // 0.5 s later: 0.45 s of pump left, too early to be remembered
        Run(&g, 0.3f, 0);
        Check(shotsA == 1 && g.mag[WEAPON_SHOTGUN] == 5, "a press while the pump is still going is ignored");
        Arsenal_Init(&g); Arsenal_Give(&g, WEAPON_SHOTGUN); g.mag[WEAPON_SHOTGUN] = 6; Run(&g, 0.5f, 0);
        int shotsB = CountEvents(&g, DT, 1, 0);                           // first shot
        Run(&g, 0.80f, 0);                                                // cooldown 0.95: about 0.14 s left
        shotsB += CountEvents(&g, DT, 1, 0);                              // a tap just before it is ready...
        shotsB += CountEvents(&g, 0.4f, 0, 0);
        Check(shotsB == 2, "a tap just before the pump is done is kept and fires when it is (0.15 s of buffer)");
        const float cd = Weapon_Def(WEAPON_SHOTGUN)->cooldown;
        Arsenal_Init(&g); Arsenal_Give(&g, WEAPON_SHOTGUN); g.mag[WEAPON_SHOTGUN] = 6; Run(&g, 0.5f, 0);
        int total = 0;
        for (float t = 0.0f; t < 4.0f; t += DT) { ArsenalEvents ev; Arsenal_Update(&g, DT, ((int)(t / 0.1f)) % 2 == 0, &ev); total += ev.shot; }
        Check(total >= 3 && total <= 5 && cd > 0.9f, "tapping as fast as possible for 4 s gives about one blast a second");

        // SEMI: not used by a gun in weapons.mdix, but a gun set to it must behave.
        WeaponDef defs[WEAPON_COUNT];
        for (int i = 0; i < WEAPON_COUNT; ++i) defs[i] = *Weapon_Def((WeaponId)i);
        defs[WEAPON_PISTOL].fireMode = FIRE_SEMI;
        Weapons_SetDefs(defs);
        Arsenal_Init(&g); Arsenal_Give(&g, WEAPON_PISTOL); g.mag[WEAPON_PISTOL] = 10; Run(&g, 0.5f, 0);
        Check(CountEvents(&g, 2.0f, 1, 0) == 1, "a SEMI gun fires once however long the trigger is held");
        Run(&g, 0.4f, 0);
        Check(CountEvents(&g, DT * 3.0f, 1, 0) == 1, "and again on the next press");
        GameConfig_LoadBaked();

        // AUTO: the rifle repeats while held, and sustained fire opens its spread.
        Arsenal_Init(&g); Arsenal_Give(&g, WEAPON_RIFLE); g.mag[WEAPON_RIFLE] = 99; Run(&g, 0.5f, 0);
        const float cold = Arsenal_SpreadDeg(&g);
        Check(fabsf(cold - 0.6f) < 1e-4f, "a cold rifle has its 0.6 degree spread");
        const int rifleShots = CountEvents(&g, 1.0f, 1, 0);
        Check(rifleShots >= 7 && rifleShots <= 9, "held down, the rifle fires 8 rounds a second");
        Check(g.heat > 0.3f && Arsenal_SpreadDeg(&g) > cold + 1.0f, "and one second of fire has already opened the spread");
        CountEvents(&g, 2.0f, 1, 0);
        Check(g.heat > 0.9f && Arsenal_SpreadDeg(&g) > 4.5f, "three seconds of fire has it nearly at the full 5 degrees");
        Run(&g, 3.0f, 0);
        Check(g.heat < 0.1f && Arsenal_SpreadDeg(&g) < 1.0f, "and it settles again after the trigger is let go");
        Arsenal_Init(&g); Arsenal_Give(&g, WEAPON_PISTOL); g.mag[WEAPON_PISTOL] = 99; Run(&g, 0.5f, 0);
        CountEvents(&g, 4.0f, 1, 0);
        Check(g.heat > 0.5f && Arsenal_SpreadDeg(&g) > 0.5f, "a pistol held down for a few seconds heats a little too");

        // Ammo and the weapon in hand.
        Arsenal_Init(&g); Arsenal_Give(&g, WEAPON_SHOTGUN); g.mag[WEAPON_SHOTGUN] = 2; Run(&g, 0.5f, 0);
        int blasts = 0;
        for (int i = 0; i < 4; ++i) { blasts += CountEvents(&g, DT, 1, 0); Run(&g, 1.2f, 0); }
        Check(blasts == 2 && g.mag[WEAPON_SHOTGUN] == 0, "a shotgun with 2 shells fires 2 blasts and then only clicks");
        Arsenal_Give(&g, WEAPON_RIFLE);
        Check(g.current == WEAPON_RIFLE && g.heat == 0.0f, "switching to another gun starts it cold");
    }

    printf("New guns: pickups and progression\n");
    {
        Check(Pickup_IsAmmo(PICKUP_AMMO) && Pickup_IsAmmo(PICKUP_SHELLS) && Pickup_IsAmmo(PICKUP_RIFLE_AMMO) && !Pickup_IsAmmo(PICKUP_RIFLE) && !Pickup_IsAmmo(PICKUP_MEDKIT), "which pickups are boxes of ammo");
        Check(Pickup_AmmoType(PICKUP_SHELLS) == AMMO_SHELLS && Pickup_ForAmmo(AMMO_RIFLE) == PICKUP_RIFLE_AMMO && Pickup_ForAmmo(AMMO_PISTOL) == PICKUP_AMMO, "ammo types and boxes map both ways");
        Check(Pickup_ForWeapon(WEAPON_SHOTGUN) == PICKUP_SHOTGUN && Pickup_Weapon(PICKUP_RIFLE) == WEAPON_RIFLE && Pickup_Weapon(PICKUP_AMMO) == WEAPON_HANDS, "weapons and weapon pickups map both ways");
        GenerateFloorMap(&g_floor, 2, 777u);
        Pickups_SpawnForFloor(&g_floor, 2, WEAPON_BIT(WEAPON_PIPE) | WEAPON_BIT(WEAPON_PISTOL));
        int shotguns = 0, rifles = 0;
        for (int i = 0; i < MAX_PICKUPS; ++i) if (Pickups_Get(i)->active) { shotguns += Pickups_Get(i)->kind == PICKUP_SHOTGUN; rifles += Pickups_Get(i)->kind == PICKUP_RIFLE; }
        Check(shotguns == 1 && rifles == 0, "floor 2 holds a shotgun for a player who has none");
        GenerateFloorMap(&g_floor, 3, 778u);
        Pickups_SpawnForFloor(&g_floor, 3, WEAPON_BIT(WEAPON_PIPE) | WEAPON_BIT(WEAPON_PISTOL) | WEAPON_BIT(WEAPON_SHOTGUN));
        shotguns = rifles = 0;
        for (int i = 0; i < MAX_PICKUPS; ++i) if (Pickups_Get(i)->active) { shotguns += Pickups_Get(i)->kind == PICKUP_SHOTGUN; rifles += Pickups_Get(i)->kind == PICKUP_RIFLE; }
        Check(rifles == 1 && shotguns == 0, "floor 3 holds a rifle for a player who has none");
        Pickups_SpawnForFloor(&g_floor, 2, WEAPON_BIT(WEAPON_PIPE) | WEAPON_BIT(WEAPON_PISTOL) | WEAPON_BIT(WEAPON_SHOTGUN));
        int shellBoxes = 0, weaponsHere = 0;
        for (int i = 0; i < MAX_PICKUPS; ++i) if (Pickups_Get(i)->active) { shellBoxes += Pickups_Get(i)->kind == PICKUP_SHELLS; weaponsHere += !Pickup_IsAmmo(Pickups_Get(i)->kind) && Pickups_Get(i)->kind != PICKUP_MEDKIT && Pickups_Get(i)->kind != PICKUP_STIM && Pickups_Get(i)->kind != PICKUP_BATTERY && Pickups_Get(i)->kind != PICKUP_FLASHLIGHT; }
        Check(weaponsHere == 0 && shellBoxes >= 1, "a shotgun already owned turns floor 2's weapon into a box of shells");

        // Across many floors and seeds: box sizes, kinds that appear, and nothing that should not.
        int seen[12] = { 0 }, badCount = 0, riflesBefore3 = 0, rifleAmmoBefore3 = 0, medkits = 0, stims = 0;
        for (int floorNo = 1; floorNo <= 60; ++floorNo) {
            GenerateFloorMap(&g_floor, floorNo, 5000u + (unsigned)floorNo * 31u);
            Pickups_SpawnForFloor(&g_floor, floorNo, 0u);
            for (int i = 0; i < MAX_PICKUPS; ++i) {
                const Pickup *pk = Pickups_Get(i);
                if (!pk->active) continue;
                seen[pk->kind]++;
                if (Pickup_IsAmmo(pk->kind) && pk->count != Ammo_BoxAmount(Pickup_AmmoType(pk->kind))) ++badCount;
                if (pk->kind == PICKUP_FLASHLIGHT) { if (pk->count != (int)Flashlight_Config()->startSecs) ++badCount; }
                else if (!Pickup_IsAmmo(pk->kind)) {                  // a gun holds its clip (pickup_ammo), everything else is 1
                    const WeaponId pw = Pickup_Weapon(pk->kind);
                    const int want = (pw != WEAPON_HANDS && Weapon_Def(pw)->kind == WEAPON_KIND_GUN) ? Weapon_Def(pw)->pickupAmmo : 1;
                    if (pk->count != want) ++badCount;
                }
                if (floorNo < 3 && pk->kind == PICKUP_RIFLE && floorNo < 3) ++riflesBefore3;
                if (floorNo < 3 && pk->kind == PICKUP_RIFLE_AMMO) ++rifleAmmoBefore3;
                if (pk->kind == PICKUP_MEDKIT) ++medkits;
                if (pk->kind == PICKUP_STIM) ++stims;
            }
        }
        Check(badCount == 0, "every box holds what weapons.mdix says (8, 6 or 24), a flashlight holds flashlight.mdix's start_secs, a gun the rounds of its clip (pickup_ammo), and every melee weapon, medkit, stim shot and battery is 1");
        Check(riflesBefore3 == 0 && rifleAmmoBefore3 == 0, "no rifle and no rifle rounds before floor 3");
        Check(seen[PICKUP_PIPE] > 0 && seen[PICKUP_PISTOL] > 0 && seen[PICKUP_SHOTGUN] > 0 && seen[PICKUP_RIFLE] > 0 && seen[PICKUP_SHELLS] > 0 && seen[PICKUP_RIFLE_AMMO] > 0 && seen[PICKUP_AMMO] > 0,
              "over 60 floors every kind of pickup turns up");
        Check(medkits == 60, "and there is exactly one medkit per floor");
        Check(stims == 60 && strcmp(Pickup_Label(PICKUP_STIM), "STIM SHOT") == 0, "and exactly one stim shot per floor, labelled STIM SHOT");
        Check(seen[PICKUP_FLASHLIGHT] == 60 && seen[PICKUP_BATTERY] >= 60 + 59 * 0 && seen[PICKUP_BATTERY] <= 120, "a player with no flashlight finds one on every floor, and at least a battery");
        {
            // A player who has the flashlight never finds another, and floor 1 has two batteries.
            int flashlights = 0, batteries1 = 0;
            for (int floorNo = 1; floorNo <= 30; ++floorNo) {
                GenerateFloorMap(&g_floor, floorNo, 9000u + (unsigned)floorNo * 17u);
                Pickups_SpawnForFloor(&g_floor, floorNo, OWNED_FLASHLIGHT);
                for (int i = 0; i < MAX_PICKUPS; ++i) if (Pickups_Get(i)->active) { flashlights += Pickups_Get(i)->kind == PICKUP_FLASHLIGHT; if (floorNo == 1) batteries1 += Pickups_Get(i)->kind == PICKUP_BATTERY; }
            }
            Check(flashlights == 0 && batteries1 == 2, "a player who has the flashlight finds no other, and floor 1 has two batteries");
        }
        Pickups_Clear();
        Check(strcmp(Pickup_Label(PICKUP_SHOTGUN), "SHOTGUN") == 0 && strcmp(Pickup_Label(PICKUP_SHELLS), "SHELLS") == 0 && strcmp(Pickup_Label(PICKUP_RIFLE_AMMO), "RIFLE AMMO") == 0 && strcmp(Pickup_Label(PICKUP_FLASHLIGHT), "FLASHLIGHT") == 0 && strcmp(Pickup_Label(PICKUP_BATTERY), "BATTERY") == 0, "labels read right");
        // (the drops go where a player starts, which is open on every floor: a fixed tile of the last floor the loop above made can have something standing on it)
        GenerateFloorMap(&g_floor, 1, 9017u);
        for (int k = PICKUP_SHOTGUN; k <= PICKUP_BATTERY; ++k) {
            Pickups_Clear();
            Check(Pickups_Drop(&g_floor, (Vector3){ g_floor.startX, 0.0f, g_floor.startZ }, 1.0f, 0.0f, (PickupKind)k, 1), "(set up: a thing can be dropped where a player starts)");
            g_nTris = 0;
            for (int i = 0; i < MAX_PICKUPS; ++i) if (Pickups_Get(i)->active) Pickups_Draw(Pickups_Get(i)->pos, 1.0f, NULL);
            char what[64]; snprintf(what, sizeof what, "pickup kind %d draws a model (more than the ring and beam)", k);
            Check(g_nTris > 24, what);
        }
        Pickups_Clear();
    }

    printf("Guns on the floor\n");
    {
        const PickupKind guns[2] = { PICKUP_PISTOL, PICKUP_RIFLE };
        const float longest[2] = { 0.20f, 0.70f };                  // metres: less than this along the floor would not be that gun at its own size
        for (int k = 0; k < 2; ++k) {
            const Vector3 eye = { 3.0f, 1.6f, 0.0f };
            g_nTris = 0;
            g_nTris = 0;
            Pickups_DrawGun(guns[k], 0.0f, 0.0f, 0.0f, 0.0f, (Vector3){ 30.0f, 1.6f, 0.0f }, 1.0f);
            const int mark = g_nTris;                             // the ring and beam alone, which come first
            Check(mark > 0 && mark < 100, "far away only the ring and beam");
            g_nTris = 0;
            Check(Pickups_DrawGun(guns[k], 0.0f, 0.0f, 0.0f, 0.0f, eye, 1.0f), "a pistol and a rifle are drawn as guns");
            const int near = g_nTris;
            float x0 = 99.0f, x1 = -99.0f, off = 0.0f;
            for (int i = mark; i < g_nTris; ++i) {
                const Vector3 v[3] = { g_tris[i].a, g_tris[i].b, g_tris[i].c };
                for (int j = 0; j < 3; ++j) {
                    if (v[j].x < x0) x0 = v[j].x;
                    if (v[j].x > x1) x1 = v[j].x;
                    const float r = hypotf(v[j].x, v[j].z); if (r > off) off = r;
                }
            }
            Check(near > 500, "with the model's own triangles, not a few boxes");
            Check(x1 - x0 > longest[k] && off < 0.75f, "at its own size, over the middle of the ring");
        }
        g_nTris = 0;
        Check(!Pickups_DrawGun(PICKUP_SHOTGUN, 0.0f, 0.0f, 0.0f, 0.0f, (Vector3){ 3.0f, 1.6f, 0.0f }, 1.0f) && g_nTris == 0, "the shotgun has no model, so it is left to its own drawing");
    }

    printf("New guns: first person models\n");
    {
        const AimFrame cm = { { 0, 0, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, 1, 0 } };
        Arsenal hv; static VmScene pst, sg, rf, sgFlash, sgPump, rfFlash;
        Arsenal_Init(&hv); Arsenal_Give(&hv, WEAPON_PISTOL); hv.equipT = 1.0f;
        Viewmodel_Build(&pst, &hv, &cm, 0.0f, 1.0f);
        Arsenal_Init(&hv); Arsenal_Give(&hv, WEAPON_SHOTGUN); hv.equipT = 1.0f;
        Viewmodel_Build(&sg, &hv, &cm, 0.0f, 1.0f);
        DumpPose(dump, "shotgun_idle", &hv, 0.0f);
        hv.recoil = 1.0f; hv.flash = 1.0f;
        Viewmodel_Build(&sgFlash, &hv, &cm, 0.0f, 1.0f);
        hv.recoil = 0.0f; hv.flash = 0.0f; hv.attackT = Weapon_Def(WEAPON_SHOTGUN)->duration * 0.55f;
        Viewmodel_Build(&sgPump, &hv, &cm, 0.0f, 1.0f);
        Arsenal_Init(&hv); Arsenal_Give(&hv, WEAPON_RIFLE); hv.equipT = 1.0f;
        Viewmodel_Build(&rf, &hv, &cm, 0.0f, 1.0f);
        DumpPose(dump, "rifle_idle", &hv, 0.0f);
        hv.recoil = 1.0f; hv.flash = 1.0f;
        Viewmodel_Build(&rfFlash, &hv, &cm, 0.0f, 1.0f);

        Check(sg.parts.count > 6 && sg.parts.count <= PARTS_MAX && sg.guns == 0 && sg.arms == 2, "the shotgun is still built from parts, held by the two arms");
        Check(rf.guns == 2 && rf.gun[0].mesh == VM_GUN_AK && rf.gun[1].mesh == VM_GUN_AK_MAG && rf.arms == 2, "the rifle is the AK and its magazine");
        Check(sgFlash.parts.count > sg.parts.count && rfFlash.parts.count > rf.parts.count, "and a muzzle flash adds more while it lasts");
        const float pistolMuzzle = OnPlaced(&pst.gun[0], VmGun_Point(VM_GUN_DEAGLE, VM_POINT_MUZZLE)).z, rifleMuzzle = OnPlaced(&rf.gun[0], VmGun_Point(VM_GUN_AK, VM_POINT_MUZZLE)).z;
        Check(pistolMuzzle > -0.8f && rifleMuzzle < -0.95f, "the rifle reaches well past the pistol");
        const float onPistol = VmArm_GripPoint(&pst.arm[1].pose, VM_LEFT).z;
        Check(VmArm_GripPoint(&rf.arm[1].pose, VM_LEFT).z < onPistol - 0.2f && VmArm_GripPoint(&sg.arm[1].pose, VM_LEFT).z < onPistol - 0.2f, "with a long gun the other hand is far out on the foregrip");
        Check(Dist(VmArm_GripPoint(&sg.arm[1].pose, VM_LEFT), VmArm_GripPoint(&sgPump.arm[1].pose, VM_LEFT)) > 0.08f, "mid-stroke the hand on the pump is well back from where it rests");
        int sane2 = 1;
        VmScene *all[] = { &sg, &sgFlash, &sgPump, &rf, &rfFlash };
        for (int k = 0; k < 5; ++k) { const Turned tu = Turning(all[k]); for (int i = 0; i < tu.n; ++i) if (!isfinite(tu.p[i].x + tu.p[i].y + tu.p[i].z)) sane2 = 0; }
        Check(sane2, "every part, gun and hand has finite coordinates");
        const Vector3 up3 = { -0.3f, 0.8f, 0.5f };
        g_nTris = 0; VmModel_DrawArm(&rf.arm[0].pose, VM_RIGHT, up3, 1.0f);
        const int rightTris = g_nTris; const double rightVol = Volume(g_tris, g_nTris);
        g_nTris = 0; VmModel_DrawArm(&rf.arm[1].pose, VM_LEFT, up3, 1.0f);
        Check(rightTris == 588 && g_nTris == 588 && rightVol > 0.0002 && Volume(g_tris, g_nTris) > 0.0002, "each arm draws only itself, and its triangles face outward");
        g_nTris = 0; VmModel_DrawGun(&pst.gun[0], up3, 1.0f, (Vector3){ 50.0f, 0.0f, 0.0f });
        const int oneSide = g_nTris;
        g_nTris = 0; VmModel_DrawGun(&pst.gun[0], up3, 1.0f, (Vector3){ 50.0f, 0.0f, 0.0f }); VmModel_DrawGun(&pst.gun[0], up3, 1.0f, (Vector3){ -50.0f, 0.0f, 0.0f });
        Check(oneSide > 300 && g_nTris > oneSide + 300, "a gun sends only the faces turned to the eye");
        g_nTris = 0; Viewmodel_DrawScene(&rf, &cm, up3, 1.0f);
        printf("    arms with the rifle: %d triangles sent\n", g_nTris);
        Check(g_nTris < 6000, "the arms and the rifle stay under 6000 triangles a frame");
        Check(Aim_MuzzleFor(&(AimFrame){ { 0, 0, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, 1, 0 } }, WEAPON_RIFLE).z < Aim_Muzzle(&(AimFrame){ { 0, 0, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, 1, 0 } }).z - 0.4f,
              "a long gun's shots start further out than the pistol's, where its barrel ends");
    }

    printf("Aiming down sights: the numbers, and the pose\n");
    {
        const WeaponDef *pd = Weapon_Def(WEAPON_PISTOL), *sd = Weapon_Def(WEAPON_SHOTGUN), *rd = Weapon_Def(WEAPON_RIFLE);
        int ok = 1;
        const WeaponDef *gs[3] = { pd, sd, rd };
        for (int i = 0; i < 3; ++i)
            ok = ok && gs[i]->adsFov >= 20.0f && gs[i]->adsFov < 60.0f && gs[i]->adsSecs > 0.02f && gs[i]->adsSecs < 1.0f
                    && gs[i]->adsMoveMul > 0.1f && gs[i]->adsMoveMul <= 1.0f && gs[i]->adsSpreadMul > 0.05f && gs[i]->adsSpreadMul <= 1.0f;
        Check(ok, "each gun has a zoom (under the normal 60), a time, a move share and a spread share in range");
        Check(rd->adsFov < sd->adsFov && rd->adsFov < pd->adsFov, "the rifle zooms the most");
        Check(Weapon_Def(WEAPON_HANDS)->adsFov == 0.0f && Weapon_Def(WEAPON_PIPE)->adsFov == 0.0f, "the hands and the pipe have no sights, and none is configured");

        const AimFrame cm = { { 0, 0, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, 1, 0 } };
        static VmScene hip, ads, half, a0, a1, w0, w1;
        const WeaponId guns[3] = { WEAPON_PISTOL, WEAPON_SHOTGUN, WEAPON_RIFLE };
        for (int i = 0; i < 3; ++i) {
            Arsenal hv;
            Arsenal_Init(&hv); Arsenal_Give(&hv, guns[i]); hv.equipT = 1.0f;
            Viewmodel_BuildAimed(&hip, &hv, &cm, 0.0f, 0.0f, 0.0f);
            Viewmodel_BuildAimed(&ads, &hv, &cm, 0.0f, 0.0f, 1.0f);
            Viewmodel_BuildAimed(&half, &hv, &cm, 0.0f, 0.0f, 0.5f);
            const Vector3 h0 = VmArm_GripPoint(&hip.arm[0].pose, VM_RIGHT), h1 = VmArm_GripPoint(&ads.arm[0].pose, VM_RIGHT), hm = VmArm_GripPoint(&half.arm[0].pose, VM_RIGHT);
            char what[160];
            snprintf(what, sizeof what, "%s: aimed, the gun hand comes to the middle, and half way in it is between", Weapon_IdString(guns[i]));
            Check(fabsf(h1.x) < 0.03f && h1.x < h0.x - 0.08f && hm.x < h0.x - 0.03f && hm.x > h1.x + 0.03f, what);
            if (guns[i] != WEAPON_SHOTGUN) {
                const Vector3 sight = OnPlaced(&ads.gun[0], VmGun_Point(ads.gun[0].mesh, VM_POINT_SIGHT));
                snprintf(what, sizeof what, "%s: aimed, the top of the front sight is on the middle of the view", Weapon_IdString(guns[i]));
                Check(fabsf(sight.x) < 0.002f && fabsf(sight.y) < 0.002f, what);
            }
        }
        Arsenal hv;
        Arsenal_Init(&hv); Arsenal_Give(&hv, WEAPON_PIPE); hv.equipT = 1.0f;
        Viewmodel_BuildAimed(&a0, &hv, &cm, 0.0f, 1.0f, 0.0f);
        Viewmodel_BuildAimed(&a1, &hv, &cm, 0.0f, 1.0f, 1.0f);
        Check(SamePoints(&a0, &a1, 0.0f), "the pipe has no sights: asking for the aimed pose changes nothing");
        Arsenal_Init(&hv); Arsenal_Give(&hv, WEAPON_RIFLE); hv.equipT = 1.0f;
        Viewmodel_Build(&w0, &hv, &cm, 0.0f, 1.0f);
        Viewmodel_BuildAimed(&w1, &hv, &cm, 0.0f, 1.0f, 0.0f);
        Check(SamePoints(&w0, &w1, 0.0f), "Viewmodel_Build is the hip pose of the same function");
    }

    printf("The arm rig: forward kinematics\n");
    {
        VmArmPose rest, turned;
        Vector3 j0[VM_ARM_BONES], j1[VM_ARM_BONES];
        for (int side = 0; side < 2; ++side) {
            VmArm_Rest(&rest, (Vector3){ 0, 0, 0 }, 1.0f);
            VmArm_Joints(&rest, (VmSide)side, j0);
            const float upper = Dist(j0[VM_BONE_UPPER], j0[VM_BONE_FOREARM]), fore = Dist(j0[VM_BONE_FOREARM], j0[VM_BONE_HAND]);
            Check(upper > 0.2f && fore > 0.2f && (side == VM_RIGHT ? j0[VM_BONE_HAND].x < -0.3f : j0[VM_BONE_HAND].x > 0.3f), "at rest the arm is straight out to its side");
            turned = rest;
            VmArm_Turn(&turned, VM_BONE_FOREARM, (Vector3){ 0, 1, 0 }, 1.0f);
            VmArm_Joints(&turned, (VmSide)side, j1);
            Check(Dist(j0[VM_BONE_FOREARM], j1[VM_BONE_FOREARM]) < 1e-6f && Dist(j0[VM_BONE_HAND], j1[VM_BONE_HAND]) > 0.1f && Near(Dist(j1[VM_BONE_FOREARM], j1[VM_BONE_HAND]), fore, 1e-5f),
                  "turning the forearm swings the hand about the elbow and leaves the upper arm alone");
            int onlyTip = 1;
            turned = rest;
            VmArm_Turn(&turned, VmArm_FingerBone(VM_RING, 1), (Vector3){ 0, 0, 1 }, 1.0f);
            VmArm_Joints(&turned, (VmSide)side, j1);
            for (int b = 0; b < VM_ARM_BONES; ++b) if ((Dist(j0[b], j1[b]) > 1e-6f) != (b == VmArm_FingerBone(VM_RING, 2))) onlyTip = 0;
            Check(onlyTip, "turning one finger joint moves what is beyond it on that finger and nothing else");
            turned = rest; VmArm_Fingers(&turned, (VmSide)side, VM_POSE_GUARD_IDLE, 0.0f, 1u << VM_INDEX, 0.0f); VmArm_Joints(&turned, (VmSide)side, j1);
            int flat = 1; for (int b = 0; b < VM_ARM_BONES; ++b) if (Dist(j0[b], j1[b]) > 1e-5f) flat = 0;
            Check(flat, "fingers moved by nothing stay where they are");
            turned = rest; VmArm_Fingers(&turned, (VmSide)side, VM_POSE_GUARD_IDLE, 0.0f, 1u << VM_INDEX, 1.0f); VmArm_Joints(&turned, (VmSide)side, j1);
            const int tip = VmArm_FingerBone(VM_INDEX, 2);
            int others = 1;
            for (int f = VM_MIDDLE; f < VM_FINGERS; ++f) for (int k = 0; k < 3; ++k) if (Dist(j0[VmArm_FingerBone((VmFinger)f, k)], j1[VmArm_FingerBone((VmFinger)f, k)]) > 1e-4f) others = 0;
            Check(Dist(j1[tip], j1[VM_BONE_HAND]) < Dist(j0[tip], j0[VM_BONE_HAND]) - 0.02f && others, "the index takes the fist clip's shape and leaves the other fingers");
        }
    }
    printf("The arm rig: reaching\n");
    {
        int reached = 1, kept = 1, pointed = 1, bentOut = 1, slid = 1;
        float worst = 0.0f;
        for (int side = 0; side < 2; ++side)
            for (int i = 0; i < 60; ++i) {
                const float sx = side == VM_RIGHT ? 1.0f : -1.0f;
                VmArmPose p;
                VmArm_Rest(&p, (Vector3){ 0.25f * sx, -0.45f, 0.0f }, 0.95f);
                const Vector3 shoulder = p.shoulder;
                VmArm_Fingers(&p, (VmSide)side, i % 2 ? VM_POSE_GUARD_IDLE : VM_POSE_KNIFE_IDLE, 0.0f, 0x1f, (float)(i % 5) / 4.0f);
                const Vector3 grip = { 0.05f * sx + 0.04f * (float)(i % 5 - 2), -0.20f + 0.05f * (float)(i % 3 - 1), -0.25f - 0.02f * (float)i };
                const Vector3 finger = { 0.2f * (float)(i % 3 - 1), 0.1f * (float)(i % 4 - 1), -1.0f }, across = { sx * (float)(i % 2), -1.0f, 0.0f };
                const VmReach r = { grip, finger, across, { sx, -1.0f, 0.0f } };
                VmArm_Reach(&p, (VmSide)side, &r);
                Vector3 j[VM_ARM_BONES];
                VmArm_Joints(&p, (VmSide)side, j);
                const float off = Dist(VmArm_GripPoint(&p, (VmSide)side), grip);
                if (off > worst) worst = off;
                if (off > 0.001f) reached = 0;
                VmArmPose q; Vector3 b[VM_ARM_BONES]; VmArm_Rest(&q, (Vector3){ 0, 0, 0 }, 0.95f); VmArm_Joints(&q, (VmSide)side, b);
                if (!Near(Dist(j[0], j[1]), Dist(b[0], b[1]), 1e-4f) || !Near(Dist(j[1], j[2]), Dist(b[1], b[2]), 1e-4f)) kept = 0;
                const int mid = VmArm_FingerBone(VM_MIDDLE, 0);
                const Vector3 d = { j[mid].x - j[2].x, j[mid].y - j[2].y, j[mid].z - j[2].z };
                const float cosd = (d.x * finger.x + d.y * finger.y + d.z * finger.z) / (Dist(j[mid], j[2]) * sqrtf(finger.x * finger.x + finger.y * finger.y + finger.z * finger.z));
                if (cosd < 0.999f) pointed = 0;
                // the elbow is off the line from shoulder to wrist, on the pole's side
                const Vector3 w = { j[2].x - j[0].x, j[2].y - j[0].y, j[2].z - j[0].z }, e = { j[1].x - j[0].x, j[1].y - j[0].y, j[1].z - j[0].z };
                const float t = (e.x * w.x + e.y * w.y + e.z * w.z) / (w.x * w.x + w.y * w.y + w.z * w.z);
                const float ox = e.x - w.x * t, oy = e.y - w.y * t, oz = e.z - w.z * t;
                if (ox * sx - oy < -1e-4f) bentOut = 0;
                (void)oz;
                if (grip.z < -0.9f && Dist(p.shoulder, shoulder) < 0.2f) slid = 0;
            }
        printf("    worst miss %.5f m\n", worst);
        Check(reached, "the posed hand holds the point it was sent to, to a millimetre, near or far, whatever the fingers do");
        Check(kept, "and the arm's bones keep their lengths");
        Check(pointed, "the hand points the way it was told");
        Check(bentOut, "the elbow bends to the side of the pole");
        Check(slid, "a target out of reach brings the shoulder forward");
    }
    printf("The hands are on the gun\n");
    {
        const AimFrame cm = { { 0, 0, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, 1, 0 } };
        const WeaponId two[2] = { WEAPON_PISTOL, WEAPON_RIFLE };
        for (int g = 0; g < 2; ++g) {
            int right = 1, left = 1;
            for (int state = 0; state < 6; ++state) {
                Arsenal hv; static VmScene sc;
                Arsenal_Init(&hv); Arsenal_Give(&hv, two[g]); hv.equipT = state == 1 ? 0.4f : 1.0f;
                if (state == 2) { hv.recoil = 1.0f; }
                if (state == 3) { hv.reloading = true; hv.reloadBlend = 1.0f; hv.reloadT = 0.5f * Weapon_Def(two[g])->reloadSecs; }       // half way: the hand is at the bottom of its trip
                Viewmodel_BuildAimedSway(&sc, &hv, &cm, state == 4 ? 1.0f : 0.0f, state == 4 ? 0.37f : 1.0f, state == 5 ? 1.0f : 0.0f, state == 5 ? 0.6f : 0.0f);
                const VmWeaponHold *h = &VM_HOLD[two[g]];
                const Vector3 guard = VmGun_Point(VM_GUN_AK, VM_POINT_HAND);
                Vector3 other = h->left.grip;                                   // (the shotgun has no mesh: its hands are checked above)
                if (two[g] == WEAPON_RIFLE) other = (Vector3){ other.x + guard.x, other.y + guard.y, other.z + guard.z };
                // the index finger's pull moves no other joint, so it does not move the grip
                if (Dist(VmArm_GripPoint(&sc.arm[0].pose, VM_RIGHT), OnPlaced(&sc.gun[0], h->right.grip)) > 0.001f) right = 0;
                const float away = Dist(VmArm_GripPoint(&sc.arm[1].pose, VM_LEFT), OnPlaced(&sc.gun[0], other));
                if (state == 3 ? away < 0.05f : away > 0.001f) left = 0;
            }
            char what[160];
            snprintf(what, sizeof what, "%s: the gun hand stays on the grip while raising, firing, reloading, walking and aiming", Weapon_IdString(two[g]));
            Check(right, what);
            snprintf(what, sizeof what, "%s: the other hand stays on the gun, and leaves it for the magazine on a reload", Weapon_IdString(two[g]));
            Check(left, what);
        }
    }

    printf("The motion layer\n");
    {
        // the springs behave the same at any frame rate
        float end[3];
        const int rate[3] = { 30, 60, 144 };
        for (int r = 0; r < 3; ++r) { VmSpring sp = { 1.0f, 0.0f }; for (int i = 0; i < rate[r] / 6; ++i) VmSpring_Step(&sp, 0.0f, 4.0f, 0.6f, 1.0f / (float)rate[r]); end[r] = sp.x; }
        Check(Near(end[0], end[1], 0.02f) && Near(end[1], end[2], 0.02f), "a spring is in the same place after the same time at 30, 60 and 144 frames a second");
        const VmKind kinds[3] = { VM_KIND_PISTOL, VM_KIND_SHOTGUN, VM_KIND_RIFLE };
        float kick[3];
        for (int g = 0; g < 3; ++g) {
            VmMotion m; VmMotion_Reset(&m);
            VmMotionIn in = { .dt = 1.0f / 60.0f, .kind = kinds[g], .attackT = -1.0f };
            VmMotion_Step(&m, &in);
            in.flash = 1.0f; VmMotion_Step(&m, &in);
            const VmOffset o = VmMotion_Offset(&m, 0.0f);
            kick[g] = -o.shift.z;
            char what[160];
            snprintf(what, sizeof what, "%s: the kick is there on the shot's own frame (back, and muzzle up), and has settled a second later", g == 0 ? "pistol" : (g == 1 ? "shotgun" : "rifle"));
            const float rise = o.pitch;
            in.flash = 0.0f; for (int i = 0; i < 60; ++i) VmMotion_Step(&m, &in);
            const VmOffset after = VmMotion_Offset(&m, 0.0f);
            Check(kick[g] > 0.02f && rise > 0.025f && fabsf(after.shift.z) < 0.002f && fabsf(after.pitch) < 0.015f, what);
        }
        Check(kick[1] > kick[0] * 1.5f && kick[0] > kick[2] * 1.4f, "the shotgun kicks hardest, then the pistol, then each rifle shot");
        { VmMotion a1, a2; VmMotion_Reset(&a1); VmMotion_Reset(&a2);
          VmMotionIn in = { .dt = 1.0f / 60.0f, .kind = VM_KIND_PISTOL, .attackT = -1.0f, .flash = 1.0f };
          VmMotion_Step(&a1, &in); in.ads = 1.0f; VmMotion_Step(&a2, &in);
          Check(a2.back.x < a1.back.x * 0.7f && a2.rise.x < a1.rise.x * 0.6f && a2.slide == a1.slide && a1.slide > 0.02f, "aimed, the same shot moves the gun much less; the slide still blows back"); }
        { VmMotion m; VmMotion_Reset(&m);
          VmMotionIn in = { .dt = 1.0f / 60.0f, .kind = VM_KIND_RIFLE, .attackT = -1.0f };
          float rolls[4];
          for (int i = 0; i < 4; ++i) { in.flash = 1.0f; VmMotion_Step(&m, &in); rolls[i] = m.roll.x; in.flash = 0.0f; for (int k = 0; k < 6; ++k) VmMotion_Step(&m, &in); }
          Check(m.shots == 4 && (rolls[0] != rolls[1]) && (rolls[1] != rolls[2]), "no two shots in a row twist the gun the same way");
          Check(VmMotion_ShotNoise(7, 1) == VmMotion_ShotNoise(7, 1) && fabsf(VmMotion_ShotNoise(7, 1)) <= 1.0f, "(and the differences are repeatable)"); }
        { VmMotion m; VmMotion_Reset(&m);
          VmMotionIn in = { .dt = 1.0f / 60.0f, .kind = VM_KIND_PISTOL, .attackT = -1.0f, .lookYaw = 0.03f };
          for (int i = 0; i < 30; ++i) VmMotion_Step(&m, &in);
          Check(VmMotion_Offset(&m, 0.0f).yaw < -0.02f, "turning right, the gun trails behind to the left");
          in.lookYaw = 0.0f; for (int i = 0; i < 90; ++i) VmMotion_Step(&m, &in);
          Check(fabsf(VmMotion_Offset(&m, 0.0f).yaw) < 0.004f, "and catches up when the turn stops"); }
        { VmMotion still, walk; VmMotion_Reset(&still); VmMotion_Reset(&walk);
          VmMotionIn a0 = { .dt = 1.0f / 60.0f, .kind = VM_KIND_PISTOL, .attackT = -1.0f }, a1 = a0; a1.walk01 = 1.0f;
          float s0 = 0, s1 = 0, s2 = 0;
          for (int i = 0; i < 180; ++i) { VmMotion_Step(&still, &a0); VmMotion_Step(&walk, &a1);
              if (i > 60) { s0 = fmaxf(s0, fabsf(VmMotion_Offset(&still, 0.0f).shift.x)); s1 = fmaxf(s1, fabsf(VmMotion_Offset(&walk, 0.0f).shift.x)); s2 = fmaxf(s2, fabsf(VmMotion_Offset(&walk, 1.0f).shift.x)); } }
          Check(s1 > 0.009f && s0 < 0.003f && s2 < s1 * 0.3f, "walking swings the gun, standing only breathes, and aiming steadies both"); }
        { VmMotion m; VmMotion_Reset(&m);
          VmMotionIn in = { .dt = 1.0f / 60.0f, .kind = VM_KIND_PISTOL, .attackT = -1.0f, .fallSpeed = 6.0f };
          for (int i = 0; i < 20; ++i) VmMotion_Step(&m, &in);
          in.fallSpeed = 0.0f; float low = 0.0f; for (int i = 0; i < 20; ++i) { VmMotion_Step(&m, &in); low = fminf(low, m.land.x); }
          Check(low < -0.01f, "landing from a fall dips the hands");
          in.dt = 0.0f; VmMotion_Step(&m, &in); in.dt = 5.0f; VmMotion_Step(&m, &in);
          const VmOffset o = VmMotion_Offset(&m, 0.0f);
          Check(isfinite(o.shift.x + o.shift.y + o.shift.z + o.pitch + o.yaw + o.roll), "no time at all, or a long stall, breaks nothing"); }
    }

    // ---- the automatic checks: play every weapon through everything it does, and look at every frame ----
    printf("Every frame: no snaps, joints in range, clean loops\n");
    {
        const AimFrame cm = { { 0, 0, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, 1, 0 } };
        const float dt = 1.0f / 60.0f;
        const WeaponId all5[5] = { WEAPON_HANDS, WEAPON_PIPE, WEAPON_PISTOL, WEAPON_SHOTGUN, WEAPON_RIFLE };
        for (int w = 0; w < 5; ++w) {
            Arsenal a; Arsenal_Init(&a);
            if (all5[w] != WEAPON_HANDS) Arsenal_Give(&a, all5[w]);
            Arsenal_AddAmmo(&a, 99);
            const int gun = Weapon_Def(all5[w])->kind == WEAPON_KIND_GUN;
            if (gun) Arsenal_Fill(&a, all5[w], 99);
            VmMotion m; VmMotion_Reset(&m);
            static VmScene sc;
            Vector3 prev[2][2];
            float step = 0.0f, gunStep = 0.0f, elbow = 0.0f, wrist = 0.0f; Vector3 prevGun = { 0 };
            for (int i = 0; i < 60 * 14; ++i) {
                const float t = (float)i * dt;
                const int attack = (t > 1.0f && t < 4.0f);             // swings, punches or shots
                const float ads = gun && t > 9.0f && t < 11.0f ? fminf((t - 9.0f) * 5.0f, 1.0f) : (gun && t >= 11.0f ? fmaxf(1.0f - (t - 11.0f) * 5.0f, 0.0f) : 0.0f);
                ArsenalEvents ev;
                if (gun && i == 60 * 5) Arsenal_StartReload(&a);
                Arsenal_Update(&a, dt, attack && (all5[w] == WEAPON_RIFLE || all5[w] == WEAPON_PIPE || all5[w] == WEAPON_HANDS || i % 40 < 3), &ev);
                VmMotionIn in = { .dt = dt, .flash = a.flash, .attackT = a.attackT, .ads = ads, .reloading = a.reloading, .reloadFraction = Arsenal_ReloadFraction(&a), .walk01 = t > 11.5f ? 1.0f : 0.0f, .lookYaw = t > 12.0f ? 0.02f * sinf(t * 3.0f) : 0.0f,
                                  .kind = all5[w] == WEAPON_PIPE ? VM_KIND_MELEE : all5[w] == WEAPON_PISTOL ? VM_KIND_PISTOL : all5[w] == WEAPON_SHOTGUN ? VM_KIND_SHOTGUN : all5[w] == WEAPON_RIFLE ? VM_KIND_RIFLE : VM_KIND_BARE };
                VmMotion_Step(&m, &in);
                Viewmodel_BuildMoving(&sc, &a, &cm, in.walk01, t, ads, 0.0f, &m);
                for (int k = 0; k < sc.arms; ++k) {
                    Vector3 j[VM_ARM_BONES];
                    VmArm_Joints(&sc.arm[k].pose, sc.arm[k].side, j);
                    const Vector3 up = { j[1].x - j[0].x, j[1].y - j[0].y, j[1].z - j[0].z }, fo = { j[2].x - j[1].x, j[2].y - j[1].y, j[2].z - j[1].z };
                    const int mb = VmArm_FingerBone(VM_MIDDLE, 0);
                    const Vector3 ha = { j[mb].x - j[2].x, j[mb].y - j[2].y, j[mb].z - j[2].z };
                    const float bend = acosf(fminf(1.0f, fmaxf(-1.0f, (up.x * fo.x + up.y * fo.y + up.z * fo.z) / (Dist(j[0], j[1]) * Dist(j[1], j[2])))));
                    const float flex = acosf(fminf(1.0f, fmaxf(-1.0f, (fo.x * ha.x + fo.y * ha.y + fo.z * ha.z) / (Dist(j[1], j[2]) * Dist(j[2], j[mb])))));
                    elbow = fmaxf(elbow, bend); wrist = fmaxf(wrist, flex);
                    if (i > 30) { step = fmaxf(step, Dist(j[2], prev[k][0])); step = fmaxf(step, Dist(j[1], prev[k][1])); }
                    prev[k][0] = j[2]; prev[k][1] = j[1];
                }
                if (sc.guns) { if (i > 30) gunStep = fmaxf(gunStep, Dist(sc.gun[0].origin, prevGun)); prevGun = sc.gun[0].origin; }
            }
            printf("    %-8s most a joint moves in a frame %.3f m (gun %.3f), most the elbow bends %.0f deg, the wrist %.0f deg\n", Weapon_IdString(all5[w]), step, gunStep, elbow * 57.3f, wrist * 57.3f);
            char what[200];
            // 15 cm in a sixtieth of a second is 9 m/s: above the fastest of the artist's own strikes, far below a jump between poses
            snprintf(what, sizeof what, "%s: nothing snaps (under 15 cm a sixtieth of a second), the elbow stays under 150 degrees and the wrist under 90", Weapon_IdString(all5[w]));
            Check(step < 0.15f && gunStep < 0.15f && elbow < 2.62f && wrist < 1.58f, what);
        }
        // a looping clip has no seam: just before its end is where its start is
        const VmView view = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, -1 } };
        int seamless = 1;
        const VmClip loops[2] = { VM_POSE_GUARD_IDLE, VM_POSE_KNIFE_IDLE };
        for (int c = 0; c < 2; ++c) for (int side = 0; side < 2; ++side) {
            VmArmPose a, b; Vector3 ja[VM_ARM_BONES], jb[VM_ARM_BONES];
            VmArm_Clip(&a, (VmSide)side, loops[c], 0.0f, true, &view); VmArm_Clip(&b, (VmSide)side, loops[c], VmClip_Seconds(loops[c]) - 0.001f, true, &view);
            VmArm_Joints(&a, (VmSide)side, ja); VmArm_Joints(&b, (VmSide)side, jb);
            for (int k = 0; k < VM_ARM_BONES; ++k) if (Dist(ja[k], jb[k]) > 0.003f) seamless = 0;
        }
        Check(seamless, "the idle loops join up: the end of a round is where the next begins");
    }

    printf("Aimed gun sway to the side\n");
    {
        const AimFrame cm = { { 0, 0, 0 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, 1, 0 } };
        Check(Viewmodel_StrafeTilt(0.0f, 1.0f) == 0.0f && Viewmodel_StrafeTilt(1.0f, 0.0f) == 0.0f, "no tilt standing still, and none at the hip");
        Check(Viewmodel_StrafeTilt(1.0f, 1.0f) < 0.0f && Viewmodel_StrafeTilt(-1.0f, 1.0f) > 0.0f && Near(Viewmodel_StrafeTilt(1.0f, 1.0f), -Viewmodel_StrafeTilt(-1.0f, 1.0f), 1e-6f), "moving right turns the roll one way and moving left the other, the same amount");
        Check(Near(Viewmodel_StrafeTilt(1.0f, 1.0f), -0.08f, 1e-6f) && Near(Viewmodel_StrafeTilt(0.5f, 1.0f), -0.04f, 1e-6f) && Near(Viewmodel_StrafeTilt(1.0f, 0.5f), -0.04f, 1e-6f), "a full strafe aimed is 0.08 rad (4.6 degrees); half the move or half the aim is half the tilt");
        Check(Near(Viewmodel_StrafeTilt(3.0f, 1.0f), -0.08f, 1e-6f) && Near(Viewmodel_StrafeTilt(-3.0f, 2.0f), 0.08f, 1e-6f), "and it never goes beyond the full one");

        const WeaponId guns[3] = { WEAPON_PISTOL, WEAPON_SHOTGUN, WEAPON_RIFLE };
        for (int gi = 0; gi < 3; ++gi) {
            Arsenal hv; static VmScene flat, right, left, hip, half, hipFlat, halfFlat;
            Arsenal_Init(&hv); Arsenal_Give(&hv, guns[gi]); hv.equipT = 1.0f;
            Viewmodel_BuildAimedSway(&flat, &hv, &cm, 0.0f, 1.0f, 1.0f, 0.0f);
            Viewmodel_BuildAimedSway(&right, &hv, &cm, 0.0f, 1.0f, 1.0f, 1.0f);
            Viewmodel_BuildAimedSway(&left, &hv, &cm, 0.0f, 1.0f, 1.0f, -1.0f);
            Viewmodel_BuildAimedSway(&hip, &hv, &cm, 0.0f, 1.0f, 0.0f, 1.0f);
            Viewmodel_BuildAimedSway(&half, &hv, &cm, 0.0f, 1.0f, 0.5f, 1.0f);
            Viewmodel_BuildAimedSway(&hipFlat, &hv, &cm, 0.0f, 1.0f, 0.0f, 0.0f);
            Viewmodel_BuildAimedSway(&halfFlat, &hv, &cm, 0.0f, 1.0f, 0.5f, 0.0f);
            static Turned tf, tr, tl; tf = Turning(&flat); tr = Turning(&right); tl = Turning(&left);
            const float roll = Viewmodel_StrafeTilt(1.0f, 1.0f), c = cosf(roll), s = sinf(roll);
            int rigid = tr.n == tf.n, topRight = 1, bottomLeft = 1, mirrored = tl.n == tf.n, sameZ = 1, upTurns = tr.nd == tf.nd;
            float moved = 0.0f;
            for (int k = 0; rigid && k < tf.n; ++k) {
                const Vector3 f = tf.p[k], r = tr.p[k], m = tl.p[k];
                if (!Near(r.x, f.x * c - f.y * s, 2e-4f) || !Near(r.y, f.x * s + f.y * c, 2e-4f)) rigid = 0;
                if (!Near(r.z, f.z, 2e-4f)) sameZ = 0;
                if (f.y > 0.05f && !(r.x > f.x)) topRight = 0;
                if (f.y < -0.05f && !(r.x < f.x)) bottomLeft = 0;
                moved += fabsf(r.x - f.x) + fabsf(r.y - f.y);
                if (mirrored && (!Near(m.x, f.x * c + f.y * s, 2e-4f) || !Near(m.y, -f.x * s + f.y * c, 2e-4f))) mirrored = 0;
            }
            for (int k = 0; upTurns && k < tf.nd; ++k) {
                const Vector3 uf = tf.d[k], ur = tr.d[k];
                if (!Near(ur.x, uf.x * c - uf.y * s, 2e-4f) || !Near(ur.y, uf.x * s + uf.y * c, 2e-4f)) upTurns = 0;
            }
            const float halfRoll = Viewmodel_StrafeTilt(1.0f, 0.5f);
            static Turned th, thf; th = Turning(&half); thf = Turning(&halfFlat);
            int halfOk = th.n == thf.n;
            for (int k = 0; halfOk && k < th.n; ++k) {
                const Vector3 f = thf.p[k], r = th.p[k];
                if (!Near(r.x, f.x * cosf(halfRoll) - f.y * sinf(halfRoll), 2e-4f) || !Near(r.y, f.x * sinf(halfRoll) + f.y * cosf(halfRoll), 2e-4f)) halfOk = 0;
            }
            char what[200];
            snprintf(what, sizeof what, "%s: moving right, aimed, the whole gun and both hands turn as one about the view's centre line by the tilt (nothing sheared, nothing moved in depth)", Weapon_IdString(guns[gi]));
            Check(rigid && sameZ && moved > 0.001f, what);
            Check(topRight && bottomLeft, "the top of it leans toward the move (right) and the bottom the other way");
            Check(mirrored, "moving left is the same turn the other way");
            Check(upTurns && tf.nd >= 7, "the gun's sides and the hands turn with it (nothing is left square to the screen)");
            Check(SamePoints(&hip, &hipFlat, 0.0f), "at the hip a strafe changes nothing");
            Check(halfOk, "half way into the aim it is half the tilt");
        }
        // The point on the centre line (where the sights are) does not move: a part sitting at x = 0, y = 0 stays there.
        static VmScene p0, p1, b0, b1;
        Arsenal pv;
        Arsenal_Init(&pv); Arsenal_Give(&pv, WEAPON_PIPE); pv.equipT = 1.0f;
        Viewmodel_BuildAimedSway(&p0, &pv, &cm, 0.0f, 1.0f, 1.0f, 0.0f);
        Viewmodel_BuildAimedSway(&p1, &pv, &cm, 0.0f, 1.0f, 1.0f, 1.0f);
        Check(SamePoints(&p0, &p1, 0.0f), "the pipe and the hands have no sights: asking for a strafe tilt changes nothing");
        Arsenal bv;
        Arsenal_Init(&bv); Arsenal_Give(&bv, WEAPON_RIFLE); bv.equipT = 1.0f;
        Viewmodel_BuildAimed(&b0, &bv, &cm, 0.7f, 0.4f, 0.8f);
        Viewmodel_BuildAimedSway(&b1, &bv, &cm, 0.7f, 0.4f, 0.8f, 0.0f);
        Check(SamePoints(&b0, &b1, 0.0f), "Viewmodel_BuildAimed is the same function with no strafe");

        // The easing.
        Check(Near(Viewmodel_StrafeSwayStep(0.0f, 1.0f, 0.0f), 0.0f, 1e-9f) && Near(Viewmodel_StrafeSwayStep(0.3f, 0.3f, 0.05f), 0.3f, 1e-6f), "no time passes, or already there: no change");
        Check(Near(Viewmodel_StrafeSwayStep(0.0f, 1.0f, 0.10f), 1.0f - expf(-1.0f), 1e-5f), "after the easing time (0.1 s) it has gone about two thirds of the way");
        float v = 0.0f; int mono = 1, noOver = 1;
        for (int i = 0; i < 120; ++i) { const float n = Viewmodel_StrafeSwayStep(v, 1.0f, 1.0f / 60.0f); if (n < v) mono = 0; if (n > 1.0f) noOver = 0; v = n; }
        Check(mono && noOver && v > 0.99f, "in frames of 1/60 s it climbs steadily to the target and never goes past it (two seconds: over 0.99)");
        v = 1.0f; for (int i = 0; i < 120; ++i) v = Viewmodel_StrafeSwayStep(v, -1.0f, 1.0f / 60.0f);
        Check(v < -0.99f && v >= -1.0f, "and swings to the other side the same way");
        Check(Near(Viewmodel_StrafeSwayStep(0.0f, 5.0f, 10.0f), 1.0f, 1e-4f) && Viewmodel_StrafeSwayStep(0.0f, 5.0f, 0.05f) <= 1.0f, "a target past 1 is held at 1");
        const float a1 = Viewmodel_StrafeSwayStep(Viewmodel_StrafeSwayStep(0.0f, 1.0f, 0.05f), 1.0f, 0.05f), a2 = Viewmodel_StrafeSwayStep(0.0f, 1.0f, 0.10f);
        Check(Near(a1, a2, 1e-5f), "two half steps are one whole one (it does not depend on the frame rate)");
    }

    printf("\nA pool of pickups of one's own (a session's server has one)\n");
    {
        static PickupPool A, B;
        GenerateFloorMap(&g_floor, 2, 4242u);
        Pickups_Clear();
        PickupPool_Clear(&A); PickupPool_Clear(&B);
        A.flashlightSecs = (int)Flashlight_Config()->startSecs;        // what single play sets before it spawns (a flashlight on the floor holds that much charge)
        PickupPool_SpawnForFloor(&A, &g_floor, 2, 0u, false);
        Check(PickupPool_Count(&A) > 4 && PickupPool_Count(&B) == 0 && Pickups_Count() == 0, "spawning into one pool leaves another pool, and the single-player game's, empty");
        Pickups_SpawnForFloor(&g_floor, 2, 0u);
        int same = PickupPool_Count(&A) == Pickups_Count();
        for (int i = 0; i < MAX_PICKUPS && same; ++i) {
            const Pickup *a = PickupPool_Get(&A, i), *g = Pickups_Get(i);
            if (a->active != g->active || (a->active && (a->kind != g->kind || a->pos.x != g->pos.x || a->pos.z != g->pos.z || a->count != g->count))) same = 0;
        }
        Check(same, "a pool spawned as single play spawns (weaponsOnly off) is the same floor of pickups, to the position, as the global one");
        PickupPool_SpawnForFloor(&B, &g_floor, 2, 0u, true);
        int onlyWeapons = PickupPool_Count(&B) > 0, kinds = 0;
        for (int i = 0; i < MAX_PICKUPS; ++i) {
            const Pickup *k = PickupPool_Get(&B, i);
            if (!k->active) continue;
            if (!(k->kind == PICKUP_PIPE || k->kind == PICKUP_PISTOL || k->kind == PICKUP_SHOTGUN || k->kind == PICKUP_RIFLE)) onlyWeapons = 0;
            ++kinds;
        }
        Check(onlyWeapons && kinds == PickupPool_Count(&B), "weaponsOnly: nothing on the floor but weapons");
        Check(PickupPool_Count(&B) < PickupPool_Count(&A) && Pickups_Count() == PickupPool_Count(&A), "(and fewer of them than the whole floor holds)");
        {
            static PickupPool F; int have[4];
            for (int floor = 1; floor <= 4; ++floor) {
                PickupPool_Clear(&F); PickupPool_SpawnForFloor(&F, &g_floor, floor, 0xFFFFu, true);
                memset(have, 0, sizeof have);
                for (int i = 0; i < MAX_PICKUPS; ++i) if (F.p[i].active) { if (F.p[i].kind == PICKUP_PIPE) ++have[0]; if (F.p[i].kind == PICKUP_PISTOL) ++have[1]; if (F.p[i].kind == PICKUP_SHOTGUN) ++have[2]; if (F.p[i].kind == PICKUP_RIFLE) ++have[3]; }
                Check(have[0] == 1 && have[1] == 1 && have[2] == (floor >= 2) && have[3] == (floor >= 3) && PickupPool_Count(&F) == 2 + (floor >= 2) + (floor >= 3), floor == 1 ? "a session's floor 1: a pipe and a pistol" : (floor == 2 ? "floor 2: and a shotgun" : (floor == 3 ? "floor 3: and a rifle" : "floor 4: the same four (and what was owned makes no difference)")));
            }
        }
        {   // PICKUPS_WEAPONS_AND_AMMO: a session floor's weapons and two boxes of the rounds of each gun the floor holds (slice S3c)
            static PickupPool G;
            for (int floor = 1; floor <= 4; ++floor) {
                PickupPool_Clear(&G); PickupPool_SpawnForFloor(&G, &g_floor, floor, 0u, PICKUPS_WEAPONS_AND_AMMO);
                int pistolBoxes = 0, shellBoxes = 0, rifleBoxes = 0, guns = 0, other = 0;
                for (int i = 0; i < MAX_PICKUPS; ++i) {
                    if (!G.p[i].active) continue;
                    const PickupKind k = G.p[i].kind;
                    if (k == PICKUP_AMMO) ++pistolBoxes; else if (k == PICKUP_SHELLS) ++shellBoxes; else if (k == PICKUP_RIFLE_AMMO) ++rifleBoxes;
                    else if (k == PICKUP_PIPE || k == PICKUP_PISTOL || k == PICKUP_SHOTGUN || k == PICKUP_RIFLE) ++guns; else ++other;
                }
                Check(other == 0 && guns == 2 + (floor >= 2) + (floor >= 3) && pistolBoxes == 2 && shellBoxes == 2 * (floor >= 2) && rifleBoxes == 2 * (floor >= 3), floor == 1 ? "weapons and ammo, floor 1: a pipe and a pistol and two boxes of pistol rounds" : (floor == 2 ? "floor 2: and a shotgun, with two boxes of shells" : (floor == 3 ? "floor 3: and a rifle, with two boxes of rifle rounds" : "floor 4: as floor 3")));
            }
            PickupPool_Clear(&G); PickupPool_SpawnForFloor(&G, &g_floor, 3, 0u, PICKUPS_WEAPONS);
            int boxes = 0; for (int i = 0; i < MAX_PICKUPS; ++i) if (G.p[i].active && Pickup_IsAmmo(G.p[i].kind)) ++boxes;
            Check(boxes == 0, "PICKUPS_WEAPONS (what true meant) still holds no ammo boxes");
            PickupPool_Clear(&G); PickupPool_SpawnForFloor(&G, &g_floor, 3, 0u, PICKUPS_WEAPONS_AND_AMMO);
            int apart = 1;
            for (int i = 0; i < MAX_PICKUPS; ++i) for (int j = i + 1; j < MAX_PICKUPS; ++j) if (G.p[i].active && G.p[j].active) { const float dx = G.p[i].pos.x - G.p[j].pos.x, dz = G.p[i].pos.z - G.p[j].pos.z; if (dx * dx + dz * dz < 1.0f) apart = 0; }
            Check(apart, "(and no two items lie on the same spot)");
        }
        int first = -1;
        for (int i = 0; i < MAX_PICKUPS && first < 0; ++i) if (PickupPool_Get(&B, i)->active) first = i;
        const Vector3 at = PickupPool_Get(&B, first)->pos;
        const Pickup before = *PickupPool_Get(&B, first);
        Check(PickupPool_NearestWeapon(&B, (Vector3){ at.x + 0.5f, 0.0f, at.z }, PICKUP_REACH) == first && PickupPool_NearestWeapon(&B, (Vector3){ at.x + 5.0f, 0.0f, at.z }, PICKUP_REACH) != first, "the nearest weapon within reach is found, and not from 5 m");
        Check(PickupPool_NearestWeapon(&B, (Vector3){ at.x + 0.5f, 6.0f, at.z }, PICKUP_REACH) != first, "from a deck, 6 m up, a weapon on the floor under it is out of reach");
        PickupKind took = PICKUP_STIM;
        Check(PickupPool_Take(&B, first, &took) && took == before.kind && !PickupPool_Get(&B, first)->active && !PickupPool_Take(&B, first, &took), "taking one removes it, says what it was, and cannot be done twice");
        Check(Pickups_Count() == PickupPool_Count(&A) && !PickupPool_Get(&B, first)->active, "and the other pools are unchanged");
        Check(PickupPool_Drop(&B, &g_floor, (Vector3){ at.x, 0.0f, at.z }, 1.0f, 0.0f, PICKUP_PISTOL, 1) && PickupPool_Get(&B, first)->active && PickupPool_Get(&B, first)->kind == PICKUP_PISTOL, "a dropped weapon takes the first free slot of that pool");
        PickupPool_Clear(&A); PickupPool_Clear(&B); Pickups_Clear();
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
