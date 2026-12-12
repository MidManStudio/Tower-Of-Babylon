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
#include "../projectiles/projectiles.h"
#include "../weapons/gunfire.h"
#include "../weapons/pickups.h"
#include "../enemies/enemy_manager.h"
#include "../floor/floor_game.h"
#include "../swarm/swarm_config.h"
#include "../dungeon/floor_access.h"
#include "../dungeon/dungeon_generator.h"
#include "../floorgen/fg_levels.h"
#include "../dungeon/staircase.h"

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
static ItemId ItemForPickup(PickupKind k)
{
    if (k == PICKUP_FLASHLIGHT) return ITEM_FLASHLIGHT;
    if (k == PICKUP_BATTERY) return ITEM_BATTERY;
    if (k == PICKUP_STIM) return ITEM_STIM;
    if (Pickup_IsAmmo(k)) return Item_ForAmmo(Pickup_AmmoType(k));
    if (k == PICKUP_MEDKIT) return ITEM_MEDKIT;
    return Item_ForWeapon(Pickup_Weapon(k));          // the pipe and the guns
}

static PickupKind PickupForItem(ItemId it)
{
    if (it == ITEM_MEDKIT) return PICKUP_MEDKIT;
    if (it == ITEM_FLASHLIGHT) return PICKUP_FLASHLIGHT;
    if (it == ITEM_BATTERY) return PICKUP_BATTERY;
    if (it == ITEM_STIM) return PICKUP_STIM;
    if (Item_AmmoType(it) != AMMO_NONE) return Pickup_ForAmmo(Item_AmmoType(it));
    if (Item_Equippable(it)) return Pickup_ForWeapon(Item_Weapon(it));
    return PICKUP_AMMO;
}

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
    Swarm_Clear(&s->swarm);
    const SwarmConfig *c = SwarmConfig_Get();
    if (floor < c->firstFloor || (floor - c->firstFloor) % c->everyNFloors != 0) return;
    Swarm_Spawn(&s->swarm, c, map, map->seed * 2654435761u + (uint32_t)floor);
}

static bool HitAnything(Vector3 pos, float radius, float damage)
{
    return CheckAndHandleEnemyDamage(pos, radius, damage) || Swarm_Hit(&g_hitSim->swarm, pos, radius, damage);
}

static FloorMap *UseDoor(GameSim *s, DoorId id)
{
    const bool up = (id == DOOR_UP);
    if (!FloorWindow_Advance(&s->window, up ? +1 : -1)) return FloorWindow_Current(&s->window);

    FloorMap *map = FloorWindow_Current(&s->window);
    Projectiles_Clear();                        // nothing flies from one floor into the next
    SpawnEnemiesForFloor(map, s->window.currentFloor);
    SpawnFloorSwarm(s, map, s->window.currentFloor);
    SpawnFloorPickups(s, map, s->window.currentFloor);
    SimEvents_Push(&s->events, SIMEV_FLOOR, s->window.currentFloor);     // the lights of this floor are made by whoever draws it
    s->floorCleared = !up;                         // coming down into a floor already climbed: its stairs are open and there is no clock
    FloorGame_NewFloor(map, s->window.currentFloor, s->floorCleared);

    Vector3 pos;
    float yaw;
    if (up) Staircase_SpawnBelow(&pos, &yaw);   // came up: stand in front of this floor's down door
    else    Staircase_SpawnAbove(&pos, &yaw);   // came down: stand on the top landing of the flight
    TeleportPlayer(&s->player, pos, yaw);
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

// Where the player starts or comes back to life: in the first start room on floor 1 (which has them), in front of the down door otherwise.
static void SpawnPoint(const GameSim *s, Vector3 *pos, float *yaw)
{
    float x, z, a;
    if (s->window.currentFloor == 1 && Floor_StartPoint(s->map, 0, &x, &z, &a)) {
        *pos = (Vector3){ x, 0.0f, z };
        *yaw = a;
        return;
    }
    Staircase_SpawnBelow(pos, yaw);
}

static void RespawnPlayer(GameSim *s)
{
    ResetPlayerHealth(&s->player);
    Vector3 pos;
    float yaw;
    SpawnPoint(s, &pos, &yaw);
    TeleportPlayer(&s->player, pos, yaw);
    s->prevEye = s->player.camera.position;
    s->prevAim = s->player.aimBlend; s->prevLean = s->player.leanBlend;
    Projectiles_Clear();
    SpawnEnemiesForFloor(s->map, s->window.currentFloor);
    SpawnFloorSwarm(s, s->map, s->window.currentFloor);
    SpawnFloorPickups(s, s->map, s->window.currentFloor);
    FloorGame_NewFloor(s->map, s->window.currentFloor, s->floorCleared);       // the clock starts again on a floor that had one
    s->doorOpen[DOOR_UP] = s->doorOpen[DOOR_DOWN] = 0.0f;
    s->seq = SEQ_NONE;
    s->fadeOut = 0.0f;
    SimEvents_Push(&s->events, SIMEV_FADE_IN, 0);
    s->deathT = 0.0f;
    if (s->torch.on) Flashlight_Toggle(&s->torch);       // it comes back switched off, with what charge it had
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
    const int count = s->inv.slots[slot].count;
    if (s->player.position.y > 0.3f) { Say(s, "CANNOT DROP HERE"); return; }   // pickups lie on the ground floor, not on the stairs
    float fx, fz;
    GameSim_FlatForward(s, &fx, &fz);
    const int dropCount = item == ITEM_FLASHLIGHT ? (int)(s->torch.charge + 0.5f) : count;     // a dropped flashlight keeps its charge (seconds)
    if (!Pickups_Drop(s->map, s->player.position, fx, fz, PickupForItem(item), dropCount)) { Say(s, "NO ROOM TO DROP"); return; }
    Inventory_RemoveAt(&s->inv, slot, count);
    if (item == ITEM_FLASHLIGHT) Flashlight_Init(&s->torch);
    if (Item_Equippable(item)) {
        const WeaponDef *gone = Weapon_Def(Item_Weapon(item));
        Arsenal_Remove(&s->arsenal, gone->id);
        GiveRounds(s, gone, Arsenal_TakeMag(&s->arsenal, gone->id));      // the rounds that were in the gun go back to the bag
    }
    SayF(s, "DROPPED %s", Item_Name(item));
}

static void LoadBattery(GameSim *s)
{
    if (!Inventory_Has(&s->inv, ITEM_FLASHLIGHT)) { Say(s, "NO FLASHLIGHT TO LOAD IT INTO"); return; }
    const float added = Flashlight_AddBattery(&s->torch);
    if (added <= 0.0f) { Say(s, "FLASHLIGHT IS FULL"); return; }
    Inventory_Remove(&s->inv, ITEM_BATTERY, 1);
    SayF(s, "BATTERY LOADED   +%d SECONDS", (int)(added + 0.5f));
    Snd(s, SIMSND_BATTERY, 0);
    s->torchLowWarned = false;
}

static void ToggleTorch(GameSim *s)
{
    if (!Inventory_Has(&s->inv, ITEM_FLASHLIGHT) || !s->player.health.isAlive) return;
    if (!s->torch.on && s->torch.charge <= 0.0f) {
        if (Inventory_Has(&s->inv, ITEM_BATTERY)) LoadBattery(s);            // loading into a flat light also switches it on
        else Say(s, "FLASHLIGHT IS FLAT. NO BATTERY");
        return;
    }
    Flashlight_Toggle(&s->torch);
    Snd(s, SIMSND_FLASHLIGHT, s->torch.on);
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
    if (item == ITEM_FLASHLIGHT) { ToggleTorch(s); return; }
    if (item == ITEM_BATTERY) { LoadBattery(s); return; }
    if (Item_EffectSecs(item) > 0.0f) { UseTimed(s, slot, item); return; }
    if (Item_HealAmount(item) > 0.0f) {
        if (HealPlayer(&s->player, Item_HealAmount(item))) {
            Inventory_RemoveAt(&s->inv, slot, 1);
            Inventory_Post(&s->inv, INV_EV_USED, item, 1);
            SimEvents_Push(&s->events, SIMEV_HEAL_FLASH, 0);
        } else {
            Say(s, "HEALTH IS FULL");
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
    if (!s->player.health.isAlive || s->seq != SEQ_NONE) return false;
    for (int i = 0; i < INV_SLOTS; ++i) {
        if (s->inv.slots[i].item == item && s->inv.slots[i].count > 0) { GameSim_UseSlot(s, i); return true; }
    }
    return false;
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
bool GameSim_SlideButtonShown(const GameSim *s) { return s->player.health.isAlive && (PlayerSprintingForward(&s->player) || s->player.sliding); }

// The dive button is there in the air after a sprinting jump, until the dive starts (it is drawn in the slide button's place).
bool GameSim_DiveButtonShown(const GameSim *s) { return PlayerDiveAvailable(&s->player); }

// ---- the step ----------------------------------------------------------------------------------------
void GameSim_FindNear(const GameSim *s, int *nearDoor, int *nearPickup, bool *nearConsole)
{
    *nearDoor = -1;
    if (s->seq == SEQ_NONE) {
        for (int i = 0; i < DOOR_COUNT; ++i)
            if (Staircase_DoorInRange((DoorId)i, s->player.position)) { *nearDoor = i; break; }
    }
    *nearPickup = -1;
    if (s->seq == SEQ_NONE && s->player.health.isAlive && *nearDoor < 0) *nearPickup = Pickups_NearestWeapon(s->player.position, PICKUP_REACH);
    // The unlock console: USE is held there, not tapped. A door or a pickup in reach comes first.
    *nearConsole = *nearDoor < 0 && *nearPickup < 0 && s->seq == SEQ_NONE && s->player.health.isAlive && FloorGame_NearConsole(s->player.position);
}

// One step of the rules. cmd is what the player wanted since the last step.
void GameSim_Step(GameSim *s, SimCmd cmd)
{
    const float dt = SIM_STEP_SECS;
    SimOut_Bind(&s->events);                      // the stair clock (floor/floor_game.c) posts its sounds and messages to the same queue
    if (s->blockToastT > 0.0f) s->blockToastT -= dt;
    Enemies_BeginTick();                          // remembers where the monsters are, for drawing between steps
    Swarm_BeginTick(&s->swarm);                    // and every dot of the swarm
    s->prevEye = s->player.camera.position;
    s->prevAim = s->player.aimBlend; s->prevLean = s->player.leanBlend;
    Pickups_Update(dt);

    // Ammo boxes are picked up by walking over them; a weapon or a medkit needs the USE button.
    if (s->seq == SEQ_NONE && s->player.health.isAlive) {
        for (int box = 0; box < MAX_PICKUPS; ++box) {
            const Pickup *pk = Pickups_Get(box);
            if (!pk->active || !Pickup_IsAmmo(pk->kind) || pk->ignoreT > 0.0f) continue;
            const float bx = s->player.position.x - pk->pos.x, bz = s->player.position.z - pk->pos.z;
            if (bx * bx + bz * bz > AMMO_AUTO_REACH * AMMO_AUTO_REACH) continue;
            const ItemId boxItem = Item_ForAmmo(Pickup_AmmoType(pk->kind));
            const int rounds = pk->count;
            if (!Inventory_CanAdd(&s->inv, boxItem, rounds)) {       // a full stack of one kind does not stop the other kinds being picked up
                if (s->blockToastT <= 0.0f) { SayF(s, "%s FULL", Item_Name(boxItem)); s->blockToastT = 2.0f; }
                continue;
            }
            Inventory_Add(&s->inv, boxItem, rounds);
            Pickups_Take(box, NULL);
        }
    }
    int nearDoor, nearPickup; bool nearConsole;
    GameSim_FindNear(s, &nearDoor, &nearPickup, &nearConsole);

    // Nothing is live while a door opens or the player is dead, and with the inventory open only walking is.
    if (s->seq != SEQ_NONE || !s->player.health.isAlive || s->invOpen) {
        cmd.jump = cmd.fire = cmd.fireHeld = cmd.use = cmd.swap = cmd.light = cmd.slide = cmd.reload = cmd.useHeld = cmd.dive = false;
        cmd.equip = cmd.useItem = 0;
        if (s->seq != SEQ_NONE || !s->player.health.isAlive) cmd.move = (Vector2){ 0 };
    }
    if (cmd.light && Inventory_Has(&s->inv, ITEM_FLASHLIGHT)) ToggleTorch(s);
    if (cmd.useItem) GameSim_UseItem(s, (ItemId)cmd.useItem);
    if (cmd.equip && s->seq == SEQ_NONE && s->player.health.isAlive) {              // the weapon wheel: take that weapon in hand (the fists, or one that is held)
        const int w = cmd.equip - 1;
        if (w >= 0 && w < WEAPON_COUNT && (w == WEAPON_HANDS || s->arsenal.owned[w])) Arsenal_Equip(&s->arsenal, (WeaponId)w);
    }
    if (cmd.slide) TrySlide(s);
    if (cmd.dive) TryDive(s, cmd.move);

    // Start using a door. The player stands still while it opens.
    if (cmd.use && nearDoor >= 0 && !Staircase_DoorLocked((DoorId)nearDoor, s->map)) {
        s->seq = SEQ_OPENING;
        s->seqDoor = (DoorId)nearDoor;
        Snd(s, SIMSND_DOOR, 0);
    }
    if (cmd.use && nearDoor < 0 && nearPickup >= 0 && s->seq == SEQ_NONE && s->player.health.isAlive) {
        const Pickup *pk = Pickups_Get(nearPickup);
        const ItemId item = ItemForPickup(pk->kind);
        const int count = pk->count;
        const int addCount = item == ITEM_FLASHLIGHT ? 1 : count;       // a flashlight's count is the seconds of charge it holds
        if (Inventory_CanAdd(&s->inv, item, addCount)) {
            PickupKind got;
            Pickups_Take(nearPickup, &got);
            Inventory_Add(&s->inv, item, addCount);
            if (item == ITEM_FLASHLIGHT) { Flashlight_Give(&s->torch, (float)count); Say(s, "FLASHLIGHT. TAP LIGHT, OR PRESS L"); }
            // A new weapon goes straight into the hand when there is a free place for it. With both places taken it stays in the
            // bag, to be swapped in from the inventory screen.
            if (Item_Equippable(item) && !Arsenal_Give(&s->arsenal, Item_Weapon(item)) && !Arsenal_IsEquipped(&s->arsenal, Item_Weapon(item)))
                Say(s, "IN THE BAG. SWAP IT IN FROM THE INVENTORY");
            const WeaponDef *gun = Item_Equippable(item) ? Weapon_Def(Item_Weapon(item)) : NULL;
            if (gun && gun->kind == WEAPON_KIND_GUN) {
                // A gun comes with a clip of its own kind of ammo: the first rounds go into the gun's magazine, the rest into the bag
                // (all of it into the bag for a gun with no magazine). Anything that does not fit is left on the floor beside the player.
                const int loaded = Arsenal_Fill(&s->arsenal, gun->id, gun->pickupAmmo);
                GiveRounds(s, gun, gun->pickupAmmo - loaded);
            }
        } else {
            Inventory_Post(&s->inv, INV_EV_FULL, item, count);
        }
    }
    if (cmd.swap && s->seq == SEQ_NONE && s->player.health.isAlive) Arsenal_Cycle(&s->arsenal);
    if (s->seq != SEQ_NONE || !s->player.health.isAlive) {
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
    PlayerStep(&s->player, cmd.move, dt, s->map);
    if (cmd.jump) PlayerTryJump(&s->player);
    if (s->cheat & SIMCHEAT_STAMINA) { s->player.stamina = PLAYER_STAMINA_MAX; s->player.staminaDelay = 0.0f; s->player.exhausted = false; }

    // --- DOORS: open, fade out, change floor ---
    if (s->seq == SEQ_OPENING) {
        s->doorOpen[s->seqDoor] += dt / DOOR_OPEN_SECS;
        if (s->doorOpen[s->seqDoor] >= 1.0f) { s->doorOpen[s->seqDoor] = 1.0f; s->seq = SEQ_FADING; s->fadeOut = 0.0f; }
    } else if (s->seq == SEQ_FADING) {
        s->fadeOut += dt / DOOR_FADE_SECS;
        if (s->fadeOut >= 1.0f) {
            s->map = UseDoor(s, s->seqDoor);
            s->doorOpen[DOOR_UP] = s->doorOpen[DOOR_DOWN] = 0.0f;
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
    const ItemId ammoItem = Item_ForAmmo(Weapon_Def(s->arsenal.current)->ammo);     // ITEM_NONE for the hands and the pipe
    s->arsenal.ammo = ammoItem != ITEM_NONE ? Inventory_Count(&s->inv, ammoItem) : 0;
    const int ammoBefore = s->arsenal.ammo;
    const float spreadBefore = GameSim_SpreadDeg(s);                                // a shot uses the spread from before it heated the gun
    const WeaponDef *heldGun = Weapon_Def(s->arsenal.current);
    const bool infAmmo = (s->cheat & SIMCHEAT_AMMO) && heldGun->kind == WEAPON_KIND_GUN;
    if (infAmmo && heldGun->magSize > 0) s->arsenal.mag[s->arsenal.current] = heldGun->magSize;
    if (cmd.reload && !Arsenal_StartReload(&s->arsenal)) SayWhyNoReload(s);         // (the reserve is set just above: a reload draws on it)
    Arsenal_Update(&s->arsenal, dt, cmd.fire, &weaponEv);
    if (infAmmo) { if (heldGun->magSize > 0) s->arsenal.mag[s->arsenal.current] = heldGun->magSize; else s->arsenal.ammo = ammoBefore; }     // nothing was spent
    if (ammoItem != ITEM_NONE && s->arsenal.ammo < ammoBefore) Inventory_Remove(&s->inv, ammoItem, ammoBefore - s->arsenal.ammo);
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
        const float steps = s->player.health.isAlive ? PlayerNoise(&s->player) : 0.0f;
        Enemies_SetPlayerNoise(s->gunNoiseT > 0.0f ? (steps > s->gunNoiseM ? steps : s->gunNoiseM) : steps);
    }
    Enemies_SetPlayerEye(s->player.camera.position.y - s->player.position.y);     // lying or diving, the player is lower and a low wall hides it
    UpdateEnemiesSystem(dt, s->player.position, s->map);
    const SwarmTarget swarmTarget = { s->player.position, s->player.radius, s->player.height, s->player.health.isAlive };
    Swarm_Step(&s->swarm, dt, s->map, &swarmTarget);            // the swarm crawls on, wakes, and is pushed out of walls and the player

    // The stair clock: the console, the countdown, the collapse. Whoever is still on a floor that has fallen dies.
    {
        FloorGameIn fin = { dt, s->map, s->player.position, s->player.health.isAlive, cmd.useHeld && nearConsole && !s->invOpen, s->window.currentFloor };
        FloorGameOut fout;
        FloorGame_Tick(&fin, &fout);
        if (fout.killPlayer && s->player.health.isAlive) { ApplyDamage(&s->player.health, s->player.health.maxHp * 10.0f); Say(s, "THE FLOOR GAVE WAY"); }
    }

    // Blows that land on the player: damage, knockback, red flash and camera shake.
    if (s->player.health.isAlive) {
        float blow;
        Vector3 blowFrom;
        if (EnemiesAttackPlayer(dt, s->player.position, s->player.height, &blow, &blowFrom) && !(s->cheat & SIMCHEAT_GOD)) {
            DamagePlayer(&s->player, blow, blowFrom);
            Snd(s, SIMSND_HURT, 0);
        }
        float bite;
        Vector3 biteFrom;
        if (Swarm_Bite(&s->swarm, dt, &swarmTarget, &bite, &biteFrom) && !(s->cheat & SIMCHEAT_GOD)) {       // the dots touching the player bite, all together
            DamagePlayer(&s->player, bite, biteFrom);
            Snd(s, SIMSND_HURT, 0);
        }
    } else {
        // Dead: cancel any door in progress, fade out, then come back.
        s->seq = SEQ_NONE;
        s->deathT += dt;
        if (s->deathT >= DEATH_TOTAL_SECS) RespawnPlayer(s);
    }
    DrainInventory(s);
    ++s->steps;
    SimOut_Bind(NULL);
}

// ---- the flashlight, every frame ---------------------------------------------------------------------------------
// It drains by time (so the frame rate does not change it), flickers when low, and its beam follows where the camera looks, which
// is turned every frame, so the beam is never behind the view.
void GameSim_TorchFrame(GameSim *s, float dt)
{
    const Vector3 lookNow = { s->player.camera.target.x - s->player.camera.position.x, s->player.camera.target.y - s->player.camera.position.y,
                              s->player.camera.target.z - s->player.camera.position.z };
    if (s->torch.on && !s->player.health.isAlive) Flashlight_Toggle(&s->torch);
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
    Staircase_SetFrame(s->window.tiles, s->window.tiles);       // the stair code lays itself out for the floor in play
    s->map = FloorWindow_Current(&s->window);
}

void GameSim_Begin(GameSim *s)
{
    SimOut_Bind(&s->events);
    SpawnEnemiesForFloor(s->map, s->window.currentFloor);
    SpawnFloorSwarm(s, s->map, s->window.currentFloor);
    Arsenal_Init(&s->arsenal);
    Inventory_Init(&s->inv);
    SpawnFloorPickups(s, s->map, s->window.currentFloor);
    SimEvents_Push(&s->events, SIMEV_FLOOR, s->window.currentFloor);
    FloorGame_NewFloor(s->map, s->window.currentFloor, false);
    {
        Vector3 spawn;
        float spawnYaw;
        SpawnPoint(s, &spawn, &spawnYaw);
        InitPlayerController(&s->player, spawn.x, spawn.z);
        TeleportPlayer(&s->player, spawn, spawnYaw);
    }
    s->prevEye = s->player.camera.position;
    s->prevAim = s->player.aimBlend; s->prevLean = s->player.leanBlend;
    SimOut_Bind(NULL);
}

// ---- testing tools (docs/cheats.md, "Single play") -------------------------------------------------------------------
void GameSim_JumpToFloor(GameSim *s, int floorNumber, int tiles)
{
    if (floorNumber < 1) floorNumber = 1;
    if (tiles < FLOOR_TILES_MIN) tiles = FLOOR_TILES_MIN;
    if (tiles > FLOOR_TILES_MAX) tiles = FLOOR_TILES_MAX;
    SimOut_Bind(&s->events);
    const uint32_t seed = s->window.towerSeed;
    FloorWindow_InitSized(&s->window, seed, floorNumber, tiles);
    Staircase_SetFrame(s->window.tiles, s->window.tiles);
    s->map = FloorWindow_Current(&s->window);
    s->floorCleared = false;                       // a floor reached from nowhere has its clock, like one climbed to
    s->invOpen = false;
    RespawnPlayer(s);                              // the start of the floor, full health, its monsters, swarm, pickups and clock, the screen fading in
    SimEvents_Push(&s->events, SIMEV_FLOOR, s->window.currentFloor);
    SimOut_Bind(NULL);
}

void GameSim_CheatToggle(GameSim *s, unsigned flag) { s->cheat ^= flag; }

void GameSim_CheatHeal(GameSim *s)
{
    if (s->player.health.isAlive) s->player.health.hp = s->player.health.maxHp;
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
    if (item == ITEM_NONE || !s->player.health.isAlive || s->seq != SEQ_NONE) return false;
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
    if (!s->player.health.isAlive || s->seq != SEQ_NONE || !FloorGame_ConsolePosition(&x, &z)) return false;
    TeleportPlayer(&s->player, (Vector3){ x, 0.0f, z }, s->player.yaw);
    s->prevEye = s->player.camera.position;
    return true;
}

void GameSim_CheatToDoor(GameSim *s)
{
    if (!s->player.health.isAlive || s->seq != SEQ_NONE) return;
    Vector3 pos;
    float yaw, wx, wz;
    Staircase_SpawnAbove(&pos, &yaw);              // the top landing of the flight, which is just outside the door's reach (a player coming down is not at the door)
    Staircase_DoorPosition(DOOR_UP, &wx, &wz);
    pos.x = wx + (pos.x - wx) * 0.5f;              // half way to the door: in reach of it, so USE works
    TeleportPlayer(&s->player, pos, yaw);
    s->prevEye = s->player.camera.position;
}

#define SIM_FLOOR_SEARCH 999      // the panel's highest floor number (SOLO_FLOOR_MAX)

bool GameSim_CheatToStair(GameSim *s)
{
    if (!s->player.health.isAlive || s->seq != SEQ_NONE || s->map->stack.levels < 2) return false;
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

bool GameSim_PopEvent(GameSim *s, SimEvent *out) { return SimEvents_Pop(&s->events, out); }
