#!/usr/bin/env python3
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/models.md, section "tests/glb_info_test.py"
# ============================================================================
"""Tests tools/glb_info.py on the three models in assets/models and on small .glb files built here (a rotated, scaled box; things that are not a .glb). Standard library only.
Run: python3 tests/glb_info_test.py"""
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import glb_info  # noqa: E402

FAILURES = 0


def check(ok, what):
    global FAILURES
    print("  [%s] %s" % ("pass" if ok else "FAIL", what))
    if not ok:
        FAILURES += 1


def near(a, b, e=0.002):
    return abs(a - b) <= e


def make_glb(doc, binary=b""):
    js = json.dumps(doc).encode()
    js += b" " * ((4 - len(js) % 4) % 4)
    binary += b"\0" * ((4 - len(binary) % 4) % 4)
    out = struct.pack("<II", 0x46546C67, 2) + b"\0\0\0\0"
    chunks = struct.pack("<II", len(js), 0x4E4F534A) + js
    if binary:
        chunks += struct.pack("<II", len(binary), 0x004E4942) + binary
    total = 12 + len(chunks)
    return struct.pack("<4sII", b"glTF", 2, total) + chunks


def box_doc(node):
    # one mesh whose POSITION accessor is the box 0..1 x 0..2 x 0..4 (min / max only; the data is not read), on a node with the given transform
    return {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}],
            "nodes": [dict(node, mesh=0, name="box")],
            "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
            "accessors": [{"count": 36, "componentType": 5126, "type": "VEC3", "min": [0, 0, 0], "max": [1, 2, 4]}]}


def main():
    root = os.path.join(HERE, "..", "assets", "models")
    print("the three models in the game")
    with open(os.path.join(root, "guns", "ak47.glb"), "rb") as f:
        ak = glb_info.summarize(glb_info.load_glb(f.read()))
    check(ak["triangles"] == 5525 and ak["meshes"] == 2 and not ak["joints"] and not ak["clips"] and not ak["has_uv"], "the AK-47: 5525 triangles in 2 meshes, no skeleton, no clips, flat colours")
    check(near(ak["size"][0], 9.501) and near(ak["size"][1], 2.713) and near(ak["size"][2], 0.374), "and it is 9.5 units long, 2.7 high and 0.37 wide in the file's own units (the barrel along x)")
    with open(os.path.join(root, "guns", "deagle.glb"), "rb") as f:
        de = glb_info.summarize(glb_info.load_glb(f.read()))
    check(de["triangles"] == 2888 and de["meshes"] == 1 and not de["has_uv"], "the Desert Eagle: 2888 triangles in one mesh, flat colours")
    check(near(de["size"][0], 9.844) and near(de["size"][1], 5.718) and near(de["size"][2], 1.400), "9.8 long, 5.7 high, 1.4 wide")
    with open(os.path.join(root, "arms", "arms_rig.glb"), "rb") as f:
        arms = glb_info.summarize(glb_info.load_glb(f.read()))
    check(arms["triangles"] == 1176 and arms["joints"] == [52] and arms["has_uv"] and arms["images"] == 1, "the arms: 1176 triangles, one skeleton of 52 joints, UVs and one texture")
    check(len(arms["clips"]) == 18 and "rest" in arms["clips"] and "jab.R" in arms["clips"] and "finger_gun_idle" in arms["clips"] and "knife_hit_01" in arms["clips"] and "guard_idle" in arms["clips"] and "relax" in arms["clips"], "and the clips the game plays")

    print("a box on a transformed node")
    d = glb_info.summarize(box_doc({"scale": [2, 3, 0.5]}))
    check(near(d["size"][0], 2) and near(d["size"][1], 6) and near(d["size"][2], 2) and d["triangles"] == 12, "scaled 2, 3 and 0.5: 2 x 6 x 2")
    d = glb_info.summarize(box_doc({"rotation": [0.70710678, 0, 0, 0.70710678]}))        # a quarter turn about x: y becomes z, z becomes -y
    check(near(d["size"][0], 1) and near(d["size"][1], 4) and near(d["size"][2], 2), "turned a quarter about x: the 2 high is now 2 deep and the 4 deep is now 4 high")
    d = glb_info.summarize(box_doc({"translation": [10, 20, 30]}))
    check(near(d["min"][0], 10) and near(d["max"][2], 34) and near(d["size"][1], 2), "moved: the size is the same and the box is where it was put")

    print("what is not a .glb")
    for name, data, word in (("text", b"hello world, this is not a model", "binary glTF"), ("short", b"glTF", "binary glTF"),
                             ("version 1", struct.pack("<4sII", b"glTF", 1, 20) + b"\0" * 8, "version 1"),
                             ("cut", make_glb(box_doc({}))[:-8], "cut short")):
        try:
            glb_info.load_glb(data)
            check(False, "%s is refused" % name)
        except ValueError as e:
            check(word in str(e), "%s is refused with a sentence that says why" % name)
    sys.argv = ["glb_info.py", "/nonexistent.glb"]
    check(glb_info.main(["/nonexistent.glb"]) == 1, "a file that is not there makes the tool exit with 1")
    check(glb_info.main([os.path.join(root, "guns", "ak47.glb")]) == 0, "a good one with 0")
    print("\nFAILED (%d failures)" % FAILURES if FAILURES else "\nALL PASSED (0 failures)")
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
