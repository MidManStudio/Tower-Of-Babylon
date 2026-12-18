#!/usr/bin/env python3
# Brought to u by MidManStudio
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/models.md, section "tools/glb_bake.py"
# ============================================================================
"""Bakes the node transforms of a static .glb (no skin, no animation) into its vertices, so the piece stands at its own origin, in metres, Y up.

    python3 tools/glb_bake.py in.glb out.glb [--keep-offset]

FBX2glTF leaves a piece as a node with a scale of 100, a tilt of -90 degrees about X (the FBX's Z up) and the position the piece had in the pack's demo
scene; a game that loads the mesh without applying node transforms sees a 100 times smaller, lying-down piece somewhere else. This applies the scale and
the tilt to the positions and normals, drops the offset (unless --keep-offset), and resets the node to the identity. Standard library only (Termux).
Refuses a file with a skin or animations, and a mesh that two nodes share. Prints the size of the result in metres."""
import json
import math
import struct
import sys

FLOAT, VEC3 = 5126, "VEC3"


def load(path):
    data = open(path, "rb").read()
    if data[:4] != b"glTF":
        raise SystemExit("%s: not a .glb" % path)
    pos, doc, blob = 12, None, b""
    while pos + 8 <= len(data):
        size, kind = struct.unpack_from("<II", data, pos)
        body = data[pos + 8:pos + 8 + size]
        if kind == 0x4E4F534A: doc = json.loads(body.decode("utf-8"))
        elif kind == 0x004E4942 and not blob: blob = bytearray(body)
        pos += 8 + size
    return doc, blob


def save(path, doc, blob):
    js = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    js += b" " * (-len(js) % 4)
    blob = bytes(blob) + b"\0" * (-len(blob) % 4)
    out = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(blob))
    out += struct.pack("<II", len(js), 0x4E4F534A) + js + struct.pack("<II", len(blob), 0x004E4942) + blob
    open(path, "wb").write(out)


def quat_matrix(q):
    x, y, z, w = q
    return [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
            [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
            [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]


def mul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


def local(node):
    r = quat_matrix(node.get("rotation", [0, 0, 0, 1]))
    s = node.get("scale", [1, 1, 1])
    m = [[r[i][j] * s[j] for j in range(3)] for i in range(3)]       # rotation times scale
    return m, node.get("translation", [0, 0, 0])


def main(argv):
    keep = "--keep-offset" in argv
    args = [a for a in argv if not a.startswith("--")]
    if len(args) != 2:
        raise SystemExit(__doc__)
    doc, blob = load(args[0])
    if doc.get("skins") or doc.get("animations"):
        raise SystemExit("%s: has a skin or animations: this tool is for static pieces" % args[0])
    nodes = doc["nodes"]
    parent = {}
    for i, n in enumerate(nodes):
        for c in n.get("children", []): parent[c] = i
    users = {}
    for i, n in enumerate(nodes):
        if "mesh" in n: users.setdefault(n["mesh"], []).append(i)
    if any(len(v) > 1 for v in users.values()):
        raise SystemExit("%s: a mesh is shared by two nodes: this tool cannot bake it" % args[0])
    acc, views = doc["accessors"], doc["bufferViews"]
    lo, hi = [1e30] * 3, [-1e30] * 3
    for i, n in enumerate(nodes):
        if "mesh" not in n: continue
        chain, j = [], i
        while j is not None:
            chain.append(j); j = parent.get(j)
        m, t = [[1, 0, 0], [0, 1, 0], [0, 0, 1]], [0.0, 0.0, 0.0]
        for j in reversed(chain):                                      # root first
            lm, lt = local(nodes[j])
            t = [sum(m[r][c] * lt[c] for c in range(3)) + t[r] for r in range(3)]
            m = mul(m, lm)
        if not keep: t = [0.0, 0.0, 0.0]
        sc = math.sqrt(sum(m[r][0] ** 2 for r in range(3)))            # uniform scale assumed (FBX2glTF gives one)
        rot = [[m[r][c] / sc for c in range(3)] for r in range(3)]
        for prim in doc["meshes"][n["mesh"]]["primitives"]:
            for name, apply in (("POSITION", lambda v: [sum(m[r][c] * v[c] for c in range(3)) + t[r] for r in range(3)]),
                                ("NORMAL", lambda v: [sum(rot[r][c] * v[c] for c in range(3)) for r in range(3)])):
                if name not in prim["attributes"]: continue
                a = acc[prim["attributes"][name]]
                if a["componentType"] != FLOAT or a["type"] != VEC3: raise SystemExit("%s: %s is not float3" % (args[0], name))
                bv = views[a["bufferView"]]
                base, stride = bv.get("byteOffset", 0) + a.get("byteOffset", 0), bv.get("byteStride", 12)
                amin, amax = [1e30] * 3, [-1e30] * 3
                for k in range(a["count"]):
                    o = base + k * stride
                    v = apply(struct.unpack_from("<3f", blob, o))
                    struct.pack_into("<3f", blob, o, *v)
                    for c in range(3): amin[c] = min(amin[c], v[c]); amax[c] = max(amax[c], v[c])
                if name == "POSITION":
                    a["min"], a["max"] = amin, amax
                    for c in range(3): lo[c] = min(lo[c], amin[c]); hi[c] = max(hi[c], amax[c])
                else:
                    a.pop("min", None); a.pop("max", None)
        n["translation"], n["rotation"], n["scale"] = [0.0, 0.0, 0.0], [0.0, 0.0, 0.0, 1.0], [1.0, 1.0, 1.0]
    for n in nodes:                                                    # the parents above the mesh nodes carry nothing now
        if "mesh" not in n and "children" in n: n["translation"], n["rotation"], n["scale"] = [0.0, 0.0, 0.0], [0.0, 0.0, 0.0, 1.0], [1.0, 1.0, 1.0]
    save(args[1], doc, blob)
    print("%s: %.2f x %.2f x %.2f m (x, y up, z), lowest point y %.2f" % (args[1], hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2], lo[1]))


if __name__ == "__main__":
    main(sys.argv[1:])
