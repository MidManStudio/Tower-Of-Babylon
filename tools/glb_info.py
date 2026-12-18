#!/usr/bin/env python3
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/models.md, section "tools/glb_info.py"
# ============================================================================
"""What is in a .glb (gun, arms, prop or character), in plain numbers: triangles, the size in the file's own units with every node's transform applied, joints, animation clips, materials,
textures and the node names. Standard library only, so it runs in Termux.

    python3 tools/glb_info.py assets/models/guns/ak47.glb [more.glb ...]

Exit status 1 if a file is not a readable .glb, else 0. (tools/glb_check.py is the checker for character exports; this one only reports.)"""
import json
import struct
import sys


def load_glb(data):
    """Returns the glTF JSON of a binary glTF. Raises ValueError with a sentence on anything that is not one."""
    if len(data) < 20 or data[:4] != b"glTF":
        raise ValueError("not a binary glTF (.glb) file")
    version, length = struct.unpack_from("<II", data, 4)
    if version != 2:
        raise ValueError("glTF version %d (2 expected)" % version)
    pos = 12
    while pos + 8 <= len(data) and pos + 8 <= length:
        size, kind = struct.unpack_from("<II", data, pos)
        body = data[pos + 8:pos + 8 + size]
        if len(body) < size:
            raise ValueError("the file is cut short")
        if kind == 0x4E4F534A:
            return json.loads(body.decode("utf-8"))
        pos += 8 + size
    raise ValueError("no JSON chunk")


def _mat(rotation, translation, scale):
    x, y, z, w = rotation
    r = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    return [[r[i][0] * scale[0], r[i][1] * scale[1], r[i][2] * scale[2], translation[i]] for i in range(3)]


def _mul(a, b):
    a = a + [[0, 0, 0, 1]]
    b = b + [[0, 0, 0, 1]]
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(3)]


def world_matrix(doc, index, parent):
    node = doc["nodes"][index]
    if "matrix" in node:
        m = node["matrix"]
        local = [[m[0 + r], m[4 + r], m[8 + r], m[12 + r]] for r in range(3)]
    else:
        local = _mat(node.get("rotation", [0, 0, 0, 1]), node.get("translation", [0, 0, 0]), node.get("scale", [1, 1, 1]))
    return _mul(world_matrix(doc, parent[index], parent), local) if index in parent else local


def summarize(doc):
    """A dict of what the file holds. `size` and `min` / `max` are the meshes' bounding box with every node's transform applied (the file's own units; the box of the vertices' accessors
    min / max, so exact for boxes and a good bound for anything else)."""
    acc = doc.get("accessors", [])
    meshes = doc.get("meshes", [])
    tris = 0
    for m in meshes:
        for p in m["primitives"]:
            tris += acc[p["indices"]]["count"] // 3 if "indices" in p else acc[p["attributes"]["POSITION"]]["count"] // 3
    parent = {}
    for i, n in enumerate(doc.get("nodes", [])):
        for c in n.get("children", []):
            parent[c] = i
    lo, hi = [1e30] * 3, [-1e30] * 3
    for i, n in enumerate(doc.get("nodes", [])):
        if "mesh" not in n:
            continue
        w = world_matrix(doc, i, parent)
        for p in meshes[n["mesh"]]["primitives"]:
            a = acc[p["attributes"]["POSITION"]]
            if "min" not in a or "max" not in a:
                continue
            for cx in (a["min"][0], a["max"][0]):
                for cy in (a["min"][1], a["max"][1]):
                    for cz in (a["min"][2], a["max"][2]):
                        v = [sum(w[r][k] * c for k, c in enumerate((cx, cy, cz))) + w[r][3] for r in range(3)]
                        for r in range(3):
                            lo[r], hi[r] = min(lo[r], v[r]), max(hi[r], v[r])
    attrs = sorted({k for m in meshes for p in m["primitives"] for k in p["attributes"]})
    return {
        "triangles": tris, "meshes": len(meshes), "min": lo, "max": hi, "size": [hi[r] - lo[r] for r in range(3)],
        "joints": [len(s["joints"]) for s in doc.get("skins", [])],
        "clips": [a.get("name", "?") for a in doc.get("animations", [])],
        "materials": [(m.get("name", "?"), m.get("pbrMetallicRoughness", {}).get("baseColorTexture") is not None) for m in doc.get("materials", [])],
        "images": len(doc.get("images", [])), "attributes": attrs, "nodes": [n.get("name", "?") for n in doc.get("nodes", [])],
        "has_uv": "TEXCOORD_0" in attrs,
    }


def main(argv):
    bad = 0
    for path in argv:
        try:
            with open(path, "rb") as f:
                s = summarize(load_glb(f.read()))
        except (OSError, ValueError, KeyError, json.JSONDecodeError) as e:
            print("%s: cannot read: %s" % (path, e))
            bad = 1
            continue
        print("%s" % path)
        print("  %d triangles in %d meshes; size %.3f x %.3f x %.3f (x, y, z) in the file's units" % (s["triangles"], s["meshes"], s["size"][0], s["size"][1], s["size"][2]))
        print("  skins (joints): %s; %d clips%s" % (s["joints"] or "none", len(s["clips"]), (": " + ", ".join(s["clips"])) if s["clips"] else ""))
        print("  materials: %s; %d images; %s" % (", ".join("%s%s" % (n, " (textured)" if t else "") for n, t in s["materials"]) or "none", s["images"], "has UVs" if s["has_uv"] else "no UVs (flat colours)"))
        print("  nodes: %s" % ", ".join(s["nodes"][:12]) + (" ... (%d)" % len(s["nodes"]) if len(s["nodes"]) > 12 else ""))
    return bad


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
