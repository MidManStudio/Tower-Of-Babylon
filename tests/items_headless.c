// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/testing.md, section "The C tests" (the items_headless.c row)
// ============================================================================
// Every item's words and numbers come from assets/config/items.mdix: the baked table loads, nothing is guessed before it does, every card says only its
// own numbers, a change in the file reaches the game, and the loader refuses what it should (a wrong id or count, a missing or out-of-range value, a
// description it cannot write out) and leaves what was loaded as it was. Inside a macro so mray's build, which compiles every .c file, does not pick up a
// second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -g -fsanitize=address,undefined -fno-sanitize-recover=all -DITEMS_HEADLESS_TEST -Isrc -Iraylib/src tests/items_headless.c src/inventory/item_types.c src/inventory/item_load.c src/config/game_config.c src/config/config_baked.c src/config/mdix_doc.c src/config/mdix_web.c src/weapons/weapons.c src/projectiles/projectile_config.c src/projectiles/projectile_patterns.c src/flashlight/flashlight.c -lm -o items_headless
#ifdef ITEMS_HEADLESS_TEST
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config/game_config.h"
#include "inventory/item_types.h"

extern const MdixBaked g_bakedItems;

static int g_failures = 0;
static void Check(int ok, const char *what) { printf("  [%s] %s\n", ok ? "pass" : "FAIL", what); if (!ok) ++g_failures; }

static MdixBakedEntry g_e[160];
static int g_n;
static void Reset(void) { g_n = g_bakedItems.count; memcpy(g_e, g_bakedItems.entries, sizeof(MdixBakedEntry) * (size_t)g_n); }
static MdixBakedEntry *Find(const char *path) { for (int i = 0; i < g_n; ++i) if (strcmp(g_e[i].path, path) == 0) return &g_e[i]; return NULL; }
static void Put(const char *path, char type, const char *text) { MdixBakedEntry *e = Find(path); if (e) { e->type = type; e->text = text; } else printf("  (test bug: no %s)\n", path); }
static void Del(const char *path) { for (int i = 0; i < g_n; ++i) if (strcmp(g_e[i].path, path) == 0) { g_e[i] = g_e[--g_n]; return; } printf("  (test bug: no %s)\n", path); }
static int Load(char *err, int cap)
{
    // the table has to be sorted by path again after a delete (a lookup is a binary search)
    for (int i = 1; i < g_n; ++i) { MdixBakedEntry k = g_e[i]; int j = i - 1; while (j >= 0 && strcmp(g_e[j].path, k.path) > 0) { g_e[j + 1] = g_e[j]; --j; } g_e[j + 1] = k; }
    MdixBaked t = { "test.mdix", 0u, g_e, g_n };
    MdixDoc *d = MdixDoc_FromBaked(&t);
    const int ok = ItemsConfig_LoadFrom(d, err, cap);
    MdixDoc_Free(d);
    return ok;
}

// every number written in a card is one of the row's own
static int OnlyOwnNumbers(ItemId id)
{
    const char *p = Item_Description(id);
    while (*p) {
        if (isdigit((unsigned char)*p)) {
            char *e; const float v = strtof(p, &e);
            if (v != Item_HealAmount(id) && v != Item_EffectSecs(id) && v != (float)Item_StackMax(id)) return 0;
            p = e;
        } else ++p;
    }
    return 1;
}

int main(void)
{
    char err[200];
    printf("items_headless: every item's words and numbers are items.mdix\n");

    printf("\nBefore the file is loaded, nothing is guessed\n");
    Check(!ItemData_Loaded(), "nothing is loaded at the start");
    Check(Item_Name(ITEM_MEDKIT)[0] == 0 && Item_Description(ITEM_MEDKIT)[0] == 0, "no name and no text");
    Check(Item_StackMax(ITEM_MEDKIT) == 1 && Item_HealAmount(ITEM_MEDKIT) == 0.0f && Item_EffectSecs(ITEM_STIM) == 0.0f && Item_StaminaRate(ITEM_STIM) == 0.0f, "stacks to 1 and gives nothing");
    Check(Item_IsA(ITEM_MEDKIT, KIND_CONSUMABLE) && Item_Usable(ITEM_MEDKIT) && Item_Equippable(ITEM_PIPE), "what an item IS needs no file");

    printf("\nThe baked file\n");
    Items_Register();
    GameConfig_LoadBaked();
    Check(ItemData_Loaded(), "the game's way of loading installs the rows");
    {
        int named = 1, onlyOwn = 1, noBraces = 1, fits = 1;
        for (int i = ITEM_NONE + 1; i < ITEM_COUNT; ++i) {
            const ItemId id = (ItemId)i;
            if (Item_Name(id)[0] == 0 || Item_Description(id)[0] == 0) named = 0;
            if (!OnlyOwnNumbers(id)) onlyOwn = 0;
            if (strchr(Item_Description(id), '{') || strchr(Item_Description(id), '}')) noBraces = 0;
            if (strlen(Item_Description(id)) >= ITEM_DESC_SHOWN - 1 || strlen(Item_Name(id)) >= 24) fits = 0;
        }
        Check(named, "every item has a name and a text");
        Check(noBraces, "no card still has a { or } in it: every word was written out");
        Check(onlyOwn, "every number on a card is the row's own heal, seconds or stack (a number written twice is how the battery's card said 150 when the flashlight said 100)");
        Check(fits, "every name and card fits");
    }
    Check(strcmp(Item_Description(ITEM_MEDKIT), "Heals 40 health. Stacks to 5.") == 0, "the medkit's card is written from its numbers");
    Check(strstr(Item_Description(ITEM_STIM), "4 seconds") && strstr(Item_Description(ITEM_STIM), "Heals 15 health") && strstr(Item_Description(ITEM_STIM), "Stacks to 5"), "and so is the stim shot's");
    Check(Item_HealAmount(ITEM_MEDKIT) == 40.0f && Item_EffectSecs(ITEM_MEDKIT) == 0.0f, "a medkit heals 40 at once");
    Check(Item_HealAmount(ITEM_STIM) == 15.0f && Item_EffectSecs(ITEM_STIM) == 4.0f && Item_StaminaRate(ITEM_STIM) == 70.0f, "a stim shot heals 15 over 4 seconds and adds 70 stamina a second");
    Check(Item_StackMax(ITEM_BATTERY) == 6 && Item_StackMax(ITEM_AMMO) == 99 && Item_StackMax(ITEM_SHELLS) == 99 && Item_StackMax(ITEM_RIFLE_AMMO) == 99 && Item_StackMax(ITEM_MEDKIT) == 5 && Item_StackMax(ITEM_STIM) == 5, "stacks come from the rows");
    Check(Item_StackMax(ITEM_PIPE) == 1 && Item_StackMax(ITEM_PISTOL) == 1 && Item_StackMax(ITEM_SHOTGUN) == 1 && Item_StackMax(ITEM_RIFLE) == 1 && Item_StackMax(ITEM_FLASHLIGHT) == 1, "weapons and the flashlight do not stack");
    Check(strstr(Item_Description(ITEM_BATTERY), "150") == NULL && strstr(Item_Description(ITEM_BATTERY), "100") == NULL, "the battery's card says no number of seconds: that is flashlight.mdix's");
    Check(strcmp(Item_Name(ITEM_STIM), "STIM SHOT") == 0 && strcmp(Item_Name(ITEM_AMMO), "PISTOL AMMO") == 0, "names are as written");
    Check(Item_Name(ITEM_NONE)[0] == 0 && Item_Description(ITEM_COUNT)[0] == 0 && Item_Name((ItemId)-1)[0] == 0 && Item_HealAmount(ITEM_COUNT) == 0.0f && Item_EffectSecs(ITEM_NONE) == 0.0f && Item_StaminaRate((ItemId)99) == 0.0f, "nothing and ids that do not exist have no words and no numbers");

    printf("\nA change in the file reaches the game\n");
    Reset();
    Put("items[3].heal", 'f', "55");
    Put("items[3].stack_max", 'i', "7");
    Put("items[3].name", 's', "BIG MEDKIT");
    Check(Load(err, sizeof err), "a changed table loads");
    Check(Item_HealAmount(ITEM_MEDKIT) == 55.0f && Item_StackMax(ITEM_MEDKIT) == 7 && strcmp(Item_Name(ITEM_MEDKIT), "BIG MEDKIT") == 0, "the new heal, stack and name are in use");
    Check(strcmp(Item_Description(ITEM_MEDKIT), "Heals 55 health. Stacks to 7.") == 0, "and the card says them");
    Check(Item_HealAmount(ITEM_STIM) == 15.0f, "the other rows are as they were");
    Reset();
    Check(Load(err, sizeof err) && Item_HealAmount(ITEM_MEDKIT) == 40.0f, "the shipped table loads again");

    printf("\nWhat the loader refuses (and leaves loaded as it was)\n");
    {
        static char longName[40], longDesc[260], bigDesc[200];
        memset(longName, 'N', 24); longName[24] = 0;                             // 24 letters: one too many for a name
        memset(longDesc, 'd', 200); longDesc[200] = 0;                           // 200 letters: too many for a card
        bigDesc[0] = 0; for (int i = 0; i < 31; ++i) strcat(bigDesc, "{heal}");   // 186 letters, but each {heal} is written out longer than itself with the number below
        struct { const char *what; const char *path; char type; const char *text; int del; const char *errHas; } c[] = {
            { "a row too few", "items[]", 'i', "10", 0, "rows" },
            { "a row too many", "items[]", 'i', "12", 0, "rows" },
            { "a row with the wrong id", "items[2].id", 's', "medkit", 0, "must be" },
            { "a missing id", "items[4].id", 0, NULL, 1, "items[4].id" },
            { "a missing name", "items[4].name", 0, NULL, 1, "name" },
            { "an empty name", "items[4].name", 's', "", 0, "empty" },
            { "a name that is too long", "items[4].name", 's', longName, 0, "name" },
            { "an empty card", "items[4].desc", 's', "", 0, "empty" },
            { "a card that is too long", "items[4].desc", 's', longDesc, 0, "desc" },
            { "a missing stack", "items[3].stack_max", 0, NULL, 1, "stack_max" },
            { "a stack of 0", "items[3].stack_max", 'i', "0", 0, "stack_max" },
            { "a stack of 1000", "items[3].stack_max", 'i', "1000", 0, "stack_max" },
            { "a negative stack", "items[3].stack_max", 'i', "-1", 0, "stack_max" },
            { "a heal just below 0", "items[3].heal", 'f', "-0.01", 0, "heal" },
            { "a heal just above 10000", "items[3].heal", 'f', "10000.01", 0, "heal" },
            { "a time just below 0", "items[3].effect_secs", 'f', "-0.01", 0, "effect_secs" },
            { "a time just above 120 s", "items[3].effect_secs", 'f', "120.01", 0, "effect_secs" },
            { "a stamina rate just below 0", "items[10].stamina_rate", 'f', "-0.01", 0, "stamina_rate" },
            { "a stamina rate just above 1000", "items[10].stamina_rate", 'f', "1000.01", 0, "stamina_rate" },
            { "a value that is text", "items[3].heal", 's', "forty", 0, "heal" },
            { "a card with a word that does not exist", "items[3].desc", 's', "Heals {hp} health.", 0, "{" },
            { "a card with a { that is never closed", "items[3].desc", 's', "Heals {heal health.", 0, "{" },
        };
        for (size_t i = 0; i < sizeof c / sizeof c[0]; ++i) {
            Reset();
            if (c[i].del) Del(c[i].path); else Put(c[i].path, c[i].type, c[i].text);
            err[0] = 0;
            char what[160];
            snprintf(what, sizeof what, "refused: %s (and it says where)", c[i].what);
            Check(!Load(err, sizeof err) && strstr(err, c[i].errHas) != NULL, what);
        }
        // the edges themselves are allowed
        Reset(); Put("items[3].heal", 'f', "10000"); Put("items[3].stack_max", 'i', "999"); Put("items[3].effect_secs", 'f', "120"); Put("items[10].stamina_rate", 'f', "1000");
        Check(Load(err, sizeof err) && Item_StackMax(ITEM_MEDKIT) == 999 && Item_EffectSecs(ITEM_MEDKIT) == 120.0f && Item_StaminaRate(ITEM_STIM) == 1000.0f, "the edges themselves are allowed: stack 999, heal 10000, 120 s, 1000 a second");
        Reset(); Put("items[3].heal", 'f', "0"); Put("items[3].stack_max", 'i', "1");
        Check(Load(err, sizeof err) && Item_StackMax(ITEM_MEDKIT) == 1 && Item_HealAmount(ITEM_MEDKIT) == 0.0f, "and so are stack 1 and heal 0");
        // the first thing wrong is the one the error names
        Reset(); Put("items[3].stack_max", 'i', "0"); Put("items[3].heal", 'f', "-5"); Put("items[8].name", 's', "");
        err[0] = 0;
        Check(!Load(err, sizeof err) && strstr(err, "items[3].stack_max") != NULL, "with several things wrong the error names the first one (the others are not piled on)");
        // a rate with no time would never add anything
        Reset(); Put("items[10].effect_secs", 'f', "0");
        err[0] = 0;
        Check(!Load(err, sizeof err) && strstr(err, "effect_secs") != NULL, "refused: a stamina rate with no time to work in");
        Reset(); Put("items[10].effect_secs", 'f', "0"); Put("items[10].stamina_rate", 'f', "0");
        Check(Load(err, sizeof err) && Item_EffectSecs(ITEM_STIM) == 0.0f, "but a stim with neither is fine (it just does nothing)");
        // a card that does not fit once its numbers are written out
        Reset(); Put("items[3].heal", 'f', "0.000123457"); Put("items[3].desc", 's', bigDesc);
        err[0] = 0;
        Check(!Load(err, sizeof err) && strstr(err, "written out") != NULL, "refused: a card that is too long once its numbers are written into it");
        // what was loaded stays when a load is refused
        Reset(); Put("items[3].heal", 'f', "77");
        Check(Load(err, sizeof err) && Item_HealAmount(ITEM_MEDKIT) == 77.0f, "a good change loads");
        Reset(); Put("items[3].heal", 'f', "-1"); Put("items[4].stack_max", 'i', "0");
        Check(!Load(err, sizeof err) && Item_HealAmount(ITEM_MEDKIT) == 77.0f && Item_StackMax(ITEM_SHOTGUN) == 1, "a refused load changes nothing, not even the rows before the bad one");
        Reset(); Put("items[3].desc", 's', "Heals {bad}."); Put("items[3].heal", 'f', "12");
        Check(!Load(err, sizeof err) && Item_HealAmount(ITEM_MEDKIT) == 77.0f && strcmp(Item_Description(ITEM_MEDKIT), "Heals 77 health. Stacks to 5.") == 0, "and a card ItemData_Set refuses leaves the old rows and cards in use");
        Reset();
        Check(Load(err, sizeof err) && Item_HealAmount(ITEM_MEDKIT) == 40.0f, "the shipped table is back");
        Check(!ItemsConfig_LoadFrom(NULL, err, sizeof err) && strstr(err, "no document") != NULL, "no document is refused");
        Check(!ItemsConfig_LoadFrom(NULL, NULL, 0), "and does not need an error buffer");
    }

    printf("\nItemData_Set on its own\n");
    {
        static ItemData rows[ITEM_COUNT];
        memset(rows, 0, sizeof rows);
        for (int i = ITEM_NONE + 1; i < ITEM_COUNT; ++i) { snprintf(rows[i].name, sizeof rows[i].name, "ITEM %d", i); snprintf(rows[i].desc, sizeof rows[i].desc, "Row {stack} {heal} {secs}."); rows[i].stackMax = 3; rows[i].heal = 12.5f; rows[i].effectSecs = 2.0f; }
        Check(ItemData_Set(rows) && strcmp(Item_Description(ITEM_MEDKIT), "Row 3 12.5 2.") == 0, "{stack}, {heal} and {secs} are each written out (12.5 is not cut to 12)");
        snprintf(rows[ITEM_STIM].desc, sizeof rows[ITEM_STIM].desc, "Row {oops}.");
        Check(!ItemData_Set(rows) && strcmp(Item_Description(ITEM_MEDKIT), "Row 3 12.5 2.") == 0, "a bad word in the last row refuses the whole set, and the earlier rows stay as they were");
        Check(!ItemData_Set(NULL), "no rows are refused");
        Reset();
        Check(Load(err, sizeof err), "and the shipped table goes back in");
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
