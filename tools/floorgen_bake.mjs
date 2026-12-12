// Brought to u by MidManStudio
// ============================================================================
// NOTICE: Full documentation, design decisions, and fix history for this file
// live in docs/floorgen.md, section "tools/floorgen_bake.mjs"
// ============================================================================
// Reads assets/config/floorgen.mdix (the recipe numbers) and assets/config/templates.mdix (the rooms for the sockets) with the same
// DixScript wasm the game loads (assets/mdix/), checks every row, and writes src/floorgen/fg_data_baked.h: the same data as plain C
// constants, which the floor generator includes. The generator never reads the .mdix files at run time, so a floor is the same on every
// client and on the server whatever is on disk.
//
//   node tools/floorgen_bake.mjs            check the files, then write src/floorgen/fg_data_baked.h
//   node tools/floorgen_bake.mjs --check    check the files and that fg_data_baked.h is up to date; changes nothing
//
// Needs Node 18 or newer and nothing else (no npm install).
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const OUT = path.join(root, "src/floorgen/fg_data_baked.h");
const checkOnly = process.argv.includes("--check");

const glue = await import(pathToFileURL(path.join(root, "assets/mdix/mdix_wasm_bg.js")).href);
const wasmBytes = fs.readFileSync(path.join(root, "assets/mdix/mdix_wasm_bg.wasm"));
const { instance } = await WebAssembly.instantiate(wasmBytes, { "./mdix_wasm_bg.js": glue });
glue.__wbg_set_wasm(instance.exports);
instance.exports.__wbindgen_start();
const realLog = console.log;
console.log = console.info = () => {};
const say = (...a) => realLog(...a);

// ---- what the C code expects (src/floorgen/fg_template.h and fg_recipe.h) ---------------------------------------------------------
const RECIPE_FIELDS = [   // [key in the file, C field, min, max]: the order of FgRecipeData
  ["boss_every", 2, 1000], ["safe_first_floor", 1, 1000], ["safe_one_in", 1, 1000], ["mission_first_floor", 1, 1000],
  ["mission_small_max", 0, 4], ["mission_medium_max", 0, 4], ["mission_large_max", 0, 4], ["special_max", 0, 4],
  ["stack_first_floor", 1, 1000], ["stack_one_in", 1, 1000], ["levels_3_per_mille", 0, 1000], ["levels_4_per_mille", 0, 1000],
  ["holes_2_per_mille", 0, 1000], ["holes_3_per_mille", 0, 1000], ["holes_4_per_mille", 0, 1000],
];
const KINDS = { safe: "FG_TK_SAFE", mission_small: "FG_TK_MISSION_S", mission_medium: "FG_TK_MISSION_M", mission_large: "FG_TK_MISSION_L", special: "FG_TK_SPECIAL" };
const MAX_SIDE = { safe: [9, 9], mission_small: [9, 9], mission_medium: [13, 11], mission_large: [17, 13], special: [9, 9] };   // [long side, short side]
const LEGEND = "#.lmDS$LMB";
const TEMPLATES_MAX = 64;

const errors = [];
const bad = (m) => errors.push(m);

function fnvInit() { return 0x811c9dc5; }
function fnvByte(h, b) { return Math.imul(h ^ (b & 255), 0x01000193) >>> 0; }
function fnvStr(h, s) { for (const ch of s) h = fnvByte(h, ch.charCodeAt(0)); return fnvByte(h, 0); }

function load(file) {
  const text = fs.readFileSync(path.join(root, "assets/config", file), "utf8");
  try { return glue.MdixDatabase.loadStr(text); }
  catch (e) { bad(`${file}: ${String(e).replace(/^Error: /, "")}`); return null; }
}

// ---- the recipe ---------------------------------------------------------------------------------------------------------------------
const recipe = [];
{
  const db = load("floorgen.mdix");
  if (db) {
    for (const [key, lo, hi] of RECIPE_FIELDS) {
      const p = `floorgen.${key}`;
      if (!db.exists(p)) { bad(`${p}: missing`); recipe.push(0); continue; }
      if (db.getValueType(p) !== "int") { bad(`${p}: is ${db.getValueType(p)}, expected a whole number`); recipe.push(0); continue; }
      const v = db.getInt(p);
      if (v < lo || v > hi) bad(`${p}: ${v} is out of range (${lo} to ${hi})`);
      recipe.push(v);
    }
    const known = new Set(RECIPE_FIELDS.map((f) => f[0]));
    for (const key of db.getKeys("floorgen")) if (!known.has(key)) bad(`floorgen.${key}: not a number the generator knows`);
  }
}

// ---- the templates ------------------------------------------------------------------------------------------------------------------
const templates = [];
{
  const db = load("templates.mdix");
  if (db) {
    const n = db.getArrayLength("templates");
    if (n < 1) bad("templates: there are none");
    if (n > TEMPLATES_MAX) bad(`templates: ${n} rows, at most ${TEMPLATES_MAX}`);
    const ids = new Set();
    for (let i = 0; i < n; ++i) {
      const pre = `templates[${i}]`;
      const get = (k, type) => {
        const p = `${pre}.${k}`;
        if (!db.exists(p)) { bad(`${p}: missing`); return null; }
        if (db.getValueType(p) !== type) { bad(`${p}: is ${db.getValueType(p)}, expected ${type}`); return null; }
        return type === "int" ? db.getInt(p) : db.getString(p);
      };
      const id = get("id", "string"), kind = get("kind", "string"), weight = get("weight", "int"), first = get("first_floor", "int"), grid = get("grid", "string");
      const known = new Set(["id", "kind", "weight", "first_floor", "grid"]);
      for (const key of db.getKeys(pre)) if (!known.has(key)) bad(`${pre}.${key}: not a field of a template`);
      if (id === null || kind === null || weight === null || first === null || grid === null) continue;
      const tag = `${pre} (${id})`;
      if (!/^[a-z0-9_]{1,24}$/.test(id)) bad(`${tag}: the id is 1 to 24 lowercase letters, digits and _`);
      if (ids.has(id)) bad(`${tag}: the id is used twice`);
      ids.add(id);
      if (!(kind in KINDS)) { bad(`${tag}: kind "${kind}" is not one of ${Object.keys(KINDS).join(", ")}`); continue; }
      if (weight < 1 || weight > 100) bad(`${tag}: weight ${weight} is out of range (1 to 100)`);
      if (first < 1 || first > 1000) bad(`${tag}: first_floor ${first} is out of range (1 to 1000)`);
      if (!/^[\x20-\x7e]*$/.test(grid)) { bad(`${tag}: the grid is not plain ASCII`); continue; }
      const rows = grid.split("/");
      const h = rows.length, w = rows[0].length;
      if (rows.some((r) => r.length !== w)) { bad(`${tag}: the rows of the grid are not all the same length`); continue; }
      const [longMax, shortMax] = MAX_SIDE[kind];
      const longSide = Math.max(w, h), shortSide = Math.min(w, h);
      if (w < 3 || h < 3) bad(`${tag}: ${w} by ${h} is smaller than 3 by 3`);
      if (longSide > longMax || shortSide > shortMax) bad(`${tag}: ${w} by ${h} is bigger than a ${kind} may be (${longMax} by ${shortMax})`);
      let doors = 0, wrongChar = false;
      for (let z = 0; z < h; ++z) for (let x = 0; x < w; ++x) {
        const c = rows[z][x];
        if (!LEGEND.includes(c)) { bad(`${tag}: '${c}' at column ${x}, row ${z} is not a cell (${LEGEND})`); wrongChar = true; continue; }
        const ring = x === 0 || z === 0 || x === w - 1 || z === h - 1;
        if (ring && c !== "#" && c !== "D") bad(`${tag}: the outer ring has '${c}' at column ${x}, row ${z}: only # and D`);
        if (!ring && c === "D") bad(`${tag}: a door at column ${x}, row ${z} is not on the outer ring`);
        const corner = (x === 0 || x === w - 1) && (z === 0 || z === h - 1);
        if (corner && c === "D") bad(`${tag}: a door in a corner`);
        if (c === "D") ++doors;
      }
      if (wrongChar) continue;
      if (doors < 1) bad(`${tag}: no door`);
      // every open cell reachable from a door over open cells (walls and cover walls stop a walker)
      const solid = (c) => c === "#" || c === "l" || c === "m";
      const seen = Array.from({ length: h }, () => new Array(w).fill(false));
      const stack = [];
      for (let z = 0; z < h; ++z) for (let x = 0; x < w; ++x) if (rows[z][x] === "D") { seen[z][x] = true; stack.push([x, z]); }
      while (stack.length) {
        const [x, z] = stack.pop();
        for (const [dx, dz] of [[1, 0], [-1, 0], [0, 1], [0, -1]]) {
          const nx = x + dx, nz = z + dz;
          if (nx < 0 || nz < 0 || nx >= w || nz >= h || seen[nz][nx] || solid(rows[nz][nx])) continue;
          seen[nz][nx] = true; stack.push([nx, nz]);
        }
      }
      for (let z = 0; z < h; ++z) for (let x = 0; x < w; ++x)
        if (!solid(rows[z][x]) && !seen[z][x]) bad(`${tag}: the cell '${rows[z][x]}' at column ${x}, row ${z} cannot be reached from a door`);
      templates.push({ id, kind, weight, first, w, h, grid });
    }
    const kindsPresent = new Set(templates.map((t) => t.kind));
    for (const k of Object.keys(KINDS)) if (!kindsPresent.has(k)) bad(`templates: there is no room of kind ${k}`);
  }
}

if (errors.length) {
  say(`floorgen_bake: ${errors.length} problem${errors.length === 1 ? "" : "s"}:`);
  for (const e of errors) say("  " + e);
  process.exit(1);
}

// ---- the hash (the C side, FgData_Hash in fg_template.h, computes the same over the same bytes) ----------------------------------
let h = fnvInit();
for (const v of recipe) for (let k = 0; k < 4; ++k) h = fnvByte(h, (v >>> (8 * k)) & 255);
for (const t of templates) {
  h = fnvStr(h, t.id);
  h = fnvByte(h, Object.keys(KINDS).indexOf(t.kind) + 1);
  h = fnvByte(h, t.weight); h = fnvByte(h, t.first & 255); h = fnvByte(h, t.first >> 8);
  h = fnvByte(h, t.w); h = fnvByte(h, t.h);
  h = fnvStr(h, t.grid);
}
const hash = h >>> 0;

// ---- the header ---------------------------------------------------------------------------------------------------------------------
let c = "";
c += "// Generated by tools/floorgen_bake.mjs from assets/config/floorgen.mdix and assets/config/templates.mdix. Do not edit.\n";
c += "// After a change to either file run: node tools/floorgen_bake.mjs  (tests/floorgen_templates_headless.c and the suite's --check fail otherwise).\n";
c += "#ifndef FG_DATA_BAKED_H\n#define FG_DATA_BAKED_H\n\n";
c += `#define FG_DATA_HASH 0x${hash.toString(16).padStart(8, "0")}u\n\n`;
c += `static const FgRecipeData FG_RECIPE_BAKED = { ${recipe.join(", ")} };\n\n`;
c += "static const FgTemplate FG_TEMPLATES_BAKED[] = {\n";
for (const t of templates) c += `    { "${t.id}", ${KINDS[t.kind]}, ${t.weight}, ${t.first}, ${t.w}, ${t.h}, "${t.grid}" },\n`;
c += "};\n";
c += `#define FG_TEMPLATES_BAKED_COUNT ${templates.length}\n\n#endif\n`;

if (checkOnly) {
  const have = fs.existsSync(OUT) ? fs.readFileSync(OUT, "utf8") : "";
  if (have !== c) { say("floorgen_bake: src/floorgen/fg_data_baked.h is out of date: run node tools/floorgen_bake.mjs"); process.exit(1); }
  say(`floorgen_bake: ok (${templates.length} templates, hash 0x${hash.toString(16).padStart(8, "0")})`);
} else {
  fs.writeFileSync(OUT, c);
  say(`floorgen_bake: wrote src/floorgen/fg_data_baked.h (${templates.length} templates, hash 0x${hash.toString(16).padStart(8, "0")})`);
}
