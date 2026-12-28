// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/sim.md, section "game_sim.h and game_sim.c"
// ============================================================================
#include "game_sim.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "raymath.h"
#include "../net/net_modes.h"
#include "../obstacles/obstacles.h"
#include "../projectiles/projectiles.h"
#include "../weapons/gunfire.h"
#include "../weapons/pickups.h"
#include "../inventory/bag_rules.h"
#include "../inventory/torch_rules.h"
#include "../enemies/enemy_manager.h"
#include "../floor/floor_game.h"
#include "../floor/floor_run.h"
#include "../swarm/swarm_config.h"
#include "../dungeon/floor_access.h"
#include "../dungeon/dungeon_generator.h"
#include "../floorgen/fg_levels.h"
#include "../dungeon/staircase.h"
#include "../dungeon/stair_collision.h"
#include "../dungeon/floor_elevator.h"

// This file is what SimTick and the functions around it in main.c became, moved as they were (docs/sim.md, "How it was moved"). The
// three differences, all in how the outside world is told: a message is Say(), a sound is Snd(), and the lights, the fade and the
// markers are events (SimEvent): the code that used to call Toast, AudioEvents_* and set the fade and marker variables now posts them
// to s->events, and main.c plays them after the steps.

static void Say(GameSim *s, const char *text) { SimEvents_PushToast(&s->events, text); }
static void SayF(GameSim *s, const char *fmt, ...)
{
    char buf[SIM_EVENT_TEXT];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    SimEvents_PushToast(&s->events, buf);
}
static void Snd(GameSim *s, SimSound sound, int arg) { SimEvents_PushSound(&s->events, sound, arg); }

// ResolveProjectileHits takes a function with no user pointer, so the step points this at the simulation it is running.
static GameSim *g_hitSim = NULL;

// ---- items and pickups -------------------------------------------------------------------------------
static void SpawnFloorPickups(GameSim *s, const FloorMap *map, int floorNumber)
{
    unsigned owned = 0;                                // which weapons the player carries, so a weapon already owned turns into its ammo
    for (int w = WEAPON_HANDS + 1; w < WEAPON_COUNT; ++w)
        if (Inventory_Has(&s->inv, Item_ForWeapon((WeaponId)w))) owned |= WEAPON_BIT(w);
    if (Inventory_Has(&s->inv, ITEM_FLASHLIGHT)) owned |= OWNED_FLASHLIGHT;
    Pickups_SpawnForFloor(map, floorNumber, owned);
}

// What the inventory reported, as messages and sounds.
static void DrainInventory(GameSim *s)
{
    InvEvent ev;
    while (Inventory_PopEvent(&s->inv, &ev)) {
        switch (ev.kind) {
            case INV_EV_ADDED:
                if (ev.count > 1) SayF(s, "+%d %s", ev.count, Item_Name(ev.item));
                else              SayF(s, "PICKED UP: %s", Item_Name(ev.item));
                Snd(s, SIMSND_PICKUP, 0);
                break;
            case INV_EV_FULL:     Say(s, "INVENTORY FULL"); break;
            case INV_EV_EQUIPPED: SayF(s, "IN HAND: %s", Item_Name(ev.item)); break;
            case INV_EV_USED:     SayF(s, "USED %s", Item_Name(ev.item)); Snd(s, SIMSND_USEITEM, 0); break;
            default: break;
        }
    }
}

static unsigned SwarmHitsTotal(const GameSim *s)  { return s->swarmHitsBase + Swarm_HitsLanded(&s->swarm); }
static unsigned SwarmKillsTotal(const GameSim *s) { return s->swarmKillsBase + Swarm_KillsLanded(&s->swarm); }

// ---- the swarm, doors, death ---------------------------------------------------------------------
// One swarm per floor from first_floor, then every_n_floors, placed from the floor's own seed. Its health is a box in the middle of it.
static void SpawnFloorSwarm(GameSim *s, const FloorMap *map, int floor)
{
    s->swarmHitsBase += Swarm_HitsLanded(&s->swarm);
    s->swarmKillsBase += Swarm_KillsLanded(&s->swarm);
    Swarm_SpawnForFloor(&s->swarm, SwarmConfig_Get(), map, floor);       // the same rule a session's server uses (net_swarm.c)
}

static bool HitAnything(Vector3 pos, float radius, float damage)
{
    return CheckAndHandleEnemyDamage(pos, radius, damage) || Swarm_Hit(&g_hitSim->swarm, pos, radius, damage);
}

static void SpawnPoint(const GameSim *s, const FloorMap *map, Vector3 *pos, float *yaw);

// The stair clock starts on a floor. Its monsters walk at the clock's speed: normal until the portals open.
static void BeginClock(GameSim *s, const FloorMap *map, bool cleared, bool viaElevator)
{
    FloorGame_NewFloor(&s->floorGame, map, s->window.currentFloor, cleared, viaElevator, &s->events);
    Enemies_SetRage(FloorGame_Rage(&s->floorGame));
}

// Up to the next floor: by a portal at the top of a staircase (the player stands in front of that floor's spawn room afterwards), or by the elevator
// (the player stays where they stand in the car, which is on the same place on every floor). The tower only goes one way.
static FloorMap *NextFloor(GameSim *s, bool viaElevator)
{
    if (!FloorWindow_Advance(&s->window, +1)) return FloorWindow_Current(&s->window);

    FloorMap *map = FloorWindow_Current(&s->window);
    Projectiles_Clear();                        // nothing flies from one floor into the next
    SpawnEnemiesForFloor(map, s->window.currentFloor);
    SpawnFloorSwarm(s, map, s->window.currentFloor);
    SpawnFloorPickups(s, map, s->window.currentFloor);
    SimEvents_Push(&s->events, SIMEV_FLOOR, s->window.currentFloor);     // the lights of this floor are made by whoever draws it
    s->floorCleared = false;
    BeginClock(s, map, false, viaElevator);
    if (viaElevator && Floor_ElevatorSocket(map)) {
        Floor_ElevatorDoorSet(map, true);        // the car's door is open on arrival
        s->player.position.y = 0.0f;
        TeleportPlayer(&s->player, (Vector3){ s->player.position.x, 0.0f, s->player.position.z }, s->player.yaw);
    } else {
        Vector3 pos;
        float yaw;
        SpawnPoint(s, map, &pos, &yaw);
        TeleportPlayer(&s->player, pos, yaw);
    }
    s->prevEye = s->player.camera.position;
    s->prevAim = s->player.aimBlend; s->prevLean = s->player.leanBlend;
    return map;
}

static void TrySlide(GameSim *s)
{
    if (PlayerTrySlide(&s->player)) return;
    if (PlayerSprintingForward(&s->player) && s->player.stamina < STAMINA_SLIDE_COST) Say(s, "TOO TIRED TO SLIDE");
}

// A dive is asked for with the stick as it is now; the controller reads the direction from it.
static void TryDive(GameSim *s, Vector2 move)
{
    if (PlayerTryDive(&s->player, move)) return;
    if (PlayerDiveAvailable(&s->player) && (s->player.exhausted || s->player.stamina < STAMINA_DIVE_COST)) Say(s, "TOO TIRED TO DIVE");
}

// Where the player starts or comes back to life, on every floor: in the spawn room that the floor's rotation gives the player's team (round R5; a
// single player is team 0 of 1). A floor built by hand, with no spawn room, uses the first start room, or the foot of the first staircase.
static void SpawnPoint(const GameSim *s, const FloorMap *map, Vector3 *pos, float *yaw)
{
    float x, z, a;
    (void)s;
    if (Floor_SpawnPoint(map, Floor_SpawnRoomFor(map, 0, 1), &x, &z, &a) || Floor_StartPoint(map, 0, &x, &z, &a)) {
        *pos = (Vector3){ x, 0.0f, z };
        *yaw = a;
        return;
    }
    *pos = (Vector3){ map->startX, 0.0f, map->startZ };
    *yaw = 0.0f;
}

// ---- health: the one model ---------------------------------------------------------------------------------------
// Single play keeps the player's health in NetVitals, as a session does (docs/vitals.md), and its rules for being out are the SOLO row of modes.mdix: no
// downed state, back after respawn_secs. The controller only knows whether the player is up (`alive`) and the grace after a blow.
static const NetMode *SoloMode(void)
{
    static const NetMode fallback = { .id = "solo", .name = "SOLO", .teams = 1, .downed = false, .respawnSecs = DEATH_TOTAL_SECS, .protectSecs = 0.0f, .hosted = false };       // a modes.mdix with no such row: the same numbers
    const int i = NetModes_Find("solo");
    return i >= 0 ? NetModes_Get(i) : &fallback;
}

static void SyncAlive(GameSim *s)
{
    if (!SoloMode()->downed && s->vit.status == NETV_DOWNED) NetVitals_Kill(&s->vit);        // at 0 health a player of this mode is out at once
    s->player.alive = s->vit.status == NETV_ALIVE;
}

// Health taken (a blow, a fall): the extra health goes first. True when it changed anything.
static bool Hurt(GameSim *s, float amount)
{
    const bool hurt = NetVitals_Damage(&s->vit, VitalsConfig_Get(), amount);
    SyncAlive(s);
    return hurt;
}

static void RespawnPlayer(GameSim *s)
{
    ResetPlayerHit(&s->player);
    NetVitals_Init(&s->vit, VitalsConfig_Get());
    Vector3 pos;
    float yaw;
    SpawnPoint(s, s->map, &pos, &yaw);
    TeleportPlayer(&s->player, pos, yaw);
    s->prevEye = s->player.camera.position;
    s->prevAim = s->player.aimBlend; s->prevLean = s->player.leanBlend;
    Projectiles_Clear();
    SpawnEnemiesForFloor(s->map, s->window.currentFloor);
    SpawnFloorSwarm(s, s->map, s->window.currentFloor);
    SpawnFloorPickups(s, s->map, s->window.currentFloor);
    BeginClock(s, s->map, s->floorCleared, false);       // the clock starts again on a floor that had one
    for (int c = 0; c < CORNERS; ++c) s->portalOpen[c] = 0.0f;
    if (Floor_ElevatorSocket(s->map)) Floor_ElevatorDoorSet(s->map, false);
    s->seq = SEQ_NONE;
    s->fadeOut = 0.0f;
    SimEvents_Push(&s->events, SIMEV_FADE_IN, 0);
    s->deathT = 0.0f;
    if (s->torch.on) Flashlight_Toggle(&s->torch);       // it comes back switched off, with what charge it had
    SimEvents_Push(&s->events, SIMEV_RESET_AUDIO, 0);
}

// A death in single play restarts the match (the SOLO mode, docs/modes.md): the same tower from floor one, a new run with nothing in the bag and the fists in hand.
// What the player switched on for testing (the cheats) stays on. The file-scope modules (creatures, shots, props) are started again as a new game starts them.
static void RestartRun(GameSim *s)
{
    const uint32_t seed = s->window.towerSeed;
    const int tiles = s->window.tiles;
    const unsigned cheat = s->cheat;
    const unsigned long steps = s->steps;                    // the count of steps that have run goes on (a run that is started again is not a new clock)
    const uint32_t calls = s->floorGame.calls;               // and so does where the clock's next monster appears
    GameSim_InitSized(s, seed, tiles);
    s->steps = steps;
    s->floorGame.calls = calls;
    InitObstaclesSystem();
    InitProjectilesSystem();
    InitEnemiesSystem();
    s->cheat = cheat;
    GameSim_Begin(s);
    SimEvents_Push(&s->events, SIMEV_FADE_IN, 0);
    SimEvents_Push(&s->events, SIMEV_RESET_AUDIO, 0);
}

// ---- inventory actions ---------------------------------------------------------------------------
void GameSim_FlatForward(const GameSim *s, float *fx, float *fz)
{
    const float x = s->player.camera.target.x - s->player.camera.position.x, z = s->player.camera.target.z - s->player.camera.position.z;
    const float l = sqrtf(x * x + z * z);
    *fx = l > 0.001f ? x / l : 0.0f;
    *fz = l > 0.001f ? z / l : 1.0f;
}

// Rounds of a gun's own kind go into the bag; whatever does not fit is left on the floor beside the player.
static void GiveRounds(GameSim *s, const WeaponDef *gun, int rounds)
{
    if (rounds <= 0 || gun->ammo == AMMO_NONE) return;
    const int added = Inventory_Add(&s->inv, Item_ForAmmo(gun->ammo), rounds);
    if (added >= rounds) return;
    float fx, fz;
    GameSim_FlatForward(s, &fx, &fz);
    Pickups_Drop(s->map, s->player.position, fx, fz, Pickup_ForAmmo(gun->ammo), rounds - added);
}

// A melee weapon that wore out is gone: out of the hand and out of the bag.
static void BreakWeapon(GameSim *s, WeaponId id)
{
    const ItemId item = Item_ForWeapon(id);
    Arsenal_Remove(&s->arsenal, id);
    Inventory_Remove(&s->inv, item, 1);
    SayF(s, "%s BROKE", Item_Name(item));
    Snd(s, SIMSND_BREAK, 0);
}

// Why the reload button did nothing, for the player. Silent for what is not a reload at all (hands, pipe, a reload already running).
static void SayWhyNoReload(GameSim *s)
{
    const WeaponDef *d = Weapon_Def(s->arsenal.current);
    if (d->kind != WEAPON_KIND_GUN || d->magSize <= 0 || s->arsenal.reloading) return;
    if (s->arsenal.mag[s->arsenal.current] >= d->magSize) Say(s, "MAGAZINE FULL");
    else if (s->arsenal.ammo <= 0) Say(s, "NO SPARE AMMO");
}

static void DropSlotImpl(GameSim *s, int slot)
{
    if (slot < 0 || slot >= INV_SLOTS || s->inv.slots[slot].item == ITEM_NONE) return;
    const ItemId item = s->inv.slots[slot].item;
    float fx, fz;
    GameSim_FlatForward(s, &fx, &fz);
    const WeaponDef *heldGun = Item_Equippable(item) ? Weapon_Def(Item_Weapon(item)) : NULL;
    const int carried = item == ITEM_FLASHLIGHT ? (int)(s->torch.charge + 0.5f)                                                         // a dropped flashlight keeps its charge (seconds)
                      : (heldGun && heldGun->kind == WEAPON_KIND_GUN ? s->arsenal.mag[heldGun->id] : 1);                             // and a gun the rounds in it
    const BagDrop dropped = BagRules_Drop(&s->inv, slot, Pickups_Pool(), s->map, s->player.position, fx, fz, carried);
    if (dropped == BAGDROP_STAIRS) { Say(s, "CANNOT DROP HERE"); return; }
    if (dropped != BAGDROP_DONE) { Say(s, "NO ROOM TO DROP"); return; }
    if (item == ITEM_FLASHLIGHT) Flashlight_Init(&s->torch);
    if (Item_Equippable(item)) {
        const WeaponDef *gone = Weapon_Def(Item_Weapon(item));
        Arsenal_Remove(&s->arsenal, gone->id);
        Arsenal_TakeMag(&s->arsenal, gone->id);                           // the rounds that were in the gun stay with it, on the floor (picking it up gives them back)
    }
    SayF(s, "DROPPED %s", Item_Name(item));
}

// What the rules (inventory/torch_rules.h) said, as a message and a sound.
static void SayTorch(GameSim *s, TorchResult r, float added)
{
    switch (r) {
        case TORCH_NO_FLASHLIGHT:    Say(s, "NO FLASHLIGHT TO LOAD IT INTO"); break;
        case TORCH_FULL:             Say(s, "FLASHLIGHT IS FULL"); break;
        case TORCH_FLAT_NO_BATTERY:  Say(s, "FLASHLIGHT IS FLAT. NO BATTERY"); break;
        case TORCH_LOADED:           SayF(s, "BATTERY LOADED   +%d SECONDS", (int)(added + 0.5f)); Snd(s, SIMSND_BATTERY, 0); s->torchLowWarned = false; break;
        case TORCH_SWITCHED:         Snd(s, SIMSND_FLASHLIGHT, s->torch.on); break;
        case TORCH_NOTHING:          break;
    }
}

static void LoadBattery(GameSim *s)
{
    float added;
    const TorchResult r = TorchRules_LoadBattery(&s->inv, &s->torch, &added);
    SayTorch(s, r, added);
}

static void ToggleTorch(GameSim *s)
{
    float added;
    const TorchResult r = TorchRules_Toggle(&s->inv, &s->torch, s->player.alive, &added);
    SayTorch(s, r, added);
}

// A consumable that works over time (the stim shot: stamina fills fast for a few seconds and a little health comes back). Which one it is is the data's
// to say: any consumable whose row in assets/config/items.mdix has effect_secs above 0 comes here, with its own seconds, stamina rate and heal. One at a
// time: a second one is refused while the first is working, so a stray tap does not waste it.
static void UseTimed(GameSim *s, int slot, ItemId item)
{
    if (!PlayerTryStim(&s->player, Item_EffectSecs(item), Item_StaminaRate(item), Item_HealAmount(item))) { SayF(s, "%s IS STILL WORKING", Item_Name(item)); return; }
    Inventory_RemoveAt(&s->inv, slot, 1);
    Inventory_Post(&s->inv, INV_EV_USED, item, 1);
}

static void UseSlotImpl(GameSim *s, int slot)
{
    const ItemId item = s->inv.slots[slot].item;
    const BagUse use = BagRules_Use(item);
    if (use == BAGUSE_TORCH) { ToggleTorch(s); return; }
    if (use == BAGUSE_BATTERY) { LoadBattery(s); return; }
    if (use == BAGUSE_TIMED) { UseTimed(s, slot, item); return; }
    if (use == BAGUSE_HEAL) {
        if (NetVitals_GiveExtra(&s->vit, VitalsConfig_Get(), Item_HealAmount(item))) {         // a medkit is extra health, as in a session
            Inventory_RemoveAt(&s->inv, slot, 1);
            Inventory_Post(&s->inv, INV_EV_USED, item, 1);
            SimEvents_Push(&s->events, SIMEV_HEAL_FLASH, 0);
        } else {
            Say(s, "EXTRA HEALTH IS FULL");
        }
    }
}

static void EquipSlotImpl(GameSim *s, int slot)
{
    const ItemId item = s->inv.slots[slot].item;
    const WeaponId w = Item_Weapon(item);
    if (Arsenal_IsEquipped(&s->arsenal, w)) {
        if (s->arsenal.current == w) { Arsenal_Remove(&s->arsenal, w); SayF(s, "PUT AWAY %s. STILL IN THE BAG", Item_Name(item)); }
        else if (Arsenal_Equip(&s->arsenal, w)) Inventory_Post(&s->inv, INV_EV_EQUIPPED, item, 1);
        return;
    }
    if (Arsenal_Give(&s->arsenal, w)) { Inventory_Post(&s->inv, INV_EV_EQUIPPED, item, 1); return; }
    if (s->arsenal.current == WEAPON_HANDS) { Say(s, "BOTH PLACES TAKEN. HOLD ONE TO SWAP IT"); return; }
    const WeaponId out = s->arsenal.current;
    if (Arsenal_Replace(&s->arsenal, w, out)) {
        SayF(s, "SWAPPED IN %s. %s IS IN THE BAG", Item_Name(item), Weapon_Def(out)->name);
        Inventory_Post(&s->inv, INV_EV_EQUIPPED, item, 1);
    }
}

void GameSim_DropSlot(GameSim *s, int slot)  { DropSlotImpl(s, slot);  DrainInventory(s); }
bool GameSim_UseItem(GameSim *s, ItemId item)
{
    if (!s->player.alive || s->seq != SEQ_NONE) return false;
    const int i = BagRules_FirstSlot(&s->inv, item);
    if (i < 0) return false;
    GameSim_UseSlot(s, i);
    return true;
}

void GameSim_UseSlot(GameSim *s, int slot)   { UseSlotImpl(s, slot);   DrainInventory(s); }
void GameSim_EquipSlot(GameSim *s, int slot) { EquipSlotImpl(s, slot); DrainInventory(s); }

// What a shot fired now would scatter by: the gun's own spread (cold to hot), narrower the further into aiming down the sights the player is.
float GameSim_SpreadDeg(const GameSim *s)
{
    float spread = Arsenal_SpreadDeg(&s->arsenal);
    const WeaponDef *held = Weapon_Def(s->arsenal.current);
    if (held->kind == WEAPON_KIND_GUN && held->adsSpreadMul > 0.0f)
        spread *= 1.0f + (held->adsSpreadMul - 1.0f) * PlayerAimAmount(&s->player);
    return spread;
}

// The slide button is there only while the player is running forward (or sliding): a slide starts from a forward sprint.
bool GameSim_SlideButtonShown(const GameSim *s) { return s->player.alive && (PlayerSprintingForward(&s->player) || s->player.sliding); }

// The dive button is there in the air after a sprinting jump, until the dive starts (it is drawn in the slide button's place).
bool GameSim_DiveButtonShown(const GameSim *s) { return PlayerDiveAvailable(&s->player); }

// ---- the step ----------------------------------------------------------------------------------------
void GameSim_FindNear(const GameSim *s, int *nearDoor, int *nearPickup, bool *nearConsole)
{
    *nearDoor = -1;
    if (s->seq == SEQ_NONE) *nearDoor = Stair_PortalNear(s->map, s->player.position);
    *nearPickup = -1;
    if (s->seq == SEQ_NONE && s->player.alive && *nearDoor < 0) *nearPickup = Pickups_NearestWeapon(s->player.position, PICKUP_REACH);
    // The unlock console: USE is held there, not tapped. A door or a pickup in reach comes first.
    *nearConsole = *nearDoor < 0 && *nearPickup < 0 && s->seq == SEQ_NONE && s->player.alive && FloorGame_NearConsole(&s->floorGame, s->player.position);
}

// One step of the rules. cmd is what the player wanted since the last step.
void GameSim_Step(GameSim *s, SimCmd cmd)
{
    const float dt = SIM_STEP_SECS;
    bool restart = false;                         // the player has been out long enough: the run starts again when this step is done
    if (s->blockToastT > 0.0f) s->blockToastT -= dt;
    Enemies_BeginTick();                          // remembers where the monsters are, for drawing between steps
    Swarm_BeginTick(&s->swarm);                    // and every dot of the swarm
    s->prevEye = s->player.camera.position;
    s->prevAim = s->player.aimBlend; s->prevLean = s->player.leanBlend;
    Pickups_Update(dt);

    // Ammo boxes are picked up by walking over them; a weapon or a medkit needs the USE button.
    if (s->seq == SEQ_NONE && s->player.alive) {
        ItemId blocked;
        BagRules_CollectAmmo(&s->inv, Pickups_Pool(), s->player.position, &blocked);
        if (blocked != ITEM_NONE && s->blockToastT <= 0.0f) { SayF(s, "%s FULL", Item_Name(blocked)); s->blockToastT = 2.0f; }
    }
    int nearDoor, nearPickup; bool nearConsole;
    GameSim_FindNear(s, &nearDoor, &nearPickup, &nearConsole);

    // Nothing is live while a door opens or the player is dead, and with the inventory open only walking is.
    if (s->seq != SEQ_NONE || !s->player.alive || s->invOpen) {
        cmd.jump = cmd.fire = cmd.fireHeld = cmd.use = cmd.swap = cmd.light = cmd.slide = cmd.reload = cmd.useHeld = cmd.dive = false;
        cmd.equip = cmd.useItem = 0;
        if (s->seq != SEQ_NONE || !s->player.alive) cmd.move = (Vector2){ 0 };
    }
    if (cmd.light && Inventory_Has(&s->inv, ITEM_FLASHLIGHT)) ToggleTorch(s);
    if (cmd.useItem) GameSim_UseItem(s, (ItemId)cmd.useItem);
    if (cmd.equip && s->seq == SEQ_NONE && s->player.alive) {              // the weapon wheel: take that weapon in hand (the fists, or one that is held)
        const int w = cmd.equip - 1;
        if (w >= 0 && w < WEAPON_COUNT && (w == WEAPON_HANDS || s->arsenal.owned[w])) Arsenal_Equip(&s->arsenal, (WeaponId)w);
    }
    if (cmd.slide) TrySlide(s);
    if (cmd.dive) TryDive(s, cmd.move);

    // A portal that has not opened yet: USE only says so (an open one takes whoever steps into it, below).
    if (cmd.use && nearDoor >= 0 && !FloorGame_PortalOpen(&s->floorGame)) Say(s, "THE PORTAL IS LOCKED. DO THE TERMINAL");
    if (cmd.use && nearDoor < 0 && nearPickup >= 0 && s->seq == SEQ_NONE && s->player.alive) {
        ItemId item;
        int count;
        if (BagRules_Take(&s->inv, Pickups_Pool(), nearPickup, &item, &count)) {
            if (item == ITEM_FLASHLIGHT) { Flashlight_Give(&s->torch, (float)count); Say(s, "FLASHLIGHT. TAP LIGHT, OR PRESS L"); }
            // A new weapon goes straight into the hand when there is a free place for it. With both places taken it stays in the
            // bag, to be swapped in from the inventory screen.
            if (Item_Equippable(item) && !Arsenal_Give(&s->arsenal, Item_Weapon(item)) && !Arsenal_IsEquipped(&s->arsenal, Item_Weapon(item)))
                Say(s, "IN THE BAG. SWAP IT IN FROM THE INVENTORY");
            const WeaponDef *gun = Item_Equippable(item) ? Weapon_Def(Item_Weapon(item)) : NULL;
            if (gun && gun->kind == WEAPON_KIND_GUN) {
                // A gun comes with the rounds that are in it (a new one: its clip; one put down: what was left in it): the first go into the
                // gun's magazine, the rest into the bag (all of it into the bag for a gun with no magazine). Anything that does not fit is left
                // on the floor beside the player.
                const int loaded = Arsenal_Fill(&s->arsenal, gun->id, count);
                GiveRounds(s, gun, count - loaded);
            }
        } else {
            Inventory_Post(&s->inv, INV_EV_FULL, item, count);
        }
    }
    if (cmd.swap && s->seq == SEQ_NONE && s->player.alive) Arsenal_Cycle(&s->arsenal);
    if (s->seq != SEQ_NONE || !s->player.alive) {
        cmd.move = (Vector2){ 0 };
        cmd.jump = false;
        cmd.fire = false;
    }

    // Sprint: the move stick pushed all the way out ahead (the icon above it turns yellow), or Shift. The controller holds
    // it back when the player is too tired. The camera was already turned this frame; the step only moves the body.
    s->player.wantSprint = cmd.sprint;
    // Aiming down sights: holding the fire pad (or F, or the left mouse button) with a gun in hand that is ready, and not reloading.
    // The gun's numbers are taken only while the player is at the hip, so swapping guns while aimed cannot jump the view.
    {
        const WeaponDef *held = Weapon_Def(s->arsenal.current);
        const bool gun = held->kind == WEAPON_KIND_GUN;
        if (gun && s->player.aimBlend <= 0.0f) {
            s->player.adsFov = held->adsFov; s->player.adsSecs = held->adsSecs; s->player.adsMoveMul = held->adsMoveMul;
        }
        s->player.wantAim = gun && cmd.fireHeld && !s->arsenal.reloading && s->arsenal.equipT >= 0.6f && s->seq == SEQ_NONE && !s->invOpen;
    }
    // Leaning, like the sights, is for a gun in hand (put the gun away and the lean lets go). The controller does the rest by itself: it
    // finds the corner and leans toward the opening (no button).
    s->player.leanAllowed = Weapon_Def(s->arsenal.current)->kind == WEAPON_KIND_GUN;
    s->player.speedMul = (s->cheat & SIMCHEAT_FAST) ? 2.0f : 0.0f;                 // 0 is the ordinary speed
    if (s->cheat & SIMCHEAT_STAMINA) { s->player.stamina = PLAYER_STAMINA_MAX; s->player.staminaDelay = 0.0f; s->player.exhausted = false; }
    const float stimBefore = s->player.stimLeft;
    PlayerStep(&s->player, cmd.move, dt, s->map);
    if (s->player.stimLeft < stimBefore)                                                // a stim shot gives its health back as it runs out, as the server does for a player
        NetVitals_Heal(&s->vit, VitalsConfig_Get(), s->player.stimHealRate * (stimBefore - s->player.stimLeft));
    if (s->player.landedDrop > PLAYER_FALL_SAFE_DROP && s->player.alive && !(s->cheat & SIMCHEAT_GOD)) {      // a long fall (off a deck) costs health
        Hurt(s, PlayerFallDamage(s->player.landedDrop));
        s->player.hitGrace = PLAYER_HIT_GRACE_SECS;
        s->player.hitFlash = 1.0f;
        s->player.shake = 1.0f;
        Snd(s, SIMSND_HURT, 0);
    }
    if (cmd.jump) PlayerTryJump(&s->player);
    if (s->cheat & SIMCHEAT_STAMINA) { s->player.stamina = PLAYER_STAMINA_MAX; s->player.staminaDelay = 0.0f; s->player.exhausted = false; }

    // --- PORTALS AND THE ELEVATOR: fade out, change floor ---
    {
        const bool open = FloorGame_PortalOpen(&s->floorGame);
        for (int c = 0; c < CORNERS; ++c) s->portalOpen[c] = (open && Floor_StairActive(s->map, c)) ? 1.0f : 0.0f;
    }
    if (s->seq == SEQ_NONE && s->player.alive && FloorGame_PortalOpen(&s->floorGame)) {
        const int c = Stair_PortalNear(s->map, s->player.position);
        if (c >= 0) { s->seq = SEQ_FADING; s->seqDoor = c; s->fadeOut = 0.0f; Snd(s, SIMSND_DOOR, 0); }       // a player who steps into an open portal is taken through it
    }
    if (s->seq == SEQ_FADING) {
        s->fadeOut += dt / DOOR_FADE_SECS;
        if (s->fadeOut >= 1.0f) {
            s->map = NextFloor(s, s->seqDoor < 0);
            for (int c = 0; c < CORNERS; ++c) s->portalOpen[c] = 0.0f;
            s->seq = SEQ_NONE;
            s->fadeOut = 0.0f;
            SimEvents_Push(&s->events, SIMEV_FADE_IN, 0);
        }
    }

    Vector3 lookDir = Vector3Normalize(Vector3Subtract(s->player.camera.target, s->player.camera.position));
    // Attack with whatever is in hand: punch, swing or fire.
    const AimFrame aim = Aim_FromCamera(&s->player.camera);
    ArsenalEvents weaponEv;
    // The inventory holds the rounds, of the kind the weapon in hand uses; the arsenal spends them.
    const WeaponId heldNow = s->arsenal.current;
    s->arsenal.ammo = BagRules_Reserve(&s->inv, heldNow);
    const int ammoBefore = s->arsenal.ammo;
    const float spreadBefore = GameSim_SpreadDeg(s);                                // a shot uses the spread from before it heated the gun
    const WeaponDef *heldGun = Weapon_Def(s->arsenal.current);
    const bool infAmmo = (s->cheat & SIMCHEAT_AMMO) && heldGun->kind == WEAPON_KIND_GUN;
    if (infAmmo && heldGun->magSize > 0) s->arsenal.mag[s->arsenal.current] = heldGun->magSize;
    if (cmd.reload && !Arsenal_StartReload(&s->arsenal)) SayWhyNoReload(s);         // (the reserve is set just above: a reload draws on it)
    Arsenal_Update(&s->arsenal, dt, cmd.fire, &weaponEv);
    if (infAmmo) { if (heldGun->magSize > 0) s->arsenal.mag[s->arsenal.current] = heldGun->magSize; else s->arsenal.ammo = ammoBefore; }     // nothing was spent
    BagRules_Spend(&s->inv, heldNow, ammoBefore, s->arsenal.ammo);
    if (weaponEv.shot) { Gunfire_Shoot(weaponEv.def, &aim, s->map, spreadBefore, &s->shotRng); Snd(s, SIMSND_SHOT, weaponEv.def->id); }
    if (weaponEv.dryFire) Snd(s, SIMSND_DRYFIRE, 0);
    if (weaponEv.reloadStart) Snd(s, SIMSND_RELOAD, 0);
    if (weaponEv.reloadRound) Snd(s, SIMSND_RELOAD, 1);
    if (weaponEv.reloadDone) Snd(s, SIMSND_RELOAD, weaponEv.def->reloadPerRound ? 3 : 2);
    if (weaponEv.impact) {
        // Aim along the floor plane: a swing hits what is in front of the player, level with the eye.
        const float fl = sqrtf(lookDir.x * lookDir.x + lookDir.z * lookDir.z);
        const float fx = fl > 0.001f ? lookDir.x / fl : 0.0f, fz = fl > 0.001f ? lookDir.z / fl : 1.0f;
        const int meleeHits = EnemiesMeleeHit(s->map, s->player.camera.position, fx, fz, weaponEv.def->reach, weaponEv.def->arcDeg,
                                              weaponEv.def->damage, weaponEv.def->knockback)
                              + Swarm_MeleeHit(&s->swarm, s->player.camera.position, fx, fz, weaponEv.def->reach, weaponEv.def->arcDeg, weaponEv.def->damage);
        Snd(s, SIMSND_MELEE, meleeHits > 0);
        if (meleeHits > 0 && Arsenal_Wear(&s->arsenal, weaponEv.def->id, 1)) BreakWeapon(s, weaponEv.def->id);   // a swing that lands wears it
    }

    // Move projectiles, then let any that touch an active enemy damage it and disappear
    UpdateProjectilesSystem(dt);
    g_hitSim = s;                                 // the callback has no user pointer
    ResolveProjectileHits(s->map, HitAnything);

    // A change in the running totals means a shot landed, or killed, since the last step.
    const unsigned hitsTotal = EnemyHitsLanded() + SwarmHitsTotal(s), killsTotal = EnemyKillsLanded() + SwarmKillsTotal(s);
    const bool hitNow = hitsTotal != s->lastHitCount, killNow = killsTotal != s->lastKillCount;
    if (hitNow) { s->lastHitCount = hitsTotal; SimEvents_Push(&s->events, SIMEV_HIT, 0); }
    if (killNow) { s->lastKillCount = killsTotal; SimEvents_Push(&s->events, SIMEV_KILL, 0); }
    if (killNow) Snd(s, SIMSND_HITMARKER, 1); else if (hitNow) Snd(s, SIMSND_HITMARKER, 0);

    // Update Enemy AI and tracking
    // How far the player can be heard: footsteps and breathing, and for a moment after a shot, the shot.
    if (weaponEv.shot) { s->gunNoiseT = weaponEv.def->noiseSecs; s->gunNoiseM = weaponEv.def->noiseMetres; }   // each gun is as loud as its row says
    else if (s->gunNoiseT > 0.0f) s->gunNoiseT -= dt;
    {
        const float steps = s->player.alive ? PlayerNoise(&s->player) : 0.0f;
        Enemies_SetPlayerNoise(s->gunNoiseT > 0.0f ? (steps > s->gunNoiseM ? steps : s->gunNoiseM) : steps);
    }
    Enemies_SetPlayerEye(s->player.camera.position.y - s->player.position.y);     // lying or diving, the player is lower and a low wall hides it
    UpdateEnemiesSystem(dt, s->player.position, s->map);
    const SwarmTarget swarmTarget = { s->player.position, s->player.radius, s->player.height, s->player.alive };
    Swarm_Step(&s->swarm, dt, s->map, &swarmTarget);            // the swarm crawls on, wakes, and is pushed out of walls and the player

    // The stair clock: the console, the countdown, the collapse. Whoever is still on a floor that has fallen dies.
    {
        FloorGameIn fin = { dt, s->map, s->player.position, s->player.alive, cmd.useHeld && nearConsole && !s->invOpen, s->window.currentFloor,
                            cmd.use && !s->invOpen, cmd.useHeld && !s->invOpen, &s->events };
        FloorGameOut fout;
        FloorGame_Tick(&s->floorGame, &fin, &fout);
        for (int i = 0; i < fout.monsterCount; ++i) Enemies_SpawnAt(fout.monsters[i], s->window.currentFloor, true);
        Enemies_SetRage(FloorGame_Rage(&s->floorGame));
        Floor_ElevatorDoorSet(s->map, FloorGame_ElevatorPassable(&s->floorGame));       // the elevator's door is part of the map
        if (fout.elevatorArrived && s->seq == SEQ_NONE) { s->seq = SEQ_FADING; s->seqDoor = -1; s->fadeOut = 0.0f; }
        if (fout.killPlayer && s->player.alive) { NetVitals_Kill(&s->vit); SyncAlive(s); Say(s, "THE FLOOR GAVE WAY"); }
    }

    // Blows that land on the player: damage, knockback, red flash and camera shake.
    if (s->player.alive) {
        float blow;
        Vector3 blowFrom;
        if (EnemiesAttackPlayer(dt, s->player.position, s->player.height, &blow, &blowFrom) && !(s->cheat & SIMCHEAT_GOD)) {
            if (PlayerBlow(&s->player, blowFrom)) Hurt(s, blow);                       // the grace and the effects are the controller's, the health the vitals'
            Snd(s, SIMSND_HURT, 0);
        }
        float bite;
        Vector3 biteFrom;
        if (Swarm_Bite(&s->swarm, dt, &swarmTarget, &bite, &biteFrom) && !(s->cheat & SIMCHEAT_GOD)) {       // the dots touching the player bite, all together
            if (PlayerBlow(&s->player, biteFrom)) Hurt(s, bite);
            Snd(s, SIMSND_HURT, 0);
        }
    } else {
        // Dead: cancel any door in progress, fade out, then come back.
        s->seq = SEQ_NONE;
        s->deathT += dt;
        if (s->deathT >= SoloMode()->respawnSecs) restart = true;                 // done after the step: the whole sim is started again
    }
    if (s->player.alive) NetVitals_Tick(&s->vit, VitalsConfig_Get(), dt, false);                // the health that comes back by itself after a while without a hit
    DrainInventory(s);
    ++s->steps;
    if (restart) RestartRun(s);
}

// ---- the flashlight, every frame ---------------------------------------------------------------------------------
// It drains by time (so the frame rate does not change it), flickers when low, and its beam follows where the camera looks, which
// is turned every frame, so the beam is never behind the view.
void GameSim_TorchFrame(GameSim *s, float dt)
{
    const Vector3 lookNow = { s->player.camera.target.x - s->player.camera.position.x, s->player.camera.target.y - s->player.camera.position.y,
                              s->player.camera.target.z - s->player.camera.position.z };
    if (s->torch.on && !s->player.alive) Flashlight_Toggle(&s->torch);
    Flashlight_Update(&s->torch, dt, lookNow);
    if (s->torch.died) { Say(s, Inventory_Has(&s->inv, ITEM_BATTERY) ? "FLASHLIGHT DIED. TAP LIGHT FOR A NEW BATTERY" : "FLASHLIGHT DIED"); Snd(s, SIMSND_FLASHLIGHT, 0); }
    if (s->torch.on && Flashlight_IsLow(&s->torch) && !s->torchLowWarned) { s->torchLowWarned = true; Say(s, "THE FLASHLIGHT IS FAILING"); }
    if (!Flashlight_IsLow(&s->torch)) s->torchLowWarned = false;
}

// ---- start ---------------------------------------------------------------------------------------------
void GameSim_Init(GameSim *s, uint32_t towerSeed) { GameSim_InitSized(s, towerSeed, TOWER_FLOOR_TILES); }

void GameSim_InitSized(GameSim *s, uint32_t towerSeed, int tiles)
{
    memset(s, 0, sizeof *s);
    Flashlight_Init(&s->torch);
    s->shotRng = towerSeed * 2654435761u | 1u;
    FloorWindow_InitSized(&s->window, towerSeed, 1, tiles);
    s->map = FloorWindow_Current(&s->window);
    NetVitals_Init(&s->vit, VitalsConfig_Get());
}

void GameSim_Begin(GameSim *s)
{
    SpawnEnemiesForFloor(s->map, s->window.currentFloor);
    SpawnFloorSwarm(s, s->map, s->window.currentFloor);
    Arsenal_Init(&s->arsenal);
    Inventory_Init(&s->inv);
    SpawnFloorPickups(s, s->map, s->window.currentFloor);
    SimEvents_Push(&s->events, SIMEV_FLOOR, s->window.currentFloor);
    BeginClock(s, s->map, false, false);
    if (Floor_ElevatorSocket(s->map)) Floor_ElevatorDoorSet(s->map, false);
    {
        Vector3 spawn;
        float spawnYaw;
        SpawnPoint(s, s->map, &spawn, &spawnYaw);
        InitPlayerController(&s->player, spawn.x, spawn.z);
        TeleportPlayer(&s->player, spawn, spawnYaw);
    }
    s->prevEye = s->player.camera.position;
    s->prevAim = s->player.aimBlend; s->prevLean = s->player.leanBlend;
}

// ---- testing tools (docs/cheats.md, "Single play") -------------------------------------------------------------------
void GameSim_JumpToFloor(GameSim *s, int floorNumber, int tiles)
{
    if (floorNumber < 1) floorNumber = 1;
    if (tiles < FLOOR_TILES_MIN) tiles = FLOOR_TILES_MIN;
    if (tiles > FLOOR_TILES_MAX) tiles = FLOOR_TILES_MAX;
    const uint32_t seed = s->window.towerSeed;
    FloorWindow_InitSized(&s->window, seed, floorNumber, tiles);
    s->map = FloorWindow_Current(&s->window);
    s->floorCleared = false;                       // a floor reached from nowhere has its clock, like one climbed to
    s->invOpen = false;
    RespawnPlayer(s);                              // the start of the floor, full health, its monsters, swarm, pickups and clock, the screen fading in
    SimEvents_Push(&s->events, SIMEV_FLOOR, s->window.currentFloor);
}

void GameSim_CheatToggle(GameSim *s, unsigned flag) { s->cheat ^= flag; }

void GameSim_CheatHeal(GameSim *s)
{
    if (s->player.alive) NetVitals_Heal(&s->vit, VitalsConfig_Get(), VitalsConfig_Get()->maxHealth);
}

int GameSim_CheatKillAll(GameSim *s)
{
    int killed = 0;
    const Vector3 at = s->player.position;
    while (killed < 512 && CheckAndHandleEnemyDamage(at, 100000.0f, 100000.0f)) ++killed;      // each call takes the first creature in reach: a reach of the whole floor
    if (Swarm_Hit(&s->swarm, at, 100000.0f, 100000.0f)) ++killed;
    return killed;
}

bool GameSim_CheatGiveWeapon(GameSim *s, WeaponId id)
{
    const ItemId item = id > WEAPON_HANDS && id < WEAPON_COUNT ? Item_ForWeapon(id) : ITEM_NONE;
    if (item == ITEM_NONE || !s->player.alive || s->seq != SEQ_NONE) return false;
    if (!Inventory_Has(&s->inv, item) && !Inventory_CanAdd(&s->inv, item, 1)) return false;
    if (!Arsenal_IsEquipped(&s->arsenal, id)) {
        if (Arsenal_EquippedCount(&s->arsenal) >= ARSENAL_MAX_EQUIPPED) {
            WeaponId out = s->arsenal.current;                         // the one in hand goes back to the bag; the hands do not count, so then the first held
            for (int w = WEAPON_HANDS + 1; out == WEAPON_HANDS && w < WEAPON_COUNT; ++w) if (Arsenal_IsEquipped(&s->arsenal, (WeaponId)w)) out = (WeaponId)w;
            Arsenal_Replace(&s->arsenal, id, out);
        } else {
            Arsenal_Give(&s->arsenal, id);
        }
    } else {
        Arsenal_Equip(&s->arsenal, id);                                // already held: take it in hand
    }
    if (!Inventory_Has(&s->inv, item)) Inventory_Add(&s->inv, item, 1);
    const WeaponDef *def = Weapon_Def(id);
    s->arsenal.wear[id] = 0;                                           // fresh
    if (def->kind == WEAPON_KIND_GUN) {
        if (def->magSize > 0) s->arsenal.mag[id] = def->magSize;
        GiveRounds(s, def, Ammo_BoxAmount(def->ammo));
    }
    DrainInventory(s);
    return true;
}

bool GameSim_CheatToConsole(GameSim *s)
{
    float x, z;
    if (!s->player.alive || s->seq != SEQ_NONE || !FloorGame_ConsolePosition(&s->floorGame, &x, &z)) return false;
    TeleportPlayer(&s->player, (Vector3){ x, 0.0f, z }, s->player.yaw);
    s->prevEye = s->player.camera.position;
    return true;
}

// The corner of the n-th staircase that is built (0 first), or -1.
static int NthStair(const FloorMap *map, int n)
{
    for (int c = 0; c < CORNERS; ++c) if (Floor_StairActive(map, c) && n-- == 0) return c;
    return -1;
}

bool GameSim_CheatToBay(GameSim *s, int n)
{
    const int c = NthStair(s->map, n);
    if (c < 0 || !s->player.alive || s->seq != SEQ_NONE) return false;
    Vector3 pos; float yaw;
    Staircase_FootPoint(s->map, c, &pos, &yaw);
    TeleportPlayer(&s->player, pos, yaw);
    s->prevEye = s->player.camera.position;
    return true;
}

bool GameSim_CheatToPortal(GameSim *s, int n)
{
    const int c = NthStair(s->map, n);
    if (c < 0 || !s->player.alive || s->seq != SEQ_NONE) return false;
    Vector3 pos; float yaw;
    Staircase_TopPoint(s->map, c, &pos, &yaw);
    TeleportPlayer(&s->player, pos, yaw);
    s->prevEye = s->player.camera.position;
    return true;
}

bool GameSim_CheatToElevator(GameSim *s)
{
    float dx, dz;
    const Socket *k = Floor_ElevatorSocket(s->map);
    if (!k || !s->player.alive || s->seq != SEQ_NONE || !Floor_ElevatorDoorPoint(s->map, &dx, &dz)) return false;
    float ox = 0.0f, oz = 0.0f;                                  // two tiles out from the door
    switch (k->dir) { case DIR_EAST: ox = 4.0f; break; case DIR_WEST: ox = -4.0f; break; case DIR_SOUTH: oz = 4.0f; break; default: oz = -4.0f; break; }
    TeleportPlayer(&s->player, (Vector3){ dx + ox, 0.0f, dz + oz }, atan2f(-ox, -oz));
    s->prevEye = s->player.camera.position;
    return true;
}

bool GameSim_CheatToGenerator(GameSim *s)
{
    float x, z;
    if (!s->player.alive || s->seq != SEQ_NONE || !FloorGame_GeneratorPosition(&s->floorGame, &x, &z)) return false;
    TeleportPlayer(&s->player, (Vector3){ x + 1.2f, 0.0f, z }, -1.5708f);
    s->prevEye = s->player.camera.position;
    return true;
}

bool GameSim_CheatToSpawn(GameSim *s, int room)
{
    float x, z, a;
    if (!s->player.alive || s->seq != SEQ_NONE || !Floor_SpawnPoint(s->map, room & 3, &x, &z, &a)) return false;
    TeleportPlayer(&s->player, (Vector3){ x, 0.0f, z }, a);
    s->prevEye = s->player.camera.position;
    return true;
}

void GameSim_CheatToDoor(GameSim *s) { GameSim_CheatToPortal(s, 0); }

void GameSim_CheatPowerOn(GameSim *s) { FloorGame_CheatPowerOn(&s->floorGame); }

void GameSim_FindNearSites(const GameSim *s, bool *nearGen, int *elev)
{
    *nearGen = s->seq == SEQ_NONE && s->player.alive && FloorGame_NearGenerator(&s->floorGame, s->player.position);
    *elev = 0;
    if (s->seq != SEQ_NONE || !s->player.alive || FloorGame_ElevatorPhase(&s->floorGame) == 0) return;
    const bool inside = Floor_ElevatorInside(s->map, s->player.position.x, s->player.position.z, s->player.position.y);
    if (!inside && !Floor_ElevatorNearButton(s->map, s->player.position.x, s->player.position.z, s->player.position.y)) return;
    const int ph = FloorGame_ElevatorPhase(&s->floorGame);
    if (ph == ELEV_SHUT && !inside) *elev = 1;
    else if (ph == ELEV_OPEN && inside) *elev = 2;
    else if (ph == ELEV_LOCKED) *elev = 3;
}

#define SIM_FLOOR_SEARCH 999      // the panel's highest floor number (SOLO_FLOOR_MAX)

bool GameSim_CheatToStair(GameSim *s)
{
    if (!s->player.alive || s->seq != SEQ_NONE || s->map->stack.levels < 2) return false;
    const Connector *c = &s->map->stack.conn[0];             // the first one always goes up from the floor
    int x, z;
    FgStack_EndTile(c, false, 1, &x, &z);
    static const float YAW[4] = { 1.5708f, -1.5708f, 0.0f, 3.14159f };          // by DIR_*: facing the way the stair climbs
    TeleportPlayer(&s->player, (Vector3){ (float)x * TILE_SIZE, 0.0f, (float)z * TILE_SIZE }, YAW[c->dir]);
    s->prevEye = s->player.camera.position;
    return true;
}

int GameSim_NextStackedFloor(const GameSim *s, int after)
{
    for (int i = 1; i <= SIM_FLOOR_SEARCH; ++i) {
        const int n = 1 + (after - 1 + i) % SIM_FLOOR_SEARCH;
        FgRecipe rec;
        GenerateRecipeFor(n, s->window.towerSeed, &rec);
        if (rec.stackLevels >= 2) return n;
    }
    return after;
}

int GameSim_NextThemedFloor(const GameSim *s, int after, int theme)
{
    for (int i = 1; i <= SIM_FLOOR_SEARCH; ++i) {
        const int n = 1 + (after - 1 + i) % SIM_FLOOR_SEARCH;
        FgRecipe rec;
        GenerateRecipeFor(n, s->window.towerSeed, &rec);
        if (rec.theme == theme) return n;
    }
    return after;
}

bool GameSim_PopEvent(GameSim *s, SimEvent *out) { return SimEvents_Pop(&s->events, out); }
