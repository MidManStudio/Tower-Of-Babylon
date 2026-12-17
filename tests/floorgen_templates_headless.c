// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "floorgen_templates_headless.c"
// ============================================================================
// The room templates of round R3 (docs/design/08, section 9), from the data to the map. (1) The baked data obeys the rules of
// tools/floorgen_bake.mjs, written again here in C from the comments of templates.mdix, and the checker is itself tried on 19 bad rooms
// so that it is known to notice each rule. (2) The hash of the data: the baked FG_DATA_HASH, a second FNV-1a written in this file and the
// generator's own agree, and a change to any number, id, weight, floor or grid cell changes it. (3) The eight orientations of a room keep
// its size (swapped for an odd one), its cells and its ring. (4) The picker: by kind, by weight, by first floor, by fit, the same every time.
// (5) The rooms on 2,880 generated floors (60 seeds, floors 1 to 12, sizes 45, 64, 81 and 128): each room on the map is its template in
// one orientation, cell for cell (walls, cover class, open ground, doors), marked as a socket, with a marker on each spot and no other,
// every door opening on open ground, a lane of 3 open tiles all round, inside its zone, one to a zone, away from the console, the starts and
// the safe zone, no more of a kind than the recipe asks, none on a fallback floor. (6) A room added by data alone, with
// GenerateUseTemplates, is used and carries its own hash, and the floors come back when the baked data is put back.
// Inside a macro so mray's build, which compiles every .c file, does not pick up a second main().
// Build (one line, from the project root):
//   cc -O2 -std=c99 -DFLOORGEN_TEMPLATES_HEADLESS_TEST -Isrc tests/floorgen_templates_headless.c src/dungeon/dungeon_generator.c -lm -o floorgen_templates_headless
// Run:
//   ./floorgen_templates_headless
#ifdef FLOORGEN_TEMPLATES_HEADLESS_TEST

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dungeon/dungeon_generator.h"
#include "dungeon/floor_access.h"
#include "floorgen/fg_hash.h"
#include "floorgen/fg_data_baked.h"

static int g_failures = 0;
static void Check(int ok, const char *what)
{
    printf("  [%s] %s\n", ok ? "pass" : "FAIL", what);
    if (!ok) ++g_failures;
}

static FloorMap g_f;

// ---- 1. the rules of the data, written again -----------------------------------------------------------------------------------
// The longest and the shortest side a room of each kind may have (FG_TK_*).
static void MaxSide(int kind, int *longMax, int *shortMax)
{
    switch (kind) {
        case FG_TK_MISSION_M: *longMax = 13; *shortMax = 11; break;
        case FG_TK_MISSION_L: *longMax = 17; *shortMax = 13; break;
        default:              *longMax = 9;  *shortMax = 9;  break;
    }
}

static int IsSolidCh(char c) { return c == '#' || c == 'l' || c == 'm'; }

// NULL when the room obeys every rule of the file's comments, else the rule it breaks. `others` are the ids of the rooms before it.
static const char *TemplateError(const FgTemplate *t, const FgTemplate *others, int nOthers)
{
    const int idLen = (int)strlen(t->id);
    if (idLen < 1 || idLen > 24) return "id length";
    for (int i = 0; i < idLen; ++i) {
        const char c = t->id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return "id characters";
    }
    for (int i = 0; i < nOthers; ++i) if (strcmp(others[i].id, t->id) == 0) return "id used twice";
    if (t->kind < FG_TK_SAFE || t->kind > FG_TK_SPECIAL) return "kind";
    if (t->weight < 1 || t->weight > 100) return "weight";
    if (t->firstFloor < 1 || t->firstFloor > 1000) return "first floor";
    const int w = t->w, h = t->h;
    if (w < 3 || h < 3) return "smaller than 3 by 3";
    int longMax, shortMax;
    MaxSide(t->kind, &longMax, &shortMax);
    if ((w > h ? w : h) > longMax || (w < h ? w : h) > shortMax) return "bigger than its kind may be";
    if ((int)strlen(t->grid) != h * (w + 1) - 1) return "rows not all the same length";
    for (int z = 0; z < h; ++z) {
        if (z < h - 1 && t->grid[z * (w + 1) + w] != '/') return "rows not all the same length";
        for (int x = 0; x < w; ++x) if (t->grid[z * (w + 1) + x] == '/') return "rows not all the same length";
    }
    int doors = 0;
    static char open[17 * 13];
    for (int z = 0; z < h; ++z)
        for (int x = 0; x < w; ++x) {
            const char c = FgTemplate_Cell(t, x, z);
            if (!strchr("#.lmDS$LMB", c)) return "a character that is not a cell";
            const int ring = x == 0 || z == 0 || x == w - 1 || z == h - 1;
            if (ring && c != '#' && c != 'D') return "the outer ring is not wall and doors";
            if (!ring && c == 'D') return "a door not on the ring";
            if ((x == 0 || x == w - 1) && (z == 0 || z == h - 1) && c == 'D') return "a door in a corner";
            if (c == 'D') ++doors;
        }
    if (doors < 1) return "no door";
    // every open cell reachable from a door over open cells
    int seen[17 * 13] = { 0 }, stack[17 * 13], sp = 0;
    (void)open;
    for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) if (FgTemplate_Cell(t, x, z) == 'D') { seen[z * w + x] = 1; stack[sp++] = z * w + x; }
    while (sp > 0) {
        const int cur = stack[--sp], cx = cur % w, cz = cur / w;
        static const int dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
        for (int k = 0; k < 4; ++k) {
            const int nx = cx + dx[k], nz = cz + dz[k];
            if (nx < 0 || nz < 0 || nx >= w || nz >= h || seen[nz * w + nx] || IsSolidCh(FgTemplate_Cell(t, nx, nz))) continue;
            seen[nz * w + nx] = 1; stack[sp++] = nz * w + nx;
        }
    }
    for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) if (!IsSolidCh(FgTemplate_Cell(t, x, z)) && !seen[z * w + x]) return "an open cell no door reaches";
    return NULL;
}

static int RecipeOk(const FgRecipeData *r)
{
    return r->bossEvery >= 2 && r->bossEvery <= 1000 && r->safeFirst >= 1 && r->safeFirst <= 1000 && r->safeOneIn >= 1 && r->safeOneIn <= 1000
        && r->missionFirst >= 1 && r->missionFirst <= 1000 && r->smallMax >= 0 && r->smallMax <= 4 && r->mediumMax >= 0 && r->mediumMax <= 4
        && r->largeMax >= 0 && r->largeMax <= 4 && r->specialMax >= 0 && r->specialMax <= 4
        && r->stackFirst >= 1 && r->stackOneIn >= 1;
}

// FNV-1a, written again from the description in fg_template.h (the numbers as 4 bytes each, then each room's id and a zero, kind, weight,
// first floor as 2 bytes, w, h, grid and a zero).
static uint32_t Fnv(uint32_t h, unsigned b) { return (h ^ (b & 255u)) * 16777619u; }
static uint32_t FnvStr(uint32_t h, const char *s) { for (; *s; ++s) h = Fnv(h, (unsigned char)*s); return Fnv(h, 0); }
static uint32_t HashAgain(const FgRecipeData *r, const FgTemplateSet *set)
{
    const int v[15] = { r->bossEvery, r->safeFirst, r->safeOneIn, r->missionFirst, r->smallMax, r->mediumMax, r->largeMax, r->specialMax,
                        r->stackFirst, r->stackOneIn, r->levels3PerMille, r->levels4PerMille, r->holes2PerMille, r->holes3PerMille, r->holes4PerMille };
    uint32_t h = 2166136261u;
    for (int i = 0; i < 15; ++i) for (int k = 0; k < 4; ++k) h = Fnv(h, (unsigned)v[i] >> (8 * k));
    for (int i = 0; i < set->n; ++i) {
        const FgTemplate *t = &set->t[i];
        h = FnvStr(h, t->id);
        h = Fnv(h, t->kind); h = Fnv(h, t->weight); h = Fnv(h, t->firstFloor & 255u); h = Fnv(h, (unsigned)t->firstFloor >> 8);
        h = Fnv(h, t->w); h = Fnv(h, t->h);
        h = FnvStr(h, t->grid);
    }
    return h;
}

// ---- stamping oracles ----------------------------------------------------------------------------------------------------------
static int MarkerKindOf(char c) { return c == 'S' ? MARKER_SENTINEL : c == '$' ? MARKER_SHOP : c == 'L' ? MARKER_LOOT : c == 'M' ? MARKER_MONSTER : c == 'B' ? MARKER_BOSS : 0; }

// Does the map show template t, turned o, with its corner at (px, pz)? Walls, cover class, open ground and the CELL_SOCKET mark, cell for cell.
static int CellsMatch(const FloorMap *f, const FgTemplate *t, int o, int px, int pz)
{
    const int tw = FgTemplate_W(t, o), th = FgTemplate_H(t, o);
    if (px < 0 || pz < 0 || px + tw > f->w || pz + th > f->h) return 0;
    for (int z = 0; z < th; ++z)
        for (int x = 0; x < tw; ++x) {
            const MapCell *c = &f->grid[pz + z][px + x];
            const char ch = FgTemplate_At(t, o, x, z);
            if (!(c->flags & CELL_SOCKET) || (c->flags & (CELL_RESERVED | CELL_PORTAL))) return 0;
            if (ch == '#') { if (c->type != TILE_WALL || c->cover != 0 || c->variant != WALL_PARTITION) return 0; }
            else if (ch == 'l') { if (c->type != TILE_WALL || c->cover != COVER_LOW || c->variant != WALL_COVER) return 0; }
            else if (ch == 'm') { if (c->type != TILE_WALL || c->cover != COVER_MID || c->variant != WALL_COVER) return 0; }
            else if (c->type == TILE_WALL) return 0;
        }
    return 1;
}

// The markers of socket `si` are exactly the spots of the room as stamped (`extra` markers are allowed on top: the safe zone's gate sentinels).
static int MarkersMatch(const FloorMap *f, int si, const FgTemplate *t, int o, int px, int pz, int extraSentinels)
{
    const int tw = FgTemplate_W(t, o), th = FgTemplate_H(t, o);
    int expect = 0;
    for (int z = 0; z < th; ++z)
        for (int x = 0; x < tw; ++x) {
            const int mk = MarkerKindOf(FgTemplate_At(t, o, x, z));
            if (!mk) continue;
            ++expect;
            int found = 0;
            for (int i = 0; i < f->markerCount; ++i) if (f->markers[i].socket == si && f->markers[i].kind == mk && f->markers[i].x == px + x && f->markers[i].z == pz + z) ++found;
            if (found != 1) return 0;
        }
    int have = 0;
    for (int i = 0; i < f->markerCount; ++i) if (f->markers[i].socket == si) ++have;
    return have == expect + extraSentinels;
}

// Every door of the room opens on open ground just outside it, and a lane of 3 tiles all round the room is open.
static int DoorsAndLane(const FloorMap *f, const FgTemplate *t, int o, int px, int pz)
{
    const int tw = FgTemplate_W(t, o), th = FgTemplate_H(t, o);
    for (int z = 0; z < th; ++z)
        for (int x = 0; x < tw; ++x) {
            if (FgTemplate_At(t, o, x, z) != 'D') continue;
            const int ox = x == 0 ? -1 : (x == tw - 1 ? 1 : 0), oz = z == 0 ? -1 : (z == th - 1 ? 1 : 0);
            if (Tile_IsSolid(f, px + x + ox, pz + z + oz)) return 0;
        }
    for (int z = pz - MIN_CORRIDOR_TILES; z < pz + th + MIN_CORRIDOR_TILES; ++z)
        for (int x = px - MIN_CORRIDOR_TILES; x < px + tw + MIN_CORRIDOR_TILES; ++x) {
            if (x >= px && x < px + tw && z >= pz && z < pz + th) continue;
            if (Tile_IsSolid(f, x, z)) return 0;
        }
    return 1;
}

static int ZoneOfSocket(const Socket *s) { return s->zone; }

int main(void)
{
    const FgTemplateSet *baked = GenerateTemplates();
    const FgRecipeData *recipe = GenerateRecipeData();

    printf("The baked data\n");
    {
        Check(baked->n == FG_TEMPLATES_BAKED_COUNT && baked->n >= 1 && baked->n <= FG_TEMPLATES_MAX, "the generator holds the baked rooms, 1 to 64 of them");
        const char *firstBad = NULL; int badAt = -1;
        for (int i = 0; i < baked->n && !firstBad; ++i) { firstBad = TemplateError(&baked->t[i], baked->t, i); if (firstBad) badAt = i; }
        if (firstBad) printf("      room %d (%s): %s\n", badAt, baked->t[badAt].id, firstBad);
        Check(firstBad == NULL, "every baked room obeys the rules of templates.mdix (ids, kind, weight, size by kind, a ring of walls and doors, every cell reached from a door)");
        int kinds[6] = { 0 };
        for (int i = 0; i < baked->n; ++i) ++kinds[baked->t[i].kind];
        Check(kinds[FG_TK_SAFE] && kinds[FG_TK_MISSION_S] && kinds[FG_TK_MISSION_M] && kinds[FG_TK_MISSION_L] && kinds[FG_TK_SPECIAL], "there is a room of every kind");
        Check(RecipeOk(recipe), "the recipe numbers are in range");

        // the checker itself: each of these breaks one rule, and has to be caught
        static const FgTemplate good = { "ok", FG_TK_MISSION_S, 5, 1, 5, 5, "#####/#...#/D.L.D/#...#/#####" };
        Check(TemplateError(&good, NULL, 0) == NULL, "(the room the bad ones are made from is fine)");
        static const FgTemplate bad[19] = {
            { "", FG_TK_MISSION_S, 5, 1, 5, 5, "#####/#...#/D.L.D/#...#/#####" },
            { "Upper", FG_TK_MISSION_S, 5, 1, 5, 5, "#####/#...#/D.L.D/#...#/#####" },
            { "ok", FG_TK_MISSION_S, 5, 1, 5, 5, "#####/#...#/D.L.D/#...#/#####" },                         // a copy of the id of the room before
            { "k0", 0, 5, 1, 5, 5, "#####/#...#/D.L.D/#...#/#####" },
            { "k6", 6, 5, 1, 5, 5, "#####/#...#/D.L.D/#...#/#####" },
            { "w0", FG_TK_MISSION_S, 0, 1, 5, 5, "#####/#...#/D.L.D/#...#/#####" },
            { "w101", FG_TK_MISSION_S, 101, 1, 5, 5, "#####/#...#/D.L.D/#...#/#####" },
            { "f0", FG_TK_MISSION_S, 5, 0, 5, 5, "#####/#...#/D.L.D/#...#/#####" },
            { "tiny", FG_TK_MISSION_S, 5, 1, 2, 5, "##/D./#./#./##" },
            { "big", FG_TK_MISSION_S, 5, 1, 11, 5, "###########/#.........#/D....L....D/#.........#/###########" },
            { "ragged", FG_TK_MISSION_S, 5, 1, 5, 5, "#####/#...#/D.L.D/#..#/#####" },
            { "badch", FG_TK_MISSION_S, 5, 1, 5, 5, "#####/#.x.#/D.L.D/#...#/#####" },
            { "ring", FG_TK_MISSION_S, 5, 1, 5, 5, "#####/#...#/D.L.D/#...#/##.##" },
            { "indoor", FG_TK_MISSION_S, 5, 1, 5, 5, "#####/#.D.#/D.L.D/#...#/#####" },
            { "corner", FG_TK_MISSION_S, 5, 1, 5, 5, "D####/#...#/D.L.D/#...#/#####" },
            { "nodoor", FG_TK_MISSION_S, 5, 1, 5, 5, "#####/#...#/#.L.#/#...#/#####" },
            { "cut", FG_TK_MISSION_S, 5, 1, 5, 5, "#####/#.m.#/Dm.mD/#.m.#/#####" },                        // the middle cell is shut in by cover
            { "cut2", FG_TK_MISSION_S, 5, 1, 7, 5, "#######/#..#..#/D.##..#/#..#..#/#######" },
            { "toolong", FG_TK_SAFE, 5, 1, 5, 11, "#####/#...#/#...#/#...#/#...#/D...#/#...#/#...#/#...#/#...#/#####" },
        };
        int caught = 0;
        for (int i = 0; i < 19; ++i) { const FgTemplate *prev = i == 2 ? &good : NULL; if (TemplateError(&bad[i], prev, prev ? 1 : 0) != NULL) ++caught; else printf("      not caught: %s\n", bad[i].id); }
        Check(caught == 19, "the checker catches all 19 bad rooms (bad id, id twice, kind, weight, floor, size, ragged rows, a stray character, the ring, a door inside or in a corner, no door, a cell no door reaches)");
    }

    printf("\nThe hash of the data\n");
    {
        Check(FG_DATA_HASH == GenerateDataHash(), "the baked hash and the generator's hash of what it holds are the same");
        Check(HashAgain(recipe, baked) == GenerateDataHash(), "so is a second FNV-1a written in this test");
        FgRecipeData r2 = *recipe; r2.smallMax += 1;
        FgRecipeData r3 = *recipe; r3.bossEvery += 1;
        Check(HashAgain(&r2, baked) != FG_DATA_HASH && HashAgain(&r3, baked) != FG_DATA_HASH, "a changed recipe number changes it");
        FgTemplate t2[8]; memcpy(t2, baked->t, sizeof(FgTemplate) * (size_t)baked->n);
        FgTemplateSet s2 = { t2, baked->n };
        int moves = 0;
        t2[0].weight = (uint8_t)(t2[0].weight + 1); moves += HashAgain(recipe, &s2) != FG_DATA_HASH; t2[0].weight = baked->t[0].weight;
        t2[1].firstFloor = (uint16_t)(t2[1].firstFloor + 300); moves += HashAgain(recipe, &s2) != FG_DATA_HASH; t2[1].firstFloor = baked->t[1].firstFloor;
        t2[2].id = "supply_closeT"; moves += HashAgain(recipe, &s2) != FG_DATA_HASH; t2[2].id = baked->t[2].id;
        t2[3].kind = FG_TK_MISSION_L; moves += HashAgain(recipe, &s2) != FG_DATA_HASH; t2[3].kind = baked->t[3].kind;
        t2[4].grid = "#######D#######/#.............#/#.##.......##.#/#.#.........#.#/#.............#/D......B......D/#.............#/#.#.........#.#/#.##.......##.#/#.............#/#######D#######";
        moves += HashAgain(recipe, &s2) != FG_DATA_HASH; t2[4].grid = baked->t[4].grid;
        s2.n = baked->n - 1; moves += HashAgain(recipe, &s2) != FG_DATA_HASH;
        Check(moves == 6, "and so does a changed weight, first floor, id, kind, one cell of a grid, or a room left out");
        Check(HashAgain(recipe, baked) == FG_DATA_HASH, "(the copies did not touch the baked data)");
    }

    printf("\nOrientations\n");
    {
        int sizeOk = 1, cellsOk = 1, ringOk = 1, identOk = 1, mirrorOk = 1;
        for (int i = 0; i < baked->n; ++i) {
            const FgTemplate *t = &baked->t[i];
            int count0[256] = { 0 };
            for (int z = 0; z < t->h; ++z) for (int x = 0; x < t->w; ++x) ++count0[(unsigned char)FgTemplate_Cell(t, x, z)];
            for (int o = 0; o < 8; ++o) {
                const int w = FgTemplate_W(t, o), h = FgTemplate_H(t, o);
                if ((o & 1) ? (w != t->h || h != t->w) : (w != t->w || h != t->h)) sizeOk = 0;
                int count[256] = { 0 };
                for (int z = 0; z < h; ++z)
                    for (int x = 0; x < w; ++x) {
                        const char c = FgTemplate_At(t, o, x, z);
                        ++count[(unsigned char)c];
                        const int ring = x == 0 || z == 0 || x == w - 1 || z == h - 1;
                        if (ring && c != '#' && c != 'D') ringOk = 0;
                        if (!ring && c == 'D') ringOk = 0;
                    }
                for (int c = 0; c < 256; ++c) if (count[c] != count0[c]) cellsOk = 0;
                if (o == 0) for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) if (FgTemplate_At(t, 0, x, z) != FgTemplate_Cell(t, x, z)) identOk = 0;
                if (o == 2) for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) if (FgTemplate_At(t, 2, x, z) != FgTemplate_Cell(t, w - 1 - x, z)) mirrorOk = 0;
                if (o == 4) for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) if (FgTemplate_At(t, 4, x, z) != FgTemplate_Cell(t, x, h - 1 - z)) mirrorOk = 0;
                if (o == 1) for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) if (FgTemplate_At(t, 1, x, z) != FgTemplate_Cell(t, z, x)) mirrorOk = 0;
            }
        }
        Check(sizeOk, "an odd orientation swaps the sides, an even one keeps them");
        Check(cellsOk, "every orientation of every room has the same cells (the same count of each kind)");
        Check(ringOk, "and its ring is still walls and doors, with no door inside");
        Check(identOk && mirrorOk, "orientation 0 is the room as drawn; 1 is its transpose; 2 mirrors x and 4 mirrors z");
        // an asymmetric room shows all 8 as different pictures
        static const FgTemplate asym = { "asym", FG_TK_MISSION_S, 5, 1, 4, 3, "#D##/#.L#/###D" };
        char pic[8][16]; int distinct = 1;
        for (int o = 0; o < 8; ++o) {
            const int w = FgTemplate_W(&asym, o), h = FgTemplate_H(&asym, o); int k = 0;
            for (int z = 0; z < h; ++z) for (int x = 0; x < w; ++x) pic[o][k++] = FgTemplate_At(&asym, o, x, z);
            pic[o][k] = 0;
            for (int p = 0; p < o; ++p) if (!((o ^ p) & 1) && strcmp(pic[p], pic[o]) == 0) distinct = 0;
        }
        Check(distinct, "a room with no symmetry gives 4 different pictures at each size: the 8 orientations are all different");
        // fit: size + 2 lanes
        static const FgTemplate fit = { "fit", FG_TK_MISSION_S, 5, 1, 7, 5, "#######/#.....#/D..L..D/#.....#/#######" };
        Check(FgTemplate_FitsZone(&fit, 0, 13, 11) && !FgTemplate_FitsZone(&fit, 0, 12, 11) && !FgTemplate_FitsZone(&fit, 0, 13, 10), "a room fits a zone when its size and a lane of 3 on each side fit");
        Check(FgTemplate_FitsZone(&fit, 1, 11, 13) && !FgTemplate_FitsZone(&fit, 1, 13, 11), "turned, the sides swap");
        Check(FgTemplate_FitsZoneAny(&fit, 11, 13) && FgTemplate_FitsZoneAny(&fit, 13, 11) && !FgTemplate_FitsZoneAny(&fit, 12, 12), "and the check for any orientation tries both");
    }

    printf("\nThe picker\n");
    {
        static const FgTemplate A = { "a", FG_TK_MISSION_S, 1, 1, 5, 5, "#####/#...#/D.L.D/#...#/#####" };
        static const FgTemplate B = { "b", FG_TK_MISSION_S, 3, 1, 5, 5, "#####/#...#/D.L.D/#...#/#####" };
        static const FgTemplate C = { "c", FG_TK_MISSION_S, 6, 1, 5, 5, "#####/#...#/D.L.D/#...#/#####" };
        static const FgTemplate L = { "l", FG_TK_MISSION_S, 50, 5, 5, 5, "#####/#...#/D.L.D/#...#/#####" };      // opens on floor 5
        static const FgTemplate X = { "x", FG_TK_SPECIAL, 90, 1, 5, 5, "#####/#...#/D.L.D/#...#/#####" };
        static const FgTemplate Big = { "big", FG_TK_MISSION_S, 99, 1, 9, 9, "###D#####/#.......#/#.......#/#.......#/D...L...D/#.......#/#.......#/#.......#/#####D###" };
        FgTemplate set0[6] = { A, B, C, L, X, Big };
        FgTemplateSet s = { set0, 6 };
        FgPcg32 rng; FgStream(&rng, 0x1234567890abcdefull, FG_STREAM_COVER, 7, 0);
        long hits[6] = { 0 };
        for (int i = 0; i < 20000; ++i) { const int p = FgTemplates_Pick(&s, FG_TK_MISSION_S, 1, 13, 13, &rng); if (p >= 0) ++hits[p]; }
        Check(hits[0] + hits[1] + hits[2] == 20000, "on floor 1, in a zone of 13 by 13, only the small rooms that are open and fit are picked (not the special room, the one for floor 5, or the 9 by 9)");
        Check(hits[0] > 1700 && hits[0] < 2300 && hits[1] > 5300 && hits[1] < 6700 && hits[2] > 11000 && hits[2] < 13000, "and they come by their weights, 1 to 3 to 6 (a tenth, three tenths, six tenths)");
        int gate4 = 0, gate5 = 0;
        for (int i = 0; i < 2000; ++i) { if (FgTemplates_Pick(&s, FG_TK_MISSION_S, 4, 13, 13, &rng) == 3) ++gate4; if (FgTemplates_Pick(&s, FG_TK_MISSION_S, 5, 13, 13, &rng) == 3) ++gate5; }
        Check(gate4 == 0 && gate5 > 300, "a room is not picked before its first floor and is from it");
        int bigAny = 0;
        for (int i = 0; i < 2000; ++i) if (FgTemplates_Pick(&s, FG_TK_MISSION_S, 1, 15, 15, &rng) == 5) ++bigAny;
        Check(bigAny > 1000, "the 9 by 9 is picked once the zone is 15 by 15 (9 and a lane of 3 on each side), by its weight of 99");
        Check(FgTemplates_Pick(&s, FG_TK_MISSION_S, 1, 10, 10, &rng) < 0 && FgTemplates_Pick(&s, FG_TK_SAFE, 1, 30, 30, &rng) < 0, "none fits, or none of the kind: -1");
        Check(FgTemplates_Any(&s, FG_TK_SPECIAL, 1, 11, 11) && !FgTemplates_Any(&s, FG_TK_SPECIAL, 1, 10, 11) && !FgTemplates_Any(&s, FG_TK_MISSION_L, 1, 40, 40), "Any says the same as Pick");
        FgPcg32 r1, r2; FgStream(&r1, 99, FG_STREAM_COVER, 1, 0); FgStream(&r2, 99, FG_STREAM_COVER, 1, 0);
        int same = 1;
        for (int i = 0; i < 200; ++i) if (FgTemplates_Pick(&s, FG_TK_MISSION_S, 5, 15, 15, &r1) != FgTemplates_Pick(&s, FG_TK_MISSION_S, 5, 15, 15, &r2)) same = 0;
        Check(same, "the same stream picks the same rooms");
    }

    printf("\nRooms on generated floors\n");
    {
        static const int SIZES[4] = { 45, 64, 81, 128 };
        long floors = 0, rooms[9] = { 0 }, safeRooms = 0, safeZones = 0, fallbacks = 0, lacking = 0, stampedAsked = 0, asked = 0;
        long badMatch = 0, badMarkers = 0, badDoorsLane = 0, badZone = 0, badSharing = 0, badOver = 0, badSlot = 0, badKind = 0, badFallback = 0, badFlags = 0, badHash = 0;
        long safeBad = 0;
        for (int si = 0; si < 4; ++si)
            for (unsigned seed = 1; seed <= 60; ++seed)
                for (int fl = 1; fl <= 12; ++fl) {
                    const uint32_t tower = 0x9000u + seed * 7919u;
                    GenerateFloorMapSized(&g_f, fl, tower, SIZES[si], SIZES[si]);
                    const FloorMap *f = &g_f;
                    FgRecipe rec; GenerateRecipeFor(fl, tower, &rec);
                    ++floors;
                    if (f->usedFallback) { ++fallbacks; if (f->safeZone != 0 || f->markerCount != 0) ++badFallback; }
                    if (f->dataHash != FG_DATA_HASH) ++badHash;
                    int perKind[9] = { 0 };
                    int zoneUsed[ZONES_MAX]; memset(zoneUsed, 0, sizeof zoneUsed);
                    int consoleZone = -1, startZone[16], ns = 0;
                    for (int i = 0; i < f->socketCount; ++i) {
                        const Socket *s = &f->sockets[i];
                        if (s->kind == SOCKET_CONSOLE) consoleZone = s->zone;
                        if ((s->kind == SOCKET_START || s->kind == SOCKET_SPAWN || s->kind == SOCKET_STAIRS || s->kind == SOCKET_ELEVATOR || s->kind == SOCKET_POWER) && ns < 16) startZone[ns++] = s->zone;
                    }
                    for (int i = 0; i < f->socketCount; ++i) {
                        const Socket *s = &f->sockets[i];
                        if (!Socket_IsMission(s->kind)) continue;
                        ++perKind[s->kind]; ++rooms[s->kind];
                        const int zi = ZoneOfSocket(s);
                        if (zi >= f->zoneCount || zoneUsed[zi]++) { ++badSharing; continue; }
                        if (zi == consoleZone || zi == f->safeZone - 1) ++badSharing;
                        for (int k = 0; k < ns; ++k) if (startZone[k] == zi) ++badSharing;
                        if (s->slot >= baked->n) { ++badSlot; continue; }
                        const FgTemplate *t = &baked->t[s->slot];
                        if (t->kind != s->kind - 3 || t->firstFloor > fl) { ++badKind; continue; }
                        const int sw = s->x1 - s->x0 + 1, sh = s->z1 - s->z0 + 1;
                        int found = -1;
                        for (int o = 0; o < 8 && found < 0; ++o)
                            if (FgTemplate_W(t, o) == sw && FgTemplate_H(t, o) == sh && CellsMatch(f, t, o, s->x0, s->z0)) found = o;
                        if (found < 0) { ++badMatch; continue; }
                        if (!MarkersMatch(f, i, t, found, s->x0, s->z0, 0)) ++badMarkers;
                        if (!DoorsAndLane(f, t, found, s->x0, s->z0)) ++badDoorsLane;
                        const Zone *q = &f->zones[zi];
                        if (s->x0 < q->x0 + MIN_CORRIDOR_TILES || s->z0 < q->z0 + MIN_CORRIDOR_TILES || s->x1 > q->x1 - MIN_CORRIDOR_TILES || s->z1 > q->z1 - MIN_CORRIDOR_TILES || q->kind != ZONE_NORMAL) ++badZone;
                        // CELL_SOCKET on exactly the footprint, nowhere beside it in this zone but the console, the starts and the elevator
                    }
                    const int askS = rec.missionS, askM = rec.missionM, askL = rec.missionL, askX = rec.special;
                    if (perKind[SOCKET_MISSION_S] > askS || perKind[SOCKET_MISSION_M] > askM || perKind[SOCKET_MISSION_L] > askL || perKind[SOCKET_SPECIAL] > askX) ++badOver;
                    // and against the numbers of the data itself, not the generator's reading of them
                    if (perKind[SOCKET_MISSION_S] > recipe->smallMax || perKind[SOCKET_MISSION_M] > recipe->mediumMax || perKind[SOCKET_MISSION_L] > recipe->largeMax || perKind[SOCKET_SPECIAL] > recipe->specialMax) ++badOver;
                    if (fl < recipe->missionFirst && perKind[SOCKET_MISSION_S] + perKind[SOCKET_MISSION_M] + perKind[SOCKET_MISSION_L] + perKind[SOCKET_SPECIAL] > 0) ++badOver;
                    if (f->usedFallback && (perKind[SOCKET_MISSION_S] + perKind[SOCKET_MISSION_M] + perKind[SOCKET_MISSION_L] + perKind[SOCKET_SPECIAL])) ++badFallback;
                    asked += askS + askM + askL + askX;
                    stampedAsked += perKind[SOCKET_MISSION_S] + perKind[SOCKET_MISSION_M] + perKind[SOCKET_MISSION_L] + perKind[SOCKET_SPECIAL];
                    if (rec.kind == FLOOR_KIND_BOSS && (perKind[SOCKET_MISSION_S] || perKind[SOCKET_SPECIAL])) ++badOver;
                    // the shop room in the safe zone: where the '$' marker is, one orientation of the template matches there
                    const int sz = Floor_SafeZone(f);
                    if (sz >= 0) {
                        ++safeZones;
                        int sk = -1;
                        for (int i = 0; i < f->socketCount; ++i) if (f->sockets[i].kind == SOCKET_SAFE) sk = i;
                        if (sk < 0) { ++safeBad; }
                        else if (f->sockets[sk].slot != 255) {
                            const FgTemplate *t = f->sockets[sk].slot < baked->n ? &baked->t[f->sockets[sk].slot] : NULL;
                            int shopX = -1, shopZ = -1;
                            for (int i = 0; i < f->markerCount; ++i) if (f->markers[i].socket == sk && f->markers[i].kind == MARKER_SHOP) { shopX = f->markers[i].x; shopZ = f->markers[i].z; }
                            int ok = 0;
                            if (t && t->kind == FG_TK_SAFE && shopX >= 0)
                                for (int o = 0; o < 8 && !ok; ++o)
                                    for (int z = 0; z < FgTemplate_H(t, o) && !ok; ++z)
                                        for (int x = 0; x < FgTemplate_W(t, o) && !ok; ++x)
                                            if (FgTemplate_At(t, o, x, z) == '$' && CellsMatch(f, t, o, shopX - x, shopZ - z) && MarkersMatch(f, sk, t, o, shopX - x, shopZ - z, 2) && DoorsAndLane(f, t, o, shopX - x, shopZ - z)) ok = 1;
                            if (ok) ++safeRooms; else ++safeBad;
                        }
                    }
                    // CELL_SOCKET marks only footprints: every marked tile is in a socket
                    for (int z = 0; z < f->h; ++z)
                        for (int x = 0; x < f->w; ++x) {
                            if (!(f->grid[z][x].flags & CELL_SOCKET)) continue;
                            int in = 0;
                            for (int i = 0; i < f->socketCount && !in; ++i) { const Socket *s = &f->sockets[i]; if (s->kind != 0 && x >= s->x0 && x <= s->x1 && z >= s->z0 && z <= s->z1) in = 1; }
                            if (!in) { ++badFlags; z = f->h; break; }
                        }
                    if (rec.kind != FLOOR_KIND_BOSS && !f->usedFallback && askS + askM + askL + askX > perKind[SOCKET_MISSION_S] + perKind[SOCKET_MISSION_M] + perKind[SOCKET_MISSION_L] + perKind[SOCKET_SPECIAL]) ++lacking;
                }
        printf("      %ld floors, %ld fallbacks; rooms: small %ld, medium %ld, large %ld, special %ld (%ld of %ld asked for); safe zones %ld with their shop room %ld\n",
               floors, fallbacks, rooms[SOCKET_MISSION_S], rooms[SOCKET_MISSION_M], rooms[SOCKET_MISSION_L], rooms[SOCKET_SPECIAL], stampedAsked, asked, safeZones, safeRooms);
        Check(badMatch == 0, "every room on a map is its template in one orientation, cell for cell: walls, cover class and variant, open ground, doors, the CELL_SOCKET mark");
        Check(badMarkers == 0, "it has a marker on each spot of the template (sentinel, shop, loot, monster, boss) and on nothing else");
        Check(badDoorsLane == 0, "every door opens on open ground, and a lane of 3 open tiles runs all round the room");
        Check(badZone == 0 && badSharing == 0, "a room is inside a normal zone, 3 tiles from its walls, one room to a zone, and never in the console's zone, one with a start, spawn room, stair bay, elevator or generator, or the safe zone");
        Check(badSlot == 0 && badKind == 0, "its slot is a real template of the socket's kind, open on that floor");
        Check(badOver == 0 && badFallback == 0 && badHash == 0, "a floor has no more rooms of a kind than the recipe asks, none on a boss floor or in the fallback layout, and carries the data hash");
        Check(badFlags == 0, "the socket mark is on footprints only");
        Check(safeZones > 0 && safeBad == 0 && safeRooms > 0, "a safe zone's shop room (or the empty slot 255) is its template in one orientation, markers and lane included");
        Check(rooms[SOCKET_MISSION_S] > 100 && rooms[SOCKET_MISSION_M] > 20 && rooms[SOCKET_MISSION_L] > 3 && rooms[SOCKET_SPECIAL] > 20, "rooms of every kind are placed (the large one is rare: zones are about 16 tiles inside)");
        Check(stampedAsked * 100 >= asked * 30, "at least 30 percent of the rooms the recipes asked for are placed, over all four sizes (the small floors have few zones with room)");
        Check(lacking > 0, "and sometimes fewer are placed than asked (a zone without room drops the socket, it does not force a room)");
    }

    printf("\nA room added by data alone\n");
    {
        // The baked rooms plus a new small room, weight 100, drawn so that it cannot be taken for any other.
        static const FgTemplate extra = { "test_alcove", FG_TK_MISSION_S, 100, 1, 5, 7, "#####/#...#/#.L.#/#...#/D...#/#.M.#/#####" };
        static FgTemplate withExtra[FG_TEMPLATES_MAX];
        memcpy(withExtra, baked->t, sizeof(FgTemplate) * (size_t)baked->n);
        withExtra[baked->n] = extra;
        const FgTemplateSet set = { withExtra, baked->n + 1 };
        const uint32_t hBefore = GenerateDataHash();
        GenerateFloorMapSized(&g_f, 3, 0x9000u + 5u * 7919u, 128, 128);
        const uint32_t floorBefore = FgFloorHash(&g_f);

        GenerateUseTemplates(&set);
        Check(GenerateTemplates() == &set && GenerateDataHash() != hBefore && GenerateDataHash() == HashAgain(recipe, &set), "installing the set changes what the generator holds and its hash (and the hash is the one this test computes)");
        long used = 0, other = 0, hashOk = 1, shape = 1, floors = 0;
        for (unsigned seed = 1; seed <= 40; ++seed)
            for (int fl = 2; fl <= 9; ++fl) {
                GenerateFloorMapSized(&g_f, fl, 0x9000u + seed * 7919u, 128, 128);
                ++floors;
                if (g_f.dataHash != GenerateDataHash()) hashOk = 0;
                for (int i = 0; i < g_f.socketCount; ++i) {
                    const Socket *s = &g_f.sockets[i];
                    if (s->kind != SOCKET_MISSION_S) continue;
                    if (s->slot == baked->n) {
                        ++used;
                        int found = 0;
                        for (int o = 0; o < 8 && !found; ++o)
                            if (FgTemplate_W(&extra, o) == s->x1 - s->x0 + 1 && FgTemplate_H(&extra, o) == s->z1 - s->z0 + 1 && CellsMatch(&g_f, &extra, o, s->x0, s->z0) && MarkersMatch(&g_f, i, &extra, o, s->x0, s->z0, 0)) found = 1;
                        if (!found) shape = 0;
                    } else ++other;
                }
            }
        printf("      %ld floors: the new room %ld times, the others %ld times\n", floors, used, other);
        Check(used > 10 && shape, "a room added to the data and nothing else is stamped on the maps, cell for cell, with its markers");
        Check(used > other, "and by its weight (100 against 10 and 6) it is the one most small rooms are");
        Check(hashOk, "a floor built from it carries the hash of that data");

        GenerateUseTemplates(NULL);
        GenerateFloorMapSized(&g_f, 3, 0x9000u + 5u * 7919u, 128, 128);
        Check(GenerateTemplates() == baked && GenerateDataHash() == hBefore && FgFloorHash(&g_f) == floorBefore, "with the baked data put back (NULL) the hash and the same floor are what they were");

        // the recipe is data too
        FgRecipeData more = *recipe; more.smallMax = 4; more.mediumMax = 4; more.largeMax = 4; more.specialMax = 4; more.missionFirst = 1;
        GenerateUseRecipe(&more);
        long askedMore = 0, askedBase = 0;
        for (unsigned seed = 1; seed <= 40; ++seed) for (int fl = 1; fl <= 9; ++fl) {
            FgRecipe a, b; const uint32_t tower = 0x9000u + seed * 7919u;
            GenerateRecipeFor(fl, tower, &a); askedMore += a.missionS + a.missionM + a.missionL + a.special;
            GenerateUseRecipe(NULL); GenerateRecipeFor(fl, tower, &b); askedBase += b.missionS + b.missionM + b.missionL + b.special; GenerateUseRecipe(&more);
        }
        Check(askedMore > 2 * askedBase, "a recipe with larger maxima asks for more rooms (the numbers in floorgen.mdix drive it)");
        GenerateUseRecipe(NULL);
        Check(GenerateRecipeData() == recipe && GenerateDataHash() == hBefore, "and the baked recipe comes back with NULL");
    }

    printf("\n%s (%d failure%s)\n", g_failures ? "FAILED" : "ALL PASSED", g_failures, g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
#endif
