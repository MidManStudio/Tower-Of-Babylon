#!/usr/bin/env python3
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/models.md, section "tools/glb_check.py"
# ============================================================================
"""Checks a character .glb exported from Blockbench against the rules in docs/models.md. Standard library only, so it runs in Termux.

    python3 tools/glb_check.py steve.glb [brou.glb ...]

Prints PASS / WARN / FAIL lines and the size of the character (in metres, and in Blockbench units at the default export scale of 16). Exit status 1 if any file has a
FAIL, 0 otherwise (warnings do not fail)."""
import json
import math
import struct
import sys

CLIPS = ["idle", "walk", "run", "slide", "downed", "punch_l", "punch_r", "swing"]   # the animations the game plays (docs/models.md)
HANDS = ["hand_r", "hand_l"]                                                          # bones a weapon is attached to
TRIS_WARN, TRIS_FAIL = 3000, 5000
JOINTS_WARN, JOINTS_FAIL = 24, 40
TEXTURE_WARN = 512
BB_UNITS_PER_METRE = 16.0                                                             # Blockbench's default Model Export Scale


def load_glb(data):
    """Returns (json, bin or None). Raises ValueError with a sentence on anything that is not a GLB."""
    if len(data) < 20 or data[:4] != b"glTF":
        raise ValueError("not a binary glTF (.glb) file: export with encoding 'glTF Binary'")
    version, length = struct.unpack_from("<II", data, 4)
    if version != 2:
        raise ValueError("glTF version %d (2 expected)" % version)
    pos, doc, binary = 12, None, None
    while pos + 8 <= len(data) and pos + 8 <= length:
        size, kind = struct.unpack_from("<II", data, pos)
        body = data[pos + 8:pos + 8 + size]
        if len(body) < size:
            raise ValueError("the file is cut short")
        if kind == 0x4E4F534A:
            doc = json.loads(body.decode("utf-8"))
        elif kind == 0x004E4942 and binary is None:
            binary = body
        pos += 8 + size + (-size % 4)
    if doc is None:
        raise ValueError("no JSON chunk")
    return doc, binary


def mat_identity():
    return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]


def mat_mul(a, b):  # column-major 4x4: a * b
    return [sum(a[k * 4 + r] * b[c * 4 + k] for k in range(4)) for c in range(4) for r in range(4)]


def node_matrix(n):
    if "matrix" in n:
        return list(n["matrix"])
    t = n.get("translation", [0, 0, 0]); q = n.get("rotation", [0, 0, 0, 1]); s = n.get("scale", [1, 1, 1])
    x, y, z, w = q
    r = [1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 0,
         2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 0,
         2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y), 0,
         0, 0, 0, 1]
    for c in range(3):
        for rr in range(3):
            r[c * 4 + rr] *= s[c]
    r[12], r[13], r[14] = t
    return r


def transform(m, p):
    return [m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13], m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]]


def analyse(doc, binary):
    """Everything the checks need, as a plain dict."""
    nodes, meshes, acc = doc.get("nodes", []), doc.get("meshes", []), doc.get("accessors", [])
    skins = doc.get("skins", [])
    parent = {}
    for i, n in enumerate(nodes):
        for c in n.get("children", []):
            parent[c] = i

    def world(i):
        m, seen = node_matrix(nodes[i]), 0
        while i in parent and seen < 64:
            i = parent[i]; m = mat_mul(node_matrix(nodes[i]), m); seen += 1
        return m

    skinned_nodes = {i for i, n in enumerate(nodes) if "skin" in n}
    lo, hi, tris, prims = [math.inf] * 3, [-math.inf] * 3, 0, 0
    for i, n in enumerate(nodes):
        if "mesh" not in n or n["mesh"] >= len(meshes):
            continue
        m = mat_identity() if i in skinned_nodes else world(i)            # a skinned mesh's own node transform is ignored by glTF
        for p in meshes[n["mesh"]].get("primitives", []):
            if p.get("mode", 4) != 4:
                continue
            pos = p.get("attributes", {}).get("POSITION")
            if pos is None or pos >= len(acc):
                continue
            a = acc[pos]
            prims += 1
            if "min" in a and "max" in a:
                for cx in (a["min"][0], a["max"][0]):
                    for cy in (a["min"][1], a["max"][1]):
                        for cz in (a["min"][2], a["max"][2]):
                            q = transform(m, [cx, cy, cz])
                            lo = [min(lo[k], q[k]) for k in range(3)]; hi = [max(hi[k], q[k]) for k in range(3)]
            idx = p.get("indices")
            tris += (acc[idx]["count"] if idx is not None and idx < len(acc) else a.get("count", 0)) // 3
    joint_names = []
    for sk in skins:
        for j in sk.get("joints", []):
            joint_names.append(nodes[j].get("name", "") if j < len(nodes) else "")
    clips = {}
    for an in doc.get("animations", []):
        length = 0.0
        for s in an.get("samplers", []):
            inp = s.get("input")
            if inp is not None and inp < len(acc) and "max" in acc[inp]:
                length = max(length, float(acc[inp]["max"][0]))
        clips[an.get("name", "")] = length
    textures = []
    for img in doc.get("images", []):
        bv = img.get("bufferView")
        if bv is not None and binary is not None and bv < len(doc.get("bufferViews", [])):
            v = doc["bufferViews"][bv]
            off = v.get("byteOffset", 0)
            head = binary[off:off + 24]
            if head[:8] == b"\x89PNG\r\n\x1a\n" and len(head) >= 24:
                textures.append(struct.unpack(">II", head[16:24]))
                continue
        textures.append(None)
    return {"tris": tris, "prims": prims, "skins": len(skins), "joints": joint_names, "clips": clips, "textures": textures,
            "lo": lo if prims else None, "hi": hi if prims else None, "meshes": len(meshes)}


def check(data, name="model"):
    """Returns a list of (level, message) with level PASS, WARN or FAIL, and the info dict (None when the file could not be read)."""
    out = []

    def add(level, msg):
        out.append((level, msg))
    try:
        doc, binary = load_glb(data)
        info = analyse(doc, binary)
    except (ValueError, KeyError, IndexError, TypeError, json.JSONDecodeError, UnicodeDecodeError, struct.error) as e:
        add("FAIL", "%s: cannot read it (%s)" % (name, e))
        return out, None
    if info["prims"] == 0:
        add("FAIL", "no triangle mesh in the file")
    else:
        t = info["tris"]
        add("FAIL" if t > TRIS_FAIL else "WARN" if t > TRIS_WARN else "PASS", "%d triangles (aim for %d or fewer; %d is too many for four players on the A13)" % (t, TRIS_WARN, TRIS_FAIL))
        lo, hi = info["lo"], info["hi"]
        h = hi[1] - lo[1]
        add("PASS", "size %.3f m tall x %.3f wide x %.3f deep = %.1f x %.1f x %.1f Blockbench units at export scale %d (game scale is set in characters.mdix)"
            % (h, hi[0] - lo[0], hi[2] - lo[2], h * BB_UNITS_PER_METRE, (hi[0] - lo[0]) * BB_UNITS_PER_METRE, (hi[2] - lo[2]) * BB_UNITS_PER_METRE, int(BB_UNITS_PER_METRE)))
        add("PASS" if abs(lo[1]) <= 0.02 * max(h, 0.001) + 0.005 else "WARN", "feet at y = %.3f (they should stand on y = 0: move the model's origin to the floor)" % lo[1])
        cx, cz = (lo[0] + hi[0]) / 2, (lo[2] + hi[2]) / 2
        add("PASS" if abs(cx) <= 0.15 * max(h, 0.001) and abs(cz) <= 0.15 * max(h, 0.001) else "WARN", "centre at x = %.3f, z = %.3f (it should stand on the origin)" % (cx, cz))
    if info["skins"] == 0:
        add("FAIL", "no skeleton (skin): raylib cannot animate it. Export with 'Export Groups As Armature' on (or use Blockbench 5's Armature)")
    else:
        if info["skins"] > 1:
            add("WARN", "%d skins: raylib uses only one per model" % info["skins"])
        j = len(info["joints"])
        add("FAIL" if j > JOINTS_FAIL else "WARN" if j > JOINTS_WARN else "PASS", "%d bones (aim for %d or fewer)" % (j, JOINTS_WARN))
        for hand in HANDS:
            add("PASS" if hand in info["joints"] else "FAIL", "bone '%s' %s" % (hand, "is there (a weapon attaches to it)" if hand in info["joints"] else "is missing: name the hand bones hand_r and hand_l"))
    missing = [c for c in CLIPS if c not in info["clips"]]
    extra = [c for c in info["clips"] if c not in CLIPS]
    if not info["clips"]:
        add("WARN", "no animations (the game would show it in its rest pose): expected %s" % ", ".join(CLIPS))
    else:
        add("PASS" if not missing else "WARN", "animations: %s%s" % (", ".join(sorted(c for c in info["clips"] if c in CLIPS)) or "none of the expected names", "" if not missing else " (missing: %s; the game falls back to idle)" % ", ".join(missing)))
        if extra:
            add("WARN", "animations the game does not know (it ignores them): %s" % ", ".join(extra))
        for c, length in sorted(info["clips"].items()):
            if length > 1.5:
                add("WARN", "animation '%s' is %.2f s long (under a second or so is plenty)" % (c, length))
    if not info["textures"]:
        add("WARN", "no texture (embedded). Export with 'Embed Textures' on")
    for t in info["textures"]:
        if t is None:
            add("WARN", "a texture whose size could not be read (not an embedded PNG)")
        else:
            add("WARN" if max(t) > TEXTURE_WARN else "PASS", "texture %dx%d (aim for %d or smaller, flat colours)" % (t[0], t[1], TEXTURE_WARN))
    return out, info


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    status = 0
    for path in argv[1:]:
        try:
            with open(path, "rb") as f:
                data = f.read()
        except OSError as e:
            print("== %s\nFAIL  cannot open it (%s)" % (path, e))
            status = 1
            continue
        print("== %s" % path)
        results, _ = check(data, path)
        for level, msg in results:
            print("%s  %s" % (level, msg))
        if any(level == "FAIL" for level, _ in results):
            status = 1
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv))
