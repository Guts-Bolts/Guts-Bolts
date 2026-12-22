#!/usr/bin/env python3
"""Builds assets/christmas/christmas-2026.gbitems: the Christmas 2026 accessories and the
gift boxes that turn into them. Every item is one real mesh (made here, point by point)
with its own painted texture (also made here, pixel by pixel), like a classic Roblox hat:
no AI pictures, no imported models. Run it from the repository root:

    python3 tools/make_christmas_2026.py                 rebuild the items file
    python3 tools/make_christmas_2026.py --preview DIR   also draw a picture of each item

Both servers read the file (worker/server.js and src/server/Server.cpp, addChristmasItems):
  decals  the textures, as Decal items (the hats point at them with "gb:<id>")
  items   the accessories (Exclusive: only from the boxes) and the gift boxes (on sale until
          Christmas Day, then they open and give everyone who has one its accessory)

Units are studs, measured from the character's feet; the character faces +Z. The head is
0.72 wide and 0.65 tall, centred 2.325 up (its top is at about 2.65). The torso is 1 wide,
0.5 deep, from 1.0 to 2.0 up; the arms are 0.5 wide beside it (centred at x = +-0.75).
"""
import base64
import io
import json
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets/christmas/christmas-2026.gbitems"
# Christmas Day 2026, midnight UTC: the boxes go off sale and open (staff can move it on
# each box's page; the servers only set it when they first add a box).
CHRISTMAS_DAY = 1798156800
# The Santa bundle stays on sale over the holidays, until New Year's Day 2027 (midnight UTC).
NEW_YEAR = 1798761600
assert CHRISTMAS_DAY == int(__import__("datetime").datetime(2026, 12, 25, tzinfo=__import__("datetime").timezone.utc).timestamp())

TAU = math.pi * 2
rng = np.random.default_rng(2026)


# --- meshes --------------------------------------------------------------------------
class Mesh:
    """Points, faces (lists of point numbers) and each face's corners' u,v."""

    def __init__(self):
        self.v, self.f, self.uv = [], [], []

    def piece(self, verts, faces, uvs, orient=True):
        base = len(self.v)
        verts = [tuple(map(float, p)) for p in verts]
        if orient:   # faces point outwards (the way the lighting expects)
            c = np.mean(np.array(verts), axis=0)
            score = 0.0
            for f in faces:
                a, b, d = (np.array(verts[k]) for k in f[:3])
                n = np.cross(b - a, d - a)
                score += float(np.dot(n, np.mean([verts[k] for k in f], axis=0) - c))
            if score < 0:
                faces = [list(reversed(f)) for f in faces]
                uvs = [list(reversed(u)) for u in uvs]
        self.v += verts
        self.f += [[k + base for k in f] for f in faces]
        self.uv += [[(float(a), float(b)) for a, b in u] for u in uvs]


def region(rect, size=512):
    """Texture place (x, y, w, h in pixels, y down) -> (s, t) in 0..1 (t = 0 at the top) -> u, v."""
    x, y, w, h = rect

    def uv(s, t):
        return ((x + 0.5 + s * (w - 1)) / size, 1.0 - (y + 0.5 + t * (h - 1)) / size)
    return uv


def grid(mesh, P, nu, nv, uv, orient=True):
    """A sheet of (nu+1) x (nv+1) points P(i, j), quads between them."""
    verts = [P(i, j) for j in range(nv + 1) for i in range(nu + 1)]
    faces, uvs = [], []
    k = lambda i, j: j * (nu + 1) + i
    for j in range(nv):
        for i in range(nu):
            faces.append([k(i, j), k(i + 1, j), k(i + 1, j + 1), k(i, j + 1)])
            uvs.append([uv(i / nu, j / nv), uv((i + 1) / nu, j / nv), uv((i + 1) / nu, (j + 1) / nv), uv(i / nu, (j + 1) / nv)])
    mesh.piece(verts, faces, uvs, orient)


def lathe(mesh, profile, seg, uv, center=(0, 0, 0), bumps=None):
    """Turn a profile [(radius, height), ...] around the up axis. bumps(theta, j) scales the radius."""
    cx, cy, cz = center

    def P(i, j):
        th = TAU * i / seg
        r, y = profile[j]
        if bumps: r *= bumps(th % TAU, j)
        return (cx + r * math.sin(th), cy + y, cz + r * math.cos(th))
    grid(mesh, P, seg, len(profile) - 1, uv)


def sphere(mesh, center, radius, seg, uv, squash=(1, 1, 1), bumps=None):
    rings = max(4, seg // 2)
    prof = [(math.sin(math.pi * j / rings), -math.cos(math.pi * j / rings)) for j in range(rings + 1)]
    cx, cy, cz = center
    sx, sy, sz = squash

    def P(i, j):
        th = TAU * i / seg
        r, y = prof[j]
        k = bumps(th % TAU, j) if bumps else 1.0
        return (cx + radius * k * r * math.sin(th) * sx, cy + radius * k * y * sy, cz + radius * k * r * math.cos(th) * sz)
    grid(mesh, P, seg, rings, uv)


def tube(mesh, spine, radius, seg, uv, shape=(1.0, 1.0), caps=False, twist_up=None):
    """A tube along spine points; radius(t) for t in 0..1; shape = cross-section (side, up) scale."""
    pts = [np.array(p, float) for p in spine]
    n = len(pts)
    tang = []
    for k in range(n):
        d = pts[min(k + 1, n - 1)] - pts[max(k - 1, 0)]
        tang.append(d / (np.linalg.norm(d) or 1))
    # parallel-transported frames (no sudden flips)
    up0 = np.array(twist_up if twist_up is not None else (0, 1, 0), float)
    if abs(np.dot(up0, tang[0])) > 0.95: up0 = np.array((1.0, 0, 0))
    side = np.cross(tang[0], up0); side /= np.linalg.norm(side)
    frames = []
    for k in range(n):
        if k:
            side = side - tang[k] * np.dot(side, tang[k])
            side /= np.linalg.norm(side) or 1
        upk = np.cross(side, tang[k])
        frames.append((side.copy(), upk))

    def P(i, k):
        th = TAU * i / seg
        r = radius(k / (n - 1))
        s, u = frames[k]
        return tuple(pts[k] + r * (math.cos(th) * shape[0] * s + math.sin(th) * shape[1] * u))
    grid(mesh, P, seg, n - 1, uv)
    if caps:
        for k in (0, n - 1):
            ring = [P(i, k) for i in range(seg)]
            c = tuple(pts[k])
            verts = [c] + ring
            faces = [[0, 1 + i, 1 + (i + 1) % seg] for i in range(seg)]
            if k == 0: faces = [list(reversed(f)) for f in faces]
            uvs = [[uv(0.5, 1.0 if k else 0.0)] * 3 for _ in faces]
            mesh.piece(verts, faces, uvs, orient=False)


def box(mesh, center, size, uvs_for):
    """A box with its own corners for each side (sharp edges). uvs_for(side) -> region uv function."""
    cx, cy, cz = center
    hx, hy, hz = (s / 2 for s in size)
    sides = {   # (normal axis, sign): corners in order, s along, t down
        "front": [(-hx, hy, hz), (hx, hy, hz), (hx, -hy, hz), (-hx, -hy, hz)],
        "back": [(hx, hy, -hz), (-hx, hy, -hz), (-hx, -hy, -hz), (hx, -hy, -hz)],
        "right": [(hx, hy, hz), (hx, hy, -hz), (hx, -hy, -hz), (hx, -hy, hz)],
        "left": [(-hx, hy, -hz), (-hx, hy, hz), (-hx, -hy, hz), (-hx, -hy, -hz)],
        "top": [(-hx, hy, -hz), (hx, hy, -hz), (hx, hy, hz), (-hx, hy, hz)],
        "bottom": [(-hx, -hy, hz), (hx, -hy, hz), (hx, -hy, -hz), (-hx, -hy, -hz)],
    }
    st = [(0, 0), (1, 0), (1, 1), (0, 1)]
    for name, corners in sides.items():
        uv = uvs_for(name)
        verts = [(cx + x, cy + y, cz + z) for x, y, z in corners]
        # corners run clockwise seen from outside: flip to counter-clockwise
        mesh.piece(verts, [[3, 2, 1, 0]], [[uv(*st[3]), uv(*st[2]), uv(*st[1]), uv(*st[0])]], orient=False)


def flat_shape(mesh, R, n, center, scale, depth, front_uv, side_uv, facing=(0, 0, 1)):
    """A flat cut-out (cookie, snowflake): outline radius R(angle) seen from the front, `depth` thick.
    front_uv(s, t) paints the front (the back gets the same picture, mirrored)."""
    cx, cy, cz = center
    ring = [(R(TAU * i / n) * math.cos(TAU * i / n), R(TAU * i / n) * math.sin(TAU * i / n)) for i in range(n)]
    xs = [p[0] for p in ring] + [0]; ys = [p[1] for p in ring] + [0]
    lo_x, hi_x, lo_y, hi_y = min(xs), max(xs), min(ys), max(ys)
    span = max(hi_x - lo_x, hi_y - lo_y)
    mx, my = (lo_x + hi_x) / 2, (lo_y + hi_y) / 2
    fx, fz = facing[0], facing[2]   # turn the shape to face this way (around the up axis)
    ang = math.atan2(fx, fz)

    def place(x, y, z):
        x, y, z = x * scale, y * scale, z
        X = x * math.cos(ang) + z * math.sin(ang)
        Z = -x * math.sin(ang) + z * math.cos(ang)
        return (cx + X, cy + y, cz + Z)
    st = lambda x, y: (0.5 + (x - mx) / span, 0.5 - (y - my) / span)
    for zsign in (1, -1):
        z = zsign * depth / 2
        verts = [place(0, 0, z)] + [place(x, y, z) for x, y in ring]
        faces = [[0, 1 + i, 1 + (i + 1) % n] for i in range(n)]
        if zsign < 0: faces = [list(reversed(f)) for f in faces]
        uvs = []
        for f in faces:
            pts = [(0, 0) if k == 0 else ring[k - 1] for k in f]
            uvs.append([front_uv(*st(x if zsign > 0 else x, y)) for x, y in pts])
        mesh.piece(verts, faces, uvs, orient=False)
    verts, faces, uvs = [], [], []
    for i in range(n):
        x0, y0 = ring[i]; x1, y1 = ring[(i + 1) % n]
        b = len(verts)
        verts += [place(x0, y0, depth / 2), place(x1, y1, depth / 2), place(x1, y1, -depth / 2), place(x0, y0, -depth / 2)]
        faces.append([b + 3, b + 2, b + 1, b])
        uvs.append([side_uv(i / n, 1), side_uv((i + 1) / n, 1), side_uv((i + 1) / n, 0), side_uv(i / n, 0)])
    mesh.piece(verts, faces, uvs, orient=True)


def lumps(seed, amp, freq=5):
    """A gentle bumpy multiplier (fur, pompoms): 1 +- amp."""
    r = np.random.default_rng(seed)
    ph = r.uniform(0, TAU, 6)

    def f(th, j):
        return 1 + amp * (math.sin(freq * th + ph[0]) * math.sin(0.9 * j + ph[1]) * 0.6
                          + math.sin((freq + 3) * th + ph[2] + j * 0.7) * 0.4)
    return f


# --- textures --------------------------------------------------------------------------
class Atlas:
    def __init__(self, size=512):
        self.size = size
        self.px = np.zeros((size, size, 3), float)

    def paint(self, rect, fn):
        """fn(s, t) -> rgb (arrays, 0..1), s across and t down the place."""
        x, y, w, h = rect
        t, s = np.mgrid[0:h, 0:w].astype(float)
        s = (s + 0.5) / w; t = (t + 0.5) / h
        self.px[y:y + h, x:x + w] = np.clip(fn(s, t), 0, 1)

    def image(self):
        return Image.fromarray((self.px * 255 + 0.5).astype(np.uint8), "RGB")


def vnoise(s, t, scale=8, seed=0, octaves=4):
    r = np.random.default_rng(seed)
    out = np.zeros_like(s)
    amp, total = 1.0, 0.0
    for o in range(octaves):
        n = int(scale * 2 ** o) + 1
        g = r.uniform(-1, 1, (n + 1, n + 1))
        x = s * n; y = t * n
        x0 = np.floor(x).astype(int) % n; y0 = np.floor(y).astype(int) % n
        fx = x - np.floor(x); fy = y - np.floor(y)
        fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy)
        a = g[y0, x0]; b = g[y0, x0 + 1]; c = g[y0 + 1, x0]; d = g[y0 + 1, x0 + 1]
        out += amp * ((a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy)
        total += amp; amp *= 0.5
    return out / total


def rgb(hexstr):
    h = hexstr.lstrip("#")
    return np.array([int(h[i:i + 2], 16) / 255 for i in (0, 2, 4)])


def mix(a, b, k):
    k = np.asarray(k)[..., None] if np.ndim(k) else k
    return a * (1 - k) + b * k


def fill(color):
    return lambda s, t: np.broadcast_to(color, s.shape + (3,)).copy()


def velvet(base, seed, streaks=True):
    """Soft cloth: base colour, a little mottling and long soft folds."""
    def f(s, t):
        n = vnoise(s, t, 6, seed) * 0.08 + vnoise(s, t, 40, seed + 1, 2) * 0.04
        fold = np.sin(s * TAU * 5 + vnoise(s, t, 3, seed + 2) * 3) * 0.06 if streaks else 0
        return base * (1 + n + fold)[..., None]
    return f


def fur(base, seed):
    """Fluffy white trim: bright, with soft tufts and tiny strands."""
    def f(s, t):
        tufts = vnoise(s, t, 10, seed) * 0.5 + 0.5
        strands = vnoise(s * 4, t, 60, seed + 1, 2) * 0.5 + 0.5
        k = 0.78 + 0.16 * tufts + 0.08 * strands
        return base * k[..., None]
    return f


def knit(colors, stripes, seed, along_t=True):
    """Knitted stripes with little V stitches."""
    def f(s, t):
        a = t if along_t else s
        b = s if along_t else t
        band = np.floor(a * stripes).astype(int) % len(colors)
        col = np.stack([np.choose(band, [c[i] for c in colors]) for i in range(3)], -1)
        # V stitches: rows across, columns along
        u = (b * 24) % 1.0; v = (a * stripes * 3) % 1.0
        vshape = np.abs(np.abs(u - 0.5) * 2 - v)
        shade = 0.86 + 0.18 * np.clip(1 - vshape * 2.2, 0, 1) + vnoise(s, t, 30, seed, 2) * 0.05
        return col * shade[..., None]
    return f


def sparkle(base, seed, density=0.004):
    r = np.random.default_rng(seed)

    def f(s, t):
        out = base(s, t)
        h, w = s.shape
        m = r.random((h, w)) < density
        out[m] = np.minimum(1, out[m] * 0.3 + 0.85)
        return out
    return f


# --- the items -------------------------------------------------------------------------
ITEMS, DECALS = [], []


def finish(mesh, atlas, item_id, kind, name, desc, decal_name, quality=88):
    """The mesh -> one MeshPart (points from -0.5 to 0.5, sized and placed by the part), its
    texture -> a Decal, and the accessory file the catalog item holds."""
    v = np.array(mesh.v)
    lo, hi = v.min(0), v.max(0)
    size = np.maximum(hi - lo, 0.02)
    center = (lo + hi) / 2
    unit = (v - center) / size
    decal_id = "decal-" + item_id[len("item-"):]
    buf = io.BytesIO()
    atlas.image().save(buf, "JPEG", quality=quality, optimize=True)
    DECALS.append({"id": decal_id, "name": decal_name, "description": "The texture of the " + name + " (Christmas 2026).",
                   "data": base64.b64encode(buf.getvalue()).decode()})
    r4 = lambda x: round(float(x), 4)
    r3 = lambda x: round(float(x), 3)   # (a millimetre, half a texture pixel: plenty, and a smaller file)
    part = {"id": 2, "name": name.replace(" ", ""), "kind": "Part", "shape": "Mesh",
            "pos": [r4(c) for c in center], "rot": [0, 0, 0], "size": [r4(c) for c in size],
            "mesh": {"v": [r3(x) for p in unit for x in p], "f": mesh.f,
                     "uv": [[r3(x) for c in face for x in c] for face in mesh.uv], "smooth": True},
            "color": [1, 1, 1], "material": "SmoothPlastic", "texture": "gb:" + decal_id,
            "anchored": True, "canCollide": False}
    acc = {"format": "gbaccessory", "version": 1, "kind": kind,
           "node": {"id": 1, "name": name.replace(" ", ""), "kind": "Model", "pos": [0, 0, 0], "rot": [0, 0, 0],
                    "size": [1, 1, 1], "children": [part]}}
    item = {"id": item_id, "kind": kind, "name": name, "description": desc, "accessory": acc, "mesh": mesh, "atlas": atlas}
    ITEMS.append(item)
    return item


def santa_hat(item_id="item-xmas26-santa-hat", name="Santa Hat 2026", desc=None, red_hex="#c4161c", droop=1.0):
    m, a = Mesh(), Atlas()
    R_CLOTH, R_FUR = (0, 0, 512, 320), (0, 320, 512, 192)
    red = rgb(red_hex)
    a.paint(R_CLOTH, velvet(red, 11))
    a.paint(R_FUR, fur(rgb("#fbf8f2"), 12))
    # the floppy cone: up from the head, then bending back and drooping down
    spine = []
    for k in range(25):
        t = k / 24
        y = 2.56 + 0.62 * math.sin(t * math.pi * 0.62)
        z = -0.04 - 0.62 * t ** 2.2
        y -= 0.30 * max(0, t - 0.6) ** 1.6 * 2.5 * droop
        spine.append((0.02 * math.sin(t * 3), y, z))
    tube(m, spine, lambda t: 0.385 * (1 - t) ** 0.85 + 0.025, 32, region(R_CLOTH), shape=(1.0, 0.96))
    # the fluffy band round the head, and the pompom on the tip
    band = lumps(3, 0.06, 7)
    prof = [(0.405 + 0.08 * math.cos(TAU * j / 20), 0.08 * math.sin(TAU * j / 20)) for j in range(21)]
    lathe(m, prof, 40, region((0, 320, 384, 192)), center=(0, 2.56, -0.02), bumps=band)
    tip = spine[-1]
    sphere(m, (tip[0], tip[1] - 0.03, tip[2] - 0.03), 0.11, 18, region((384, 320, 128, 192)), bumps=lumps(4, 0.1, 6))
    return finish(m, a, item_id, "hat", name,
                  desc or "A big floppy red Santa hat with a fluffy white trim and pompom. From the Ruby Wrap gift box, Christmas 2026.",
                  name + " Texture")


def reindeer_antlers():
    m, a = Mesh(), Atlas()
    R_ANT, R_BAND, R_BELL = (0, 0, 512, 320), (0, 320, 384, 192), (384, 320, 128, 192)

    def antler(s, t):   # bark-brown, lighter and smoother at the tips (t = along the antler)
        dark, light = rgb("#5b3a21"), rgb("#c9a27a")
        k = np.clip(t ** 1.4, 0, 1)
        grooves = np.sin(s * TAU * 9 + vnoise(s, t, 6, 21) * 4) * 0.07
        return mix(dark, light, k) * (1 + grooves + vnoise(s, t, 24, 22, 3) * 0.08)[..., None]
    a.paint(R_ANT, antler)

    def band(s, t):   # red velvet headband with a thin gold stripe each side
        col = velvet(rgb("#b3121b"), 23, False)(s, t)
        stripe = (np.abs(s - 0.18) < 0.035) | (np.abs(s - 0.82) < 0.035)
        col[stripe] = rgb("#e8b84a") * 1.0
        return col
    a.paint(R_BAND, band)

    def bell(s, t):
        g = rgb("#e6b230") * (0.8 + 0.35 * np.cos((t - 0.35) * math.pi))[..., None]
        slit = (np.abs(t - 0.72) < 0.03)
        g[slit] = rgb("#3a2a10")
        return g
    a.paint(R_BELL, bell)
    # headband: an arch over the head, ear to ear
    arch = [(0.40 * math.cos(math.pi * k / 30), 2.33 + 0.36 * math.sin(math.pi * k / 30), 0.02) for k in range(31)]
    tube(m, arch, lambda t: 0.032, 12, region(R_BAND), shape=(1.0, 0.55), caps=True, twist_up=(0, 0, 1))
    for side in (1, -1):
        base = np.array((side * 0.25, 2.62, 0.02))

        def path(start, d, length, n, curl):
            pts, p, d = [], np.array(start, float), np.array(d, float)
            for k in range(n + 1):
                pts.append(tuple(p))
                p = p + d * (length / n)
                d = d + np.array(curl) / n
                d /= np.linalg.norm(d)
            return pts
        main = path(base, (side * 0.45, 1.0, -0.15), 0.62, 14, (side * 0.6, -0.3, -0.25))
        tube(m, main, lambda t: 0.055 * (1 - t) + 0.018, 12, region(R_ANT), caps=True)
        for at, d, ln in ((4, (side * -0.2, 1.0, 0.35), 0.24), (8, (side * 0.15, 1.0, 0.2), 0.2), (11, (side * 0.9, 0.5, 0.0), 0.15)):
            tine = path(main[at], d, ln, 7, (side * 0.3, -0.2, 0.0))
            tube(m, tine, lambda t: 0.032 * (1 - t) + 0.012, 10, region(R_ANT), caps=True)
        # a little jingle bell where each antler meets the band
        sphere(m, (side * 0.18, 2.66, 0.13), 0.05, 14, region(R_BELL))
    return finish(m, a, "item-xmas26-reindeer-antlers", "hat", "Reindeer Antlers 2026",
                  "Big branching reindeer antlers on a red velvet headband, with two little gold jingle bells. From the Cocoa Kraft gift box, Christmas 2026.",
                  "Reindeer Antlers 2026 Texture")


def elf_hat():
    m, a = Mesh(), Atlas()
    R_FELT, R_CUFF, R_BELL = (0, 0, 512, 320), (0, 320, 384, 192), (384, 320, 128, 192)
    a.paint(R_FELT, velvet(rgb("#1f8a3b"), 31))

    def cuff(s, t):   # red and white candy stripes, slanted
        k = ((s * 14 + t * 1.2) % 1.0) < 0.5
        col = np.where(k[..., None], rgb("#d01f2a"), rgb("#f7f3ea"))
        return col * (0.9 + vnoise(s, t, 30, 32, 2) * 0.06 + 0.1 * np.sin(t * math.pi))[..., None]
    a.paint(R_CUFF, cuff)

    def bell(s, t):
        g = rgb("#f0c23b") * (0.75 + 0.4 * np.cos((t - 0.3) * math.pi))[..., None]
        g[np.abs(t - 0.75) < 0.03] = rgb("#3a2a10")
        return g
    a.paint(R_BELL, bell)
    # the pointy hat: tall, leaning forward at the top with a curl
    spine = []
    for k in range(25):
        t = k / 24
        spine.append((0.0, 2.6 + 0.78 * t - 0.1 * t ** 3, 0.04 + 0.42 * t ** 2.6))
    tube(m, spine, lambda t: 0.37 * (1 - t) ** 1.1 + 0.02, 28, region(R_FELT))
    # zig-zag cuff: a short thick band whose bottom edge goes up and down
    zig = lambda th: 0.05 * abs(((th / TAU * 10) % 1.0) * 2 - 1)
    seg = 60
    prof = [(0.395, -0.06), (0.405, 0.0), (0.405, 0.06), (0.38, 0.085)]

    def P(i, j):
        th = TAU * i / seg
        r, y = prof[j]
        if j == 0: y += zig(th) - 0.03
        return (r * math.sin(th), 2.6 + y, 0.02 + r * math.cos(th))
    grid(m, P, seg, len(prof) - 1, region(R_CUFF))
    tip = spine[-1]
    sphere(m, (tip[0], tip[1] - 0.05, tip[2] + 0.04), 0.075, 16, region(R_BELL))
    return finish(m, a, "item-xmas26-elf-hat", "hat", "Elf Hat 2026",
                  "A tall green elf hat with a red and white zig-zag cuff and a gold bell on the tip. From the Pine Plaid gift box, Christmas 2026.",
                  "Elf Hat 2026 Texture")


def snowflake_R(arms=6, w=0.13):
    """Radius of a snowflake outline at an angle: six arms with side branches."""
    def R(th):
        k = (th % (TAU / arms)) / (TAU / arms)            # 0..1 between two arms
        d = min(k, 1 - k) * (TAU / arms)                  # angle from the nearest arm
        arm = 1.0 / (1 + (d / w) ** 4) ** 0.25 if d < w * 3 else 0.0
        branch = 0.62 / (1 + ((d - 0.42) / 0.08) ** 4) ** 0.25 if 0.3 < d < 0.56 else 0.0
        return max(0.2, arm, branch)
    return R


def snowflake_crown():
    m, a = Mesh(), Atlas()
    R_BAND, R_FLAKE, R_EDGE = (0, 0, 512, 192), (0, 192, 320, 320), (320, 192, 192, 320)

    def ice(s, t):
        base = mix(rgb("#bfe6ff"), rgb("#4f9fe0"), np.clip(t * 1.1, 0, 1))
        return base * (0.92 + vnoise(s, t, 12, 41) * 0.12)[..., None]
    a.paint(R_BAND, sparkle(lambda s, t: ice(s, t) * 0.95 + np.where((np.abs(t - 0.5) < 0.08)[..., None], 0.18, 0), 42, 0.006))

    def flake(s, t):
        d = np.hypot(s - 0.5, t - 0.5)
        col = mix(rgb("#ffffff"), rgb("#8cc8f5"), np.clip(d * 1.8, 0, 1))
        return col * (0.95 + vnoise(s, t, 20, 43, 2) * 0.06)[..., None]
    a.paint(R_FLAKE, sparkle(flake, 44, 0.008))
    a.paint(R_EDGE, fill(rgb("#d8f0ff")))
    # the band: a ring with some thickness (outside, top, inside, bottom)
    prof = [(0.385, -0.06), (0.405, -0.05), (0.405, 0.06), (0.39, 0.075), (0.37, 0.06), (0.37, -0.05), (0.385, -0.06)]
    lathe(m, prof, 48, region(R_BAND), center=(0, 2.52, 0.0))
    # five snowflakes standing up round it, the biggest at the front
    for k, (deg, big) in enumerate(((0, 1.0), (60, 0.78), (-60, 0.78), (130, 0.62), (-130, 0.62))):
        th = math.radians(deg)
        c = (0.41 * math.sin(th), 2.52 + 0.13 + 0.13 * big, 0.41 * math.cos(th))
        flat_shape(m, snowflake_R(), 96, c, 0.2 * big, 0.035, region(R_FLAKE), region(R_EDGE),
                   facing=(math.sin(th), 0, math.cos(th)))
    return finish(m, a, "item-xmas26-snowflake-crown", "hat", "Snowflake Crown 2026",
                  "An icy blue crown with five sparkly snowflakes standing round it. From the Frost Flake gift box, Christmas 2026.",
                  "Snowflake Crown 2026 Texture")


def candy_cane_scarf():
    m, a = Mesh(), Atlas()
    R_WRAP, R_TAIL = (0, 0, 512, 256), (0, 256, 512, 256)
    stripes = [rgb("#d3202b"), rgb("#f6f1e6"), rgb("#d3202b"), rgb("#2f8f46"), rgb("#f6f1e6")]
    a.paint(R_WRAP, knit(stripes, 25, 51, along_t=True))
    a.paint(R_TAIL, knit(stripes, 10, 52, along_t=True))
    # round the neck: an oval loop (the torso is deeper side to side than front to back)
    loop = [(0.39 * math.sin(TAU * k / 48), 2.03 + 0.025 * math.sin(TAU * k / 24), 0.27 * math.cos(TAU * k / 48)) for k in range(49)]
    tube(m, loop, lambda t: 0.075, 14, region(R_WRAP), shape=(1.0, 1.35), twist_up=(0, 1, 0))
    # the end hanging down the front, slightly to one side, flat like a real scarf
    tail = []
    for k in range(17):
        t = k / 16
        tail.append((0.16 + 0.04 * t, 2.02 - 0.62 * t, 0.29 + 0.05 * math.sin(t * math.pi)))
    tube(m, tail, lambda t: 0.075, 12, region(R_TAIL), shape=(1.45, 0.42), caps=True, twist_up=(0, 0, 1))
    return finish(m, a, "item-xmas26-candy-cane-scarf", "neck", "Candy Cane Scarf 2026",
                  "A cosy knitted scarf in candy cane red, white and pine green, with one end hanging down the front. From the Peppermint Swirl gift box, Christmas 2026.",
                  "Candy Cane Scarf 2026 Texture")


def gingerbread_R(th):
    """The gingerbread man's outline (radius at an angle), from a smooth blob of circles."""
    blobs = [((0.0, 0.50), 0.26), ((0.0, 0.05), 0.30), ((0.0, -0.18), 0.27),
             ((0.36, 0.14), 0.13), ((-0.36, 0.14), 0.13), ((0.52, 0.18), 0.12), ((-0.52, 0.18), 0.12),
             ((0.19, -0.50), 0.14), ((-0.19, -0.50), 0.14), ((0.26, -0.72), 0.13), ((-0.26, -0.72), 0.13)]

    def inside(x, y):
        k = 24.0   # smooth union
        v = sum(math.exp(-k * (math.hypot(x - bx, y - by) - r)) for (bx, by), r in blobs)
        return v > 1.0
    r = 0.0
    while r < 1.2 and inside(r * math.cos(th), 0.02 + r * math.sin(th)):
        r += 0.004
    return r


def gingerbread_buddy():
    m, a = Mesh(), Atlas()
    R_FRONT, R_SIDE = (0, 0, 384, 384), (384, 0, 128, 512)
    dough = rgb("#b8692c")

    def cookie(s, t):
        x, y = (s - 0.5) * 2, (0.5 - t) * 2   # -1..1, y up
        baked = dough * (0.92 + vnoise(s, t, 14, 61) * 0.1 + vnoise(s, t, 50, 62, 2) * 0.05)[..., None]
        icing = np.zeros_like(x, bool)
        for ex in (-0.09, 0.09):   # eyes
            icing |= np.hypot(x - ex, y - 0.54) < 0.045
        sm = np.hypot(x, y - 0.5)   # smile
        icing |= (np.abs(sm - 0.13) < 0.018) & (y < 0.47)
        for sx in (1, -1):   # wavy icing on the arms and legs
            icing |= (np.abs(x * sx - 0.64 - 0.03 * np.sin(y * 70)) < 0.02) & (np.abs(y - 0.3) < 0.12)
            icing |= (np.abs(y + 0.66 - 0.035 * np.sin(x * 70)) < 0.02) & (np.abs(x * sx - 0.25) < 0.1)
        col = baked.copy()
        col[icing] = rgb("#fffaf2")
        for by, c in ((0.18, "#d81e2a"), (0.02, "#2e9e4f"), (-0.14, "#d81e2a")):
            d = np.hypot(x, y - by)
            m_ = d < 0.055
            col[m_] = rgb(c) * (1.15 - d[m_] * 4)[..., None]
        return col
    a.paint(R_FRONT, cookie)
    a.paint(R_SIDE, lambda s, t: dough * 0.8 * (0.95 + vnoise(s, t, 20, 63, 2) * 0.08)[..., None])
    # standing on the right shoulder (the character's right is -X), looking forward
    flat_shape(m, gingerbread_R, 160, (-0.72, 2.28, 0.0), 0.34, 0.09, region(R_FRONT, 512), region(R_SIDE, 512))
    return finish(m, a, "item-xmas26-gingerbread-buddy", "shoulder", "Gingerbread Buddy 2026",
                  "A little gingerbread man who rides on your shoulder, with white icing and sweet buttons. From the Gingersnap gift box, Christmas 2026.",
                  "Gingerbread Buddy 2026 Texture")


# --- the Santa bundle: a new body (round belly, chunky boots), a suit (shirt + pants on the
# clothing template), a beard and Santa's own hat -------------------------------------------
TEMPLATE_W, TEMPLATE_H = 585, 559
T_TORSO = {"FRONT": (231, 74, 128, 128), "BACK": (427, 74, 128, 128), "R": (165, 74, 64, 128),
           "L": (361, 74, 64, 128), "UP": (231, 8, 128, 64), "DOWN": (231, 204, 128, 64)}
T_RIGHT = {"FRONT": (217, 355, 64, 128), "BACK": (85, 355, 64, 128), "R": (151, 355, 64, 128),
           "L": (19, 355, 64, 128), "UP": (217, 289, 64, 64), "DOWN": (217, 485, 64, 64)}
T_LEFT = {"FRONT": (308, 355, 64, 128), "BACK": (440, 355, 64, 128), "R": (506, 355, 64, 128),
          "L": (374, 355, 64, 128), "UP": (308, 289, 64, 64), "DOWN": (308, 485, 64, 64)}
SUIT_RED, FUR_WHITE, BELT_BLACK, GOLD = rgb("#c3121b"), rgb("#fbf8f2"), rgb("#1c1a1d"), rgb("#e9b949")


class Template:
    """A shirt or pants picture (585 x 559, see-through where nothing is painted)."""

    def __init__(self):
        self.px = np.zeros((TEMPLATE_H, TEMPLATE_W, 4), float)

    def paint(self, rect, fn):
        x, y, w, h = rect
        t, s = np.mgrid[0:h, 0:w].astype(float)
        s = (s + 0.5) / w; t = (t + 0.5) / h
        self.px[y:y + h, x:x + w, :3] = np.clip(fn(s, t), 0, 1)
        self.px[y:y + h, x:x + w, 3] = 1

    def png(self):
        buf = io.BytesIO()
        Image.fromarray((self.px * 255 + 0.5).astype(np.uint8), "RGBA").save(buf, "PNG", optimize=True)
        return buf.getvalue()


def suit_cloth(seed):
    return velvet(SUIT_RED, seed, streaks=False)


def santa_shirt():
    tp = Template()
    red = suit_cloth(71)
    furf = fur(FUR_WHITE, 72)

    def torso(side):
        def f(s, t):
            col = red(s, t)
            belt = (t > 0.6) & (t < 0.75)
            hem = t > 0.86
            col[hem] = furf(s, t)[hem]
            if side == "FRONT":
                strip = (np.abs(s - 0.5) < 0.09) & (t < 0.6)
                col[strip] = furf(s, t)[strip]
            col[belt] = (BELT_BLACK * (1 + 0.15 * np.cos((t - 0.675) / 0.075 * math.pi / 2))[..., None])[belt]
            if side == "FRONT":   # the gold buckle
                bx, by = np.abs(s - 0.5), np.abs(t - 0.675)
                ring = (bx < 0.13) & (by < 0.09) & ~((bx < 0.08) & (by < 0.045))
                col[ring] = GOLD * 1.05
            return col
        return f
    for side, rect in T_TORSO.items():
        tp.paint(rect, torso(side) if side not in ("UP", "DOWN") else red)

    def arm(side):
        def f(s, t):
            col = red(s, t)
            cuff = (t > 0.64) & (t < 0.8)
            col[cuff] = furf(s, t)[cuff]
            glove = t >= 0.8
            col[glove] = (BELT_BLACK * 1.4 * (0.9 + vnoise(s, t, 12, 73, 2) * 0.1)[..., None])[glove]
            return col
        return f
    for boxes in (T_RIGHT, T_LEFT):
        for side, rect in boxes.items():
            if side == "UP": tp.paint(rect, red)
            elif side == "DOWN": tp.paint(rect, lambda s, t: BELT_BLACK * 1.4 + 0 * s[..., None])
            else: tp.paint(rect, arm(side))
    return tp


def santa_pants():
    tp = Template()
    red = suit_cloth(81)

    def leg(side):
        def f(s, t):
            col = red(s, t)
            boot = t > 0.55
            shine = 1 + 0.25 * np.exp(-((s - 0.35) / 0.12) ** 2)
            col[boot] = (BELT_BLACK * 1.2 * shine[..., None])[boot]
            fold = (t > 0.55) & (t < 0.63)   # the boot's turned-down top
            col[fold] = BELT_BLACK * 1.9
            return col
        return f
    for boxes in (T_RIGHT, T_LEFT):
        for side, rect in boxes.items():
            if side == "UP": tp.paint(rect, red)
            elif side == "DOWN": tp.paint(rect, lambda s, t: BELT_BLACK + 0 * s[..., None])
            else: tp.paint(rect, leg(side))
    return tp


def rounded_part(size, center, seg=28, rings=20, power=0.35, shape=None):
    """A rounded box (a squarish blob) of this size; shape(x, y, z) -> (x, y, z) can push its
    points (a belly, a boot's toe). Returns points and faces in real studs."""
    pts, faces = [], []
    hx, hy, hz = (v / 2 for v in size)
    sg = lambda v: math.copysign(abs(v) ** power, v)
    for j in range(rings + 1):
        ph = math.pi * j / rings          # 0 at the top
        for i in range(seg):
            th = TAU * i / seg
            dx, dy, dz = math.sin(ph) * math.sin(th), math.cos(ph), math.sin(ph) * math.cos(th)
            x, y, z = sg(dx) * hx, sg(dy) * hy, sg(dz) * hz
            if shape: x, y, z = shape(x, y, z)
            pts.append((center[0] + x, center[1] + y, center[2] + z))
    k = lambda i, j: j * seg + (i % seg)
    for j in range(rings):
        for i in range(seg):
            faces.append([k(i, j), k(i, j + 1), k(i + 1, j + 1), k(i + 1, j)])
    # fold the poles' rings of points into one point each
    top = [k(i, 0) for i in range(seg)]; bot = [k(i, rings) for i in range(seg)]
    remap = {}
    for g in (top, bot):
        for q in g[1:]: remap[q] = g[0]
    faces = [[remap.get(q, q) for q in f] for f in faces]
    clean = []
    for f in faces:
        g = []
        for q in f:
            if not g or g[-1] != q: g.append(q)
        if len(g) > 1 and g[0] == g[-1]: g.pop()
        if len(g) >= 3: clean.append(g)
    used = sorted({q for f in clean for q in f})
    newi = {q: n for n, q in enumerate(used)}
    pts = [pts[q] for q in used]
    clean = [[newi[q] for q in f] for f in clean]
    # outwards
    c = np.mean(np.array(pts), 0); score = 0.0
    for f in clean:
        a, b, d = (np.array(pts[q]) for q in f[:3])
        score += float(np.dot(np.cross(b - a, d - a), np.mean([pts[q] for q in f], 0) - c))
    if score < 0: clean = [list(reversed(f)) for f in clean]
    return pts, clean


def body_part(pts, faces):
    v = np.array(pts); lo, hi = v.min(0), v.max(0)
    size = hi - lo; center = (lo + hi) / 2
    unit = (v - center) / size
    r3 = lambda x: round(float(x), 4)
    return {"v": [r3(x) for p in unit for x in p], "f": faces, "size": [r3(x) for x in size],
            "pos": [r3(x) for x in center], "smooth": True}


def santa_body():
    def belly(x, y, z):   # a round tummy in front, lowest and biggest just above the belt
        if z > 0:
            k = math.exp(-((y + 0.08) / 0.38) ** 2) * math.cos(min(abs(x) / 0.5, 1) * math.pi / 2) ** 0.7
            z += 0.36 * k
        return x * (1 + 0.06 * math.exp(-((y + 0.1) / 0.4) ** 2)), y, z

    def boot(x, y, z):    # a chunky toe out in front at the bottom
        if y < -0.3 and z > 0:
            z += 0.17 * min(1, (-0.3 - y) / 0.12)
        return x, y, z
    body = {
        "Torso": body_part(*rounded_part((1.0, 1.0, 0.58), (0, 1.5, 0.0), power=0.3, shape=belly)),
        "Left Arm": body_part(*rounded_part((0.5, 1.0, 0.52), (-0.75, 1.5, 0), power=0.4)),
        "Right Arm": body_part(*rounded_part((0.5, 1.0, 0.52), (0.75, 1.5, 0), power=0.4)),
        "Left Leg": body_part(*rounded_part((0.5, 1.0, 0.52), (-0.25, 0.5, 0), power=0.3, shape=boot)),
        "Right Leg": body_part(*rounded_part((0.5, 1.0, 0.52), (0.25, 0.5, 0), power=0.3, shape=boot)),
    }
    return body


def santa_beard():
    m, a = Mesh(), Atlas(256)
    R_BEARD, R_MOUS = (0, 0, 256, 192), (0, 192, 256, 64)
    a.paint(R_BEARD, fur(FUR_WHITE, 91))
    a.paint(R_MOUS, fur(FUR_WHITE * 0.97, 92))
    # round the lower face, from cheek to cheek: each slice a loop (outside down, inside back up)
    cols, loop = 34, 16
    lump = lumps(9, 0.07, 9)

    def P(i, j):
        u = i / cols
        th = math.radians(-105 + 210 * u)
        side = abs(th) / math.radians(105)
        top = 2.27 + 0.2 * side ** 1.5
        bottom = 1.86 + 0.2 * side ** 1.2
        half = loop // 2
        if j <= half:   # outside, top to bottom
            t = j / half
            r = 0.375 + 0.11 * math.sin(math.pi * t) ** 0.8 * (1 - 0.6 * side) + 0.04 * t
            r *= lump(th % TAU, j)
        else:           # inside, bottom back to top
            t = 1 - (j - half) / half
            r = 0.355
        y = top + (bottom - top) * t
        zc = -0.02 + 0.08 * max(0, (2.0 - y)) / 0.2   # below the chin it comes forward over the chest
        return (r * math.sin(th), y, zc + r * math.cos(th) * 1.0)
    grid(m, P, cols, loop, region(R_BEARD, 256))
    for sx in (1, -1):   # the moustache: two curly sweeps from the middle
        pts = [(sx * (0.01 + 0.19 * t), 2.265 + 0.015 * math.sin(t * math.pi) + 0.025 * t ** 3, 0.415 - 0.11 * t ** 2) for t in np.linspace(0, 1, 10)]
        tube(m, pts, lambda t: 0.055 * (1 - t) + 0.025, 10, region(R_MOUS, 256), shape=(1.0, 0.75), caps=True)
    return finish(m, a, "item-xmas26-santa-beard", "faceacc", "Santa's Beard 2026",
                  "A big fluffy white beard and moustache. Comes with the Santa bundle, Christmas 2026.", "Santa's Beard 2026 Texture")


# Gift boxes: worn on the head like the classic ones, each wrapped differently. Each gives one accessory.
WRAPS = [
    ("ruby", "Ruby Wrap", "#b5121b", "#e9b949", "stars", "item-xmas26-santa-hat",
     "Something big, red and floppy is inside... It opens on Christmas Day 2026."),
    ("cocoa", "Cocoa Kraft", "#9a6a3f", "#c41e2a", "dots", "item-xmas26-reindeer-antlers",
     "Something that pulls a sleigh would wear this... It opens on Christmas Day 2026."),
    ("pine", "Pine Plaid", "#1d6e35", "#d4202b", "plaid", "item-xmas26-elf-hat",
     "Santa's helpers would love what's inside... It opens on Christmas Day 2026."),
    ("frost", "Frost Flake", "#6fb6ea", "#f2f6fa", "flakes", "item-xmas26-snowflake-crown",
     "Something cold and sparkly fit for a winter king or queen... It opens on Christmas Day 2026."),
    ("peppermint", "Peppermint Swirl", "#f5f0e6", "#2e8b48", "candy", "item-xmas26-candy-cane-scarf",
     "Something warm and stripy for chilly necks... It opens on Christmas Day 2026."),
    ("gingersnap", "Gingersnap", "#d58a3a", "#c41e2a", "icing", "item-xmas26-gingerbread-buddy",
     "Something sweet that sits on your shoulder... It opens on Christmas Day 2026."),
]


def paper(base, accent, pattern, seed):
    def f(s, t):
        col = base * (0.95 + vnoise(s, t, 10, seed, 3) * 0.06)[..., None]
        if pattern == "stars":
            u, v = (s * 5) % 1 - 0.5, (t * 5 + np.floor(s * 5) * 0.5) % 1 - 0.5
            ang = np.arctan2(v, u); r = np.hypot(u, v)
            star = r < 0.13 + 0.07 * np.cos(5 * ang)
            col[star] = rgb("#f3cf6a")
        elif pattern == "dots":
            u, v = (s * 7) % 1 - 0.5, (t * 7 + np.floor(s * 7) * 0.5) % 1 - 0.5
            col[np.hypot(u, v) < 0.14] = rgb("#f4ead8")
        elif pattern == "plaid":
            a1 = (np.abs((s * 4) % 1 - 0.5) < 0.12); a2 = (np.abs((t * 4) % 1 - 0.5) < 0.12)
            b1 = (np.abs((s * 4) % 1 - 0.5) < 0.02); b2 = (np.abs((t * 4) % 1 - 0.5) < 0.02)
            col = col * np.where((a1 | a2)[..., None], 0.7, 1.0)
            col[a1 & a2] = base * 0.5
            col[b1 | b2] = rgb("#d4202b") * 0.9
        elif pattern == "flakes":
            u, v = (s * 4) % 1 - 0.5, (t * 4 + np.floor(s * 4) * 0.5) % 1 - 0.5
            ang = np.arctan2(v, u); r = np.hypot(u, v)
            arm = (np.abs(np.sin(3 * ang)) < 0.12 / np.maximum(r, 0.02) * 0.2) & (r < 0.2)
            col[arm | (r < 0.03)] = rgb("#ffffff")
        elif pattern == "candy":
            k = ((s + t) * 6) % 1 < 0.4
            col[k] = rgb("#d3202b")
        elif pattern == "icing":
            wave = np.abs(((t * 6) % 1) - 0.5 - 0.12 * np.sin(s * TAU * 6)) < 0.04
            col[wave] = rgb("#fff8ee")
        return col
    return f


def gift_box(key, title, base_hex, ribbon_hex, pattern, gives, desc):
    m, a = Mesh(), Atlas(256)
    base, ribbon = rgb(base_hex), rgb(ribbon_hex)
    R_SIDE, R_TOP, R_LIDSIDE, R_BOW = (0, 0, 128, 128), (128, 0, 128, 128), (0, 128, 128, 24), (128, 128, 128, 128)
    wrap = paper(base, ribbon, pattern, sum(map(ord, key)))

    def with_ribbon(fn, cross):
        def f(s, t):
            col = fn(s, t)
            band = np.abs(s - 0.5) < 0.09
            if cross: band = band | (np.abs(t - 0.5) < 0.09)
            shine = 1 + 0.18 * np.cos((np.abs(s - 0.5) if not cross else np.minimum(np.abs(s - 0.5), np.abs(t - 0.5))) / 0.09 * math.pi / 2)
            col[band] = (ribbon * shine[..., None])[band]
            return col
        return f
    a.paint(R_SIDE, with_ribbon(wrap, False))
    a.paint(R_TOP, with_ribbon(wrap, True))
    a.paint(R_LIDSIDE, with_ribbon(wrap, False))
    a.paint(R_BOW, lambda s, t: ribbon * (0.85 + 0.25 * np.sin(s * math.pi) + vnoise(s, t, 8, 7, 2) * 0.05)[..., None])
    rs = lambda r: region(r, 256)
    # the box sits on top of the head (a little sunk into its round top), the lid a little wider
    box(m, (0, 2.75, 0), (0.6, 0.42, 0.6), lambda side: rs(R_TOP) if side in ("top", "bottom") else rs(R_SIDE))
    box(m, (0, 2.99, 0), (0.66, 0.1, 0.66), lambda side: rs(R_TOP) if side in ("top", "bottom") else rs(R_LIDSIDE))
    # the bow: two loops and two short tails
    for side in (1, -1):
        loop = [(side * (0.02 + 0.08 * (1 - math.cos(TAU * k / 24))), 3.055 + 0.07 * math.sin(TAU * k / 24), 0.0) for k in range(25)]
        tube(m, loop, lambda t: 0.028, 10, rs(R_BOW), shape=(1.0, 0.45), twist_up=(0, 0, 1))
        tail = [(side * 0.03 + side * 0.11 * t, 3.05 - 0.02 * t, 0.04 + 0.1 * t) for t in np.linspace(0, 1, 6)]
        tube(m, tail, lambda t: 0.03, 8, rs(R_BOW), shape=(1.0, 0.3), caps=True, twist_up=(0, 1, 0))
    sphere(m, (0, 3.055, 0), 0.04, 12, rs(R_BOW), squash=(1, 0.8, 1))
    item = finish(m, a, "item-xmas26-gift-" + key, "hat", "Christmas 2026 Gift: " + title, desc,
                  title + " Gift 2026 Texture", quality=90)
    item["giftItem"] = gives
    return item


def build():
    hats = [santa_hat(), reindeer_antlers(), elf_hat(), snowflake_crown(), candy_cane_scarf(), gingerbread_buddy()]
    for h in hats: h["exclusive"] = True
    boxes = [gift_box(*w) for w in WRAPS]
    for b in boxes:
        b["price"] = 50
        b["offsaleAt"] = CHRISTMAS_DAY
    # The Santa bundle: its own hat (darker and less floppy than the gift box one), a beard,
    # the suit, and a new body. Its pieces only come with it (Exclusive).
    hat = santa_hat("item-xmas26-santa-suit-hat", "Santa's Hat 2026",
                    "Santa's own hat, deep red with a white trim. Comes with the Santa bundle, Christmas 2026.", "#a50f18", 0.6)
    beard = santa_beard()
    shirt = {"id": "item-xmas26-santa-suit-shirt", "kind": "shirt", "name": "Santa Suit Shirt 2026",
             "description": "Santa's red coat with white fur, a black belt and gold buckle, and black gloves. Comes with the Santa bundle, Christmas 2026.",
             "image": base64.b64encode(santa_shirt().png()).decode()}
    pants = {"id": "item-xmas26-santa-suit-pants", "kind": "pants", "name": "Santa Suit Pants 2026",
             "description": "Santa's red trousers and shiny black boots. Comes with the Santa bundle, Christmas 2026.",
             "image": base64.b64encode(santa_pants().png()).decode()}
    parts = [hat, beard, shirt, pants]
    for x in parts: x["exclusive"] = True
    bundle = {"id": "item-xmas26-santa-bundle", "kind": "bundle", "name": "Santa Claus 2026",
              "description": "Be Santa! A new body with a big round belly and chunky boots, Santa's red suit, his fluffy beard and his hat. Christmas 2026.",
              "price": 250, "offsaleAt": NEW_YEAR,
              "bundle": {"items": [x["id"] for x in parts], "body": santa_body()}}
    return hats, boxes, parts, bundle


# --- pictures (a small software renderer: the real mesh and texture, lit) ---------------
def smooth_normals(v, faces):
    n = np.zeros_like(v)
    for f in faces:
        for i in range(1, len(f) - 1):
            a, b, c = v[f[0]], v[f[i]], v[f[i + 1]]
            fn = np.cross(b - a, c - a)
            for k in (f[0], f[i], f[i + 1]): n[k] += fn
    l = np.linalg.norm(n, axis=1, keepdims=True)
    return n / np.maximum(l, 1e-12)


def render(item, size=512, ss=2):
    mesh, atlas = item["mesh"], item["atlas"]
    v = np.array(mesh.v)
    nrm = smooth_normals(v, mesh.f)
    tex = atlas.px
    TH, TW = tex.shape[:2]
    c = (v.min(0) + v.max(0)) / 2
    rad = np.linalg.norm(v - c, axis=1).max()
    eye_dir = np.array([0.55, 0.38, 1.0]); eye_dir /= np.linalg.norm(eye_dir)
    fwd = -eye_dir
    right = np.cross(fwd, [0, 1, 0]); right /= np.linalg.norm(right)
    up = np.cross(right, fwd)
    W = size * ss
    dist = rad * 3.2
    eye = c + eye_dir * dist
    rel = v - eye
    cz = rel @ fwd
    f = (W / 2) / (rad * 1.12 / dist)
    sx = W / 2 + (rel @ right) / cz * f
    sy = W / 2 - (rel @ up) / cz * f
    img = np.zeros((W, W, 3)); zb = np.full((W, W), np.inf)
    bg_top, bg_bot = rgb("#f4f5f7"), rgb("#dfe3e8")
    yy = np.linspace(0, 1, W)[:, None, None]
    img[:] = bg_top * (1 - yy) + bg_bot * yy
    light = np.array([0.4, 0.8, 0.6]); light /= np.linalg.norm(light)
    for fi, face in enumerate(mesh.f):
        uvs = mesh.uv[fi]
        for i in range(1, len(face) - 1):
            ids = (face[0], face[i], face[i + 1])
            tuv = (uvs[0], uvs[i], uvs[i + 1])
            x = np.array([sx[k] for k in ids]); y = np.array([sy[k] for k in ids]); z = np.array([cz[k] for k in ids])
            area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])
            if abs(area) < 1e-9: continue
            x0, x1 = int(max(0, np.floor(x.min()))), int(min(W - 1, np.ceil(x.max())))
            y0, y1 = int(max(0, np.floor(y.min()))), int(min(W - 1, np.ceil(y.max())))
            if x0 > x1 or y0 > y1: continue
            py, px = np.mgrid[y0:y1 + 1, x0:x1 + 1] + 0.5
            w0 = ((x[1] - px) * (y[2] - py) - (x[2] - px) * (y[1] - py)) / area
            w1 = ((x[2] - px) * (y[0] - py) - (x[0] - px) * (y[2] - py)) / area
            w2 = 1 - w0 - w1
            inside = (w0 >= -1e-6) & (w1 >= -1e-6) & (w2 >= -1e-6)
            if not inside.any(): continue
            iz = w0 / z[0] + w1 / z[1] + w2 / z[2]   # perspective-correct
            depth = 1 / iz
            sub = zb[y0:y1 + 1, x0:x1 + 1]
            ok = inside & (depth < sub)
            if not ok.any(): continue
            p0, p1, p2 = w0 / z[0] / iz, w1 / z[1] / iz, w2 / z[2] / iz
            u = p0 * tuv[0][0] + p1 * tuv[1][0] + p2 * tuv[2][0]
            vv = p0 * tuv[0][1] + p1 * tuv[1][1] + p2 * tuv[2][1]
            tx = np.clip((u * TW).astype(int), 0, TW - 1); ty = np.clip(((1 - vv) * TH).astype(int), 0, TH - 1)
            col = tex[ty, tx]
            n = p0[..., None] * nrm[ids[0]] + p1[..., None] * nrm[ids[1]] + p2[..., None] * nrm[ids[2]]
            n /= np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-9)
            facing = (n @ -fwd) < 0
            n[facing] *= -1   # (seen from behind: light the side we see)
            diff = np.clip(n @ light, 0, 1)
            h = light - fwd; h /= np.linalg.norm(h)
            spec = np.clip(n @ h, 0, 1) ** 40 * 0.18
            shade = col * (0.42 + 0.68 * diff)[..., None] + spec[..., None]
            img[y0:y1 + 1, x0:x1 + 1][ok] = np.clip(shade[ok], 0, 1)
            sub[ok] = depth[ok]
    im = Image.fromarray((img * 255).astype(np.uint8), "RGB")
    return im.resize((size, size), Image.LANCZOS)


def main():
    hats, boxes, parts, bundle = build()
    out = {"format": "gbitems", "version": 1, "event": "Christmas 2026",
           "note": "Made by tools/make_christmas_2026.py (meshes and textures made in code). Don't edit by hand.",
           "decals": DECALS, "items": []}
    for it in hats + boxes + parts + [bundle]:
        e = {k: it[k] for k in ("id", "kind", "name", "description", "accessory", "image", "bundle") if k in it}
        for k in ("exclusive", "giftItem", "price", "offsaleAt"):
            if k in it: e[k] = it[k]
        out["items"].append(e)
    hats = hats + [x for x in parts if "mesh" in x]
    OUT.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(out, separators=(",", ":"))
    OUT.write_text(text)
    print(f"wrote {OUT.relative_to(ROOT)}: {len(out['items'])} items, {len(DECALS)} textures, {len(text) // 1024} KB")
    for it in hats + boxes:
        print(f"  {it['id']}: {len(it['mesh'].v)} points, {len(it['mesh'].f)} faces")
    if "--preview" in sys.argv:
        d = Path(sys.argv[sys.argv.index("--preview") + 1])
        d.mkdir(parents=True, exist_ok=True)
        for it in hats + boxes:
            render(it).save(d / (it["id"][len("item-xmas26-"):] + ".png"))
            it["atlas"].image().save(d / (it["id"][len("item-xmas26-"):] + "-texture.png"))
        for x in parts:
            if "image" in x: Path(d / (x["id"][len("item-xmas26-"):] + ".png")).write_bytes(base64.b64decode(x["image"]))
        print("pictures in", d)


if __name__ == "__main__":
    main()
