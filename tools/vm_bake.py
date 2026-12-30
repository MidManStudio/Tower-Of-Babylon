#!/usr/bin/env python3
# Brought to u by MidManStudio
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/weapons.md, section "tools/vm_bake.py"
# ============================================================================
# Bakes the first person models into src/weapons/vm_data.h: the arms rig (assets/models/arms/arms_rig.glb: skin, normals, and
# its animation clips frame by frame as a shoulder position and one rotation per bone) and the two guns (assets/models/guns).
# The models are used as they were made (docs/art_direction.md): their own colours, normals and geometry. The arms' texture is
# the pack's own assets/models/arms/arms_01.png, loaded by the game as it is. Standard library only (Termux).
#   python3 tools/vm_bake.py           write src/weapons/vm_data.h
#   python3 tools/vm_bake.py --check   fail when the file on disk is not what the models bake to
import json, math, os, struct, sys, zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
OUT = os.path.join(ROOT, "src/weapons/vm_data.h")

# ---- the guns: how each file maps into "gun space" (x right, y up, z forward to the muzzle, origin in the middle of the grip, metres)
# forward: the file's axis the muzzle points along. grip / muzzle / hand / mag / sight are points in the file's own units (x, y).
# split: a mesh of its own for the moving part: a node's name (the AK's magazine), or "slide" (the pieces wholly above slide_above).
GUNS = [
    dict(name="AK", file="assets/models/guns/ak47.glb", forward=+1, scale=0.095, grip=(-1.90, -0.15), muzzle=(4.72, 0.93),
         hand=(1.55, 0.72), mag=(0.15, 0.05), sight=(4.42, 1.45), split="AKMag", part="MAG"),
    dict(name="DEAGLE", file="assets/models/guns/deagle.glb", forward=-1, scale=0.031, grip=(2.75, -0.90), muzzle=(-4.90, 2.05),
         hand=(2.75, -1.60), mag=(2.90, -2.60), sight=(-4.45, 2.80), split="slide", slide_above=0.98, part="SLIDE"),
]

# ---- the clips taken from the rig, and how many frames a second of each is kept (the game blends between frames)
CLIPS = [("GUARD_IDLE", "guard_idle", 15), ("GUARD_DRAW", "guard_draw", 30), ("JAB_R", "jab.R", 30), ("JAB_L", "jab.L", 30),
         ("KNIFE_IDLE", "knife_idle", 15), ("KNIFE_DRAW", "knife_draw", 30), ("SLASH", "knife_hit_01", 30), ("STAB", "knife_hit_02", 30),
         ("FINGER_GUN", "finger_gun_idle", 2)]
FINGERS = ["palm.01", "f_index.01", "f_index.02", "f_index.03", "thumb.01", "thumb.02", "thumb.03", "palm.02", "f_middle.01", "f_middle.02",
           "f_middle.03", "palm.03", "f_ring.01", "f_ring.02", "f_ring.03", "palm.04", "f_pinky.01", "f_pinky.02", "f_pinky.03"]

# ---------------------------------------------------------------- glTF
FMT = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4)}
COUNT = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


class Glb:
    def __init__(self, path):
        b = open(path, "rb").read()
        if b[:4] != b"glTF":
            raise SystemExit("%s: not a .glb" % path)
        n = struct.unpack("<I", b[12:16])[0]
        self.j = json.loads(b[20:20 + n])
        self.bin = b[28 + n:]
        self.nodes = self.j["nodes"]
        self.parent = {c: i for i, node in enumerate(self.nodes) for c in node.get("children", [])}

    def acc(self, i):
        a = self.j["accessors"][i]
        bv = self.j["bufferViews"][a["bufferView"]]
        c, size = FMT[a["componentType"]]
        n = COUNT[a["type"]]
        off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        stride = bv.get("byteStride", size * n)
        return [struct.unpack_from("<" + c * n, self.bin, off + k * stride) for k in range(a["count"])]

    def glob(self, i, pose=None):
        node = self.nodes[i]
        if pose and i in pose:
            node = dict(node)
            node.update(pose[i])
        m = local(node)
        return mul(self.glob(self.parent[i], pose), m) if i in self.parent else m

    def sample(self, clip, frac):
        found = [a for a in self.j["animations"] if a["name"] == clip]
        if not found:
            raise SystemExit("the rig has no clip %r" % clip)
        an, pose = found[0], {}
        for ch in an["channels"]:
            s = an["samplers"][ch["sampler"]]
            t = [v[0] for v in self.acc(s["input"])]
            out = self.acc(s["output"])
            at = t[0] + (t[-1] - t[0]) * frac
            k = max([q for q in range(len(t)) if t[q] <= at + 1e-6] or [0])
            k2 = min(k + 1, len(t) - 1)
            u = 0.0 if k2 == k else (at - t[k]) / (t[k2] - t[k])
            a, c = out[k], out[k2]
            path = ch["target"]["path"]
            if path == "rotation" and sum(x * y for x, y in zip(a, c)) < 0:
                c = [-x for x in c]
            v = [x + (y - x) * u for x, y in zip(a, c)]
            if path == "rotation":
                v = unit(v)
            pose.setdefault(ch["target"]["node"], {})[path] = v
        return pose


def qmat(q):
    x, y, z, w = q
    return [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
            [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
            [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]


def local(n):
    if "matrix" in n:
        m = n["matrix"]
        return [[m[0], m[4], m[8], m[12]], [m[1], m[5], m[9], m[13]], [m[2], m[6], m[10], m[14]], [0, 0, 0, 1]]
    r = qmat(n.get("rotation", [0, 0, 0, 1]))
    s = n.get("scale", [1, 1, 1])
    t = n.get("translation", [0, 0, 0])
    return [[r[i][c] * s[c] for c in range(3)] + [t[i]] for i in range(3)] + [[0, 0, 0, 1]]


def mul(a, b):
    return [[sum(a[r][k] * b[k][c] for k in range(len(b))) for c in range(len(b[0]))] for r in range(len(a))]


def xf(m, p):
    return tuple(m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + m[r][3] for r in range(3))


def unit(v):
    l = math.sqrt(sum(x * x for x in v)) or 1.0
    return [x / l for x in v]


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def rotation(m):
    """The 3x3 rotation of a 4x4 with any scale taken out."""
    cols = [unit([m[r][c] for r in range(3)]) for c in range(3)]
    return [[cols[c][r] for c in range(3)] for r in range(3)]


def transpose(m):
    return [list(r) for r in zip(*m)]


def quat(m):
    t = m[0][0] + m[1][1] + m[2][2]
    if t > 0:
        s = math.sqrt(t + 1.0) * 2
        q = ((m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, s / 4)
    elif m[0][0] > m[1][1] and m[0][0] > m[2][2]:
        s = math.sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2
        q = (s / 4, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s)
    elif m[1][1] > m[2][2]:
        s = math.sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2
        q = ((m[0][1] + m[1][0]) / s, s / 4, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s)
    else:
        s = math.sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2
        q = ((m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, s / 4, (m[1][0] - m[0][1]) / s)
    q = unit(q)
    return q if q[3] >= 0 else [-x for x in q]


# ---------------------------------------------------------------- PNG (8 or 16 bit RGB or RGBA, not interlaced)
def png_rgb(data):
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit("the arms texture is not a PNG")
    pos, idat, w = 8, b"", 0
    while pos < len(data):
        n = struct.unpack(">I", data[pos:pos + 4])[0]
        kind, body = data[pos + 4:pos + 8], data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth not in (8, 16) or ctype not in (2, 6) or interlace:
                raise SystemExit("the arms texture must be 8 or 16 bit RGB or RGBA, not interlaced")
            wide = depth // 8                                  # bytes per sample: of 16 bits the high byte is kept
            bpp = (3 if ctype == 2 else 4) * wide
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    raw, stride = zlib.decompress(idat), w * bpp
    prev, rows, i = bytearray(stride), [], 0
    for _ in range(h):
        f, line = raw[i], bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + ((a + b) >> 1)) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else (b if pb <= pc else c))) & 255
        rows.append([(line[x], line[x + wide], line[x + 2 * wide]) for x in range(0, stride, bpp)])
        prev = line
    return w, h, rows


def srgb(c):
    """A glTF colour factor (linear light) as the screen colour it is meant to look like."""
    out = []
    for v in c[:3]:
        v = max(0.0, min(1.0, v))
        out.append(int(round((12.92 * v if v <= 0.0031308 else 1.055 * v ** (1 / 2.4) - 0.055) * 255)))
    return tuple(out)


def snorm8(v):
    return max(-127, min(127, int(round(v * 127))))


# ---------------------------------------------------------------- arms
def bake_arms():
    g = Glb(os.path.join(ROOT, "assets/models/arms/arms_rig.glb"))
    joints = g.j["skins"][0]["joints"]
    node_of = {g.nodes[i]["name"]: i for i in joints}
    bind = {name: g.glob(i) for name, i in node_of.items()}
    at = lambda m: tuple(m[r][3] for r in range(3))
    sides = []
    for s in ("R", "L"):
        bones = ["upper_arm." + s, "forearm." + s, "hand." + s] + [f + "." + s for f in FINGERS]
        parents = [-1, 0, 1]
        for f in FINGERS:
            parents.append(bones.index(g.nodes[g.parent[node_of[f + "." + s]]]["name"]))
        p = lambda b: at(bind[b])
        sides.append(dict(s=s, bones=bones, parents=parents, pos=[p(b) for b in bones],
                          finger=unit(sub(p("f_middle.01." + s), p("hand." + s))),
                          across=unit(sub(p("f_pinky.01." + s), p("f_index.01." + s)))))

    prim = g.j["meshes"][0]["primitives"][0]
    a = prim["attributes"]
    pos, nrm, uv = g.acc(a["POSITION"]), g.acc(a["NORMAL"]), g.acc(a["TEXCOORD_0"])
    jj, ww = g.acc(a["JOINTS_0"]), g.acc(a["WEIGHTS_0"])
    idx = [v[0] for v in g.acc(prim["indices"])]
    verts = []
    for p, n, t, j4, w4 in zip(pos, nrm, uv, jj, ww):
        side = 0 if p[0] < 0 else 1                        # the rig looks along +Z, so its right arm is at -x
        sd = sides[side]
        weights = {}
        for j, w in zip(j4, w4):
            if w <= 0:
                continue
            name = g.nodes[joints[j]]["name"]
            local_i = sd["bones"].index(name) if name in sd["bones"] else 0      # shoulder and root move with the upper arm
            weights[local_i] = weights.get(local_i, 0.0) + w
        top = sorted(weights.items(), key=lambda kv: (-kv[1], kv[0]))[:4]
        total = sum(w for _, w in top)
        ws = [int(round(w / total * 255)) for _, w in top]
        ws[0] += 255 - sum(ws)
        js = [b for b, _ in top]
        verts.append(dict(p=p, n=unit(n), uv=(int(round((t[0] % 1.0) * 65535)), int(round((t[1] % 1.0) * 65535))),
                          j=js + [0] * (4 - len(js)), w=ws + [0] * (4 - len(ws)), side=side))
    tris = [tuple(idx[k:k + 3]) for k in range(0, len(idx), 3)]
    tris.sort(key=lambda t: verts[t[0]]["side"])           # the right arm's triangles, then the left's (stable)

    # The clips. A frame is, for each arm, where the upper arm starts (rig space) and one rotation per bone: the upper arm's
    # turn away from the bind pose, then every other bone's relative to its parent (what forward kinematics chains).
    clips = []
    for name, clip, fps in CLIPS:
        an = [x for x in g.j["animations"] if x["name"] == clip]
        if not an:
            raise SystemExit("the rig has no clip %r" % clip)
        seconds = max(v[0] for sm in an[0]["samplers"] for v in g.acc(sm["input"]))
        count = max(2, int(round(seconds * fps)) + 1)
        frames = []
        for k in range(count):
            posed = g.sample(clip, k / (count - 1))
            row = []
            for sd in sides:
                world = {}
                turn = []
                for b in sd["bones"]:
                    world[b] = g.glob(node_of[b], posed)
                    turn.append(mul(rotation(world[b]), transpose(rotation(bind[b]))))
                q = [quat(turn[0])] + [quat(mul(transpose(turn[sd["parents"][i]]), turn[i])) for i in range(1, len(sd["bones"]))]
                row.append(dict(shoulder=at(world[sd["bones"][0]]), q=q, hand=at(world[sd["bones"][2]])))
            frames.append(row)
        clips.append(dict(name=name, seconds=seconds, frames=frames))

    img = os.path.join(ROOT, "assets/models/arms/arms_01.png")
    w, h, rows_ = png_rgb(open(img, "rb").read())
    n = w * h
    mean = tuple((sum(p[c] for r in rows_ for p in r) + n // 2) // n for c in range(3))
    finger_bones = [[sides[0]["bones"].index("%s.%02d.R" % (nm, j)) for j in (1, 2, 3)] for nm in ("thumb", "f_index", "f_middle", "f_ring", "f_pinky")]
    return dict(sides=sides, verts=verts, tris=tris, clips=clips, fingers=finger_bones, mean=mean)


# ---------------------------------------------------------------- guns
def gun_tris(g):
    out = []

    def walk(i, m):
        n = g.nodes[i]
        m2 = mul(m, local(n))
        if "mesh" in n:
            normal_m = rotation(m2)
            for pr in g.j["meshes"][n["mesh"]]["primitives"]:
                pos = [xf(m2, p) for p in g.acc(pr["attributes"]["POSITION"])]
                nrm = [unit([sum(normal_m[r][c] * p[c] for c in range(3)) for r in range(3)]) for p in g.acc(pr["attributes"]["NORMAL"])]
                idx = [v[0] for v in g.acc(pr["indices"])]
                pbr = g.j["materials"][pr["material"]].get("pbrMetallicRoughness", {})
                material = srgb(pbr.get("baseColorFactor", [1, 1, 1, 1])) + (int(round(pbr.get("metallicFactor", 1.0) * 255)), int(round(pbr.get("roughnessFactor", 1.0) * 255)))
                for k in range(0, len(idx), 3):
                    out.append((n.get("name"), material, [pos[idx[k + c]] for c in range(3)], [nrm[idx[k + c]] for c in range(3)]))
        for c in n.get("children", []):
            walk(c, m2)

    identity = [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]]
    for r in g.j["scenes"][0]["nodes"]:
        walk(r, identity)
    return out


def pieces(tris):
    """Which connected piece (by shared corners) each triangle belongs to."""
    parent = {}

    def root(x):
        while parent.setdefault(x, x) != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    keys = [[tuple(round(c, 3) for c in p) for p in t[2]] for t in tris]
    for k in keys:
        parent[root(k[0])] = root(k[1])
        parent[root(k[1])] = root(k[2])
    return [root(k[0]) for k in keys]


def bake_guns():
    colours, meshes, points = [], [], []
    for spec in GUNS:
        g = Glb(os.path.join(ROOT, spec["file"]))
        s, f, (gx, gy) = spec["scale"], spec["forward"], spec["grip"]
        to = lambda x, y, z: (z * f * s, (y - gy) * s, (x - gx) * f * s)       # right = forward x up
        turn = lambda n: (n[2] * f, n[1], n[0] * f)
        tris = gun_tris(g)
        if spec["split"] == "slide":
            piece = pieces(tris)
            low = {}
            for t, k in zip(tris, piece):
                low[k] = min(low.get(k, 1e9), min(p[1] for p in t[2]))
            moving = [low[k] >= spec["slide_above"] for k in piece]
        else:
            moving = [t[0] == spec["split"] for t in tris]
        groups = [[], []]
        for (node, col, pts, nrm), m in zip(tris, moving):
            if col not in colours:
                colours.append(col)
            corner = []
            for p, n in zip(pts, nrm):
                q = to(*p)
                nn = turn(n)
                corner.append((int(round(q[0] * 10000)), int(round(q[1] * 10000)), int(round(q[2] * 10000)), snorm8(nn[0]), snorm8(nn[1]), snorm8(nn[2])))
            groups[1 if m else 0].append((corner, colours.index(col)))
        for part, group in enumerate(groups):
            if not group:
                raise SystemExit("%s: nothing in its %s mesh" % (spec["file"], spec["part"] if part else "body"))
            index, verts, faces = {}, [], []
            for corner, c in group:
                ids = []
                for v in corner:
                    if v not in index:
                        index[v] = len(verts)
                        verts.append(v)
                    ids.append(index[v])
                faces.append((ids[0], ids[1], ids[2], c))
            meshes.append(dict(name=spec["name"] + ("_" + spec["part"] if part else ""), verts=verts, faces=faces))
        pt = lambda xy: to(xy[0], xy[1], 0.0)
        points.append(dict(name=spec["name"], muzzle=pt(spec["muzzle"]), hand=pt(spec["hand"]), mag=pt(spec["mag"]), sight=pt(spec["sight"])))
    return colours, meshes, points


# ---------------------------------------------------------------- the header
def rows(items, per=12, indent="    "):
    return "\n".join(indent + " ".join(x + "," for x in items[i:i + per]) for i in range(0, len(items), per))


def f3(v):
    return "{ %.6ff, %.6ff, %.6ff }" % tuple(v)


def render():
    arms = bake_arms()
    colours, meshes, points = bake_guns()
    o = []
    w = o.append
    w("// Brought to u by MidManStudio")
    w("// Written by tools/vm_bake.py from the models in assets/models. Do not edit: change the tool or the model and run it again.")
    w("#ifndef VM_DATA_H")
    w("#define VM_DATA_H")
    w("")
    w("#include <stdint.h>")
    w("")
    bones = len(arms["sides"][0]["bones"])
    w("#define VM_ARM_BONES %d            // per arm: upper arm, forearm, hand, then the hand's own bones, parents first" % bones)
    w("#define VM_ARM_VERTS %d" % len(arms["verts"]))
    w("#define VM_ARM_TRIS %d" % len(arms["tris"]))
    w("#define VM_ARM_RIGHT_TRIS %d" % sum(1 for t in arms["tris"] if arms["verts"][t[0]]["side"] == 0))
    w("static const uint8_t VM_SKIN_MEAN[3] = { %d, %d, %d };      // the texture's average, for where there is no texture" % arms["mean"])
    w("")
    w("// position in 1/10000 m (bind pose), normal x 127, texture place x 65535, four bones and their weights (of 255)")
    w("typedef struct { int16_t x, y, z; int8_t nx, ny, nz; uint16_t u, v; uint8_t bone[4], weight[4], side; } VmArmVert;")
    w("typedef struct { int8_t parent[VM_ARM_BONES]; float pos[VM_ARM_BONES][3]; float finger[3], across[3]; } VmArmSide;")
    w("")
    w("static const VmArmSide VM_ARM_SIDE[2] = {")
    for sd in arms["sides"]:
        w("  { { %s }," % ", ".join(str(p) for p in sd["parents"]))
        w("    {")
        w(rows([f3(p) for p in sd["pos"]], 4, "      "))
        w("    }, %s, %s }," % (f3(sd["finger"]), f3(sd["across"])))
    w("};")
    w("")
    w("static const VmArmVert VM_ARM_VERT[VM_ARM_VERTS] = {")
    w(rows(["{%d,%d,%d,%d,%d,%d,%d,%d,{%s},{%s},%d}" % (round(v["p"][0] * 10000), round(v["p"][1] * 10000), round(v["p"][2] * 10000),
                                                       snorm8(v["n"][0]), snorm8(v["n"][1]), snorm8(v["n"][2]), v["uv"][0], v["uv"][1],
                                                       ",".join(map(str, v["j"])), ",".join(map(str, v["w"])), v["side"]) for v in arms["verts"]], 2))
    w("};")
    w("")
    w("static const uint16_t VM_ARM_TRI[VM_ARM_TRIS][3] = {")
    w(rows(["{%d,%d,%d}" % t for t in arms["tris"]], 8))
    w("};")
    w("// The bones of each finger, base to tip: thumb, index, middle, ring, little.")
    w("static const uint8_t VM_FINGER_BONE[5][3] = { %s };" % ", ".join("{%d,%d,%d}" % tuple(f) for f in arms["fingers"]))
    w("")
    w("// ---- the rig's clips: per frame and arm, the shoulder (upper arm joint, rig space, 1/10000 m) and the bones' turns x 32767 ----")
    w("typedef struct { int16_t shoulder[3]; int16_t q[VM_ARM_BONES][4]; } VmFrame;")
    for c in arms["clips"]:
        n = c["name"]
        w("static const VmFrame VM_FRAMES_%s[][2] = {" % n)
        for row in c["frames"]:
            cells = []
            for side in row:
                sh = ",".join(str(int(round(v * 10000))) for v in side["shoulder"])
                qs = ",".join("{%d,%d,%d,%d}" % tuple(int(round(v * 32767)) for v in q) for q in side["q"])
                cells.append("{{%s},{%s}}" % (sh, qs))
            w("    { %s }," % ", ".join(cells))
        w("};")
    for i, c in enumerate(arms["clips"]):
        w("#define VM_CLIP_%s %d" % (c["name"], i))
    w("#define VM_CLIP_COUNT %d" % len(arms["clips"]))
    w("typedef struct { const VmFrame (*frame)[2]; int frames; float seconds; } VmClipData;")
    w("static const VmClipData VM_CLIPS[VM_CLIP_COUNT] = {")
    for c in arms["clips"]:
        w("    { VM_FRAMES_%s, %d, %.6ff }," % (c["name"], len(c["frames"]), c["seconds"]))
    w("};")
    w("")
    w("// ---- guns, in gun space: x right, y up, z forward, origin in the middle of the grip, 1/10000 m; normals x 127 ----")
    for i, m in enumerate(meshes):
        w("#define VM_MESH_%s %d" % (m["name"], i))
    w("#define VM_MESH_COUNT %d" % len(meshes))
    for p in points:
        for key in ("muzzle", "hand", "mag", "sight"):
            w("#define VM_%s_%s_Y %.4ff" % (p["name"], key.upper(), p[key][1]))
            w("#define VM_%s_%s_Z %.4ff" % (p["name"], key.upper(), p[key][2]))
    w("")
    w("static const uint8_t VM_GUN_COLOUR[%d][5] = {      // the files' own materials: colour, then metallic and roughness of 255" % len(colours))
    w(rows(["{%d,%d,%d,%d,%d}" % c for c in colours], 8))
    w("};")
    w("typedef struct { int16_t x, y, z; int8_t nx, ny, nz; } VmGunVert;")
    for m in meshes:
        n = m["name"]
        w("static const VmGunVert VM_%s_VERT[%d] = {" % (n, len(m["verts"])))
        w(rows(["{%d,%d,%d,%d,%d,%d}" % v for v in m["verts"]], 5))
        w("};")
        w("static const uint16_t VM_%s_TRI[%d][4] = {   // three corners and a colour" % (n, len(m["faces"])))
        w(rows(["{%d,%d,%d,%d}" % f for f in m["faces"]], 6))
        w("};")
    w("#define VM_MESH_VERTS_MAX %d" % max(len(m["verts"]) for m in meshes))
    w("")
    w("typedef struct { const VmGunVert *vert; const uint16_t (*tri)[4]; int verts, tris; } VmGunMesh;")
    w("static const VmGunMesh VM_MESH[VM_MESH_COUNT] = {")
    for m in meshes:
        w("    { VM_%s_VERT, VM_%s_TRI, %d, %d }," % (m["name"], m["name"], len(m["verts"]), len(m["faces"])))
    w("};")
    w("")
    w("#endif")
    return "\n".join(o) + "\n"


def main(argv):
    text = render()
    if "--check" in argv:
        old = open(OUT).read() if os.path.exists(OUT) else ""
        if old != text:
            print("src/weapons/vm_data.h is not what the models bake to: run python3 tools/vm_bake.py")
            return 1
        print("src/weapons/vm_data.h is up to date")
        return 0
    open(OUT, "w").write(text)
    print("wrote %s (%d bytes)" % (os.path.relpath(OUT, ROOT), len(text)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
