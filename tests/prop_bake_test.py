#!/usr/bin/env python3
# Brought to u by MidManStudio
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/themes.md, section "tests/prop_bake_test.py"
# ============================================================================
"""Tests tools/prop_bake.py: the primitives (counts, bounds, winding), a .glb part, every refusal, determinism, and that the checked-in
src/dungeon/prop_data.h is exactly what the checked-in spec bakes to (a stale header fails here). Standard library only. Run: python3 tests/prop_bake_test.py"""
import copy
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, ".."))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, HERE)
import prop_bake  # noqa: E402
import glb_bake_test  # noqa: E402

FAILURES = 0


def check(ok, what):
    global FAILURES
    print("  [%s] %s" % ("pass" if ok else "FAIL", what))
    if not ok:
        FAILURES += 1


def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def outward(tris, centre):
    bad = 0
    for a, b, c in tris:
        n = cross(sub(b, a), sub(c, a))
        mid = ((a[0] + b[0] + c[0]) / 3, (a[1] + b[1] + c[1]) / 3, (a[2] + b[2] + c[2]) / 3)
        if dot(n, sub(mid, centre)) <= 1e-9: bad += 1
    return bad


def refused(spec, needle):
    try:
        prop_bake.bake(spec)
    except prop_bake.BakeError as e:
        return needle in str(e)
    return False


def one(parts, **kw):
    p = {"name": "t", "themes": ["corporate"], "weight": 1, "parts": parts}
    p.update(kw)
    return {"props": [p]}


def main():
    print("the primitives")
    box, cyl, cone, sph = prop_bake.prim_box(), prop_bake.prim_cylinder(8), prop_bake.prim_cone(8), prop_bake.prim_sphere(8)
    check(len(box) == 12 and len(cyl) == 32 and len(cone) == 16 and len(sph) == 48, "a box is 12 triangles, a cylinder of 8 is 32, a cone of 8 is 16, a sphere of 8 is 48")
    ok = all(0.0 - 1e-9 <= p[1] <= 1.0 + 1e-9 and abs(p[0]) <= 0.5 + 1e-9 and abs(p[2]) <= 0.5 + 1e-9 for prim in (box, cyl, cone, sph) for t in prim for p in t)
    check(ok, "each stands on y = 0 inside a unit box (x and z from -0.5 to 0.5, y from 0 to 1)")
    check(outward(box, (0, 0.5, 0)) == 0 and outward(cyl, (0, 0.5, 0)) == 0 and outward(sph, (0, 0.5, 0)) == 0, "box, cylinder and sphere have every triangle wound to face outward")
    check(outward(cone, (0, 0.3, 0)) == 0, "so does the cone")

    print("a spec")
    spec = json.load(open(os.path.join(ROOT, "assets", "props", "props.json"), encoding="utf-8"))
    props = prop_bake.bake(spec)
    check(len(props) >= 12 and all(len(p["tris"]) <= prop_bake.BUDGET for p in props), "the shipped spec bakes: %d props, none over the budget of %d triangles" % (len(props), prop_bake.BUDGET))
    masks = [0, 0, 0, 0]
    for p in props:
        for t in range(4):
            if p["mask"] >> t & 1: masks[t] += 1
    check(all(m >= 3 for m in masks), "every theme has at least three props (%s)" % masks)
    a = prop_bake.emit(props, "x"); b = prop_bake.emit(prop_bake.bake(copy.deepcopy(spec)), "x")
    check(a == b, "baking twice gives the same text")
    committed = open(os.path.join(ROOT, "src", "dungeon", "prop_data.h"), encoding="utf-8").read()
    fresh = prop_bake.emit(props, "assets/props/props.json")
    check(committed == fresh, "src/dungeon/prop_data.h is exactly what assets/props/props.json bakes to (if not: python3 tools/prop_bake.py)")
    check("PROP_PLANTER" in fresh and "PROP_BARREL" in fresh and "#define PROP_DEF_COUNT %d" % len(props) in fresh, "the header names every prop and counts them")

    print("parts: size, position, turn")
    p = prop_bake.bake(one([{"src": "prim:box", "slot": 1, "size": [2.0, 1.0, 0.5], "at": [1.0, 0.5, 0.0]}]))[0]
    xs = [pt[0] for t, _ in p["tris"] for pt in t]; ys = [pt[1] for t, _ in p["tris"] for pt in t]
    check(abs(min(xs) - 0.0) < 1e-9 and abs(max(xs) - 2.0) < 1e-9 and abs(min(ys) - 0.5) < 1e-9 and abs(max(ys) - 1.5) < 1e-9 and p["height"] == 150, "a box 2 x 1 x 0.5 placed at (1, 0.5, 0) spans x 0 to 2 and y 0.5 to 1.5, height 150 cm")
    p = prop_bake.bake(one([{"src": "prim:cylinder:8", "slot": 0, "size": [0.2, 1.0, 0.2], "rot": [90, 0, 0]}]))[0]
    zs = [pt[2] for t, _ in p["tris"] for pt in t]; ys = [pt[1] for t, _ in p["tris"] for pt in t]
    check(max(zs) - min(zs) > 0.95 and max(ys) - min(ys) < 0.25, "turned 90 degrees about x, a standing cylinder lies down")

    print("a .glb part")
    tmp = tempfile.mkdtemp()
    glb = os.path.join(tmp, "piece.glb")
    glb_bake_test.build(glb)
    p = prop_bake.bake(one([{"src": glb, "slots": [2], "size": [1.0, 1.0, 1.0]}]))[0]
    check(len(p["tris"]) == 2 and all(slot == 2 for _, slot in p["tris"]), "a .glb part is read (two triangles) and takes its material's slot")
    ys = [pt[1] for t, _ in p["tris"] for pt in t]
    check(min(ys) > -1e-6 and max(ys) <= 1.0 + 1e-6, "and is fitted to the size, standing on y = 0")

    print("refusals")
    box = {"src": "prim:box", "slot": 0, "size": [1, 1, 1]}
    check(refused(one([{"src": "prim:sphere:64", "slot": 0, "size": [1, 1, 1]}]), "budget"), "a prop over 120 triangles is refused")
    check(refused(one([box], themes=["haunted"]), "unknown theme"), "an unknown theme")
    check(refused(one([box], themes=[]), "no theme"), "no theme at all")
    check(refused(one([box], name="Bad Name"), "name"), "a name with capitals or spaces")
    check(refused(one([dict(box, slot=3)]), "slot"), "a palette slot of 3")
    check(refused(one([dict(box, size=[1, 0, 1])]), "size"), "a size with a zero")
    check(refused(one([]), "no parts"), "a prop with no parts")
    check(refused(one([box], weight=0), "weight"), "a weight of 0")
    check(refused(one([dict(box, src="prim:torus")]), "unknown primitive"), "an unknown primitive")
    check(refused(one([dict(box, src="nowhere.glb")]), "no such model"), "a model that is not there")
    twice = {"props": [one([box])["props"][0], one([box])["props"][0]]}
    check(refused(twice, "twice"), "two props with the same name")
    bad = os.path.join(tmp, "bad.json"); open(bad, "w").write("{ not json")
    check(prop_bake.main([bad, os.path.join(tmp, "out.h")]) == 1, "a spec that is not JSON: the tool exits with 1")
    good = os.path.join(tmp, "good.json"); json.dump(spec, open(good, "w"))
    out = os.path.join(tmp, "out.h")
    check(prop_bake.main([good, out]) == 0 and os.path.exists(out) and prop_bake.main(["--check", good]) == 0, "main writes the header, and --check writes nothing")

    print("\n%s (%d failure%s)" % ("FAILED" if FAILURES else "ALL PASSED", FAILURES, "" if FAILURES == 1 else "s"))
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
