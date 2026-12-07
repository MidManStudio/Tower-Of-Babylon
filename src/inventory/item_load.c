// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/inventory.md, section "item_load.c"
// ============================================================================
// The loader of assets/config/items.mdix and its registration, apart from item_types.c so that code which only reads an item's name or numbers does not
// have to link the config layer.
#include "item_types.h"

#include <stdio.h>
#include <string.h>

#include "../config/game_config.h"

extern const MdixBaked g_bakedItems;             // config_baked.c, written by tools/mdix_bake.mjs

// The id of each row, in the order of ItemId from ITEM_PIPE on (tools/mdix_bake.mjs has the same list).
static const char *const k_ids[ITEM_COUNT] = {
    "", "pipe", "pistol", "pistol_ammo", "medkit", "shotgun", "rifle", "shells", "rifle_ammo", "flashlight", "battery", "stim"
};

typedef struct { const MdixDoc *doc; char *err; int cap; bool ok; } Reader;

static void Fail(Reader *r, const char *path, const char *why)
{
    if (r->ok) snprintf(r->err, (size_t)r->cap, "%s: %s", path, why);
    r->ok = false;
}

static void Str(Reader *r, int row, const char *key, char *out, int cap, int minLen)
{
    char path[64];
    snprintf(path, sizeof path, "items[%d].%s", row, key);
    out[0] = 0;
    if (!MdixDoc_Str(r->doc, path, out, cap)) { out[0] = 0; Fail(r, path, "missing, not text, or too long"); return; }
    if ((int)strlen(out) < minLen) Fail(r, path, "is empty");
}

static float Num(Reader *r, int row, const char *key, float lo, float hi)
{
    char path[64]; float v = 0.0f;
    snprintf(path, sizeof path, "items[%d].%s", row, key);
    if (!MdixDoc_Float(r->doc, path, &v)) { Fail(r, path, "missing, or not a number"); return lo; }
    if (!(v >= lo && v <= hi)) {
        char why[80];
        snprintf(why, sizeof why, "%g is outside %g to %g", (double)v, (double)lo, (double)hi);
        Fail(r, path, why);
        return lo;
    }
    return v;
}

bool ItemsConfig_LoadFrom(const MdixDoc *doc, char *err, int errCap)
{
    if (err && errCap > 0) err[0] = 0;
    if (!doc) { if (err && errCap > 0) snprintf(err, (size_t)errCap, "no document"); return false; }
    char scratch[160] = { 0 };
    Reader r = { doc, err && errCap > 0 ? err : scratch, err && errCap > 0 ? errCap : (int)sizeof scratch, true };

    const int n = MdixDoc_ArrayLen(doc, "items");
    if (n != ITEM_COUNT - 1) {
        char why[80];
        snprintf(why, sizeof why, "has %d rows, the game has %d items", n, ITEM_COUNT - 1);
        Fail(&r, "items", why);
        return false;
    }

    static ItemData rows[ITEM_COUNT];
    memset(rows, 0, sizeof rows);
    for (int id = ITEM_NONE + 1; id < ITEM_COUNT; ++id) {
        const int row = id - 1;
        ItemData *d = &rows[id];
        char idText[40];
        Str(&r, row, "id", idText, (int)sizeof idText, 1);
        if (r.ok && strcmp(idText, k_ids[id]) != 0) {
            char path[64], why[96];
            snprintf(path, sizeof path, "items[%d].id", row);
            snprintf(why, sizeof why, "is \"%s\" but this row must be \"%s\" (the order of ItemId)", idText, k_ids[id]);
            Fail(&r, path, why);
        }
        Str(&r, row, "name", d->name, (int)sizeof d->name, 1);
        Str(&r, row, "desc", d->desc, (int)sizeof d->desc, 1);
        d->stackMax    = (int)Num(&r, row, "stack_max", 1.0f, 999.0f);
        d->heal        = Num(&r, row, "heal", 0.0f, 10000.0f);
        d->effectSecs  = Num(&r, row, "effect_secs", 0.0f, 120.0f);
        d->staminaRate = Num(&r, row, "stamina_rate", 0.0f, 1000.0f);
        if (r.ok && d->staminaRate > 0.0f && d->effectSecs <= 0.0f) {
            char path[64];
            snprintf(path, sizeof path, "items[%d].stamina_rate", row);
            Fail(&r, path, "is above 0 but effect_secs is 0, so it would never add anything");
        }
        if (!r.ok) return false;
    }
    if (!ItemData_Set(rows)) {
        if (err && errCap > 0) snprintf(err, (size_t)errCap, "items: a description has a { that is not {heal}, {secs} or {stack}, or is too long once written out");
        return false;
    }
    return true;
}

void Items_Register(void) { GameConfig_RegisterExtra("assets/config/items.mdix", &g_bakedItems, ItemsConfig_LoadFrom); }
