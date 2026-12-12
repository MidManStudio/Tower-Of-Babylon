// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/inventory.md, section "item_types.h and item_types.c"
// ============================================================================
#include "item_types.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    const char *name;
    ItemKind    parent;
    int         usable;      // -1 inherit, else 0 or 1
    int         equippable;
    int         droppable;
} KindRow;

static const KindRow k_kinds[KIND_COUNT] = {
    //  name          parent         use equip drop
    { "ITEM",       KIND_ITEM,       0,  0,    1 },
    { "WEAPON",     KIND_ITEM,      -1,  1,   -1 },
    { "MELEE",      KIND_WEAPON,    -1, -1,   -1 },
    { "FIREARM",    KIND_WEAPON,    -1, -1,   -1 },
    { "CONSUMABLE", KIND_ITEM,       1, -1,   -1 },
    { "AMMUNITION", KIND_ITEM,      -1, -1,   -1 },
    { "TOOL",       KIND_ITEM,       1,  0,    1 },     // used (switched on and off), not equipped
};

// What each item is. Its words and numbers are in assets/config/items.mdix, in this order.
typedef struct {
    ItemKind    kind;
    int         usable, equippable, droppable;   // -1 inherit
    WeaponId    weapon;
    AmmoType    ammo;        // ammunition: which kind of rounds
} ItemRow;

static const ItemRow k_items[ITEM_COUNT] = {
    { KIND_ITEM,       -1, -1, -1, WEAPON_HANDS,   AMMO_NONE   },     // nothing
    { KIND_MELEE,      -1, -1, -1, WEAPON_PIPE,    AMMO_NONE   },     // pipe
    { KIND_GUN,        -1, -1, -1, WEAPON_PISTOL,  AMMO_NONE   },     // pistol
    { KIND_AMMO,       -1, -1, -1, WEAPON_HANDS,   AMMO_PISTOL },     // pistol_ammo
    { KIND_CONSUMABLE, -1, -1, -1, WEAPON_HANDS,   AMMO_NONE   },     // medkit
    { KIND_GUN,        -1, -1, -1, WEAPON_SHOTGUN, AMMO_NONE   },     // shotgun
    { KIND_GUN,        -1, -1, -1, WEAPON_RIFLE,   AMMO_NONE   },     // rifle
    { KIND_AMMO,       -1, -1, -1, WEAPON_HANDS,   AMMO_SHELLS },     // shells
    { KIND_AMMO,       -1, -1, -1, WEAPON_HANDS,   AMMO_RIFLE  },     // rifle_ammo
    { KIND_TOOL,       -1, -1, -1, WEAPON_HANDS,   AMMO_NONE   },     // flashlight
    { KIND_CONSUMABLE, -1, -1, -1, WEAPON_HANDS,   AMMO_NONE   },     // battery
    { KIND_CONSUMABLE, -1, -1, -1, WEAPON_HANDS,   AMMO_NONE   },     // stim
};

// ---- the words and numbers (items.mdix) ------------------------------------------------------------------------
static ItemData g_data[ITEM_COUNT];
static char     g_shown[ITEM_COUNT][ITEM_DESC_SHOWN];
static bool     g_loaded = false;

// Writes one description out: {heal}, {secs} and {stack} become the row's own numbers. False when a { is not one of them or the result does not fit.
static bool Expand(const ItemData *d, char *out, int cap)
{
    if (cap <= 0) return false;
    const size_t room = (size_t)cap;
    size_t n = 0;                                                  // (unsigned, and always below room: the compiler can see the copy cannot start before the buffer)
    for (const char *p = d->desc; *p; ) {
        char word[32];
        size_t len = 0;
        if (*p == '{') {
            if      (strncmp(p, "{heal}", 6) == 0)  { snprintf(word, sizeof word, "%g", (double)d->heal);       p += 6; }
            else if (strncmp(p, "{secs}", 6) == 0)  { snprintf(word, sizeof word, "%g", (double)d->effectSecs); p += 6; }
            else if (strncmp(p, "{stack}", 7) == 0) { snprintf(word, sizeof word, "%d", d->stackMax);           p += 7; }
            else return false;
            len = strlen(word);
        } else {
            word[0] = *p++; word[1] = 0; len = 1;
        }
        if (len >= room - n) return false;                         // no room for it and the closing 0
        memcpy(out + n, word, len);
        n += len;
    }
    out[n] = 0;
    return true;
}

bool ItemData_Set(const ItemData rows[])
{
    static char shown[ITEM_COUNT][ITEM_DESC_SHOWN];
    if (!rows) return false;
    for (int i = ITEM_NONE + 1; i < ITEM_COUNT; ++i) if (!Expand(&rows[i], shown[i], ITEM_DESC_SHOWN)) return false;
    memset(g_data, 0, sizeof g_data);
    memset(g_shown, 0, sizeof g_shown);
    for (int i = ITEM_NONE + 1; i < ITEM_COUNT; ++i) { g_data[i] = rows[i]; memcpy(g_shown[i], shown[i], ITEM_DESC_SHOWN); }
    g_loaded = true;
    return true;
}

bool ItemData_Loaded(void) { return g_loaded; }

static bool Valid(ItemId id) { return id > ITEM_NONE && id < ITEM_COUNT; }

const char *ItemKind_Name(ItemKind k) { return (k >= 0 && k < KIND_COUNT) ? k_kinds[k].name : ""; }
ItemKind ItemKind_Parent(ItemKind k) { return (k >= 0 && k < KIND_COUNT) ? k_kinds[k].parent : KIND_ITEM; }

bool Item_IsA(ItemId id, ItemKind k)
{
    if (!Valid(id)) return false;
    ItemKind at = k_items[id].kind;
    for (int guard = 0; guard < KIND_COUNT; ++guard) {
        if (at == k) return true;
        if (at == KIND_ITEM) return false;
        at = k_kinds[at].parent;
    }
    return false;
}

const char *Item_Name(ItemId id) { return Valid(id) ? g_data[id].name : ""; }
const char *Item_Description(ItemId id) { return Valid(id) ? g_shown[id] : ""; }
ItemKind Item_Kind(ItemId id) { return Valid(id) ? k_items[id].kind : KIND_ITEM; }

// Looks an attribute up the chain: the item's own value, then its kind, then the kind's parent, and so on.
static int Resolve(ItemId id, int field, int fallback)
{
    if (!Valid(id)) return fallback;
    const ItemRow *r = &k_items[id];
    const int own = field == 0 ? r->usable : (field == 1 ? r->equippable : r->droppable);
    if (own >= 0) return own;
    ItemKind at = r->kind;
    for (int guard = 0; guard < KIND_COUNT + 1; ++guard) {
        const KindRow *k = &k_kinds[at];
        const int v = field == 0 ? k->usable : (field == 1 ? k->equippable : k->droppable);
        if (v >= 0) return v;
        if (at == KIND_ITEM) break;
        at = k->parent;
    }
    return fallback;
}

int  Item_StackMax(ItemId id)   { return (Valid(id) && g_data[id].stackMax > 0) ? g_data[id].stackMax : 1; }
bool Item_Usable(ItemId id)     { return Resolve(id, 0, 0) != 0; }
bool Item_Equippable(ItemId id) { return Resolve(id, 1, 0) != 0; }
bool Item_Droppable(ItemId id)  { return Resolve(id, 2, 1) != 0; }

WeaponId Item_Weapon(ItemId id) { return Valid(id) ? k_items[id].weapon : WEAPON_HANDS; }
float Item_HealAmount(ItemId id)  { return Valid(id) ? g_data[id].heal : 0.0f; }
float Item_EffectSecs(ItemId id)  { return Valid(id) ? g_data[id].effectSecs : 0.0f; }
float Item_StaminaRate(ItemId id) { return Valid(id) ? g_data[id].staminaRate : 0.0f; }

AmmoType Item_AmmoType(ItemId id) { return Valid(id) ? k_items[id].ammo : AMMO_NONE; }

ItemId Item_ForAmmo(AmmoType t)
{
    if (t == AMMO_NONE) return ITEM_NONE;
    for (int i = ITEM_NONE + 1; i < ITEM_COUNT; ++i) if (k_items[i].ammo == t) return (ItemId)i;
    return ITEM_NONE;
}

ItemId Item_ForWeapon(WeaponId w)
{
    if (w == WEAPON_HANDS) return ITEM_NONE;
    for (int i = ITEM_NONE + 1; i < ITEM_COUNT; ++i) if (k_items[i].weapon == w && Item_IsA((ItemId)i, KIND_WEAPON)) return (ItemId)i;
    return ITEM_NONE;
}
