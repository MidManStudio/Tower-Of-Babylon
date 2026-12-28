// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/enemies.md, section "spider.h"
// ============================================================================
#ifndef SPIDER_H
#define SPIDER_H

#include <stdbool.h>
#include <stdint.h>

#include "raylib.h"
#include "../dungeon/dungeon_types.h"
#include "../shared/health.h"

#define SPIDER_LEGS 8
#define MAX_SPIDERS 4

typedef struct {
    Vector3 foot, footNormal;           // current foot tip and the surface under it
    Vector3 from, fromNormal;           // swing start
    Vector3 to, toNormal;               // swing end
    float   t, dur, liftH;
    bool    swinging;
    bool    grounded;                   // false while swinging or when no ground was found
    bool    probing;                    // front leg reaching for the next surface
    bool    probeDone;
    float   phase, prevPhase, phaseOffset;
    bool    due;                        // phase wrapped and the foot has not been re-placed yet
    int     row;                        // 0 front .. 3 rear
    int     side;                       // -1 left, +1 right
    Vector3 root, knee, ankle;          // joints, refreshed every update for drawing
} SpiderLeg;

typedef struct {
    bool     active;
    uint32_t id;

    // Anchor: a point on the current surface, its normal and the direction of travel.
    Vector3 anchor, normal, heading;
    float   speed;

    // Surface switch in progress.
    bool    transActive, transConvex;
    Vector3 transPoint, transNormal, transHeading;
    float   transTimer;

    // Body, following the legs.
    Vector3 pos, vel, up, fwd;
    Vector3 prevPos;                    // where the body was at the start of the last step: drawing blends from here to pos (Spiders_BeginTick)

    float     gaitPhase;
    SpiderLeg legs[SPIDER_LEGS];

    HealthComponent health;
    Color    tint;

    // Counters for tests and the HUD.
    float attackTimer;                  // counts down while touching the player; a blow lands at 0
    float rear;                         // 0..1: rearing up before a bite (animation only)
    float lunge;                        // 1 at the moment of a bite, fades to 0 (animation only)
    float hurtTimer;                    // seconds left of the flash and stagger after being hit

    int switches;
    int failsafes;
    int lostSurface;
} Spider;

// ---- Locomotion (no AI) ----------------------------------------------------
// Places a spider on a surface. normal and heading need not be exact.
void Spider_Init(Spider *s, const FloorMap *f, Vector3 anchor, Vector3 normal, Vector3 heading);

// Advances one spider. want is the direction it would like to travel, in world
// space. It is projected onto the current surface. wantSpeed is in m/s.
void Spider_Step(Spider *s, const FloorMap *f, float dt, Vector3 want, float wantSpeed);

// Head, thorax and abdomen spheres, used for pushing out of terrain, hit tests and drawing.
void Spider_BodySpheres(const Spider *s, Vector3 centers[3], float radii[3]);

// Moves the legs of a spider whose body is placed from outside (a session's screen, told where the server's is): no steering, no surface
// switching, only the gait and the joints.
void Spider_Follow(Spider *s, const FloorMap *f, float dt, Vector3 pos, Vector3 up, Vector3 fwd, float speed);

// The colour of the k-th spider of a floor: the same on every machine.
Color Spider_TintFor(uint32_t floorSeed, int k);

// ---- One floor's spiders as an object --------------------------------------
// Single play keeps one (behind the Spiders_ functions below); a session's server keeps its own (net/net_spiders.h). One set of rules.
#define SPIDER_PREY_MAX 4

// Someone to hunt. present false: not there. downed: picked only when nobody standing is there.
typedef struct { Vector3 pos; float height, noise; bool present, downed; } SpiderPrey;

// A bite that landed on one prey in a call of SpiderPack_Attack.
typedef struct { bool landed; float damage; Vector3 from; } SpiderBlow;

typedef struct {
    Spider  s[MAX_SPIDERS];
    bool    descend[MAX_SPIDERS];                       // latched: once the prey is close the spider keeps coming down
    int8_t  after[MAX_SPIDERS];                         // the prey each one hunts, -1 none
    int8_t  biting[MAX_SPIDERS];                        // the prey its bite is winding up for, -1 none
    int16_t nav[SPIDER_PREY_MAX][MAP_MAX * MAP_MAX];    // steps over open tiles to each prey, row by row of the floor's width
    int     navTX[SPIDER_PREY_MAX], navTZ[SPIDER_PREY_MAX];
    float   navAge[SPIDER_PREY_MAX];
} SpiderPack;

void SpiderPack_Clear(SpiderPack *p);
void SpiderPack_Spawn(SpiderPack *p, const FloorMap *f, int tier);
// One spider in slot k, standing on the floor at anchor, with a floor's health for this tier.
void SpiderPack_Place(SpiderPack *p, const FloorMap *f, int k, Vector3 anchor, Vector3 normal, Vector3 heading, int tier);
void SpiderPack_Update(SpiderPack *p, float dt, const FloorMap *f, const SpiderPrey *prey, int n);
// Advances the bites. A spider bites one prey at a time; turning to another starts its wind-up again. out has SPIDER_PREY_MAX entries.
void SpiderPack_Attack(SpiderPack *p, float dt, const SpiderPrey *prey, int n, SpiderBlow *out);
bool SpiderPack_Damage(SpiderPack *p, int k, float damage, float hurtSecs);     // true when this killed it
int  SpiderPack_MeleeHit(SpiderPack *p, Vector3 eye, float fx, float fz, float reach, float arcDeg, float damage);
int  SpiderPack_Count(const SpiderPack *p);

// Draws a set of spiders within 40 m of viewer. alpha: 0 the start of the last step, 1 its end.
void Spiders_DrawSet(const Spider *set, int n, Vector3 viewer, float alpha);

// ---- Enemy system (single play's pack) -------------------------------------
SpiderPack *Spiders_Pack(void);
void Spiders_Init(void);
void Spiders_SpawnForFloor(const FloorMap *f, int tier);
void Spiders_Update(float dt, Vector3 playerPos, const FloorMap *f);
// For drawing between fixed steps: BeginTick before each step remembers where the bodies are, SetRenderAlpha (0 the start of the
// last step, 1 its end) says how far to blend when drawing.
void Spiders_BeginTick(void);
void Spiders_SetRenderAlpha(float alpha);
// Sets how far the player can be heard, metres (see Enemies_SetPlayerNoise). A spider hunts from a base of 12 tiles of
// path, plus a tile for every metre of noise, up to the whole map (22 m, a hunt of 34 tiles, until it is called).
void Spiders_SetNoise(float metres);
// Draws the spiders within 40 m of viewer. Rearing, lunging and hit flashes are drawn here.
void Spiders_Draw(Vector3 viewer);
void Spiders_Unload(void);
#define SPIDER_DAMAGE        15.0f
#define SPIDER_WINDUP_SECS   0.45f   // the rear-up the player can see coming
#define SPIDER_COOLDOWN_SECS 1.20f
#define SPIDER_REACH         0.60f   // beyond touching: a bite lunges this far
#define SPIDER_LUNGE_SECS    0.25f   // how long the lunge shows
#define SPIDER_HURT_SECS     0.18f   // flash and stagger after a hit

// Advances the spiders' attack timers and reports one blow landing this frame. A spider hits
// when any of its body spheres is within SPIDER_REACH of the player's body, a vertical
// capsule standing at playerPos (the feet) that is playerHeight tall.
bool Spiders_AttackPlayer(float dt, Vector3 playerPos, float playerHeight, float *outDamage, Vector3 *outFrom);
// A melee blow from eye, aimed along the floor-plane direction (fx, fz) (unit). Hits each spider
// that has a body sphere within reach (3D) and inside the arc. Returns how many were hit.
// A struck spider is staggered for 0.35 s.
int Spiders_MeleeHit(Vector3 eye, float fx, float fz, float reach, float arcDeg, float damage);
bool Spiders_CheckDamage(Vector3 pos, float radius, float damage);
int  Spiders_CountActive(void);
const Spider *Spiders_Get(int index);

#endif
