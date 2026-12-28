#!/usr/bin/env python3
# Brought to u by MidManStudio
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/testing.md, section "tools/mutate_r5.py (break the rules on purpose)"
# ============================================================================
# Breaks one round R5 rule at a time in a scratch copy of the tree and runs the headless tests that should notice, in order, until one fails.
# A mutant nobody notices is a hole in the tests (or an equivalent change: read the line and decide).
#   python3 tools/mutate_r5.py                 run every mutant (about 15 minutes on one core), write /tmp/mutate_r5.txt
#   python3 tools/mutate_r5.py --list          show the mutants
#   python3 tools/mutate_r5.py 3 17 24         run only these numbers
#   python3 tools/mutate_r5.py --area elevator run one area
#   python3 tools/mutate_r5.py --equivalent   also run the mutants known to change nothing (area 'equiv-...'): they should survive
# The tree is never touched: every mutant is a hard-linked copy where only the one file is rewritten.
import os, re, shlex, subprocess, sys, shutil, time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
WORK = os.environ.get("MUTATE_WORK", "/tmp/mutate_r5_work")
LOG = "/tmp/mutate_r5.txt"

GEN   = ["floorgen_skeleton", "floorgen_sockets", "stairs", "floor_access", "floorgen_zones", "floorgen_hash"]
STAIR = ["stairs", "floor_access", "floorgen_skeleton"]
RUN   = ["floor_run", "floor_game", "game_sim"]
ACCESS = ["floor_access", "floor_game", "game_sim", "stairs"]
MEZZ = ["floorgen_levels", "floorgen_hash"]
THEME = ["floorgen_themes", "theme"]

# (area, file, old, new, tests). `old` must occur exactly once in the file.
M = [
 # ---- the bays: the mirror of the base flight into each corner
 ("mirror", "src/dungeon/dungeon_types.h", "bx + (w - MAP_WIDTH) : (MAP_WIDTH - 1 - bx)", "bx + (w - MAP_WIDTH) : (MAP_WIDTH - bx)", STAIR),
 ("mirror", "src/dungeon/dungeon_types.h", "(float)(MAP_WIDTH - 1) * TILE_SIZE - xb", "(float)(MAP_WIDTH) * TILE_SIZE - xb", STAIR),
 ("mirror", "src/dungeon/dungeon_types.h", "return Bay_South(c) ? (float)(h - 1) * TILE_SIZE - zb : zb;", "return Bay_South(c) ? (float)(h) * TILE_SIZE - zb : zb;", STAIR),
 ("mirror", "src/dungeon/dungeon_types.h", "Bay_South(c) ? (float)(h - 1) * TILE_SIZE - z : z; }", "Bay_South(c) ? (float)(h) * TILE_SIZE - z : z; }", STAIR),
 ("mirror", "src/dungeon/dungeon_types.h", "*x = Bay_East(c) ? w - 10 : 9;", "*x = Bay_East(c) ? w - 9 : 9;", STAIR),
 ("mirror", "src/dungeon/dungeon_types.h", "Bay_East(c) ? DIR_WEST_ : DIR_EAST_", "Bay_East(c) ? DIR_EAST_ : DIR_WEST_", STAIR),
 ("mirror", "src/dungeon/dungeon_types.h", "#define BAY_TILES 9", "#define BAY_TILES 8", STAIR),
 # ---- the storey rule and the monsters' route
 ("storey", "src/dungeon/stair_collision.c", "if (s > 0 && x <= RUN_X_HIGH && z >= LANE_B_Z0 && y - (float)s * STAIR_STOREY_RISE < 0.05f) --s;", "", STAIR),
 ("equiv-storey", "src/dungeon/stair_collision.c", "int s = (int)((y + 0.01f) / STAIR_STOREY_RISE);", "int s = (int)((y + 0.5f) / STAIR_STOREY_RISE);", STAIR + ["enemies", "spider"]),
 ("storey", "src/dungeon/stair_collision.c", "if (d2 <= bestD2 + 1e-4f)", "if (d2 < bestD2)", STAIR + ["enemies", "spider"]),
 ("storey", "src/dungeon/stair_collision.c", "z >= LANE_B_Z0 && y -", "z <= LANE_B_Z0 && y -", STAIR + ["enemies", "spider"]),
 # ---- the portal
 ("portal", "src/dungeon/stair_collision.c", "p.y > STAIR_TOP_Y - 0.6f", "p.y > 0.0f", STAIR + ["game_sim", "floor_game"]),
 ("portal", "src/dungeon/stair_collision.c", "p.y < STAIR_TOP_Y + 1.6f", "p.y < STAIR_TOP_Y + 40.0f", STAIR + ["game_sim", "floor_game"]),
 ("portal", "src/dungeon/stair_collision.c", "fabsf(lz - PORTAL_Z) < PORTAL_W * 0.5f + 0.4f", "fabsf(lz - PORTAL_Z) < PORTAL_W * 2.5f", STAIR + ["game_sim", "floor_game"]),
 ("portal", "src/dungeon/stair_collision.c", "lx < ALC_X0 + 2.0f", "lx < ALC_X0 + 12.0f", STAIR + ["game_sim", "floor_game"]),
 ("portal", "src/dungeon/stair_collision.c", "if (!Stair_InBay(f, c, p.x, p.z, 0.0f)) continue;\n        const float lx = LX(f, c, p.x), lz = LZ(f, c, p.z);\n        if (lx < ALC_X0", "const float lx = LX(f, c, p.x), lz = LZ(f, c, p.z);\n        if (lx < ALC_X0", STAIR + ["game_sim", "floor_game"]),
 ("portal", "src/sim/game_sim.c", "s->player.alive && FloorGame_PortalOpen(&s->floorGame)) {", "s->player.alive) {", ["game_sim"]),
 ("portal", "src/sim/game_sim.c", "(open && Floor_StairActive(s->map, c)) ? 1.0f : 0.0f", "open ? 1.0f : 0.0f", ["game_sim"]),
 ("portal", "src/floor/floor_run.c", "for (int i = 0; i < r->doorCount; ++i) if (hypotf(x - r->doorsX[i]", "for (int i = 0; i < 1; ++i) if (hypotf(x - r->doorsX[i]", RUN),
 ("portal", "src/floor/floor_run.c", "if (count > 4) count = 4;", "if (count > 2) count = 2;", RUN),
 ("portal", "src/floor/floor_run.c", "bool FloorRun_DoorOpen(const FloorRun *r) { return r->phase == RUN_COLLAPSING; }", "bool FloorRun_DoorOpen(const FloorRun *r) { return r->phase >= RUN_COUNTDOWN; }", RUN),
 # ---- spawn rooms
 ("spawn", "src/dungeon/floor_access.h", "(f->floorNumber > 0 ? f->floorNumber - 1 : 0)", "(f->floorNumber > 0 ? f->floorNumber : 0)", ACCESS),
 ("spawn", "src/dungeon/floor_access.h", "const int step = teams == 2 ? 2 : 1;", "const int step = 1;", ACCESS),
 ("spawn", "src/dungeon/floor_access.h", "team * step) & 3;", "team * step) % 3;", ACCESS),
 ("spawn", "src/dungeon/floor_access.h", "if (s->kind != SOCKET_SPAWN || s->slot != room) continue;\n        *x = ((float)s->x0 + (float)s->x1) * 0.5f * TILE_SIZE;\n        *z = ((float)s->z0 + (float)s->z1) * 0.5f * TILE_SIZE;\n        const float pi2 = 1.5707963f;\n        *yaw = s->dir == DIR_EAST ? pi2 :", "if (s->kind != SOCKET_SPAWN || s->slot != room) continue;\n        *x = ((float)s->x0 + (float)s->x1) * 0.5f * TILE_SIZE;\n        *z = ((float)s->z0 + (float)s->z1) * 0.5f * TILE_SIZE;\n        const float pi2 = 1.5707963f;\n        *yaw = s->dir == DIR_EAST ? -pi2 :", ACCESS),
 ("spawn", "src/dungeon/floor_access.h", "if (s->kind != SOCKET_SPAWN || s->slot != room) continue;", "if (s->kind != SOCKET_SPAWN) continue;", ACCESS),
 ("spawn", "src/dungeon/floor_access.h", "SOCKET_SPAWN) continue;\n        const float dx = x -", "SOCKET_SPAWN && 0) continue;\n        const float dx = x -", ACCESS + ["swarm"]),
 ("spawn", "src/swarm/swarm.c", "d1 = Floor_ArrivalDist(map, wx, wz)", "d1 = 1e9f", ["swarm"]),
 ("spawn", "src/enemies/enemy_plan.h", "#define ENEMY_SAFE_TILES  8.0f", "#define ENEMY_SAFE_TILES  1.0f", ["enemies", "swarm"]),
 ("spawn", "src/enemies/spider_ai.c", "#define SPIDER_SAFE_TILES 9.0f", "#define SPIDER_SAFE_TILES 1.0f", ["spider", "enemies"]),
 ("spawn", "src/dungeon/dungeon_generator.c", "if (s->kind == SOCKET_SPAWN && s->slot == 0) { f->startX", "if (s->kind == SOCKET_SPAWN && s->slot == 1) { f->startX", GEN + ["game_sim"]),
 # ---- the elevator: door, gating, trip
 ("elevator", "src/floor/floor_run.c", "r->terminalDone && FloorRun_PowerOn(r)", "FloorRun_PowerOn(r)", RUN),
 ("elevator", "src/floor/floor_run.c", "r->terminalDone && FloorRun_PowerOn(r)", "r->terminalDone", RUN),
 ("elevator", "src/floor/floor_run.c", "r->power == POWER_NONE || r->power == POWER_ON", "r->power == POWER_ON", RUN),
 ("elevator", "src/floor/floor_run.c", "if (r->elev == ELEV_SHUT && !insideCar)", "if (r->elev == ELEV_SHUT)", RUN),
 ("elevator", "src/floor/floor_run.c", "if (r->elev == ELEV_OPEN && insideCar)", "if (r->elev == ELEV_OPEN)", RUN),
 ("elevator", "src/floor/floor_run.c", "if (inside <= 0) {", "if (inside < 0) {", RUN),
 ("elevator", "src/floor/floor_run.c", "r->elev = ELEV_MOVING; r->elevT = r->cfg.elevTravelSecs;", "r->elev = ELEV_MOVING; r->elevT = 1.0f;", RUN),
 ("elevator", "src/floor/floor_run.c", "case ELEV_LOCKED:  return r->elevT > 0.0f ? 1.0f : 0.0f;", "case ELEV_LOCKED:  return 0.0f;", RUN),
 ("elevator", "src/dungeon/floor_elevator.h", "type = open ? TILE_FLOOR : TILE_WALL;", "type = open ? TILE_WALL : TILE_FLOOR;", ACCESS),
 ("elevator", "src/dungeon/floor_elevator.h", "fabsf(x - cx) < 2.6f", "fabsf(x - cx) < 6.0f", ACCESS),
 ("elevator", "src/dungeon/floor_elevator.h", "if (!s || y > 1.6f) return false;", "if (!s) return false;", ACCESS),
 ("elevator", "src/dungeon/floor_elevator.h", "return hypotf(x - dx, z - dz) < 3.6f;", "return hypotf(x - dx, z - dz) < 12.0f;", ACCESS),
 ("equiv-elevator", "src/dungeon/floor_elevator.h", "f->grid[(z0 + z1) / 2][(x0 + x1) / 2].type != TILE_WALL", "f->grid[z0][x0].type != TILE_WALL", ACCESS),
 # ---- the generator (the power mission)
 ("generator", "src/floor/floor_run.c", "c->genHoldSecs = 6.0f;", "c->genHoldSecs = 3.0f;", RUN),
 ("generator", "src/floor/floor_run.c", "c->genRunSecs = 40.0f;", "c->genRunSecs = 20.0f;", RUN),
 ("generator", "src/floor/floor_run.c", "c->genMonsters = 14;", "c->genMonsters = 7;", RUN),
 ("generator", "src/floor/floor_run.c", "r->genProgress -= r->cfg.drainPerSec * dt;\n            if (r->genProgress < 0.0f) r->genProgress = 0.0f;\n        }\n    } else if (r->power == POWER_RUNNING)", "r->genProgress -= 0.0f;\n            if (r->genProgress < 0.0f) r->genProgress = 0.0f;\n        }\n    } else if (r->power == POWER_RUNNING)", RUN),
 ("generator", "src/floor/floor_run.c", "r->genMonstersLeft = r->cfg.genMonsters; r->genTimer = 0.5f;", "r->genMonstersLeft = r->cfg.genMonsters - 1; r->genTimer = 0.5f;", RUN),
 ("generator", "src/floor/floor_run.c", "r->power = POWER_ON; Post(r, RUN_EV_POWER_ON, 0.0f); ElevatorCheck(r); }", "r->power = POWER_ON; Post(r, RUN_EV_POWER_ON, 0.0f); }", RUN),
 ("generator", "src/floor/floor_run.c", "if (r->power != POWER_OFF && r->power != POWER_RUNNING) return;", "if (r->power != POWER_OFF) return;", RUN),
 ("generator", "src/floor/floor_run.c", "if (reachable && useHeld) {\n            if (!r->genHolding)", "if (useHeld) {\n            if (!r->genHolding)", RUN),
 # ---- the generator of floors: where things go
 ("skeleton", "src/floorgen/fg_skeleton.h", "#define FG_CORNER_ZONE_MIN 14", "#define FG_CORNER_ZONE_MIN 11", GEN),
 ("skeleton", "src/floorgen/fg_skeleton.h", "#define FG_CENTRE_HALF 8 ", "#define FG_CENTRE_HALF 5 ", GEN),
 ("skeleton", "src/dungeon/dungeon_types.h", "#define SPAWN_DEEP_TILES 5", "#define SPAWN_DEEP_TILES 4", GEN),
 ("skeleton", "src/dungeon/dungeon_types.h", "#define ELEVATOR_TILES   5", "#define ELEVATOR_TILES   7", GEN),
 ("skeleton", "src/dungeon/dungeon_generator.c", "if (s->kind == SOCKET_STAIRS && !((f->stairMask >> s->slot) & 1)) {              // no flight in this corner", "if (0) {              // no flight in this corner", GEN),
 ("skeleton", "src/floorgen/fg_recipe.h", "for (int i = 0; i < out->stairCount; ++i) out->stairMask", "for (int i = 0; i < out->stairCount - 1; ++i) out->stairMask", GEN),
 ("skeleton", "src/floorgen/fg_recipe.h", "out->stairCount = nr < FG_STAIRS_FOUR_PM ? 4 :", "out->stairCount = nr < FG_STAIRS_FOUR_PM ? 5 :", GEN),
 ("skeleton", "src/dungeon/dungeon_generator.c", "if (s->kind == SOCKET_ELEVATOR && !(d->flags & CELL_DOOR)) return", "if (0) return", GEN),
 # ---- the follow-up: real railings with gaps, and a car that never shuts anyone in
 ("rails", "src/dungeon/stair_collision.c", "        if (s == 0) continue;\n        const uint32_t h", "        const uint32_t h", STAIR),
 ("rails", "src/dungeon/stair_collision.c", "% 26u)", "% 30u)", STAIR),
 ("rails", "src/dungeon/stair_collision.c", "a = start + ((p - start) & ~1);", "a = p;", STAIR),
 ("rails", "src/dungeon/stair_collision.c", "masks[s] |= (3u << a);", "masks[s] |= (1u << a);", STAIR),
 ("rails", "src/dungeon/stair_collision.c", "if (b->kind == STAIR_BOX_RAIL && ((broken[b->rail >> 5] >> (b->rail & 31)) & 1u)) continue;", "", STAIR),
 ("rails", "src/dungeon/stair_collision.c", "const int gaps = 1 + (int)((h >> 5) & 1u);", "const int gaps = 0;", STAIR),
 ("rails", "src/dungeon/stair_layout.h", "#define RAIL_LOW     0.35f", "#define RAIL_LOW     0.0f", STAIR),
 ("rails", "src/dungeon/staircase.c", "if (!brokenRail[b->rail]) BaseCuboid", "if (1) BaseCuboid", STAIR),
 ("arrival", "src/floor/floor_run.c", "if (inside > 0) r->elevT = FLOOR_RUN_ARRIVE_OPEN_SECS;", "if (0) r->elevT = FLOOR_RUN_ARRIVE_OPEN_SECS;", RUN),
 ("arrival", "src/floor/floor_run.c", "{ if (r->elev == ELEV_LOCKED) r->elevT = FLOOR_RUN_ARRIVE_OPEN_SECS; }", "{ (void)r; }", RUN),
 ("arrival", "src/floor/floor_game.c", "if (viaElevator) FloorRun_ArriveByElevator(&f->run);", "if (0) FloorRun_ArriveByElevator(&f->run);", RUN),
 ("equiv-arrival", "src/sim/game_sim.c", "Floor_ElevatorDoorSet(map, true);        // the car's door is open on arrival", "", ["game_sim"]),
 # ---- the follow-up: the mezzanine of the small floors
 ("mezz", "src/floorgen/fg_levels.h", "return s->margin ? s->margin : HOLE_MARGIN_TILES;", "return HOLE_MARGIN_TILES;", MEZZ),
 ("mezz", "src/dungeon/dungeon_generator.c", "kind != SOCKET_STAIRS && kind != SOCKET_SPAWN && kind != SOCKET_ELEVATOR) fixedOnly = false;", "kind == 99) fixedOnly = false;", MEZZ),
 ("mezz", "src/dungeon/dungeon_generator.c", "{ { 9, 10 }, { 10, 9 }, { 8, 9 }, { 9, 8 }, { 7, 8 }, { 8, 7 } }", "{ { 12, 13 }, { 13, 12 }, { 8, 9 }, { 9, 8 }, { 7, 8 }, { 8, 7 } }", MEZZ),
 ("mezz", "src/dungeon/dungeon_generator.c", "if (!ring || o->kind == SOCKET_STAIRS || f->grid[zz][xx].type != TILE_WALL) ok = false;", "if (0) ok = false;", MEZZ),
 ("mezz", "src/dungeon/dungeon_generator.c", "if (!ring || o->kind == SOCKET_STAIRS || f->grid[zz][xx].type != TILE_WALL) ok = false;", "if (!ring || f->grid[zz][xx].type != TILE_WALL) ok = false;", MEZZ),
 ("mezz", "src/dungeon/dungeon_generator.c", "return best >= 0 ? best : ChooseMezzanine(c, seed64, attempt, keep);", "return best;", MEZZ),
 ("mezz", "src/dungeon/dungeon_generator.c", "    BuildProtectMask(c, false);\n", "    BuildProtectMask(c, true);\n", MEZZ),
 ("mezz", "src/floorgen/fg_levels.h", "for (int x = x0; x <= x1; ++x) if (g->prot[z][x]) return false;", "for (int x = x0; x <= x1; ++x) if (0) return false;", MEZZ),
 ("equiv-mezz", "src/floorgen/fg_levels.h", "for (int x = c->x0; x <= c->x1; ++x) if (f->grid[z][x].type != TILE_FLOOR) return false;", "for (int x = c->x0; x <= c->x1; ++x) if (0) return false;", MEZZ),
 ("equiv-mezz", "src/floorgen/fg_levels.h", "if (x < 0 || z < 0 || x >= f->w || z >= f->h || f->grid[z][x].type != TILE_FLOOR) return false;", "if (0) return false;", MEZZ),
 ("mezz", "src/floorgen/fg_levels.h", "if (s->levels != 2) return \"a mezzanine has more than two levels\";", "", MEZZ),
 ("mezz", "src/floorgen/fg_levels.h", "if (s->margin != 0 && s->margin != MEZZ_MARGIN_TILES) return \"a stack has an unknown margin\";", "", MEZZ),
 ("mezz", "src/floorgen/fg_levels.h", "if (s->x0 < q->x0 || s->z0 < q->z0 || s->x1 > q->x1 || s->z1 > q->z1) return \"a mezzanine reaches out of its zone\";", "", MEZZ),
 ("mezz", "src/floorgen/fg_hash.h", "h = FgHashByte(h, s->x1); h = FgHashByte(h, s->z1); h = FgHashByte(h, s->margin);", "h = FgHashByte(h, s->x1); h = FgHashByte(h, s->z1);", MEZZ),
 ("equiv-mezz", "src/dungeon/dungeon_generator.c", "for (int t = 0; t < np && t < 12; ++t) {", "for (int t = 0; t < np && t < 1; ++t) {", MEZZ),
 # ---- round R6: themes and dressing
 ("theme", "src/floorgen/fg_recipe.h", "#define FG_THEME_FIRST       2", "#define FG_THEME_FIRST       1", THEME),
 ("theme", "src/floorgen/fg_recipe.h", "if (out->kind != FLOOR_KIND_BOSS && floorNum >= FG_THEME_FIRST)", "if (floorNum >= FG_THEME_FIRST)", THEME),
 ("theme", "src/floorgen/fg_recipe.h", "#define FG_THEME_FLORAL_PM   150", "#define FG_THEME_FLORAL_PM   300", THEME),
 ("theme", "src/floorgen/fg_hash.h", "    h = FgHashByte(h, f->theme);", "", THEME + ["floorgen_hash"]),
 ("theme", "src/dungeon/dungeon_generator.c", "else if (th->ownFill != ZONE_FILL_HALL && roll < (edge += th->fillPct[4])) want = th->ownFill;", "", THEME),
 ("theme", "src/dungeon/dungeon_generator.c", "else ShapeRect(rng, s, 2, FgRng_Int(rng, 4, 6), COVER_LOW);", "else ShapeRect(rng, s, 2, FgRng_Int(rng, 4, 6), COVER_MID);", THEME),
 ("theme", "src/dungeon/dungeon_generator.c", "s->cell[s->n].cls = core ? COVER_MID : COVER_LOW;", "s->cell[s->n].cls = COVER_LOW;", THEME),
 ("theme", "src/dungeon/dungeon_generator.c", "if (cell->type != TILE_FLOOR || cell->flags != 0) continue;", "if (cell->type != TILE_FLOOR) continue;", THEME),
 ("theme", "src/dungeon/dungeon_generator.c", "            if (NearBuilt(f, x, z, 2)) continue;\n", "", THEME),
 ("theme", "src/dungeon/dungeon_generator.c", "f->grid[z - 1][x].type != TILE_WALL) continue;\n            if (NearBuilt", "f->grid[z - 1][x].type != TILE_WALL && 0) continue;\n            if (NearBuilt", THEME),
 ("theme", "src/dungeon/dungeon_generator.c", "    if (f->floorKind == FLOOR_KIND_BOSS) return;                              // an arena stays bare\n", "", THEME),
 ("theme", "src/dungeon/dungeon_generator.c", "if ((PROP_DEFS[i].themeMask >> f->theme) & 1u) {", "if (1) {", THEME),
 ("theme", "src/dungeon/dungeon_renderer.c", "        if (dx * dx + dz * dz > PROP_DRAW_M * PROP_DRAW_M) continue;\n", "", ["renderer"]),
 ("theme", "src/dungeon/dungeon_renderer.c", "#define PROP_DRAW_MAX  64 ", "#define PROP_DRAW_MAX  640", ["renderer"]),
 ("theme", "src/dungeon/dungeon_renderer.c", "    g_pal = Theme_Get(floor->theme);\n", "    g_pal = &THEMES[0];\n", ["renderer"]),
 ("theme", "src/lighting/lighting.c", "g_darkBias = (float)th->darkBiasPm / 1000.0f;", "g_darkBias = 0.0f;", ["lighting"]),
 ("theme", "src/lighting/lighting.c", "*g = (0.050f + light * 0.90f) * g_tint[1];", "*g = (0.050f + light * 0.90f);", ["lighting"]),
 ("theme", "src/dungeon/theme.h", "{ { 176, 160, 112 }, { 170, 150, 108 }, { 188, 168, 122 },", "{ { 176, 160, 113 }, { 170, 150, 108 }, { 188, 168, 122 },", ["theme"]),
 ("theme", "src/dungeon/theme.h", "{ 20, 25, 15, 10, 0 }, ZONE_FILL_HALL, 25 }", "{ 20, 25, 15, 11, 0 }, ZONE_FILL_HALL, 25 }", ["theme"]),
 ("theme", "src/sim/game_sim.c", "if (rec.theme == theme) return n;", "if (rec.theme != theme) return n;", ["solo_cheats"]),
]


def build_and_run(tree, t):
    f = os.path.join(tree, "tests", t + "_headless.c")
    line = None
    for ln in open(f, encoding="utf-8", errors="replace"):
        if ln.startswith("//   cc "):
            line = ln[5:].strip(); break
    if not line: return "NOBUILDLINE"
    out = os.path.join(WORK, "bin_" + t)
    line = re.sub(r"-o \S+", "-o " + out, line)
    r = subprocess.run(line, shell=True, cwd=tree, capture_output=True, text=True)
    if r.returncode != 0: return "BUILD"
    try:
        r = subprocess.run([out], cwd=tree, capture_output=True, text=True, timeout=150)
    except subprocess.TimeoutExpired:
        return "TIMEOUT"
    return "PASS" if r.returncode == 0 else "FAIL"


def make_tree(n, rel, old, new):
    tree = os.path.join(WORK, "m%d" % n)
    if os.path.exists(tree): shutil.rmtree(tree)
    subprocess.run(["cp", "-al", ROOT, tree], check=True)
    shutil.rmtree(os.path.join(tree, ".git"), ignore_errors=True)
    p = os.path.join(tree, rel)
    s = open(p, encoding="utf-8").read()
    c = s.count(old)
    if c != 1: return tree, "ANCHOR(%d)" % c
    os.unlink(p)
    open(p, "w", encoding="utf-8").write(s.replace(old, new))
    return tree, None


def main(argv):
    if "--list" in argv:
        for i, m in enumerate(M): print(i, m[0], m[1], "|", m[2][:60].replace("\n", " "), "->", m[3][:40].replace("\n", " "))
        return 0
    area = None
    if "--area" in argv: area = argv[argv.index("--area") + 1]
    nums = [int(a) for a in argv if a.isdigit()]
    os.makedirs(WORK, exist_ok=True)
    res = []
    with open(LOG, "w") as lg:
        for i, (a, rel, old, new, tests) in enumerate(M):
            if nums and i not in nums: continue
            if area and a != area: continue
            if a.startswith("equiv-") and "--equivalent" not in argv: continue
            t0 = time.time()
            tree, bad = make_tree(i, rel, old, new)
            verdict = bad
            if not bad:
                verdict = "SURVIVED"
                for t in tests:
                    r = build_and_run(tree, t)
                    if r != "PASS": verdict = "killed by %s (%s)" % (t, r); break
            shutil.rmtree(tree, ignore_errors=True)
            row = "%3d %-9s %-34s %-64s %s  [%ds]" % (i, a, rel.split("/")[-1], old[:60].replace("\n", " "), verdict, time.time() - t0)
            print(row, flush=True); lg.write(row + "\n"); lg.flush()
            res.append(verdict)
    bad = [r for r in res if r.startswith("SURVIVED") or r.startswith("ANCHOR")]
    print("\n%d mutants, %d not noticed" % (len(res), len(bad)))
    return 1 if bad else 0

if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
