#!/usr/bin/env python3
# Brought to u by MidManStudio
# ============================================================================
# NOTICE: Full documentation, design decisions, and fix history for this file
# live in docs/weapons.md, section "tools/vm_bake.py"
# ============================================================================
# Bakes the first person models into src/weapons/vm_data.h: the arms rig (assets/models/arms/arms_rig.glb: skin, the
# finger poses taken from some of its clips, and its texture shrunk to 128x128 with 64 colours) and the two guns
# (assets/models/guns/ak47.glb, deagle.glb). The game then needs no model loader. Standard library only (Termux).
#   python3 tools/vm_bake.py           write src/weapons/vm_data.h
#   python3 tools/vm_bake.py --check   fail when the file on disk is not what the models bake to
import json, math, os, struct, sys, zlib

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
OUT = os.path.join(ROOT, "src/weapons/vm_data.h")

# ---- the guns: how each file maps into "gun space" (x right, y up, z forward to the muzzle, origin in the middle of the grip, metres)
# forward: the file's axis the muzzle points along. grip / muzzle / hand / mag are points in the file's own units (x, y).
# back: how far behind the grip anything may reach (metres): the AK's stock would be a block against the lens, so it is flattened there.
GUNS = [
    dict(name="AK", file="assets/models/guns/ak47.glb", forward=+1, scale=0.105, grip=(-1.90, -0.15), muzzle=(4.72, 0.93),
         hand=(1.55, 0.72), mag=(0.15, 0.05), sight=1.45, back=0.052, split="AKMag",
         colours={"AKMagMat": (50, 52, 58), "AKBodyMetalMat": (84, 88, 98), "AKBodyWoodMat": (112, 72, 46)}),
    dict(name="DEAGLE", file="assets/models/guns/deagle.glb", forward=-1, scale=0.034, grip=(2.75, -0.90), muzzle=(-4.90, 2.05),
         hand=(2.75, -1.60), mag=(2.90, -2.60), sight=2.80, back=0.080, split=None,
         colours={"Deagle": (78, 82, 94)}),
]

# ---- the arms are posed by forward kinematics in the game, joint by joint. A finger joint's "curl" runs from 0 (the flat hand of the bind
# pose) to 1 (where this clip has it: a closed fist), so the only thing taken from the rig's animations is that fist.
FIST = ("guard_idle", 0.0)
FINGERS = ["palm.01", "f_index.01", "f_index.02", "f_index.03", "thumb.01", "thumb.02", "thumb.03", "palm.02", "f_middle.01", "f_middle.02",
           "f_middle.03", "palm.03", "f_ring.01", "f_ring.02", "f_ring.03", "palm.04", "f_pinky.01", "f_pinky.02", "f_pinky.03"]
TEX = 128
SLEEVE = 1.75      # a sleeve covers the arm from the shoulder to here (1 the elbow, 2 the wrist); triangles crossing it are cut
COLOURS = 64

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


def shrink(w, h, rows, size):
    k, out = w // size, []
    for y in range(size):
        for x in range(size):
            px = [rows[y * k + j][x * k + i] for j in range(k) for i in range(k)]
            out.append(tuple((sum(p[c] for p in px) + len(px) // 2) // len(px) for c in range(3)))
    return out


def median_cut(pixels, n):
    boxes = [list(pixels)]
    while len(boxes) < n:
        def spread(b):
            return max(((max(p[c] for p in b) - min(p[c] for p in b), c) for c in range(3)))
        best = max(range(len(boxes)), key=lambda i: (spread(boxes[i])[0] * len(boxes[i]), -i))
        if spread(boxes[best])[0] == 0:
            break
        c = spread(boxes[best])[1]
        b = sorted(boxes[best], key=lambda p: (p[c], p))
        boxes[best:best + 1] = [b[:len(b) // 2], b[len(b) // 2:]]
    pal = [tuple((sum(p[c] for p in b) + len(b) // 2) // len(b) for c in range(3)) for b in boxes]
    pal += [pal[-1]] * (n - len(pal))
    memo = {}
    idx = []
    for p in pixels:
        if p not in memo:
            memo[p] = min(range(n), key=lambda i: sum((p[c] - pal[i][c]) ** 2 for c in range(3)))
        idx.append(memo[p])
    return pal, idx


# ---------------------------------------------------------------- arms
def cut_sleeve(verts, tris):
    """Splits every triangle that crosses the end of the sleeve, so the cloth has a clean edge. Returns the triangles, which of
    them are under cloth, and the edges of the cut (a, b as the cloth's triangle runs them)."""
    made = {}

    def meet(a, b):
        key = (min(a, b), max(a, b))
        if key not in made:
            p, q = verts[key[0]], verts[key[1]]
            t = (SLEEVE - p["along"]) / (q["along"] - p["along"])
            weights = {}
            for v, k in ((p, 1.0 - t), (q, t)):
                for bone, w in zip(v["j"], v["w"]):
                    if w:
                        weights[bone] = weights.get(bone, 0.0) + w * k
            top = sorted(weights.items(), key=lambda kv: (-kv[1], kv[0]))[:4]
            total = sum(w for _, w in top)
            ws = [int(round(w / total * 255)) for _, w in top]
            ws[0] += 255 - sum(ws)
            js = [b for b, _ in top]
            made[key] = len(verts)
            verts.append(dict(p=tuple(x + (y - x) * t for x, y in zip(p["p"], q["p"])), uv=tuple(int(round(x + (y - x) * t)) for x, y in zip(p["uv"], q["uv"])),
                              j=js + [0] * (4 - len(js)), w=ws + [0] * (4 - len(ws)), side=p["side"], along=SLEEVE))
        return made[key]

    out, sleeve, cuff = [], [], []
    for tri in tris:
        ring = []                                   # the triangle's outline with the points where it crosses the cut put in
        for k in range(3):
            a, b = tri[k], tri[(k + 1) % 3]
            ring.append(a)
            if (verts[a]["along"] - SLEEVE) * (verts[b]["along"] - SLEEVE) < 0:
                ring.append(meet(a, b))
        for cloth in (True, False):
            poly = [i for i in ring if (verts[i]["along"] <= SLEEVE if cloth else verts[i]["along"] >= SLEEVE)]
            if len(poly) < 3 or all(verts[i]["along"] == SLEEVE for i in poly):
                continue
            for k in range(1, len(poly) - 1):
                out.append((poly[0], poly[k], poly[k + 1]))
                sleeve.append(1 if cloth else 0)
            if cloth:
                for k in range(len(poly)):
                    a, b = poly[k], poly[(k + 1) % len(poly)]
                    if verts[a]["along"] == SLEEVE and verts[b]["along"] == SLEEVE:
                        cuff.append((a, b))
    return out, sleeve, cuff


def bake_arms():
    g = Glb(os.path.join(ROOT, "assets/models/arms/arms_rig.glb"))
    joints = g.j["skins"][0]["joints"]
    node_of = {g.nodes[i]["name"]: i for i in joints}
    bind = {name: g.glob(i) for name, i in node_of.items()}
    at = lambda name: tuple(bind[name][r][3] for r in range(3))
    sides = []
    for s in ("R", "L"):
        bones = ["upper_arm." + s, "forearm." + s, "hand." + s] + [f + "." + s for f in FINGERS]
        parents = [-1, 0, 1]
        for f in FINGERS:
            parents.append(bones.index(g.nodes[g.parent[node_of[f + "." + s]]]["name"]))
        sides.append(dict(s=s, bones=bones, parents=parents, pos=[at(b) for b in bones],
                          finger=unit(sub(at("f_middle.01." + s), at("hand." + s))),
                          across=unit(sub(at("f_pinky.01." + s), at("f_index.01." + s)))))

    prim = g.j["meshes"][0]["primitives"][0]
    a = prim["attributes"]
    pos, uv = g.acc(a["POSITION"]), g.acc(a["TEXCOORD_0"])
    jj, ww = g.acc(a["JOINTS_0"]), g.acc(a["WEIGHTS_0"])
    idx = [v[0] for v in g.acc(prim["indices"])]
    verts = []
    for p, t, j4, w4 in zip(pos, uv, jj, ww):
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
        js += [0] * (4 - len(js))
        ws += [0] * (4 - len(ws))
        # how far along the arm the vertex is: 0 the shoulder joint, 1 the elbow, 2 the wrist, more in the hand
        u, f, h = sd["pos"][0], sd["pos"][1], sd["pos"][2]
        seg = lambda o, e: sum(x * y for x, y in zip(sub(p, o), sub(e, o))) / sum(x * x for x in sub(e, o))
        along = seg(u, f) if seg(u, f) < 1.0 else 1.0 + max(0.0, seg(f, h))
        verts.append(dict(p=p, uv=(int(round((t[0] % 1.0) * 255)), int(round((t[1] % 1.0) * 255))), j=js, w=ws, side=side,
                          along=along))
    tris, sleeve, cuff = cut_sleeve(verts, [tuple(idx[k:k + 3]) for k in range(0, len(idx), 3)])
    order = sorted(range(len(tris)), key=lambda k: verts[tris[k][0]]["side"])      # the right arm's triangles, then the left's (stable)
    tris, sleeve = [tris[k] for k in order], [sleeve[k] for k in order]
    cuff.sort(key=lambda e: verts[e[0]]["side"])

    fist = []
    for sd in sides:
        posed = g.sample(*FIST)
        hand_b = rotation(bind["hand." + sd["s"]])
        hand_p = rotation(g.glob(node_of["hand." + sd["s"]], posed))
        # each bone's turn away from the bind pose relative to the hand, then relative to its parent (what forward kinematics chains)
        turn = [None, None, [[1, 0, 0], [0, 1, 0], [0, 0, 1]]]
        for name in sd["bones"][3:]:
            fp = rotation(g.glob(node_of[name], posed))
            turn.append(mul(mul(mul(hand_b, transpose(hand_p)), fp), transpose(rotation(bind[name]))))
        fist.append([quat(mul(transpose(turn[sd["parents"][k]]), turn[k])) for k in range(3, len(sd["bones"]))])
    finger_bones = [[sides[0]["bones"].index("%s.%02d.R" % (n, j)) for j in (1, 2, 3)] for n in ("thumb", "f_index", "f_middle", "f_ring", "f_pinky")]

    img = g.j["images"][0]
    bv = g.j["bufferViews"][img["bufferView"]]
    png = g.bin[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]]
    pal, pix = median_cut(shrink(*png_rgb(png), TEX), COLOURS)
    return dict(sides=sides, verts=verts, tris=tris, sleeve=sleeve, cuff=cuff, fist=fist, fingers=finger_bones, pal=pal, pix=pix)


# ---------------------------------------------------------------- guns
def gun_tris(g):
    out = []

    def walk(i, m):
        n = g.nodes[i]
        m2 = mul(m, local(n))
        if "mesh" in n:
            for pr in g.j["meshes"][n["mesh"]]["primitives"]:
                pos = [xf(m2, p) for p in g.acc(pr["attributes"]["POSITION"])]
                idx = [v[0] for v in g.acc(pr["indices"])]
                mat = g.j["materials"][pr["material"]]["name"]
                for k in range(0, len(idx), 3):
                    out.append((n.get("name"), mat, [pos[idx[k]], pos[idx[k + 1]], pos[idx[k + 2]]]))
        for c in n.get("children", []):
            walk(c, m2)

    identity = [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]]
    for r in g.j["scenes"][0]["nodes"]:
        walk(r, identity)
    return out


def bake_guns():
    colours, meshes, points = [], [], []
    for spec in GUNS:
        g = Glb(os.path.join(ROOT, spec["file"]))
        s, f, (gx, gy) = spec["scale"], spec["forward"], spec["grip"]
        to = lambda x, y, z: (z * f * s, (y - gy) * s, (x - gx) * f * s)       # right = forward x up
        groups = [[], []] if spec["split"] else [[]]
        for node, mat, tri in gun_tris(g):
            if mat not in spec["colours"]:
                raise SystemExit("%s: no colour for material %r" % (spec["file"], mat))
            c = spec["colours"][mat]
            if c not in colours:
                colours.append(c)
            pts = []
            for p in tri:
                q = to(*p)
                q = (q[0], q[1], max(q[2], -spec["back"]))
                pts.append(tuple(int(round(v * 10000.0)) for v in q))
            u, v = sub(pts[1], pts[0]), sub(pts[2], pts[0])
            if (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]) == (0, 0, 0):
                continue                                                       # flattened to nothing
            groups[1 if node == spec["split"] else 0].append((pts, colours.index(c)))
        for part, tris in enumerate(groups):
            index, verts, faces = {}, [], []
            for pts, c in tris:
                ids = []
                for p in pts:
                    if p not in index:
                        index[p] = len(verts)
                        verts.append(p)
                    ids.append(index[p])
                faces.append((ids[0], ids[1], ids[2], c))
            meshes.append(dict(name=spec["name"] + ("_MAG" if part else ""), verts=verts, faces=faces))
        pt = lambda xy: to(xy[0], xy[1], 0.0)
        points.append(dict(name=spec["name"], muzzle=pt(spec["muzzle"]), hand=pt(spec["hand"]), mag=pt(spec["mag"]),
                           sight=(spec["sight"] - gy) * s))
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
    w("#define VM_ARM_CUFF_EDGES %d" % len(arms["cuff"]))
    w("#define VM_TEX_SIZE %d" % TEX)
    w("#define VM_TEX_COLOURS %d" % COLOURS)
    w("")
    w("typedef struct { int16_t x, y, z; uint8_t u, v, bone[4], weight[4], side; } VmArmVert;        // position in 1/10000 m, bind pose")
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
    w(rows(["{%d,%d,%d,%d,%d,{%s},{%s},%d}" % (round(v["p"][0] * 10000), round(v["p"][1] * 10000), round(v["p"][2] * 10000), v["uv"][0], v["uv"][1],
                                                  ",".join(map(str, v["j"])), ",".join(map(str, v["w"])), v["side"]) for v in arms["verts"]], 3))
    w("};")
    w("")
    w("static const uint16_t VM_ARM_TRI[VM_ARM_TRIS][3] = {")
    w(rows(["{%d,%d,%d}" % t for t in arms["tris"]], 8))
    w("};")
    w("static const uint8_t VM_ARM_SLEEVE[VM_ARM_TRIS] = {      // 1: under the sleeve")
    w(rows([str(x) for x in arms["sleeve"]], 32))
    w("};")
    w("static const uint16_t VM_ARM_CUFF[VM_ARM_CUFF_EDGES][2] = {      // the sleeve's end, the right arm's edges first")
    w(rows(["{%d,%d}" % e for e in arms["cuff"]], 8))
    w("};")
    w("")
    w("// The closed fist: for each bone after the hand, its turn (x, y, z, w) away from the bind pose relative to its parent, in the bind axes.")
    w("static const float VM_FIST_QUAT[2][VM_ARM_BONES - 3][4] = {")
    for qs in arms["fist"]:
        w("  {")
        w(rows(["{%.5ff,%.5ff,%.5ff,%.5ff}" % tuple(q) for q in qs], 4))
        w("  },")
    w("};")
    w("// The bones of each finger, base to tip: thumb, index, middle, ring, little.")
    w("static const uint8_t VM_FINGER_BONE[5][3] = { %s };" % ", ".join("{%d,%d,%d}" % tuple(f) for f in arms["fingers"]))
    w("")
    w("static const uint8_t VM_TEX_PALETTE[VM_TEX_COLOURS][3] = {")
    w(rows(["{%d,%d,%d}" % c for c in arms["pal"]], 8))
    w("};")
    w("static const uint8_t VM_TEX_PIXELS[VM_TEX_SIZE * VM_TEX_SIZE] = {")
    w(rows([str(i) for i in arms["pix"]], 32))
    w("};")
    w("")
    w("// ---- guns, in gun space: x right, y up, z forward, origin in the middle of the grip, 1/10000 m ----")
    for i, m in enumerate(meshes):
        w("#define VM_MESH_%s %d" % (m["name"], i))
    w("#define VM_MESH_COUNT %d" % len(meshes))
    for p in points:
        for key in ("muzzle", "hand", "mag"):
            for axis, value in zip("XYZ", p[key]):
                if axis != "X":
                    w("#define VM_%s_%s_%s %.4ff" % (p["name"], key.upper(), axis, value))
        w("#define VM_%s_SIGHT_Y %.4ff" % (p["name"], p["sight"]))
    w("")
    w("static const uint8_t VM_GUN_COLOUR[%d][3] = {" % len(colours))
    w(rows(["{%d,%d,%d}" % c for c in colours], 8))
    w("};")
    for m in meshes:
        n = m["name"]
        w("#define VM_%s_VERTS %d" % (n, len(m["verts"])))
        w("#define VM_%s_TRIS %d" % (n, len(m["faces"])))
        w("static const int16_t VM_%s_VERT[VM_%s_VERTS][3] = {" % (n, n))
        w(rows(["{%d,%d,%d}" % v for v in m["verts"]], 6))
        w("};")
        w("static const uint16_t VM_%s_TRI[VM_%s_TRIS][4] = {   // three corners and a colour" % (n, n))
        w(rows(["{%d,%d,%d,%d}" % f for f in m["faces"]], 6))
        w("};")
    w("#define VM_MESH_VERTS_MAX %d" % max(len(m["verts"]) for m in meshes))
    w("")
    w("typedef struct { const int16_t (*vert)[3]; const uint16_t (*tri)[4]; int verts, tris; } VmGunMesh;")
    w("static const VmGunMesh VM_MESH[VM_MESH_COUNT] = {")
    for m in meshes:
        w("    { VM_%s_VERT, VM_%s_TRI, VM_%s_VERTS, VM_%s_TRIS }," % ((m["name"],) * 4))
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
