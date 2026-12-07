// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/inventory.md, section "item_types.h and item_types.c"
// ============================================================================
#ifndef ITEM_TYPES_H
#define ITEM_TYPES_H

#include <stdbool.h>

#include "../weapons/weapons.h"

// Items are described in two layers (the Type Object pattern from the patterns package):
//   * in the code, what an item IS: a small tree of kinds with defaults (ITEM > WEAPON > MELEE, GUN; ITEM > CONSUMABLE; ITEM > AMMO) and one row per item that
//     names its kind and what it wraps (a weapon, a kind of rounds). A value of -1 means "ask the parent", so "weapons are equipped" is written once, on WEAPON.
//   * in assets/config/items.mdix, every word and number: the name, the card's text, the stack, what it heals and for how long. item_load.c reads the file
//     and hands the rows to ItemData_Set; the Android build runs on the baked copy of it (docs/config.md).
// A new item is one new row in k_items and one in items.mdix; a new behaviour is a new kind.

// ITEM_AMMO is pistol ammo (its id is older than the other guns). The rest were added after, so the ids above are unchanged.
typedef enum {
    ITEM_NONE = 0, ITEM_PIPE, ITEM_PISTOL, ITEM_AMMO, ITEM_MEDKIT,
    ITEM_SHOTGUN, ITEM_RIFLE, ITEM_SHELLS, ITEM_RIFLE_AMMO,
    ITEM_FLASHLIGHT, ITEM_BATTERY,
    ITEM_STIM,            // stim shot: stamina fills fast for a few seconds, a little health back
    ITEM_COUNT
} ItemId;

typedef enum { KIND_ITEM = 0, KIND_WEAPON, KIND_MELEE, KIND_GUN, KIND_CONSUMABLE, KIND_AMMO, KIND_TOOL, KIND_COUNT } ItemKind;

// One row of assets/config/items.mdix (the order of ItemId, row 0 is nothing).
typedef struct {
    char  name[24];          // what the player reads
    char  desc[192];         // the card's text; {heal}, {secs} and {stack} are written out from this row's numbers by ItemData_Set
    int   stackMax;          // the most one slot holds (1 = it does not stack)
    float heal;              // health it gives: at once, or spread over effectSecs
    float effectSecs;        // how long it keeps working after it is used; 0 = over at once
    float staminaRate;       // stamina a second it adds while it works
} ItemData;
#define ITEM_DESC_SHOWN 256  // room for a description once its numbers are written out

// Installs the rows (ITEM_COUNT of them, indexed by ItemId; row 0 is ignored) and writes the numbers into the descriptions. False, with nothing changed,
// when a description has a { that is not one of its three words or does not fit once written out. Until it succeeds every item has no name or text and
// stacks to 1: nothing is guessed (a program that forgot to load items.mdix shows it at once).
bool ItemData_Set(const ItemData rows[]);
bool ItemData_Loaded(void);

// item_load.c, which needs the config layer: the loader of assets/config/items.mdix and its registration (call Items_Register before GameConfig_Init, as the
// other config files do). The loader refuses a file with a wrong id or row count, a missing or out-of-range value, or a description that ItemData_Set refuses,
// and says which in err; the rows already installed stay.
struct MdixDoc;
bool ItemsConfig_LoadFrom(const struct MdixDoc *doc, char *err, int errCap);
void Items_Register(void);

const char *ItemKind_Name(ItemKind k);
ItemKind    ItemKind_Parent(ItemKind k);        // KIND_ITEM is its own parent
bool        Item_IsA(ItemId id, ItemKind k);    // true when id's kind is k or descends from k

const char *Item_Name(ItemId id);
const char *Item_Description(ItemId id);
ItemKind    Item_Kind(ItemId id);

int  Item_StackMax(ItemId id);       // 1 for things that do not stack
bool Item_Usable(ItemId id);         // has a USE button: a medkit heals
bool Item_Equippable(ItemId id);     // has an EQUIP button: a weapon goes in hand
bool Item_Droppable(ItemId id);

WeaponId Item_Weapon(ItemId id);     // which weapon an equippable item is; WEAPON_HANDS for others
AmmoType Item_AmmoType(ItemId id);   // which kind of rounds an ammo item is; AMMO_NONE for others
ItemId   Item_ForAmmo(AmmoType t);   // the item that holds that kind of rounds; ITEM_NONE for AMMO_NONE
ItemId   Item_ForWeapon(WeaponId w); // the item that is that weapon; ITEM_NONE for the hands
float    Item_HealAmount(ItemId id); // health a consumable gives; 0 for others (a stim shot's is given over Item_EffectSecs)
float    Item_EffectSecs(ItemId id); // how long a consumable keeps working after it is used; 0 = over at once
float    Item_StaminaRate(ItemId id);// stamina a second it adds while it works; 0 for others

#endif
