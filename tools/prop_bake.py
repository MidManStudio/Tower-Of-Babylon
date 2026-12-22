#!/usr/bin/env python3
# Brought to u by MidManStudio
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/themes.md, section "tools/prop_bake.py"
# ============================================================================
"""Bakes the prop set (assets/props/props.json) into src/dungeon/prop_data.h: small vertex-coloured models for the renderer, with no textures.

    python3 tools/prop_bake.py [spec.json [out.h]]        defaults: assets/props/props.json  src/dungeon/prop_data.h
    python3 tools/prop_bake.py --check                    bake to nowhere and print the table (budget, triangles, themes)

A prop is a list of parts. A part is a primitive (`prim:box`, `prim:cylinder:8`, `prim:cone:8`, `prim:sphere:8`) or a .glb model (static; the node transforms are applied;
its textures are ignored), scaled to fit `size` (metres, x y z) with its base centre at `at` and turned by `rot` (degrees about x, y, z) first. Every triangle
carries a palette slot, 0 to 2, which the theme recolours (theme.h THEME_COL_PROP_A..C): for a primitive the part's `slot`, for a .glb the part's `slots` list
indexed by material (or `slot` for all). Coordinates are written as centimetres in int16. A prop over the triangle budget (120) is refused.
Standard library only (Termux)."""
import json
import math
import os
import re
import struct
import sys

BUDGET = 120
THEMES = ["corporate", "floral", "fungal", "mechanical"]
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, ".."))


class BakeError(Exception):
    pass


def prim_box():
    v = [(x, y, z) for x in (-0.5, 0.5) for y in (0.0, 1.0) for z in (-0.5, 0.5)]
    def i(x, y, z): return x * 4 + y * 2 + z
    quads = [((0, 0, 0), (0, 0, 1), (0, 1, 1), (0, 1, 0)), ((1, 0, 0), (1, 1, 0), (1, 1, 1), (1, 0, 1)),
             ((0, 0, 0), (1, 0, 0), (1, 0, 1), (0, 0, 1)), ((0, 1, 0), (0, 1, 1), (1, 1, 1), (1, 1, 0)),
             ((0, 0, 0), (0, 1, 0), (1, 1, 0), (1, 0, 0)), ((0, 0, 1), (1, 0, 1), (1, 1, 1), (0, 1, 1))]
    tris = []
    for q in quads:
        a, b, c, d = [v[i(*p)] for p in q]
        tris += [(a, b, c), (a, c, d)]
    return tris


def ring(n, y, r):
    return [(0.5 * r * math.cos(2 * math.pi * k / n), y, 0.5 * r * math.sin(2 * math.pi * k / n)) for k in range(n)]


def prim_cylinder(n):
    lo, hi = ring(n, 0.0, 1.0), ring(n, 1.0, 1.0)
    tris = []
    for k in range(n):
        j = (k + 1) % n
        tris += [(lo[k], hi[k], hi[j]), (lo[k], hi[j], lo[j])]
        tris.append(((0, 1.0, 0), hi[j], hi[k]))
        tris.append(((0, 0.0, 0), lo[k], lo[j]))
    return tris


def prim_cone(n):
    lo = ring(n, 0.0, 1.0)
    tris = []
    for k in range(n):
        j = (k + 1) % n
        tris.append((lo[k], (0, 1.0, 0), lo[j]))
        tris.append(((0, 0.0, 0), lo[k], lo[j]))
    return tris


def prim_sphere(n):
    rings = max(2, n // 2)
    pts = []
    for r in range(rings + 1):
        a = math.pi * r / rings
        pts.append(ring(n, 0.5 - 0.5 * math.cos(a), math.sin(a)))
    tris = []
    for r in range(rings):
        for k in range(n):
            j = (k + 1) % n
            a, b, c, d = pts[r][k], pts[r][j], pts[r + 1][j], pts[r + 1][k]
            if r < rings - 1: tris.append((a, d, c))          # (the top band is one triangle at the pole, the bottom band one at the other: no flat ones)
            if r > 0: tris.append((a, c, b))
    return tris


def load_glb(path):
    data = open(path, "rb").read()
    if data[:4] != b"glTF": raise BakeError("%s: not a .glb" % path)
    pos, doc, blob = 12, None, b""
    while pos + 8 <= len(data):
        size, kind = struct.unpack_from("<II", data, pos)
        body = data[pos + 8:pos + 8 + size]
        if kind == 0x4E4F534A: doc = json.loads(body.decode("utf-8"))
        elif kind == 0x004E4942 and not blob: blob = body
        pos += 8 + size
    sys.path.insert(0, HERE)
    import glb_bake  # noqa: E402  (the same node maths as the bake of the modular pack)
    nodes, acc, views = doc["nodes"], doc["accessors"], doc["bufferViews"]
    parent = {c: i for i, n in enumerate(nodes) for c in n.get("children", [])}
    out = []
    for i, n in enumerate(nodes):
        if "mesh" not in n: continue
        chain, j = [], i
        while j is not None: chain.append(j); j = parent.get(j)
        m, t = [[1, 0, 0], [0, 1, 0], [0, 0, 1]], [0.0, 0.0, 0.0]
        for j in reversed(chain):
            lm, lt = glb_bake.local(nodes[j])
            t = [sum(m[r][c] * lt[c] for c in range(3)) + t[r] for r in range(3)]
            m = glb_bake.mul(m, lm)
        for prim in doc["meshes"][n["mesh"]]["primitives"]:
            a = acc[prim["attributes"]["POSITION"]]
            bv = views[a["bufferView"]]
            base, stride = bv.get("byteOffset", 0) + a.get("byteOffset", 0), bv.get("byteStride", 12)
            verts = []
            for k in range(a["count"]):
                v = struct.unpack_from("<3f", blob, base + k * stride)
                verts.append(tuple(sum(m[r][c] * v[c] for c in range(3)) + t[r] for r in range(3)))
            if "indices" in prim:
                ia = acc[prim["indices"]]; ib = views[ia["bufferView"]]
                fmt = {5121: "B", 5123: "H", 5125: "I"}[ia["componentType"]]
                size = struct.calcsize(fmt)
                off = ib.get("byteOffset", 0) + ia.get("byteOffset", 0)
                idx = [struct.unpack_from("<" + fmt, blob, off + k * size)[0] for k in range(ia["count"])]
            else:
                idx = list(range(len(verts)))
            for k in range(0, len(idx) - 2, 3):
                out.append(((verts[idx[k]], verts[idx[k + 1]], verts[idx[k + 2]]), prim.get("material", 0)))
    return out


def rotate(p, rot):
    x, y, z = p
    rx, ry, rz = [math.radians(a) for a in rot]
    y, z = y * math.cos(rx) - z * math.sin(rx), y * math.sin(rx) + z * math.cos(rx)
    x, z = x * math.cos(ry) + z * math.sin(ry), -x * math.sin(ry) + z * math.cos(ry)
    x, y = x * math.cos(rz) - y * math.sin(rz), x * math.sin(rz) + y * math.cos(rz)
    return (x, y, z)


def part_tris(part, where):
    src = part.get("src", "")
    if src.startswith("prim:"):
        bits = src.split(":")
        kind, n = bits[1], int(bits[2]) if len(bits) > 2 else 8
        if kind == "box": raw = prim_box()
        elif kind == "cylinder": raw = prim_cylinder(n)
        elif kind == "cone": raw = prim_cone(n)
        elif kind == "sphere": raw = prim_sphere(n)
        else: raise BakeError("%s: unknown primitive '%s'" % (where, kind))
        tris = [(t, 0) for t in raw]
    elif src.endswith(".glb"):
        path = src if os.path.isabs(src) else os.path.join(ROOT, src)
        if not os.path.exists(path): raise BakeError("%s: no such model %s" % (where, src))
        tris = load_glb(path)
        pts = [p for t, _ in tris for p in t]
        lo = [min(p[i] for p in pts) for i in range(3)]; hi = [max(p[i] for p in pts) for i in range(3)]
        mid = [(lo[0] + hi[0]) / 2, lo[1], (lo[2] + hi[2]) / 2]
        span = [max(hi[i] - lo[i], 1e-6) for i in range(3)]
        tris = [(tuple(((p[0] - mid[0]) / span[0], (p[1] - mid[1]) / span[1], (p[2] - mid[2]) / span[2]) for p in t), mat) for t, mat in tris]
    else:
        raise BakeError("%s: a part needs a 'src' of prim:... or a .glb" % where)
    size, at, rot = part.get("size"), part.get("at", [0, 0, 0]), part.get("rot", [0, 0, 0])
    if not (isinstance(size, list) and len(size) == 3 and all(s > 0 for s in size)): raise BakeError("%s: 'size' must be three positive numbers (metres)" % where)
    slots = part.get("slots")
    out = []
    for t, mat in tris:
        slot = (slots[mat] if slots and mat < len(slots) else part.get("slot", 0)) if not src.startswith("prim:") else part.get("slot", 0)
        if slot not in (0, 1, 2): raise BakeError("%s: slot %r is not 0, 1 or 2" % (where, slot))
        pts = []
        for p in t:
            q = (p[0] * size[0], p[1] * size[1] - 0.0, p[2] * size[2])
            q = rotate(q, rot)
            pts.append((q[0] + at[0], q[1] + at[1], q[2] + at[2]))
        out.append((tuple(pts), slot))
    return out


def bake(spec):
    props, names = [], set()
    for k, p in enumerate(spec["props"]):
        name = p.get("name", "")
        where = "prop %d (%s)" % (k, name)
        if not re.fullmatch(r"[a-z][a-z0-9_]*", name): raise BakeError("%s: the name must be lower case letters, digits and _" % where)
        if name in names: raise BakeError("%s: the name is used twice" % where)
        names.add(name)
        mask = 0
        for t in p.get("themes", []):
            if t not in THEMES: raise BakeError("%s: unknown theme '%s'" % (where, t))
            mask |= 1 << THEMES.index(t)
        if not mask: raise BakeError("%s: no theme" % where)
        weight = int(p.get("weight", 1))
        if not 1 <= weight <= 255: raise BakeError("%s: weight must be 1 to 255" % where)
        tris = []
        for j, part in enumerate(p.get("parts", [])): tris += part_tris(part, "%s part %d" % (where, j))
        if not tris: raise BakeError("%s: no parts" % where)
        if len(tris) > BUDGET: raise BakeError("%s: %d triangles, the budget is %d" % (where, len(tris), BUDGET))
        ys = [pt[1] for t, _ in tris for pt in t]
        props.append({"name": name, "mask": mask, "weight": weight, "tris": tris, "height": max(0, int(round(max(ys) * 100)))})
    return props


def emit(props, spec_name):
    c = lambda v: int(round(v * 100))
    L = ["// Brought to u by MidManStudio",
         "// GENERATED by tools/prop_bake.py from %s. Do not edit: change the spec and bake again." % spec_name,
         "// Round R6 (docs/themes.md): small vertex-coloured models, coordinates in centimetres, a palette slot (0 to 2) on every triangle.",
         "#ifndef PROP_DATA_H", "#define PROP_DATA_H", "", "#include <stdint.h>", "",
         "typedef struct { int16_t v[3][3]; uint8_t slot; } PropTri;",
         "typedef struct { const char *name; const PropTri *tri; uint16_t triN; uint8_t themeMask, weight; uint16_t heightCm; } PropDef;", ""]
    for p in props:
        L.append("static const PropTri PROP_TRIS_%s[%d] = {" % (p["name"], len(p["tris"])))
        for t, slot in p["tris"]:
            L.append("    { { { %d, %d, %d }, { %d, %d, %d }, { %d, %d, %d } }, %d }," % (tuple(c(x) for pt in t for x in pt) + (slot,)))
        L.append("};")
    L += ["", "static const PropDef PROP_DEFS[%d] = {" % len(props)]
    for p in props:
        L.append("    { \"%s\", PROP_TRIS_%s, %d, 0x%02x, %d, %d }," % (p["name"], p["name"], len(p["tris"]), p["mask"], p["weight"], p["height"]))
    L += ["};", "#define PROP_DEF_COUNT %d" % len(props), ""]
    for i, p in enumerate(props): L.append("#define PROP_%s %d" % (p["name"].upper(), i))
    L += ["", "#endif", ""]
    return "\n".join(L)


def main(argv):
    check = "--check" in argv
    args = [a for a in argv if not a.startswith("--")]
    spec_path = args[0] if args else os.path.join(ROOT, "assets", "props", "props.json")
    out_path = args[1] if len(args) > 1 else os.path.join(ROOT, "src", "dungeon", "prop_data.h")
    try:
        spec = json.load(open(spec_path, encoding="utf-8"))
        props = bake(spec)
    except (BakeError, KeyError, ValueError, json.JSONDecodeError) as e:
        print("prop_bake: %s" % e, file=sys.stderr)
        return 1
    print("%-16s %5s  %-28s %s" % ("prop", "tris", "themes", "height"))
    for p in props:
        print("%-16s %5d  %-28s %.2f m  (weight %d)" % (p["name"], len(p["tris"]), ",".join(t for i, t in enumerate(THEMES) if p["mask"] >> i & 1), p["height"] / 100, p["weight"]))
    if not check:
        open(out_path, "w", encoding="utf-8", newline="\n").write(emit(props, os.path.relpath(spec_path, ROOT) if os.path.isabs(spec_path) else spec_path))
        print("wrote %s (%d props)" % (out_path, len(props)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
