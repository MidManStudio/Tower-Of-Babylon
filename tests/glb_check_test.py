#!/usr/bin/env python3
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/models.md, section "tests/glb_check_test.py"
# ============================================================================
"""Tests tools/glb_check.py on small .glb files built here: a good character, and one thing wrong at a time. Standard library only.  Run: python3 tests/glb_check_test.py"""
import json
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import glb_check  # noqa: E402

FAILURES = 0


def check(ok, what):
    global FAILURES
    print("  [%s] %s" % ("pass" if ok else "FAIL", what))
    if not ok:
        FAILURES += 1


def png(w, h):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + b"\xff\x00\x00" * w for _ in range(h))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")


def make(height=0.75, tris=1500, joints=("root", "hips", "hand_r", "hand_l"), clips=glb_check.CLIPS, clip_len=0.8, skin=True, y0=0.0, tex=(256, 256), cx=0.0, cz=0.0, mesh_t=None, parent_t=None, parent_s=None):
    """A skinned character: one mesh with the given triangle count and bounds, a skeleton of `joints`, and animations."""
    nodes = [{"name": n} for n in joints]
    for i in range(1, len(nodes)):
        nodes[0].setdefault("children", []).append(i) if False else None
    nodes[0]["children"] = list(range(1, len(nodes))) if len(nodes) > 1 else []
    mesh_node = len(nodes)
    nodes.append({"name": "body", "mesh": 0, **({"skin": 0} if skin else {}), **({"translation": mesh_t} if mesh_t else {})})
    scene_nodes = [0, mesh_node]
    if parent_t or parent_s:                                                # the mesh hangs under a parent node that is moved and scaled
        nodes.append({"name": "armature", "translation": parent_t or [0, 0, 0], **({"scale": parent_s} if parent_s else {}), "children": [mesh_node]})
        scene_nodes = [0, len(nodes) - 1]
    accessors = [
        {"count": max(3, tris * 3 // 2), "componentType": 5126, "type": "VEC3", "min": [cx - 0.15, y0, cz - 0.1], "max": [cx + 0.15, y0 + height, cz + 0.1]},   # 0 positions
        {"count": tris * 3, "componentType": 5125, "type": "SCALAR"},                                                                       # 1 indices
        {"count": 2, "componentType": 5126, "type": "SCALAR", "min": [0.0], "max": [clip_len]},                                             # 2 times
    ]
    anims = [{"name": c, "samplers": [{"input": 2, "output": 2}], "channels": []} for c in clips]
    img = png(*tex) if tex else None
    buf = img or b"\0\0\0\0"
    doc = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": scene_nodes}], "nodes": nodes,
           "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1, "mode": 4}]}], "accessors": accessors,
           "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": len(buf)}], "buffers": [{"byteLength": len(buf)}]}
    if skin:
        doc["skins"] = [{"joints": list(range(len(joints)))}]
    if clips:
        doc["animations"] = anims
    if img:
        doc["images"] = [{"bufferView": 0, "mimeType": "image/png"}]
    js = json.dumps(doc).encode()
    js += b" " * (-len(js) % 4)
    buf += b"\0" * (-len(buf) % 4)
    body = struct.pack("<II", len(js), 0x4E4F534A) + js + struct.pack("<II", len(buf), 0x004E4942) + buf
    return b"glTF" + struct.pack("<II", 2, 12 + len(body)) + body


def run(data):
    results, info = glb_check.check(data)
    return {m.split(" ")[0]: lvl for lvl, m in results}, results, info


def levels(results):
    return [lvl for lvl, _ in results]


def has(results, level, text):
    return any(lvl == level and text in msg for lvl, msg in results)


print("a good character")
_, res, info = run(make())
check("FAIL" not in levels(res) and "WARN" not in levels(res), "no failure and no warning")
check(info["tris"] == 1500 and abs(info["hi"][1] - info["lo"][1] - 0.75) < 1e-6, "its triangles and its height are read (1500, 0.75 m)")
check(has(res, "PASS", "12.0 x"), "the height is also told in Blockbench units at scale 16 (0.75 m = 12 units)")
check(info["joints"] == ["root", "hips", "hand_r", "hand_l"] and set(info["clips"]) == set(glb_check.CLIPS), "bones and clips are read")

print("one thing wrong at a time")
_, res, _ = run(make(skin=False))
check(has(res, "FAIL", "no skeleton"), "no skeleton is a FAIL (raylib cannot animate it)")
_, res, _ = run(make(joints=("root", "hips", "hand_r")))
check(has(res, "FAIL", "hand_l"), "a missing hand bone is a FAIL")
_, res, _ = run(make(joints=("root", "hips", "hand_l")))
check(has(res, "FAIL", "hand_r"), "(either one)")
_, res, _ = run(make(tris=3500))
check(has(res, "WARN", "3500 triangles") and "FAIL" not in levels(res), "3500 triangles is a WARN")
_, res, _ = run(make(tris=5001))
check(has(res, "FAIL", "5001 triangles"), "over 5000 is a FAIL")
_, res, _ = run(make(tris=3000))
check(not has(res, "WARN", "triangles"), "exactly 3000 is fine")
_, res, _ = run(make(tris=3001))
check(has(res, "WARN", "3001 triangles"), "3001 is the first WARN")
_, res, _ = run(make(tris=5000))
check(has(res, "WARN", "5000 triangles") and "FAIL" not in levels(res), "exactly 5000 is still only a WARN")
_, res, _ = run(make(joints=tuple(["root", "hand_r", "hand_l"] + ["b%d" % i for i in range(21)])))
check("WARN" not in levels(res) and "FAIL" not in levels(res), "24 bones is fine")
_, res, _ = run(make(joints=tuple(["root", "hand_r", "hand_l"] + ["b%d" % i for i in range(37)])))
check(has(res, "WARN", "40 bones") and "FAIL" not in levels(res), "40 bones is still only a WARN")
_, res, _ = run(make(joints=tuple(["root", "hand_r", "hand_l"] + ["b%d" % i for i in range(22)])))
check(has(res, "WARN", "25 bones") and "FAIL" not in levels(res), "25 bones is a WARN")
_, res, _ = run(make(joints=tuple(["root", "hand_r", "hand_l"] + ["b%d" % i for i in range(38)])))
check(has(res, "FAIL", "41 bones"), "over 40 bones is a FAIL")
_, res, _ = run(make(y0=-0.2))
check(has(res, "WARN", "feet at y = -0.200"), "feet below the floor is a WARN, with the number")
_, res, _ = run(make(y0=0.01))
check(not has(res, "WARN", "feet at"), "a hair off the floor is fine")
_, res, _ = run(make(y0=0.3))
check(has(res, "WARN", "feet at y = 0.300"), "floating above the floor is a WARN too")
_, res, _ = run(make(cx=0.5))
check(has(res, "WARN", "centre at x = 0.500"), "standing off the origin is a WARN")
_, res, _ = run(make(cz=0.5))
check(has(res, "WARN", "z = 0.500"), "(along z too)")
_, res, _ = run(make(cx=0.05, cz=-0.05))
check(not has(res, "WARN", "centre"), "(a little off is fine)")
_, res, _ = run(make(clips=("idle", "walk")))
check(has(res, "WARN", "missing: run, slide, downed, punch_l, punch_r, swing"), "missing clips are listed (a WARN: the game falls back to idle)")
_, res, _ = run(make(clips=()))
check(has(res, "WARN", "no animations"), "no animations at all is a WARN")
_, res, _ = run(make(clips=glb_check.CLIPS + ["dance"]))
check(has(res, "WARN", "dance"), "a clip the game does not know is named")
_, res, _ = run(make(clip_len=2.5))
check(has(res, "WARN", "is 2.50 s long"), "a long clip is a WARN")
_, res, _ = run(make(clip_len=1.6))
check(has(res, "WARN", "is 1.60 s long"), "1.6 s is the long side already")
_, res, _ = run(make(clip_len=1.5))
check(not has(res, "WARN", "long"), "1.5 s is fine")
_, res, _ = run(make(tex=(1024, 1024)))
check(has(res, "WARN", "texture 1024x1024"), "a 1024 texture is a WARN")
_, res, _ = run(make(tex=(512, 512)))
check(has(res, "PASS", "texture 512x512"), "512 is fine")
_, res, _ = run(make(tex=(513, 16)))
check(has(res, "WARN", "texture 513x16"), "513 on either side is a WARN")
_, res, _ = run(make(tex=None))
check(has(res, "WARN", "no texture"), "no embedded texture is a WARN")

print("where the mesh is (node transforms)")
_, res, info = run(make(skin=False, mesh_t=[0.0, 0.5, 0.0]))
check(abs(info["lo"][1] - 0.5) < 1e-6 and abs(info["hi"][1] - 1.25) < 1e-6, "a static mesh is moved by its node's translation")
_, res, info = run(make(skin=True, mesh_t=[0.0, 0.5, 0.0]))
check(abs(info["lo"][1]) < 1e-6 and abs(info["hi"][1] - 0.75) < 1e-6, "a skinned mesh's own node transform is ignored (glTF says so)")
_, res, info = run(make(skin=False, parent_t=[0.0, 1.0, 0.0]))
check(abs(info["lo"][1] - 1.0) < 1e-6, "and a parent's transform counts (the world matrix is the chain)")
_, res, info = run(make(skin=False, parent_t=[0.0, 1.0, 0.0], mesh_t=[0.5, 0.0, 0.0]))
check(abs(info["lo"][1] - 1.0) < 1e-6 and abs(info["lo"][0] - 0.35) < 1e-6, "both together")

_, res, info = run(make(skin=False, parent_s=[2.0, 2.0, 2.0], mesh_t=[0.0, 0.5, 0.0]))
check(abs(info["lo"][1] - 1.0) < 1e-6 and abs(info["hi"][1] - 2.5) < 1e-6, "a parent's scale scales the child's own offset (the chain is parent * child, in that order)")

print("things that are not a character")
for label, data in (("garbage", b"this is not a model"), ("empty", b""), ("a .gltf text file", b'{"asset":{"version":"2.0"}}'), ("cut short", make()[:200])):
    _, res, info = run(data)
    check(info is None and has(res, "FAIL", "cannot read it"), "%s: a FAIL with a sentence, no crash" % label)
bad = bytearray(make()); bad[4:8] = struct.pack("<I", 1)
_, res, info = run(bytes(bad))
check(has(res, "FAIL", "version 1"), "glTF version 1 is refused")
doc = json.dumps({"asset": {"version": "2.0"}, "nodes": [{"name": "a"}]}).encode(); doc += b" " * (-len(doc) % 4)
body = struct.pack("<II", len(doc), 0x4E4F534A) + doc
_, res, info = run(b"glTF" + struct.pack("<II", 2, 12 + len(body)) + body)
check(has(res, "FAIL", "no triangle mesh"), "a file with no mesh is a FAIL")

print("the command line")
import tempfile
with tempfile.TemporaryDirectory() as d:
    good, bad_ = os.path.join(d, "good.glb"), os.path.join(d, "bad.glb")
    open(good, "wb").write(make()); open(bad_, "wb").write(make(skin=False))
    import io
    import contextlib
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        rc_good = glb_check.main(["x", good]); rc_bad = glb_check.main(["x", good, bad_]); rc_missing = glb_check.main(["x", os.path.join(d, "nope.glb")]); rc_none = glb_check.main(["x"])
    check(rc_good == 0 and rc_bad == 1 and rc_missing == 1 and rc_none == 2, "exit status: 0 for a good file, 1 when any file has a FAIL or cannot be opened, 2 with no argument")
    check("== " + good in buf.getvalue() and "FAIL  no skeleton" in buf.getvalue(), "and the lines are printed per file")

print("\n%s (%d failures)" % ("FAILED" if FAILURES else "ALL PASSED", FAILURES))
sys.exit(1 if FAILURES else 0)
