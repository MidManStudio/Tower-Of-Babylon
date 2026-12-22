# Themes and dressing (round R6)

Built 2026-12-20. The tower is a corporate office from the inside of a hell-hole; from floor 2 a floor can be one of three altered versions of it. A theme is
**data and a few rules**, not a new generator: a palette, how the lights behave, how a floor's normal zones are filled, and what stands against its walls.
`design/08-floor-generation.md` section 15 had this round as "themes and dressing: ThemePalette at run time (corporate equal to today); garden, spore and machinery
zones; prop bake tool, licence ledger, first prop set". All of it is here except what is listed under "Not done".

## What a player sees

| | corporate | floral | fungal | mechanical |
|---|---|---|---|---|
| share of floors (from floor 2; boss floors and floor 1 are always corporate) | 55 in 100 | 15 | 15 | 15 |
| walls, ground, cover | as the game has always looked | pale green walls, mossy ground, green planter cover | violet walls, dark purple ground, violet growths | cold grey walls, concrete ground, rust-orange machines |
| lights | untouched | lean green | lean violet, darker than the rest (more of them dead) | cold, a little darker |
| zones (of the normal ones) | cubicles 20, lounges 25, offices 15, storage 10, the rest halls | 40 in 100 are **planter beds** | 45 in 100 are **fungal growths** | 35 in 100 are **machine blocks** |
| props | bins, boxes, a plant | planters, bushes, flowers | mushrooms, big mushrooms, spore pods | barrels, pipes, hazard boxes, boxes |

Everything stays dim: no colour of any theme is brighter than 210 in any channel (a test). The grainy look and the stained-glass effect the owner chose are not part of
this round (the real work on feel comes after the multiplayer merge).

## theme.h

`src/dungeon/theme.h`, integer only so the generator may read it: `THEMES[THEME_COUNT]`, one `ThemePalette` per theme:

- `rgb[THEME_COL_COUNT][3]`: the eight surface slots the renderer draws with (shell, partition, pillar, cover, carpet, ceiling, deck edge, stair) and three accent
  slots for props (`THEME_COL_PROP_A` to `C`, what a model's three materials map to);
- `tintPm[3]` and `darkBiasPm`: the light's colour (Lighting_Tint's red, green and blue times this over 1000) and the push toward dark (added to the patch mood that
  decides which ceiling lights are on, dim, flickering or dead);
- `fillPct[5]`: the shares of the normal zones that get a cubicle farm, a lounge, an office block, a storage block and the theme's own fill; `ownFill`;
- `propPm`: props per mille of the open tiles that stand against a wall.

**Corporate is entry 0 and is exactly what the game was**: `theme_headless.c` holds the old renderer's eight colours, the old fill shares (20, 25, 15, 10) and an
untinted light, copied from the old code and not read from the table; `lighting_headless.c` checks `Lighting_Tint` against the old formula bit for bit at 21 light
levels. To add a theme: a row in `THEMES`, a constant in `THEME_*`, a share in `fg_recipe.h`, props in the spec (themes list), a version bump (`FG_GEN_VERSION`).

## The recipe and the generator

- `FgRecipe.theme`, drawn **after** every older roll (so none of them moves): from floor `FG_THEME_FIRST` (2), not on a boss floor, 150 per mille each for floral,
  fungal and mechanical. `Floor.theme` carries it; **the floor hash covers it** (two machines that disagree on the theme disagree on the floor), the props are not
  hashed. `FG_GEN_VERSION` is **8**: the hash has a byte more and every theme row changes what the fills draw; all 56 goldens and the stream vectors were re-pinned
  (the vectors from the independent Python port, which first reproduced the version 7 ones).
- **The theme's own fill** (`FillThemed`, `ZONE_FILL_GARDEN`, `_SPORE`, `_MACHINE`, 8 to 10): placed like a lounge's clusters (open ground, outside the protect mask,
  `FG_LANE_TILES` from any wall) but from shapes of its own, in the zone's cover classes:
  - **planter beds**: low cover, 2 wide and 4 to 6 long either way round, now and then a single pot;
  - **fungal growths**: a blob grown by cellular automaton on a 9 by 9 grid (rows are bit masks: random cells, two smoothing passes where a cell lives when five of the
    nine cells round it do, then the biggest 4-connected piece, at most 24 tiles): the core is **mid** cover (you can hide behind it), the rim **low**;
  - **machines**: mid blocks 2 to 3 by 2 to 3 or 2 by 4 to 5, and low pipe runs 1 by 5 to 8.
  A zone with a room in it may take it (the room's own cover carries a flag, the fill's does not). `Floor.themeZones` counts them.
- **Dressing** (stage 7, `Dress`, stream `FG_STREAM_DRESS`): props, cosmetic, drawn and never read by the simulation. A tile gets one with the theme's density if it is
  open ground with no flag, has a wall or cover wall on one of its four sides, is more than 2 tiles from every socket and portal, and is not in or beside the stacked
  zone; the kind comes from the theme's pool by weight, the offset is within a quarter tile of the middle (`Prop`: x, z, ox, oz, yaw, kind; 6 bytes; up to `PROPS_MAX` 640).
  A boss floor has none. About 10 to 20 on a floor of 45 tiles, up to the cap on 128.

## Drawing

`dungeon_renderer.c` reads the palette of `floor->theme` (`g_pal`, set by `DrawView`); `lighting.c` takes the tint and the mood bias when it builds a floor
(`Lighting_BuildForFloor`: the tint belongs to the floor built last). Props are drawn after the tiles when the viewer is on the ground (`DrawProps`): within 22 m, in view,
at most 64 a frame, each triangle through the same lit-vertex path as the walls (the light of the tile it stands on, bilinear between the tile's corners, the
flashlight's glow, the distance fade); a face turned away is left to the GPU's back-face culling. They do not collide and they cast nothing.

## Props: tools/prop_bake.py

`assets/props/props.json` is the spec; `python3 tools/prop_bake.py` writes `src/dungeon/prop_data.h` (generated, committed; `tests/prop_bake_test.py` fails when it
is stale). A prop is a list of parts; a part is a primitive (`prim:box`, `prim:cylinder:8`, `prim:cone:8`, `prim:sphere:8`) or a `.glb` fitted to `size` metres, with
`at` (base centre) and `rot` (degrees about x, y, z). Every triangle carries a palette slot 0 to 2 (`slot` for a primitive; `slots`, by material, for a `.glb`), which
the theme recolours. A prop is refused over 120 triangles. `--check` prints the table (name, triangles, themes, height) and writes nothing. Python and the standard
library only (Termux). It was written in Python, not Node (the design doc said `.mjs`), because that is what the other tools here are.

**The first set** (12 props): wastebin, boxes, plant (corporate); planter, bush, flowers (floral); mushroom, mushroom_big, spore_pods (fungal); barrel, pipe, hazard_box
(mechanical; wastebin and boxes also stand there). **It is primitives only: no third-party model went into it, so there is nothing to credit.** That is the ledger
for now: `docs/assets_credits.md` lists every outside model with its licence, and a `.glb` part may only be added with its line there first (the CC0 modular pack in
`assets/models/modular/` is the first candidate: bake its pieces with `tools/glb_bake.py` and name them as parts).

## The cheat panel

The FLOOR page has a **THEME** button: each tap picks the next floor, from the one picked, whose recipe has the next theme in the cycle floral, fungal, mechanical,
corporate (the button shows the theme just picked; the info line shows the theme of the floor picked). GO goes there. `GameSim_NextThemedFloor` does the search.

## Tests

`theme_headless.c` (the table; corporate is the old numbers), `floorgen_themes_headless.c` (the recipe's shares over 6000 floors, floor 1 and boss floors corporate, the
theme in the hash, the own fills only on their theme and only in cover of the right class, blobs with a core and a rim, props deterministic / on open ground by a wall /
clear of doorways / from the pool / not hashed / none on a boss floor / more on a themed floor), `renderer_headless.c` (the same view in four palettes: same quads, told
apart by colour; a prop adds quads in range and none far away or behind; 400 props cost at most 64), `lighting_headless.c` (the old tint bit for bit; the lean of each
theme's light; more dead lights in a fungal floor), `solo_cheats_headless.c` (the THEME button and finding each theme), `prop_bake_test.py` (primitives, winding, parts,
a `.glb`, every refusal, the header not stale). `tools/mutate_r5.py` has 20 more mutants for the themes (area `theme`: the recipe's rules, the hash, each fill, each dressing rule, the renderer's palette and prop limits, the lighting's tint and bias, the table's corporate row, the cheat's search).

## Not done, weak, to decide

- **Nothing was seen on the phone.** Whether the four palettes are different enough in the dark, whether the props read, what 64 props cost a frame on the A13.
- No **catwalk decks** or machine blocks that are walkable (the design doc imagined them for the mechanical theme); machines are cover.
- No **hazards** (spore clouds, steam, live wires), no **ambience** (sound), no **stained glass**, no **grain**: the owner's art style is later.
- Props are plain shapes: no textures, and a prop's colour is three palette slots. The modular pack's pieces and the horror texture pack are not used yet.
- Props do not collide: a player walks through a barrel. Making them solid means the player, the enemies, the swarm and the server's creatures all learn them; the plan
  is to do it in the multiplayer merge, once there is one world.
- Fungal fills are rare on a floor of 45 tiles (every zone holds a bay, a room or the elevator and the blobs need 3 tiles of clear ground); there the theme shows in
  the colours, the light and the props.
- The safe zone and the stairs keep their own colours (`staircase.c` has its own constants): a stair bay looks the same in every theme.
