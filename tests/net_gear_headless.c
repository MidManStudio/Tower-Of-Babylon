// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/testing.md, section "The C tests" (the net_gear_headless.c row)
// ============================================================================
// What a player in a session does with the weapons on the floor (net_gear.c, docs/items.md): picking up with a free slot, swapping when both are full, dropping, the
// bytes of the wire, the nearest items, and the wear of a melee weapon. Inside a macro so mray's build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DNET_GEAR_HEADLESS_TEST -Isrc -Iraylib/src tests/net_gear_headless.c src/net/net_gear.c src/weapons/pickups.c src/weapons/weapons.c src/config/game_config.c src/config/config_baked.c src/config/mdix_doc.c src/config/mdix_web.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/flashlight/flashlight.c src/dungeon/staircase.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c -lm -o net_gear_headless
#ifdef NET_GEAR_HEADLESS_TEST
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config/game_config.h"
#include "dungeon/dungeon_generator.h"
#include "net/net_gear.h"

// The staircase code draws; nothing here looks at it.
void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCylinderEx(Vector3 a, Vector3 b, float r1, float r2, int sides, Color c) { (void)a; (void)b; (void)r1; (void)r2; (void)sides; (void)c; }

static int g_failures = 0;
static void Check(int ok, const char *what) { printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }

static FloorMap g_map;
static PickupPool g_pool;
static Vector3 g_at;                                          // a spot of open floor to stand on

static void Put(int slot, PickupKind kind, float dx, float dz)
{
    memset(&g_pool.p[slot], 0, sizeof g_pool.p[slot]);
    g_pool.p[slot].active = true; g_pool.p[slot].kind = kind; g_pool.p[slot].count = Pickup_LoadedRounds(kind);
    g_pool.p[slot].pos = (Vector3){ g_at.x + dx, 0.0f, g_at.z + dz };
}
static int Active(void) { int n = 0; for (int i = 0; i < MAX_PICKUPS; ++i) if (g_pool.p[i].active) ++n; return n; }
static int Have(PickupKind k) { int n = 0; for (int i = 0; i < MAX_PICKUPS; ++i) if (g_pool.p[i].active && g_pool.p[i].kind == k) ++n; return n; }

int main(void)
{
    GameConfig_LoadBaked();
    GenerateFloorMap(&g_map, 3, 777u);
    g_at = (Vector3){ g_map.startX, 0.0f, g_map.startZ };

    printf("Picking up\n");
    {
        Arsenal a; Arsenal_Init(&a);
        PickupPool_Clear(&g_pool);
        Put(0, PICKUP_PIPE, 0.4f, 0.0f); Put(1, PICKUP_PISTOL, -0.4f, 0.0f); Put(2, PICKUP_SHOTGUN, 0.0f, 0.5f); Put(3, PICKUP_RIFLE, 0.0f, -0.5f);
        Check(NetGear_Pickup(&a, &g_pool, &g_map, (Vector3){ g_at.x + 30.0f, 0.0f, g_at.z }, 0.0f) == NETGEAR_NOTHING && Active() == 4, "with nothing in reach, nothing is picked up");
        Check(NetGear_Pickup(&a, &g_pool, &g_map, (Vector3){ g_at.x + 0.4f + PICKUP_REACH + 0.3f, 0.0f, g_at.z }, 0.0f) == NETGEAR_NOTHING, "an item just past the reach is not picked up");
        a.wear[WEAPON_PIPE] = 7;                                                        // wear left over from an earlier life
        Check(NetGear_Pickup(&a, &g_pool, &g_map, (Vector3){ g_at.x + 0.3f, 0.0f, g_at.z }, 0.0f) == NETGEAR_TOOK && a.owned[WEAPON_PIPE] && a.current == WEAPON_PIPE && !g_pool.p[0].active, "with a free slot it is taken, held and in hand, and gone from the floor");
        Check(a.wear[WEAPON_PIPE] == 0 && Active() == 3, "a weapon from the floor is a fresh one (no wear carried over)");
        Check(NetGear_Pickup(&a, &g_pool, &g_map, g_at, 0.0f) == NETGEAR_TOOK && a.owned[WEAPON_PISTOL] && a.current == WEAPON_PISTOL && Arsenal_EquippedCount(&a) == 2, "the second goes in the second slot and into the hand");
        Check(a.mag[WEAPON_PISTOL] == Weapon_Def(WEAPON_PISTOL)->pickupAmmo && Weapon_Def(WEAPON_PISTOL)->pickupAmmo > 0, "a gun comes with the rounds that come with it, in its magazine");
        Check(Have(PICKUP_SHOTGUN) == 1 && Have(PICKUP_RIFLE) == 1 && Active() == 2, "(the others are still there)");
        // both full, the pistol in hand: the shotgun replaces it, the pistol goes on the floor in front
        const int before = Active();
        Check(NetGear_Pickup(&a, &g_pool, &g_map, (Vector3){ g_at.x, 0.0f, g_at.z + 0.4f }, 0.0f) == NETGEAR_SWAPPED, "with both slots full the item is swapped in");
        Check(a.owned[WEAPON_SHOTGUN] && !a.owned[WEAPON_PISTOL] && a.owned[WEAPON_PIPE] && a.current == WEAPON_SHOTGUN, "the shotgun is in hand in the pistol's place, and the pipe is still held");
        Check(Active() == before && Have(PICKUP_PISTOL) == 1 && Have(PICKUP_SHOTGUN) == 0, "and the pool has as many items as before: the pistol is on the floor where the shotgun was");
        int pistolAt = -1; for (int i = 0; i < MAX_PICKUPS; ++i) if (g_pool.p[i].active && g_pool.p[i].kind == PICKUP_PISTOL) pistolAt = i;
        Check(pistolAt >= 0 && hypotf(g_pool.p[pistolAt].pos.x - g_at.x, g_pool.p[pistolAt].pos.z - (g_at.z + 0.4f)) < 2.5f, "within a couple of metres of the player (a drop in front of them)");
        Check(a.mag[WEAPON_PISTOL] == 0, "its magazine did not stay in the arsenal (a dropped gun is fresh when picked up again)");
        // holding the one on the floor: nothing
        Check(NetGear_Pickup(&a, &g_pool, &g_map, g_pool.p[pistolAt].pos, 0.0f) == NETGEAR_SWAPPED && a.owned[WEAPON_PISTOL], "the pistol can be picked up again (the shotgun in hand goes down in its place)");
        Arsenal b; Arsenal_Init(&b);
        PickupPool_Clear(&g_pool); Put(0, PICKUP_PIPE, 0.2f, 0.0f);
        NetGear_Pickup(&b, &g_pool, &g_map, g_at, 0.0f);
        Put(1, PICKUP_PIPE, 0.2f, 0.0f);
        Check(NetGear_Pickup(&b, &g_pool, &g_map, g_at, 0.0f) == NETGEAR_NOTHING && g_pool.p[1].active, "a weapon the player already holds is left where it is");
        // the hands in hand, both slots full: the first held is the one swapped out
        Arsenal c; Arsenal_Init(&c); Arsenal_Give(&c, WEAPON_PIPE); Arsenal_Give(&c, WEAPON_PISTOL); Arsenal_Equip(&c, WEAPON_HANDS);
        PickupPool_Clear(&g_pool); Put(0, PICKUP_RIFLE, 0.2f, 0.0f);
        Check(NetGear_Pickup(&c, &g_pool, &g_map, g_at, 0.0f) == NETGEAR_SWAPPED && c.owned[WEAPON_RIFLE] && !c.owned[WEAPON_PIPE] && c.owned[WEAPON_PISTOL] && Have(PICKUP_PIPE) == 1, "with the hands in hand and both slots full, the first held weapon (the pipe) goes down and the rifle comes up");
        Arsenal d; Arsenal_Init(&d);
        PickupPool_Clear(&g_pool); Put(0, PICKUP_AMMO, 0.2f, 0.0f); Put(1, PICKUP_MEDKIT, -0.2f, 0.0f);
        Check(NetGear_Pickup(&d, &g_pool, &g_map, g_at, 0.0f) == NETGEAR_NOTHING && Active() == 2, "things that are not weapons (ammo, a medkit) are not picked up by USE: they come with the inventory");
    }

    printf("\nDropping\n");
    {
        Arsenal a; Arsenal_Init(&a);
        PickupPool_Clear(&g_pool);
        Check(!NetGear_Drop(&a, &g_pool, &g_map, g_at, 0.0f), "the hands cannot be dropped");
        Arsenal_Give(&a, WEAPON_SHOTGUN); Arsenal_Fill(&a, WEAPON_SHOTGUN, 4);
        Check(NetGear_Drop(&a, &g_pool, &g_map, g_at, 0.0f) && !a.owned[WEAPON_SHOTGUN] && a.current == WEAPON_HANDS && Have(PICKUP_SHOTGUN) == 1 && a.mag[WEAPON_SHOTGUN] == 0, "dropping puts the weapon in hand on the floor and the hands in hand, with its rounds out of the magazine");
        {   // the rounds stay with the gun: picking it up again gives back what was in it, not a fresh clip
            int at = -1; for (int i = 0; i < MAX_PICKUPS; ++i) if (g_pool.p[i].active && g_pool.p[i].kind == PICKUP_SHOTGUN) at = i;
            Check(at >= 0 && g_pool.p[at].count == 4, "the gun on the floor holds the 4 rounds that were in it");
            Check(NetGear_Pickup(&a, &g_pool, &g_map, g_at, 0.0f) == NETGEAR_TOOK && a.mag[WEAPON_SHOTGUN] == 4, "and picking it up again gives those 4 back (not a fresh clip: emptying a gun and dropping it does not refill it)");
            NetGear_Drop(&a, &g_pool, &g_map, g_at, 0.0f);
            Arsenal_Give(&a, WEAPON_SHOTGUN); Arsenal_Fill(&a, WEAPON_SHOTGUN, 0);
            NetGear_Drop(&a, &g_pool, &g_map, g_at, 0.0f);
            for (int i = 0; i < MAX_PICKUPS; ++i) if (g_pool.p[i].active && g_pool.p[i].kind == PICKUP_SHOTGUN) at = i;
            Check(g_pool.p[at].count == 0 && NetGear_Pickup(&a, &g_pool, &g_map, g_at, 0.0f) == NETGEAR_TOOK && a.mag[WEAPON_SHOTGUN] == 0, "an empty gun put down is empty when it is picked up");
            NetGear_Drop(&a, &g_pool, &g_map, g_at, 0.0f);
            PickupPool_Clear(&g_pool);
            Arsenal_Give(&a, WEAPON_PISTOL); Arsenal_Fill(&a, WEAPON_PISTOL, 3); Arsenal_Give(&a, WEAPON_PIPE);
            Arsenal_Equip(&a, WEAPON_PISTOL);                                              // (the pistol is the one in hand: it is the one swapped out)
            Put(0, PICKUP_SHOTGUN, 0.4f, 0.0f);
            Check(NetGear_Pickup(&a, &g_pool, &g_map, g_at, 0.0f) == NETGEAR_SWAPPED, "(a third weapon, both slots taken: the one in hand is swapped out)");
            int out = -1; for (int i = 0; i < MAX_PICKUPS; ++i) if (g_pool.p[i].active && g_pool.p[i].kind == PICKUP_PISTOL) out = i;
            Check(out >= 0 && g_pool.p[out].count == 3, "the pistol swapped out lies there with its 3 rounds");
            Arsenal_Init(&a); PickupPool_Clear(&g_pool);
            Arsenal_Give(&a, WEAPON_SHOTGUN); Arsenal_Fill(&a, WEAPON_SHOTGUN, 4);
        }
        for (int i = 0; i < MAX_PICKUPS; ++i) if (!g_pool.p[i].active) Put(i, PICKUP_PIPE, 3.0f, 3.0f);       // a floor with no room
        Arsenal_Give(&a, WEAPON_RIFLE);
        Check(!NetGear_Drop(&a, &g_pool, &g_map, g_at, 0.0f) && a.owned[WEAPON_RIFLE] && a.current == WEAPON_RIFLE, "with no room on the floor the drop is refused and the player keeps the weapon");
    }

    printf("\nThe wire's bytes\n");
    {
        Arsenal a; Arsenal_Init(&a);
        NetOwnerState o; memset(&o, 0xAA, sizeof o);
        NetGear_Wire(&a, &o);
        Check(o.w0 == 0 && o.w1 == 0 && o.cur == 0 && o.mag == 0 && o.cond == 255, "hands only: nothing held, the hands in hand, new");
        Arsenal_Give(&a, WEAPON_PIPE); Arsenal_Give(&a, WEAPON_RIFLE); Arsenal_Fill(&a, WEAPON_RIFLE, 9);
        NetGear_Wire(&a, &o);
        Check(o.w0 == WEAPON_PIPE && o.w1 == WEAPON_RIFLE && o.cur == WEAPON_RIFLE && o.mag == 9 && o.cond == 255, "two held (in id order), the rifle in hand with its magazine");
        Arsenal_Equip(&a, WEAPON_PIPE); a.wear[WEAPON_PIPE] = Weapon_Def(WEAPON_PIPE)->durability / 2;
        NetGear_Wire(&a, &o);
        Check(o.cur == WEAPON_PIPE && o.mag == 0 && o.cond >= 126 && o.cond <= 129, "the pipe in hand, half worn: no magazine, a condition of about half");
        a.mag[WEAPON_RIFLE] = 700;
        Arsenal_Equip(&a, WEAPON_RIFLE); NetGear_Wire(&a, &o);
        Check(o.mag == 255, "a magazine above 255 is held to 255");
    }

    printf("\nThe items nearest a player\n");
    {
        PickupPool_Clear(&g_pool);
        const float ds[12] = { 30, 3, 9, 1, 7, 20, 5, 12, 2, 4, 39, 41 };
        for (int i = 0; i < 12; ++i) Put(i, PICKUP_PIPE, ds[i], 0.0f);
        NetItem it[NET_ITEMS_SENT];
        const int n = NetGear_ItemsNear(&g_pool, g_at, 40.0f, it, NET_ITEMS_SENT);
        Check(n == NET_ITEMS_SENT, "of twelve (eleven within 40 m), eight are listed");
        int sorted = 1; for (int i = 1; i < n; ++i) if (abs(it[i].px - (int)lroundf(g_at.x * 1000.0f)) < abs(it[i - 1].px - (int)lroundf(g_at.x * 1000.0f))) sorted = 0;
        Check(sorted && it[0].id == 3 && it[1].id == 8 && it[2].id == 1 && it[3].id == 9 && it[7].id == 7, "nearest first (1, 2, 3, 4 m ... and the eighth is the one 12 m away)");
        Check(it[0].kind == PICKUP_PIPE && it[0].count == 1 && it[0].px == (int)lroundf((g_at.x + 1.0f) * 1000.0f) && it[0].pz == (int)lroundf(g_at.z * 1000.0f), "with its kind, count and position in millimetres");
        const int few = NetGear_ItemsNear(&g_pool, g_at, 10.0f, it, NET_ITEMS_SENT);
        Check(few == 7, "within 10 m there are seven (1, 2, 3, 4, 5, 7 and 9 m)");
        Check(NetGear_ItemsNear(&g_pool, (Vector3){ g_at.x + 500.0f, 0, g_at.z }, 40.0f, it, NET_ITEMS_SENT) == 0, "far from all of them: none");
        Check(NetGear_ItemsNear(&g_pool, g_at, 40.0f, it, 3) == 3 && it[0].id == 3 && it[2].id == 1, "a smaller limit gives the nearest few");
        PickupPool_Clear(&g_pool);
        Check(NetGear_ItemsNear(&g_pool, g_at, 40.0f, it, NET_ITEMS_SENT) == 0, "an empty floor lists nothing");
    }

    printf("\nMelee weapons wear\n");
    {
        Arsenal a; Arsenal_Init(&a); Arsenal_Give(&a, WEAPON_PIPE);
        const int dur = Weapon_Def(WEAPON_PIPE)->durability;
        int broke = 0;
        for (int i = 0; i < dur - 1; ++i) broke |= NetGear_Blows(&a, WEAPON_PIPE, 1);
        Check(!broke && a.owned[WEAPON_PIPE] && a.wear[WEAPON_PIPE] == dur - 1, "a pipe that has landed one blow fewer than its durability is still there, and worn");
        Check(NetGear_Blows(&a, WEAPON_PIPE, 1) && !a.owned[WEAPON_PIPE] && a.current == WEAPON_HANDS && a.wear[WEAPON_PIPE] == 0, "the blow that wears it out breaks it: gone from the hands, the hands in hand, the wear reset");
        Check(!NetGear_Blows(&a, WEAPON_PIPE, 0) && !NetGear_Blows(&a, WEAPON_PIPE, -3) && !NetGear_Blows(&a, WEAPON_HANDS, 5), "no blows, a negative count and the hands never break anything");
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
