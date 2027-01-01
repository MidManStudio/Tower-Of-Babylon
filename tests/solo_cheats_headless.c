// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/cheats.md, section "solo_cheats_headless.c"
// ============================================================================
// The cheat panel of single play and what it does (docs/cheats.md, "Single play"). (1) The layout: the CHEAT button and the panel are on the screen, clear of the STATS and
// INV buttons, the stick zone and every touch control; every button of both pages is inside the panel, big enough for a thumb and clear of the others. (2) The taps: open, close,
// the two pages, one op for each button, the floor and size steppers with their limits (floor 1 to 999, size 45 to the cap of 128) and presets, GO, and a tap in the panel never
// going through to the game. (3) The floor jump (GameSim_JumpToFloor) at every size from 45 to 128 and floors 1, 2, 3, 10 and 37: the floor in play is the floor the tower makes
// (the same hash as a direct build), the player stands alive on open ground at its start with full health, the lights are told, what the player carries and the switches stay, and
// the clamps hold. (4) The cheats: god mode, infinite stamina, double speed, infinite ammo, a full heal, killing every ghoul, each weapon, the console and the stairs door.
// Inside a macro so mray's build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DSOLO_CHEATS_HEADLESS_TEST -Isrc -Iraylib/src tests/solo_cheats_headless.c src/hud/solo_cheats.c src/hud/hud_layout.c src/input/touch_controls.c src/ui/weapon_wheel.c src/sim/game_sim.c src/floor/floor_places.c src/net/net_vitals.c src/net/net_modes.c src/inventory/torch_rules.c src/inventory/bag_rules.c src/sim/sim_events.c src/floor/floor_game.c src/floor/floor_run.c src/floor/floor_config.c src/weapons/weapons.c src/weapons/parts.c src/weapons/pickups.c src/weapons/pickups_solo.c src/weapons/vm_model.c src/weapons/gunfire.c src/weapons/gunfire_plan.c src/projectiles/projectiles.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/projectiles/projectile_simulation.c src/flashlight/flashlight.c src/config/game_config.c src/config/mdix_doc.c src/config/mdix_web.c src/config/config_baked.c src/enemies/enemy_manager.c src/enemies/monsters_config.c src/enemies/spider.c src/enemies/spider_ai.c src/enemies/spider_draw.c src/dungeon/dungeon_raycast.c src/dungeon/stair_collision.c src/dungeon/dungeon_generator.c src/dungeon/dungeon_probes.c src/dungeon/staircase.c src/dungeon/floor_window.c src/player/player_controller.c src/inventory/item_types.c src/inventory/item_load.c src/inventory/inventory.c src/core/timers.c src/core/fixed_step.c src/swarm/swarm.c src/swarm/swarm_config.c src/swarm/swarm_register.c src/obstacles/obstacles.c -lm -o solo_cheats_headless
// Run:
//   ./solo_cheats_headless
#ifdef SOLO_CHEATS_HEADLESS_TEST

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config/game_config.h"
#include "dungeon/dungeon_generator.h"
#include "dungeon/floor_access.h"
#include "dungeon/staircase.h"
#include "dungeon/stair_collision.h"
#include "enemies/enemy_manager.h"
#include "floor/floor_game.h"
#include "floorgen/fg_hash.h"
#include "floorgen/fg_levels.h"
#include "hud/hud_layout.h"
#include "hud/solo_cheats.h"
#include "lobby/session_ui.h"
#include "input/touch_controls.h"
#include "inventory/inventory.h"
#include "obstacles/obstacles.h"
#include "projectiles/projectiles.h"
#include "rlgl.h"
#include "sim/game_sim.h"
#include "swarm/swarm_config.h"
#include "weapons/pickups.h"
#include "weapons/weapons.h"

// ---- stand-ins for what a window would be: drawing does nothing ----
static int g_clockCalls = 0;
double GetTime(void) { ++g_clockCalls; return 0.0; }
float GetFrameTime(void) { ++g_clockCalls; return 0.0f; }
void DrawCube(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCubeWires(Vector3 p, float w, float h, float l, Color c) { (void)p; (void)w; (void)h; (void)l; (void)c; }
void DrawCylinderEx(Vector3 a, Vector3 b, float r0, float r1, int sides, Color c) { (void)a; (void)b; (void)r0; (void)r1; (void)sides; (void)c; }
void DrawCylinder(Vector3 p, float rt, float rb, float h, int s, Color c) { (void)p; (void)rt; (void)rb; (void)h; (void)s; (void)c; }
void DrawCylinderWires(Vector3 p, float rt, float rb, float h, int s, Color c) { (void)p; (void)rt; (void)rb; (void)h; (void)s; (void)c; }
void DrawSphereEx(Vector3 p, float r, int a, int b, Color c) { (void)p; (void)r; (void)a; (void)b; (void)c; }
Color Fade(Color c, float a) { (void)a; return c; }
const char *TextFormat(const char *fmt, ...) { static char b[8][512]; static int i = 0; char *o = b[i++ & 7]; va_list ap; va_start(ap, fmt); vsnprintf(o, 512, fmt, ap); va_end(ap); return o; }
void BeginBlendMode(int m) { (void)m; }
void EndBlendMode(void) {}
void rlBegin(int m) { (void)m; }
void rlEnd(void) {}
void rlColor4ub(unsigned char r, unsigned char g, unsigned char b, unsigned char a) { (void)r; (void)g; (void)b; (void)a; }
void rlVertex3f(float x, float y, float z) { (void)x; (void)y; (void)z; }
bool rlCheckRenderBatchLimit(int n) { (void)n; return false; }
void rlDrawRenderBatchActive(void) {}
void rlSetTexture(unsigned int id) { (void)id; }
void rlTexCoord2f(float x, float y) { (void)x; (void)y; }
Texture2D LoadTexture(const char *path) { (void)path; return (Texture2D){ 0 }; }
void rlDisableBackfaceCulling(void) {}
void rlEnableBackfaceCulling(void) {}
void rlDisableDepthMask(void) {}
void rlEnableDepthMask(void) {}


static int g_failures = 0, g_checks = 0;
static void Check(int ok, const char *what) { ++g_checks; printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }

static GameSim sim;
// Out, as the sim's own death leaves the player (the vitals say so, the controller is told): the one health model of docs/vitals.md.
static void Slay(void) { NetVitals_Kill(&sim.vit); sim.vit.hp = 0.0f; sim.player.alive = false; }
static int g_floorEvents = 0, g_floorArg = 0, g_hurt = 0, g_shots = 0, g_dry = 0;
static void Drain(void)
{
    SimEvent ev;
    while (GameSim_PopEvent(&sim, &ev)) {
        if (ev.kind == SIMEV_FLOOR) { ++g_floorEvents; g_floorArg = ev.arg; }
        if (ev.kind == SIMEV_SOUND && ev.sound == SIMSND_HURT) ++g_hurt;
        if (ev.kind == SIMEV_SOUND && ev.sound == SIMSND_SHOT) ++g_shots;
        if (ev.kind == SIMEV_SOUND && ev.sound == SIMSND_DRYFIRE) ++g_dry;
    }
}
static void Counters(void) { g_floorEvents = g_floorArg = g_hurt = g_shots = g_dry = 0; }
static void BootSized(unsigned seed, int tiles)
{
    GameSim_InitSized(&sim, seed, tiles);
    InitObstaclesSystem();
    InitProjectilesSystem();
    InitEnemiesSystem();
    GameSim_Begin(&sim);
    Counters();
    Drain();
}
static SimCmd None(void) { SimCmd c; memset(&c, 0, sizeof c); return c; }
static void Stp(SimCmd c) { GameSim_Step(&sim, c); Drain(); }
static void Idle(int n) { for (int i = 0; i < n; ++i) Stp(None()); }
static int ActiveEnemies(void) { int n = 0; for (int i = 0; i < MAX_FLOOR_ENEMIES; ++i) { const Enemy *e = Enemies_At(i); if (e && e->active) ++n; } return n; }
static int Near2(Vector3 a, float x, float z, float r) { const float dx = a.x - x, dz = a.z - z; return dx * dx + dz * dz <= r * r; }

static int Tap(float x, float y, SoloCheatOp *op) { SoloCheatOp o = SCO_NONE; const int r = SoloCheat_Tap(x, y, &o); if (op) *op = o; return r; }
static int TapRect(UiRect r, SoloCheatOp *op) { return Tap(r.x + r.w * 0.5f, r.y + r.h * 0.5f, op); }

int main(void)
{
    FloorGame_Register();
    Swarm_Register();
    Items_Register();
    GameConfig_Init();                                  // the numbers of weapons, items and creatures, as the game loads them
    const TcLayout *L = Tc_Layout();
    printf("Layout\n");
    {
        const UiRect b = SoloCheat_Button(), p = SoloCheat_Panel(), st = HudLayout_StatsButton(), inv = { 698, 8, 92, 36 };
        Check(b.x >= 0 && b.y >= 0 && b.x + b.w <= TC_SCREEN_W && b.y + b.h <= TC_SCREEN_H && b.w >= 60.0f && b.h >= 28.0f, "the CHEAT button is inside the screen and big enough to hit");
        Check(!UiRect_Overlaps(b, st) && !UiRect_Overlaps(b, inv) && !UiRect_Overlaps(b, L->stickZone), "it is apart from the STATS button, the INV button and the stick zone");
        const UiCircle round[] = { L->jump, L->use, L->wheel, L->light, L->slide, L->reload, L->drop, L->heal, L->healSwap, L->firePad, L->dive };
        int onControl = 0;
        for (int i = 0; i < (int)(sizeof round / sizeof round[0]); ++i) if (UiCircle_OverlapsRect(round[i], b) || UiCircle_OverlapsRect(round[i], p)) ++onControl;
        Check(onControl == 0, "neither the button nor the open panel covers a touch control (you can still move, shoot and jump with it open)");
        const UiRect s = HudLayout_StatsPanel();
        Check(p.x == s.x && p.y == s.y && p.w == s.w && p.h == s.h && p.x + p.w <= TC_SCREEN_W && p.y + p.h <= TC_SCREEN_H, "the panel is where the stats popup is, inside the screen");

        int inside = 1, small = 0, overlap = 0, n = 0;
        UiRect rects[40];
        for (int page = 0; page < 2; ++page) {
            n = 0;
            rects[n++] = SoloCheat_Tab(0); rects[n++] = SoloCheat_Tab(1); rects[n++] = SoloCheat_Exit();
            if (page == 0) { for (int i = 1; i <= SCO_PAGE_OPS; ++i) rects[n++] = SoloCheat_Row(i); }
            else {
                for (int row = 0; row < 2; ++row) { for (int k = 0; k < 5; ++k) rects[n++] = SoloCheat_StepBtn(row, k); for (int k = 0; k < SOLO_PRESETS; ++k) rects[n++] = SoloCheat_Preset(row, k); }
                rects[n++] = SoloCheat_Go(); rects[n++] = SoloCheat_NextStack(); rects[n++] = SoloCheat_Theme(); rects[n++] = SoloCheat_Info(); rects[n++] = SoloCheat_Now();
            }
            for (int i = 0; i < n; ++i) {
                if (rects[i].x < p.x || rects[i].y < p.y || rects[i].x + rects[i].w > p.x + p.w || rects[i].y + rects[i].h > p.y + p.h) inside = 0;
                if (i < 3 + (page == 0 ? SCO_PAGE_OPS : 0) + (page == 1 ? 10 + 2 * SOLO_PRESETS + 3 : 0) && (rects[i].w < 36.0f || rects[i].h < 24.0f)) ++small;       // everything a finger taps
                for (int j = i + 1; j < n; ++j) if (UiRect_Overlaps(rects[i], rects[j])) { ++overlap; printf("      overlap on page %d: %d and %d\n", page, i, j); }
            }
        }
        Check(inside, "every button, box and line of both pages is inside the panel");
        Check(small == 0, "every button is at least 36 by 24 (a thumb)");
        Check(overlap == 0, "no two of them overlap, on either page");
        const UiRect none = SoloCheat_Row(0), none2 = SoloCheat_Row(SCO_PAGE_OPS + 1), none3 = SoloCheat_StepBtn(2, 0), none4 = SoloCheat_Preset(0, SOLO_PRESETS);
        Check(none.w == 0 && none2.w == 0 && none3.w == 0 && none4.w == 0, "a number that is not a button gives an empty rectangle");
        Check(SoloCheat_Blocked((UiRect[1]){ { 0 } }, 0) == 0, "a list with no room takes nothing");
    }

    printf("\nTaps\n");
    {
        SoloCheat_Reset(1, 64);
        UiRect keep[4];
        SoloCheatOp op = SCO_NONE;
        Check(!SoloCheat_IsOpen() && SoloCheat_Blocked(keep, 4) == 1 && SoloCheat_Floor() == 1 && SoloCheat_Size() == 64, "it starts shut, with the floor and size it was given, and only its button takes taps");
        Check(!Tap(400, 300, &op) && op == SCO_NONE, "a tap on the game while it is shut is not taken");
        Check(!TapRect(SoloCheat_Row(1), &op) && op == SCO_NONE, "nor where a button would be");
        Check(TapRect(SoloCheat_Button(), &op) && SoloCheat_IsOpen() && op == SCO_NONE && SoloCheat_Blocked(keep, 4) == 2, "the CHEAT button opens it, and then the panel takes taps too");
        Check(!Tap(5, 440, &op), "a tap away from it, on the game, is not taken");
        Check(TapRect(SoloCheat_Exit(), &op) && !SoloCheat_IsOpen(), "the X shuts it");
        TapRect(SoloCheat_Button(), &op);
        Check(TapRect(SoloCheat_Button(), &op) && !SoloCheat_IsOpen(), "the CHEAT button shuts it again");
        TapRect(SoloCheat_Button(), &op);
        int allOps = 1;
        for (int i = 1; i <= SCO_PAGE_OPS; ++i) { op = SCO_NONE; if (!TapRect(SoloCheat_Row(i), &op) || op != (SoloCheatOp)i) allOps = 0; }
        Check(SoloCheat_Page() == SCP_CHEATS && allOps, "on the CHEATS page each of the 13 buttons gives its own op");
        Check(SoloCheat_IsSwitch(SCO_GOD) && SoloCheat_IsSwitch(SCO_FAST) && !SoloCheat_IsSwitch(SCO_HEAL) && !SoloCheat_IsSwitch(SCO_PIPE), "the first four are switches");
        int labels = 1;
        for (int i = 1; i < SCO_COUNT; ++i) if (SoloCheat_Label(i)[0] == 0) labels = 0;
        Check(labels && SoloCheat_Label(0)[0] == 0, "every op has a label");
        const UiRect go = SoloCheat_Go();
        op = SCO_NONE; TapRect(go, &op);
        Check(op != SCO_GO, "the GO button is not on the CHEATS page (a tap there is another button's or nothing)");
        Check(Tap(SoloCheat_Panel().x + 1, SoloCheat_Panel().y + SoloCheat_Panel().h - 2, &op) && op == SCO_NONE, "a tap on an empty part of the panel is taken and does nothing");

        TapRect(SoloCheat_Tab(SCP_FLOOR), &op);
        Check(SoloCheat_Page() == SCP_FLOOR, "the FLOOR tab shows the other page");
        Check(TapRect(go, &op) && op == SCO_GO && SoloCheat_Floor() == 1 && SoloCheat_Size() == 64, "GO gives its op and changes nothing picked");
        int noOp = 1;
        for (int i = 1; i <= SCO_PAGE_OPS; ++i) { op = SCO_NONE; TapRect(SoloCheat_Row(i), &op); if (op != SCO_NONE && op != SCO_GO && op != SCO_NEXT_THEME && op != SCO_NEXT_STACK) noOp = 0; }      // (the last rows of the other page lie under GO and the two buttons beside NOW)
        Check(noOp, "the buttons of the other page give none of their ops here (a tap there is a step, a preset, GO or nothing)");

        SoloCheat_Select(1, 64);
        TapRect(SoloCheat_StepBtn(0, 3), &op);       // floor +10
        Check(SoloCheat_Floor() == 11 && op == SCO_NONE, "floor +10 from 1 is 11, and a step is no cheat");
        TapRect(SoloCheat_StepBtn(0, 2), &op);       // +1
        TapRect(SoloCheat_StepBtn(0, 1), &op); TapRect(SoloCheat_StepBtn(0, 1), &op);    // -1 twice
        Check(SoloCheat_Floor() == 10, "+1 and -1 and -1 from 11 is 10");
        for (int i = 0; i < 3; ++i) TapRect(SoloCheat_StepBtn(0, 0), &op);              // -10 three times
        Check(SoloCheat_Floor() == 1, "the floor does not go below 1");
        for (int i = 0; i < 120; ++i) TapRect(SoloCheat_StepBtn(0, 3), &op);
        Check(SoloCheat_Floor() == SOLO_FLOOR_MAX, "or above 999");
        TapRect(SoloCheat_StepBtn(1, 3), &op);       // size +8
        Check(SoloCheat_Size() == 72, "size +8 from 64 is 72");
        TapRect(SoloCheat_StepBtn(1, 2), &op); TapRect(SoloCheat_StepBtn(1, 0), &op);   // +1, -8
        Check(SoloCheat_Size() == 65, "+1 and -8 from 72 is 65");
        for (int i = 0; i < 20; ++i) TapRect(SoloCheat_StepBtn(1, 3), &op);
        Check(SoloCheat_Size() == 128, "the size stops at the cap, 128");
        for (int i = 0; i < 20; ++i) TapRect(SoloCheat_StepBtn(1, 0), &op);
        Check(SoloCheat_Size() == 45, "and at the least, 45");
        int sizesOk = 1, floorsOk = 1;
        for (int k = 0; k < SOLO_PRESETS; ++k) {
            TapRect(SoloCheat_Preset(1, k), &op); if (SoloCheat_Size() != SoloCheat_PresetValue(1, k)) sizesOk = 0;
            TapRect(SoloCheat_Preset(0, k), &op); if (SoloCheat_Floor() != SoloCheat_PresetValue(0, k)) floorsOk = 0;
        }
        Check(sizesOk && floorsOk && SoloCheat_PresetValue(1, 0) == 45 && SoloCheat_PresetValue(1, SOLO_PRESETS - 1) == FLOOR_TILES_MAX, "each preset sets its number; the sizes run from 45 to the cap");
        Check(SoloCheat_PresetValue(0, 3) == 10, "and one of the floor presets is 10, the first boss floor");
        SoloCheat_Select(-5, 9999); Check(SoloCheat_Floor() == 1 && SoloCheat_Size() == FLOOR_TILES_MAX, "picking a number out of range is clamped");
        SoloCheat_Select(0, 0); Check(SoloCheat_Floor() == 1 && SoloCheat_Size() == FLOOR_TILES_MIN, "both ways");
        TapRect(SoloCheat_Tab(SCP_CHEATS), &op);
        Check(SoloCheat_Page() == SCP_CHEATS, "the CHEATS tab brings the first page back");
        SoloCheat_Reset(7, 100);
        Check(!SoloCheat_IsOpen() && SoloCheat_Page() == SCP_CHEATS && SoloCheat_Floor() == 7 && SoloCheat_Size() == 100, "Reset shuts it and picks the floor and size it is given");
    }

    printf("\nA new floor of any size\n");
    {
        static const int SIZES[5] = { 45, 64, 81, 100, 128 }, FLOORS[5] = { 1, 2, 3, 10, 37 };
        const unsigned seed = 0x7A11u;
        BootSized(seed, 64);
        long jumps = 0, badTiles = 0, badHash = 0, badAlive = 0, badSpot = 0, badEvent = 0, badStable = 0, badKind = 0, badNear = 0;
        for (int fi = 0; fi < 5; ++fi)
            for (int si = 0; si < 5; ++si) {
                const int fl = FLOORS[fi], sz = SIZES[si];
                Counters();
                GameSim_JumpToFloor(&sim, fl, sz);
                Drain();
                ++jumps;
                if (sim.window.tiles != sz || sim.map->w != sz || sim.map->h != sz || sim.window.currentFloor != fl || sim.map != FloorWindow_Current(&sim.window) || sim.window.towerSeed != seed) ++badTiles;
                static FloorMap direct;
                GenerateFloorMapSized(&direct, fl, seed, sz, sz);
                if (FgFloorHash(sim.map) != FgFloorHash(&direct)) ++badHash;
                if (!sim.player.alive || sim.vit.hp != VitalsConfig_Get()->maxHealth || sim.seq != SEQ_NONE) ++badAlive;
                const int tx = (int)(sim.player.position.x / TILE_SIZE), tz = (int)(sim.player.position.z / TILE_SIZE);
                if (tx < 0 || tz < 0 || tx >= sz || tz >= sz || Floor_Solid(sim.map, 0, tx, tz)) ++badSpot;
                { float x, z, a; if (!Floor_SpawnPoint(sim.map, Floor_SpawnRoomFor(sim.map, 0, 1), &x, &z, &a) || !Near2(sim.player.position, x, z, 1.5f)) ++badNear; }     // round R5: every floor starts in a spawn room
                if (g_floorEvents < 1 || g_floorArg != fl) ++badEvent;
                FgRecipe rec; GenerateRecipeFor(fl, seed, &rec);
                if ((sim.map->floorKind == FLOOR_KIND_BOSS) != (rec.kind == FLOOR_KIND_BOSS) || (fl % 10 == 0) != (sim.map->floorKind == FLOOR_KIND_BOSS)) ++badKind;
                Idle(60);
                if (!sim.player.alive || sim.window.currentFloor != fl || sim.map->w != sz) ++badStable;
            }
        printf("      %ld jumps (5 floors by 5 sizes, 45 to 128)\n", jumps);
        Check(badTiles == 0, "after a jump the window, the map and the sim all say the floor and size asked for, with the same tower seed");
        Check(badHash == 0, "the floor in play is exactly the floor the tower makes for that number and size (the hash of a direct build)");
        Check(badAlive == 0, "the player is alive with full health and no door in progress");
        Check(badSpot == 0, "and stands on open ground inside the floor");
        Check(badNear == 0, "at the start room on floor 1 and in front of the down door on any other floor");
        Check(badEvent == 0, "a SIMEV_FLOOR with the floor number is queued, for the lights");
        Check(badKind == 0, "floor 10 is a boss floor (the recipe) and no other of these is");
        Check(badStable == 0, "two seconds later the player is still alive on that floor");

        // what is carried stays
        BootSized(seed, 64);
        GameSim_CheatGiveWeapon(&sim, WEAPON_PISTOL);
        Inventory_Add(&sim.inv, ITEM_MEDKIT, 2);
        const int meds = Inventory_Count(&sim.inv, ITEM_MEDKIT), pistolAmmo = Inventory_Count(&sim.inv, Item_ForAmmo(Weapon_Def(WEAPON_PISTOL)->ammo));
        GameSim_CheatToggle(&sim, SIMCHEAT_GOD | SIMCHEAT_FAST);
        GameSim_JumpToFloor(&sim, 7, 100);
        Check(Arsenal_IsEquipped(&sim.arsenal, WEAPON_PISTOL) && sim.arsenal.current == WEAPON_PISTOL && Inventory_Has(&sim.inv, Item_ForWeapon(WEAPON_PISTOL)), "the pistol is still in hand and in the bag");
        Check(Inventory_Count(&sim.inv, ITEM_MEDKIT) == meds && Inventory_Count(&sim.inv, Item_ForAmmo(Weapon_Def(WEAPON_PISTOL)->ammo)) == pistolAmmo, "and the medkits and ammo are as they were");
        Check(sim.cheat == (SIMCHEAT_GOD | SIMCHEAT_FAST), "the switches that were on are still on");
        GameSim_JumpToFloor(&sim, 0, 5);
        Check(sim.window.currentFloor == 1 && sim.window.tiles == FLOOR_TILES_MIN, "a floor below 1 and a size below 45 are made 1 and 45");
        GameSim_JumpToFloor(&sim, 4, 500);
        Check(sim.window.currentFloor == 4 && sim.window.tiles == FLOOR_TILES_MAX && sim.map->w == FLOOR_TILES_MAX, "a size over the cap is made the cap, 128");
        int ok = 1;
        for (int i = 0; i < 12; ++i) { GameSim_JumpToFloor(&sim, 1 + i * 3, (i & 1) ? 128 : 45); Idle(5); if (!sim.player.alive || sim.map->w != ((i & 1) ? 128 : 45)) ok = 0; }
        Check(ok, "twelve jumps in a row, 128 and 45 by turns, leave a live player on the right size each time");
        Slay(); sim.deathT = 1.0f;
        GameSim_JumpToFloor(&sim, 5, 64);
        Check(sim.player.alive && sim.vit.hp == VitalsConfig_Get()->maxHealth && sim.deathT == 0.0f, "a jump from the death screen brings the player back");
    }

    printf("\nThe cheats\n");
    {
        BootSized(1, 45);
        Check(sim.cheat == 0, "no switch is on in a new game");
        GameSim_CheatToggle(&sim, SIMCHEAT_GOD); GameSim_CheatToggle(&sim, SIMCHEAT_GOD);
        Check(sim.cheat == 0, "a switch tapped twice is off again");

        // god mode: standing in the swarm, with and without
        for (int pass = 0; pass < 2; ++pass) {
            BootSized(1, 45);
            if (pass == 1) GameSim_CheatToggle(&sim, SIMCHEAT_GOD);
            const float full = VitalsConfig_Get()->maxHealth;
            Vector3 p = sim.swarm.core; p.y = 0.0f; p.x += 0.4f;
            TeleportPlayer(&sim.player, p, 0.0f); sim.prevEye = sim.player.camera.position;
            Counters();
            Idle(150);
            if (pass == 0) Check(g_hurt > 0 && sim.vit.hp < full, "(without it, standing in the swarm hurts)");
            else Check(g_hurt == 0 && sim.vit.hp == full && sim.player.alive, "god mode: standing in the swarm for 5 seconds does nothing to the player");
        }

        // god mode against a ghoul: one put beside the player, hunting
        for (int pass = 0; pass < 2; ++pass) {
            BootSized(1, 45);
            if (pass == 1) GameSim_CheatToggle(&sim, SIMCHEAT_GOD);
            const float full = VitalsConfig_Get()->maxHealth;
            Enemies_SpawnAt((Vector3){ sim.player.position.x + 0.9f, 0.0f, sim.player.position.z }, 1, true);
            Counters();
            Idle(150);
            if (pass == 0) Check(g_hurt > 0 && sim.vit.hp < full, "(without it, a ghoul beside the player hurts)");
            else Check(g_hurt == 0 && sim.vit.hp == full && sim.player.alive, "god mode: a ghoul beside the player for 5 seconds does nothing to the player");
        }

        // stamina
        for (int pass = 0; pass < 2; ++pass) {
            BootSized(1, 45);
            if (pass == 1) GameSim_CheatToggle(&sim, SIMCHEAT_STAMINA);
            sim.player.stamina = 5.0f; sim.player.exhausted = true;
            Stp(None());
            if (pass == 0) Check(sim.player.stamina < PLAYER_STAMINA_MAX && sim.player.exhausted, "(without it, a tired player stays tired)");
            else Check(sim.player.stamina == PLAYER_STAMINA_MAX && !sim.player.exhausted, "infinite stamina: the stamina is full and the player rested after a step");
        }
        {
            BootSized(1, 45);
            GameSim_CheatToggle(&sim, SIMCHEAT_STAMINA);
            SimCmd c = None(); c.move = (Vector2){ 0.0f, 1.0f }; c.sprint = true;
            int low = 0;
            for (int i = 0; i < 150; ++i) { Stp(c); if (sim.player.stamina < PLAYER_STAMINA_MAX) low = 1; }
            Check(!low && !sim.player.exhausted, "and sprinting for 5 seconds never lowers it");
        }

        // speed
        BootSized(1, 45);
        Stp(None());
        Check(sim.player.speedMul == 0.0f, "(the speed is the ordinary one with no switch)");
        GameSim_CheatToggle(&sim, SIMCHEAT_FAST); Stp(None());
        Check(sim.player.speedMul == 2.0f, "double speed: the controller's speed multiplier is 2 after a step");
        GameSim_CheatToggle(&sim, SIMCHEAT_FAST); Stp(None());
        Check(sim.player.speedMul == 0.0f, "and 0 (ordinary) again when it is switched off");

        // heal
        BootSized(1, 45);
        sim.vit.hp = 7.0f;
        GameSim_CheatHeal(&sim);
        Check(sim.vit.hp == VitalsConfig_Get()->maxHealth, "full heal puts the health at the top");
        Slay();
        GameSim_CheatHeal(&sim);
        Check(!sim.player.alive && sim.vit.hp == 0.0f, "and does not raise the dead");

        // weapons
        BootSized(1, 45);
        int weaponsOk = 1, loaded = 1, bag = 1;
        static const WeaponId W[4] = { WEAPON_PIPE, WEAPON_PISTOL, WEAPON_SHOTGUN, WEAPON_RIFLE };
        for (int i = 0; i < 4; ++i) {
            const int ret = GameSim_CheatGiveWeapon(&sim, W[i]);
            const WeaponDef *d = Weapon_Def(W[i]);
            if (!ret || sim.arsenal.current != W[i] || !Arsenal_IsEquipped(&sim.arsenal, W[i]) || Arsenal_EquippedCount(&sim.arsenal) > ARSENAL_MAX_EQUIPPED) weaponsOk = 0;
            if (!Inventory_Has(&sim.inv, Item_ForWeapon(W[i]))) bag = 0;
            if (d->kind == WEAPON_KIND_GUN && (sim.arsenal.mag[W[i]] != d->magSize || Inventory_Count(&sim.inv, Item_ForAmmo(d->ammo)) < 1)) loaded = 0;
        }
        Check(weaponsOk, "each of the pipe, pistol, shotgun and rifle goes into the hand in turn, and two are held at most");
        Check(bag, "each is in the bag too");
        Check(loaded, "a gun comes loaded, with ammo of its kind in the bag");
        Check(GameSim_CheatGiveWeapon(&sim, WEAPON_PISTOL) && sim.arsenal.current == WEAPON_PISTOL, "giving one that was put away takes it in hand again");
        {
            BootSized(1, 45);
            GameSim_CheatGiveWeapon(&sim, WEAPON_PISTOL); GameSim_CheatGiveWeapon(&sim, WEAPON_SHOTGUN);          // both held, the shotgun in hand
            Check(sim.arsenal.current == WEAPON_SHOTGUN && Arsenal_IsEquipped(&sim.arsenal, WEAPON_PISTOL), "(the pistol is held and the shotgun is in hand)");
            GameSim_CheatGiveWeapon(&sim, WEAPON_PISTOL);
            Check(sim.arsenal.current == WEAPON_PISTOL && Arsenal_EquippedCount(&sim.arsenal) == 2, "giving the one that is held but away takes it in hand, and no third is held");
        }
        sim.arsenal.wear[WEAPON_PIPE] = 3; GameSim_CheatGiveWeapon(&sim, WEAPON_PIPE);
        Check(sim.arsenal.wear[WEAPON_PIPE] == 0, "a pipe is made fresh");
        Check(!GameSim_CheatGiveWeapon(&sim, WEAPON_HANDS) && !GameSim_CheatGiveWeapon(&sim, WEAPON_COUNT), "the hands, and a weapon that does not exist, are refused");
        Slay();
        Check(!GameSim_CheatGiveWeapon(&sim, WEAPON_RIFLE), "and so is a dead player's");

        // infinite ammo: an empty pistol and an empty bag, then the same with a full bag
        for (int pass = 0; pass < 3; ++pass) {
            BootSized(1, 45);
            GameSim_CheatGiveWeapon(&sim, WEAPON_PISTOL);
            const WeaponDef *d = Weapon_Def(WEAPON_PISTOL);
            const ItemId ammoItem = Item_ForAmmo(d->ammo);
            Inventory_Remove(&sim.inv, ammoItem, 999);
            if (pass == 2) Inventory_Add(&sim.inv, ammoItem, 20);
            sim.arsenal.mag[WEAPON_PISTOL] = 0;
            if (pass >= 1) GameSim_CheatToggle(&sim, SIMCHEAT_AMMO);
            const int bagBefore = Inventory_Count(&sim.inv, ammoItem);
            Counters();
            for (int i = 0; i < 120; ++i) { SimCmd c = None(); c.fire = (i & 1) == 0; c.fireHeld = c.fire; Stp(c); }
            if (pass == 0) Check(d->magSize > 0 && g_dry > 0 && g_shots == 0 && sim.arsenal.mag[WEAPON_PISTOL] == 0, "(without it, a pistol with nothing in it and nothing in the bag only clicks)");
            else if (pass == 1) Check(g_shots >= 5 && g_dry == 0 && sim.arsenal.mag[WEAPON_PISTOL] == d->magSize && Inventory_Count(&sim.inv, ammoItem) == 0, "infinite ammo: that pistol fires on for 4 seconds, its magazine is full after, and nothing was put in the bag");
            else Check(g_shots >= 5 && sim.arsenal.mag[WEAPON_PISTOL] == d->magSize && Inventory_Count(&sim.inv, ammoItem) == bagBefore, "and with 20 in the bag, the bag is not spent either");
        }

        // kill all
        BootSized(3, 64);
        GameSim_JumpToFloor(&sim, 6, 64);
        const int before = ActiveEnemies();
        const int killed = GameSim_CheatKillAll(&sim);
        Check(before > 0, "(floor 6 has creatures)");
        Check(killed > 0 && ActiveEnemies() == 0, "kill all ghouls leaves none standing");
        Check(GameSim_CheatKillAll(&sim) == 0, "and a second one finds none");

        // the console and the stairs door
        BootSized(5, 64);
        GameSim_JumpToFloor(&sim, 2, 128);
        Check(GameSim_CheatToConsole(&sim) && FloorGame_NearConsole(&sim.floorGame, sim.player.position), "go to the console: the player is within reach of it (on a floor of 128)");
        GameSim_CheatToDoor(&sim);
        Check(Stair_PortalNear(sim.map, sim.player.position) >= 0, "go to the portal: the player is on a top landing, in reach of the portal");
        sim.seq = SEQ_FADING;
        Check(!GameSim_CheatToConsole(&sim), "neither works while a floor is changing");
        sim.seq = SEQ_NONE;
    }

    printf("\nThemes: the THEME button and the next floor of a theme (round R6)\n");
    {
        BootSized(5, 45);
        SoloCheatOp op = SCO_NONE;
        SoloCheat_Reset(5, 45);
        Tap(SoloCheat_Button().x + 2, SoloCheat_Button().y + 2, &op);
        TapRect(SoloCheat_Tab(SCP_FLOOR), &op);
        Check(TapRect(SoloCheat_Theme(), &op) && op == SCO_NEXT_THEME, "the THEME button of the FLOOR page gives SCO_NEXT_THEME");
        Check(strcmp(SoloCheat_Label(SCO_NEXT_THEME), "THEME") == 0, "and is labelled THEME");
        int ok = 1, found[THEME_COUNT] = { 0 };
        for (int th = 0; th < THEME_COUNT; ++th) {
            int n = 1;
            for (int k = 0; k < 6; ++k) {
                const int next = GameSim_NextThemedFloor(&sim, n, th);
                FgRecipe rec;
                GenerateRecipeFor(next, sim.window.towerSeed, &rec);
                if (rec.theme != th || next == n) ok = 0; else ++found[th];
                n = next;
            }
        }
        Check(ok && found[1] == 6 && found[2] == 6 && found[3] == 6 && found[0] == 6, "NEXT THEME finds, for each of the four themes, six different floors in a row whose recipe has that theme");
        GameSim_JumpToFloor(&sim, GameSim_NextThemedFloor(&sim, 1, THEME_FUNGAL), 64);
        Check(sim.map->theme == THEME_FUNGAL && sim.map->floorKind != FLOOR_KIND_BOSS, "a jump to a fungal floor builds a fungal floor");
    }

    printf("\nThe stacked zone on a small floor: a mezzanine (round R5 follow-up)\n");
    {
        BootSized(5, 45);
        int n = 1;
        for (int tries = 0; tries < 8 && sim.map->stack.levels < 2; ++tries) { n = GameSim_NextStackedFloor(&sim, n); GameSim_JumpToFloor(&sim, n, 45); }
        Check(sim.map->stack.levels == 2 && sim.map->stack.margin == MEZZ_MARGIN_TILES && Floor_Width(sim.map) == 45, "NEXT STACKED on a floor of 45 tiles finds a floor with a mezzanine (it used to find nothing), and the jump builds it");
        if (sim.map->stack.levels == 2) {
            const Connector *c = &sim.map->stack.conn[0];
            float px, pz;
            const bool ok = GameSim_CheatToStair(&sim);
            px = sim.player.position.x; pz = sim.player.position.z;
            Check(ok && sim.player.position.y == 0.0f && Floor_StairU(c, px, pz) < -0.5f && !Floor_Solid(sim.map, 0, Floor_TileOfWorld(px), Floor_TileOfWorld(pz)), "GO TO DECK STAIR puts the player on open floor before the mezzanine's first step");
        }
    }

    printf("\nThe stacked zone: its cheats, and a fall from a deck (round R4)\n");
    {
        BootSized(5, 100);                            // round R5: a stacked zone needs a floor of 100 tiles or more
        int n = 1;
        for (int tries = 0; tries < 8 && sim.map->stack.levels < 2; ++tries) { n = GameSim_NextStackedFloor(&sim, n); GameSim_JumpToFloor(&sim, n, 100); }
        const int stacked = sim.map->stack.levels >= 2;
        Check(stacked, "NEXT STACKED finds a floor with a stacked zone, and the jump builds it");
        if (stacked) {
            const int again = GameSim_NextStackedFloor(&sim, n);
            FgRecipe rec;
            GenerateRecipeFor(again, sim.window.towerSeed, &rec);
            Check(again != n && rec.stackLevels >= 2, "and asked again from there it finds another, whose recipe asks for one");
            Check(GameSim_CheatToStair(&sim) && sim.player.position.y == 0.0f, "GO TO DECK STAIR puts the player on the floor");
            const Connector *c = &sim.map->stack.conn[0];
            float x0, x1, z0, z1;
            Floor_StairRect(c, &x0, &x1, &z0, &z1);
            const float px = sim.player.position.x, pz = sim.player.position.z;
            Check(Floor_StairU(c, px, pz) < -0.5f && Floor_StairU(c, px, pz) > -2.6f && !(px > x0 && px < x1 && pz > z0 && pz < z1), "just before the stair's first step");
            Check(Floor_Solid(sim.map, 0, Floor_TileOfWorld(px), Floor_TileOfWorld(pz)) == false, "on open floor");
            sim.seq = SEQ_FADING;
            Check(!GameSim_CheatToStair(&sim), "it does nothing while a floor is changing");
            sim.seq = SEQ_NONE;

            // a fall: from the deck through the open drop beside the stair
            const bool alongX = c->dir == DIR_EAST || c->dir == DIR_WEST;
            const int off = c->side ? 0 : STAIR_WIDE_TILES;
            const float dropX = ((float)(alongX ? c->x0 + 2 : c->x0 + off)) * TILE_SIZE, dropZ = ((float)(alongX ? c->z0 + off : c->z0 + 2)) * TILE_SIZE;
            GameSim_CheatKillAll(&sim);
            struct { float from; unsigned cheat; const char *what; float lost; } cases[4] = {
                { LEVEL_HEIGHT, 0, "a fall of 6 m from a deck costs 28 health (8 for every metre past 2.5)", PlayerFallDamage(6.0f) },
                { LEVEL_HEIGHT, SIMCHEAT_GOD, "and nothing in god mode", 0.0f },
                { 2.4f, 0, "a drop of 2.4 m costs nothing", 0.0f },
                { 0.6f, 0, "nor a hop off a step", 0.0f },
            };
            for (int k = 0; k < 4; ++k) {
                if ((sim.cheat & SIMCHEAT_GOD) != cases[k].cheat) GameSim_CheatToggle(&sim, SIMCHEAT_GOD);
                GameSim_CheatHeal(&sim);
                sim.player.hitGrace = 0.0f;
                TeleportPlayer(&sim.player, (Vector3){ dropX, cases[k].from, dropZ }, 0.0f);
                sim.player.isGrounded = false;
                const float hp0 = sim.vit.hp;
                float dropSeen = 0.0f;
                for (int i = 0; i < 90; ++i) { Stp(None()); if (sim.player.landedDrop > dropSeen) dropSeen = sim.player.landedDrop; }
                char what[200];
                snprintf(what, sizeof what, "%s (lost %.1f, fell %.2f m)", cases[k].what, hp0 - sim.vit.hp, dropSeen);
                Check(fabsf((hp0 - sim.vit.hp) - cases[k].lost) < 0.5f && sim.player.alive, what);
            }
            if (sim.cheat & SIMCHEAT_GOD) GameSim_CheatToggle(&sim, SIMCHEAT_GOD);
            Check(fabsf(PlayerFallDamage(6.0f) - 28.0f) < 0.01f && PlayerFallDamage(2.5f) == 0.0f && PlayerFallDamage(100.0f) == PLAYER_FALL_DAMAGE_MAX, "(the numbers: 6 m is 28, 2.5 m is nothing, no fall costs more than 60)");
        }
    }

    printf("\nThe same panel in a session\n");
    {
        SoloCheat_Reset(1, FLOOR_TILES_MIN);
        SoloCheat_SetSession(false);
        const UiRect solo = SoloCheat_Button();
        Check(SoloCheat_Pages() == 3 && SoloCheat_Tab(SCP_MORE).w == 0.0f, "single play has three pages: nothing of a session's");
        SoloCheat_SetSession(true);
        const UiRect b = SoloCheat_Button(), p = SoloCheat_Panel();
        Check(SoloCheat_Pages() == 4 && b.y >= 40.0f && !UiRect_Overlaps(b, SessionUI_Stats(true)) && !UiRect_Overlaps(b, SessionUI_Leave()) && !UiRect_Overlaps(b, SessionUI_Inv()) && (b.x != solo.x || b.y != solo.y),
              "a session has a fourth page, and its button sits under the header, clear of STATS, the bag and LEAVE");
        Check(!UiRect_Overlaps(p, SessionUI_Leave()), "the panel does not cover LEAVE");
        int tabs = 1;
        for (int i = 0; i < SoloCheat_Pages(); ++i) {
            const UiRect t = SoloCheat_Tab(i);
            if (t.w < 60.0f || t.x < p.x || t.x + t.w > p.x + p.w || UiRect_Overlaps(t, SoloCheat_Exit())) tabs = 0;
            for (int j = i + 1; j < SoloCheat_Pages(); ++j) if (UiRect_Overlaps(t, SoloCheat_Tab(j))) tabs = 0;
        }
        Check(tabs, "the four tabs fit, do not overlap, and are clear of the X");
        SoloCheatOp op = SCO_NONE;
        SoloCheat_Tap(b.x + b.w * 0.5f, b.y + b.h * 0.5f, &op);
        SoloCheat_Tap(SoloCheat_Tab(SCP_MORE).x + 4.0f, SoloCheat_Tab(SCP_MORE).y + 4.0f, &op);
        Check(SoloCheat_IsOpen() && SoloCheat_Page() == SCP_MORE, "MORE opens");
        int rows = 1;
        for (int i = SCO_MORE_FIRST; i <= SCO_MORE_LAST; ++i) {
            const UiRect r = SoloCheat_MoreRow(i);
            op = SCO_NONE;
            if (!(r.h >= 24.0f && r.x >= p.x && r.y >= p.y + 40.0f && r.x + r.w <= p.x + p.w && r.y + r.h <= p.y + p.h)) rows = 0;
            if (!SoloCheat_Tap(r.x + r.w * 0.5f, r.y + r.h * 0.5f, &op) || (int)op != i || !SoloCheat_Label(i)[0]) rows = 0;
            for (int j = i + 1; j <= SCO_MORE_LAST; ++j) if (UiRect_Overlaps(r, SoloCheat_MoreRow(j))) rows = 0;
        }
        Check(rows, "each of its buttons fits, is big enough for a thumb, and gives its own cheat");
        SoloCheat_SetSession(false);
        Check(SoloCheat_Page() == SCP_CHEATS && SoloCheat_Pages() == 3, "leaving the session, MORE is gone and the page goes back");
        SoloCheat_Close();
    }

    printf("\n%s (%d failure%s of %d checks)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s", g_checks);
    return g_failures ? 1 : 0;
}
#endif
