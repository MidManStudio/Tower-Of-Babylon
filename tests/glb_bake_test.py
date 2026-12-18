#!/usr/bin/env python3
# Brought to u by MidManStudio
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/models.md, section "tests/glb_bake_test.py"
# ============================================================================
"""Tests tools/glb_bake.py on small .glb files built here: a box the way FBX2glTF leaves it (a node with a scale of 100, a tilt of -90 degrees about X and an offset),
and the things it refuses. Standard library only. Run: python3 tests/glb_bake_test.py"""
import json
import os
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import glb_bake  # noqa: E402

FAILURES = 0


def check(ok, what):
    global FAILURES
    print("  [%s] %s" % ("pass" if ok else "FAIL", what))
    if not ok:
        FAILURES += 1


def near(a, b, e=1e-4):
    return abs(a - b) <= e


def build(path, node_extra=None, skin=False, two_nodes=False):
    """A box 0.02 x 0.02 x 0.04 (the FBX's centimetres divided by 100), in a node with scale 100, rotation -90 about X, offset (15, 0, -18)."""
    s = 0.7071068
    pts = [(x, y, z) for x in (0.0, 0.02) for y in (0.0, 0.02) for z in (0.0, 0.04)]
    pos = b"".join(struct.pack("<3f", *p) for p in pts)
    nrm = b"".join(struct.pack("<3f", 0.0, 0.0, 1.0) for _ in pts)           # every normal toward +z (mesh space)
    blob = pos + nrm
    node = {"name": "Piece", "translation": [15.0, 0.0, -18.0], "rotation": [-s, 0.0, 0.0, s], "scale": [100.0, 100.0, 100.0], "mesh": 0}
    if node_extra: node.update(node_extra)
    nodes = [{"name": "RootNode", "children": [1] if not two_nodes else [1, 2]}, node]
    if two_nodes: nodes.append(dict(node, name="Piece2"))
    doc = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": nodes,
           "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1}}]}],
           "accessors": [{"bufferView": 0, "componentType": 5126, "count": 8, "type": "VEC3", "min": [0, 0, 0], "max": [0.02, 0.02, 0.04]},
                         {"bufferView": 1, "componentType": 5126, "count": 8, "type": "VEC3"}],
           "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": len(pos)}, {"buffer": 0, "byteOffset": len(pos), "byteLength": len(nrm)}],
           "buffers": [{"byteLength": len(blob)}]}
    if skin: doc["skins"] = [{"joints": [1]}]
    glb_bake.save(path, doc, bytearray(blob))


def bounds(path):
    doc, blob = glb_bake.load(path)
    a = doc["accessors"][0]
    lo, hi = [1e9] * 3, [-1e9] * 3
    for k in range(a["count"]):
        v = struct.unpack_from("<3f", blob, k * 12)
        for c in range(3): lo[c] = min(lo[c], v[c]); hi[c] = max(hi[c], v[c])
    nrm = struct.unpack_from("<3f", blob, 8 * 12)
    return lo, hi, nrm, doc


def run(argv):
    try:
        glb_bake.main(argv)
        return 0
    except SystemExit as e:
        return 1 if e.code else 0


def main():
    tmp = tempfile.mkdtemp()
    src, out = os.path.join(tmp, "in.glb"), os.path.join(tmp, "out.glb")
    print("a piece the way FBX2glTF leaves it")
    build(src)
    check(run([src, out]) == 0, "bakes")
    lo, hi, nrm, doc = bounds(out)
    check(near(hi[0] - lo[0], 2.0) and near(hi[1] - lo[1], 4.0) and near(hi[2] - lo[2], 2.0), "the size is in metres, y up: 2 wide, 4 tall, 2 deep (a 0.02 x 0.02 x 0.04 box at scale 100, tilted -90 about X)")
    check(near(lo[0], 0.0) and near(lo[1], 0.0) and near(hi[2], 0.0) and near(lo[2], -2.0), "the offset of the demo scene is dropped: the piece stays at its own origin")
    check(near(nrm[0], 0.0) and near(nrm[1], 1.0) and near(nrm[2], 0.0), "the normals are turned with the piece (+z in the mesh is up now) and are not scaled")
    n = doc["nodes"][1]
    check(n["scale"] == [1.0, 1.0, 1.0] and n["translation"] == [0.0, 0.0, 0.0] and n["rotation"] == [0.0, 0.0, 0.0, 1.0], "the node is the identity afterwards")
    check(near(doc["accessors"][0]["max"][1], hi[1]) and near(doc["accessors"][0]["min"][1], lo[1]), "the accessor's min and max follow the new positions")
    print("keep the offset")
    run([src, out, "--keep-offset"])
    lo, hi, _, _ = bounds(out)
    check(near(lo[0], 15.0) and near(lo[2], -20.0), "with --keep-offset the piece stays where the scene had it")
    print("refusals")
    skin = os.path.join(tmp, "skin.glb")
    build(skin, skin=True)
    check(run([skin, out]) == 1, "a file with a skin is refused")
    two = os.path.join(tmp, "two.glb")
    build(two, two_nodes=True)
    check(run([two, out]) == 1, "a mesh used by two nodes is refused")
    bad = os.path.join(tmp, "bad.glb")
    open(bad, "wb").write(b"not a glb at all, no")
    check(run([bad, out]) == 1, "a file that is not a .glb is refused")
    check(run([src]) == 1, "no output name: usage")
    print("\n%s (%d failure%s)" % ("FAILED" if FAILURES else "ALL PASSED", FAILURES, "" if FAILURES == 1 else "s"))
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
