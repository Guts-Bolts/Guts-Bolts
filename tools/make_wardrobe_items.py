#!/usr/bin/env python3
"""Builds assets/wardrobe/wardrobe-items.gbitems: a wardrobe of everyday mesh hairstyles,
hats and accessories for avatars. Like the Christmas 2026 items, every item is one real mesh
(made here, point by point) with its own painted texture (also made here, pixel by pixel):
no AI pictures, no imported models, nobody else's designs. Run it from the repository root:

    python3 tools/make_wardrobe_items.py                 rebuild the items file
    python3 tools/make_wardrobe_items.py --preview DIR   also draw each item, alone and worn

Both servers read the file (worker/server.js and src/server/Server.cpp, addEventItems):
  decals  the textures, as Decal items (each item's part points at its own with "gb:<id>")
  items   the hairstyles, hats and accessories (free: staff can set a price on each item's page)

Units are studs, measured from the character's feet; the character faces +Z, so its right
side is -X. The head is 0.72 wide and 0.65 tall, centred 2.325 up (its top is at about 2.65);
the face is on its front (z = 0.36), the eyes about 2.38 up. The torso is 1 wide and 0.5 deep,
from 1.0 to 2.0 up (the neck is at 2.0); the arms are 0.5 wide beside it (centred at x = +-0.75).

The shape helpers and the small software renderer are the Christmas 2026 ones
(tools/make_christmas_2026.py), so both sets look and fit the same.
"""
import base64
import importlib.util
import io
import json
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets/wardrobe/wardrobe-items.gbitems"
PREFIX = "item-wardrobe-"

_spec = importlib.util.spec_from_file_location("xmas", ROOT / "tools/make_christmas_2026.py")
X = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(X)
Mesh, Atlas, region, grid, lathe, sphere, tube, box, flat_shape, lumps = (
    X.Mesh, X.Atlas, X.region, X.grid, X.lathe, X.sphere, X.tube, X.box, X.flat_shape, X.lumps)
vnoise, rgb, mix, fill, velvet, fur, knit, sparkle = X.vnoise, X.rgb, X.mix, X.fill, X.velvet, X.fur, X.knit, X.sparkle
TAU = math.pi * 2

HEAD_Y, HEAD_TOP, HEAD_R = 2.325, 2.65, 0.36

ITEMS, DECALS = [], []


def finish(mesh, atlas, key, kind, name, desc, quality=88, material="SmoothPlastic"):
    """The mesh -> one MeshPart (points from -0.5 to 0.5, sized and placed by the part), its
    texture -> a Decal, and the accessory file the catalog item holds (like the Christmas ones)."""
    item_id = PREFIX + key
    v = np.array(mesh.v)
    lo, hi = v.min(0), v.max(0)
    size = np.maximum(hi - lo, 0.02)
    center = (lo + hi) / 2
    unit = (v - center) / size
    decal_id = "decal-wardrobe-" + key
    buf = io.BytesIO()
    atlas.image().save(buf, "JPEG", quality=quality, optimize=True)
    DECALS.append({"id": decal_id, "name": name + " Texture", "description": "The texture of the " + name + " (Wardrobe).",
                   "data": base64.b64encode(buf.getvalue()).decode()})
    r4 = lambda x: round(float(x), 4)
    r3 = lambda x: round(float(x), 3)
    part = {"id": 2, "name": name.replace(" ", "").replace("'", ""), "kind": "Part", "shape": "Mesh",
            "pos": [r4(c) for c in center], "rot": [0, 0, 0], "size": [r4(c) for c in size],
            "mesh": {"v": [r3(x) for p in unit for x in p], "f": mesh.f,
                     "uv": [[r3(x) for c in face for x in c] for face in mesh.uv], "smooth": True},
            "color": [1, 1, 1], "material": material, "texture": "gb:" + decal_id,
            "anchored": True, "canCollide": False}
    acc = {"format": "gbaccessory", "version": 1, "kind": kind,
           "node": {"id": 1, "name": part["name"], "kind": "Model", "pos": [0, 0, 0], "rot": [0, 0, 0],
                    "size": [1, 1, 1], "children": [part]}}
    item = {"id": item_id, "kind": kind, "name": name, "description": desc, "price": 0,
            "accessory": acc, "mesh": mesh, "atlas": atlas}
    ITEMS.append(item)
    return item


# --- painting -------------------------------------------------------------------------------
def strands(base, seed, along_t=True, shine=0.22, count=70, dark=0.55):
    """Hair: lots of thin strands of slightly different shades, a soft shine band across them,
    and darker roots (t = 0 at the roots when along_t)."""
    def f(s, t):
        a, b = (t, s) if along_t else (s, t)
        wav = b + 0.012 * np.sin(a * 9 + vnoise(s, t, 3, seed) * 4)
        streak = vnoise(wav * 0 + wav, a * 0.08, count, seed + 1, 2) * 0.5 + 0.5
        fine = np.sin(wav * TAU * count * 1.7) * 0.5 + 0.5
        k = 0.72 + 0.22 * streak + 0.08 * fine
        band = np.exp(-((a - 0.32 - 0.05 * np.sin(b * TAU * 2)) / 0.07) ** 2) * shine
        root = dark + (1 - dark) * np.clip(a * 3.0, 0, 1)
        return base * (k * root)[..., None] + band[..., None]
    return f


def stubble(base, seed):
    """A very short buzz cut: dark dots on a skin-tinted scalp shade."""
    def f(s, t):
        n = vnoise(s, t, 120, seed, 2) * 0.5 + 0.5
        dots = (np.sin(s * 900 + np.sin(t * 700) * 3) * np.sin(t * 860 + np.sin(s * 640) * 3) > 0.35)
        col = base * (0.85 + 0.25 * n)[..., None]
        col[dots] *= 0.7
        return col
    return f


def metal(base, seed, brushed=True):
    def f(s, t):
        n = vnoise(s, t, 8, seed) * 0.08
        lines = vnoise(s * 0.02, t, 160, seed + 1, 1) * 0.06 if brushed else 0
        sheen = 0.18 * np.exp(-((t - 0.35) / 0.12) ** 2)
        return base * (0.9 + n + lines)[..., None] + sheen[..., None]
    return f


def stripes_across(colors, count, seed, along_t=True, soft=0.0):
    def f(s, t):
        a = t if along_t else s
        band = np.floor(a * count).astype(int) % len(colors)
        col = np.stack([np.choose(band, [c[i] for c in colors]) for i in range(3)], -1)
        return col * (0.92 + vnoise(s, t, 20, seed, 2) * 0.08)[..., None]
    return f


def woven(base, seed, cells=36):
    """Straw: a basket weave of light and dark bands."""
    def f(s, t):
        u, v = s * cells, t * cells
        over = ((np.floor(u) + np.floor(v)) % 2) == 0
        ridge = np.where(over, np.sin((u % 1) * math.pi), np.sin((v % 1) * math.pi))
        k = 0.78 + 0.25 * ridge + vnoise(s, t, 30, seed, 2) * 0.06
        return base * k[..., None]
    return f


# --- hair -------------------------------------------------------------------------------------
# Hair is built the way hand-made avatar hair is: a soft, round cap over the head, and on top of
# it lots of separate clumps ("locks"): wide at the root, tapering to a point, each a curved
# ribbon with a rounded top and a flatter underside, so it catches the light like a real clump of
# hair. The clumps break up the outline (spikes, swoops, flicks, tails), so the hair never reads
# as a box. Each lock gets painted strands, darker at the root, lighter at the tip, with a sheen.

HEAD_C = np.array((0.0, HEAD_Y, 0.0))
CAP = (2.50, 2.79, 0.395, 1.0)   # the cap: seam height (its widest ring), top, side radius, roundness
#                                  (1 = a round dome; less is squarer and hugs the head closer)


def _cap_raw(th, v, prof):
    seam, top, rs, e = prof
    if v <= 1.0:
        a = v * math.pi / 2
        sa, ca = math.sin(a), math.cos(a)
        r, y, s = rs * sa ** e, seam + (top - seam) * ca ** e, sa
    else:   # below the seam: on down the sides (0.1 of v = 0.05 studs), very slightly narrower
        r, y, s = rs - 0.012 * (v - 1), seam - 0.5 * (v - 1), 1.0
    back = 1.0 + 0.07 * max(0.0, -math.cos(th)) * s   # fuller at the back of the head, like a skull
    return np.array((r * back * math.sin(th), y, r * back * math.cos(th)))


def cap_point(th, v, off=0.0, prof=CAP):
    """A point on the cap (theta = 0 at the face, v = 0 at the crown, 1 at the seam, more = lower
    down the sides), moved `off` out from it. Returns (point, outward direction)."""
    p = _cap_raw(th, v, prof)
    e = 1e-3
    n = np.cross(_cap_raw(th + e, v, prof) - _cap_raw(th - e, v, prof),
                 _cap_raw(th, v + e, prof) - _cap_raw(th, max(0.0, v - e), prof))
    ln = np.linalg.norm(n)
    n = n / ln if ln > 1e-12 else np.array((0.0, 1.0, 0.0))
    if np.dot(n, p - np.array((0.0, min(p[1], HEAD_Y), 0.0))) < 0: n = -n
    return p + n * off, n


def v_at(h, prof=CAP):
    """The cap's v at height h (on the dome, or below the seam)."""
    seam, top, _, e = prof
    if h >= seam:
        return math.acos(min(1.0, ((h - seam) / (top - seam)) ** (1 / e))) / (math.pi / 2)
    return 1.0 + (seam - h) / 0.5


def cap(mesh, uv, bottom, off=0.0, prof=CAP, seg=48, rings=16):
    """The cap itself, from the crown down to bottom(theta) (a height), painted crown -> edge."""
    def P(i, j):
        th = TAU * i / seg
        return tuple(cap_point(th, v_at(bottom(th % TAU), prof) * j / rings, off, prof)[0])
    grid(mesh, P, seg, rings, uv)


def keep_out(p, margin=0.025, prof=CAP):
    """Pushes a point out of the cap (and so out of the head), keeping its direction."""
    seam, top, rs, _ = prof
    x, y, z = p
    d = math.hypot(x, z)
    if y >= seam:
        ex, ey = d / (rs + margin), (y - seam) / (top - seam + margin)
        q = math.hypot(ex, ey)
        if q < 1.0:
            if q < 1e-6: return np.array((x, top + margin, z))
            d, y = d / q, seam + (y - seam) / q
    elif y > 1.98 and d < rs + margin:
        d = rs + margin
    k = d / math.hypot(x, z) if math.hypot(x, z) > 1e-6 else 0.0
    return np.array((x * k, y, z * k)) if k else np.array((x, y, z + d))


def lock(mesh, uv, spine, width, thick, nu=3, under=0.35):
    """One clump of hair along spine points: width(t) across, thick(t) out, t = 0 at the root.
    A rounded top sheet and a flatter underside meet at its two edges."""
    pts = [np.array(p, float) for p in spine]
    n = len(pts)
    frames, prev = [], None
    for k in range(n):
        d = pts[min(k + 1, n - 1)] - pts[max(k - 1, 0)]
        T = d / (np.linalg.norm(d) or 1)
        o = pts[k] - np.array((0.0, min(pts[k][1], HEAD_Y), 0.0))   # out from the head
        N = o - T * np.dot(T, o)
        if np.linalg.norm(N) < 1e-6: N = prev if prev is not None else np.array((0.0, 0.0, 1.0))
        N = N / np.linalg.norm(N)
        if prev is not None:   # no sudden flips along the lock
            N = N + prev * 0.6
            N = N - T * np.dot(T, N)
            N /= np.linalg.norm(N)
        prev = N
        frames.append((np.cross(T, N), N))

    def sheet(sign, k_under):
        def P(i, k):
            u = -1 + 2 * i / nu
            t = k / (n - 1)
            B, N = frames[k]
            w, h = max(width(t), 0.003), max(thick(t), 0.002)
            bulge = math.sqrt(max(0.0, 1 - u * u))
            return tuple(pts[k] + B * w * u * sign + N * h * bulge * k_under)
        return P
    grid(mesh, sheet(1, 1.0), nu, n - 1, uv, orient=False)          # the top (faces point out)
    grid(mesh, sheet(-1, -under), nu, n - 1, uv, orient=False)      # the underside (faces point in)


def taper(w0, belly=0.25, power=0.9, root=0.55):
    """A lock's width or thickness: from `root` of w0 at the root (so its end tucks in), up to
    w0 and a little fuller along, then to a point at the tip."""
    def f(t):
        k = min(1.0, t / 0.18)
        return w0 * (root + (1 - root) * k * k * (3 - 2 * k)) * (1 + belly * math.sin(math.pi * t)) * (1 - t) ** power
    return f


def path_on_cap(th, v, off, n=9, prof=CAP, margin=0.02):
    """Spine points that follow the cap: th(t), v(t), off(t) for t = 0..1."""
    return [keep_out(cap_point(th(k / (n - 1)), v(k / (n - 1)), off(k / (n - 1)), prof)[0], margin, prof)
            for k in range(n)]


def lerp(a, b):
    return lambda t: a + (b - a) * t


def eased(a, b, p):
    return lambda t: a + (b - a) * t ** p


def lifted(root=-0.012, mid=0.03, tip=0.03):
    return lambda t: root * (1 - t) + tip * t + mid * math.sin(math.pi * t)


def bezier(p0, p1, p2, p3, n=10):
    p0, p1, p2, p3 = (np.array(p, float) for p in (p0, p1, p2, p3))
    out = []
    for k in range(n):
        t = k / (n - 1)
        out.append((1 - t) ** 3 * p0 + 3 * (1 - t) ** 2 * t * p1 + 3 * (1 - t) * t ** 2 * p2 + t ** 3 * p3)
    return out


def hair_paint(base, seed, shine=0.24, grooves=3, tip_light=0.35):
    """Painted hair for a lock (or the cap): t = 0 at the root, 1 at the tip; s across.
    A few deep grooves between strand groups, fine strands, a dark root, a lighter tip, a sheen."""
    def f(s, t):
        wob = 0.03 * np.sin(t * 7 + vnoise(s, t, 3, seed) * 3)
        g = np.cos((s + wob) * TAU * grooves + seed) * 0.5 + 0.5
        fine = vnoise((s + wob) * 1.0, t * 0.05, 60, seed + 1, 2) * 0.5 + 0.5
        k = 0.78 + 0.16 * g + 0.12 * fine
        root = 0.62 + 0.38 * np.clip(t * 2.2, 0, 1)
        tip = 1 + tip_light * np.clip((t - 0.55) / 0.45, 0, 1) ** 1.5
        edge = 1 - 0.18 * (np.abs(s - 0.5) * 2) ** 4
        band = np.exp(-((t - 0.3 - 0.06 * np.sin(s * TAU * 2 + seed)) / 0.07) ** 2) * shine
        return base * (k * root * tip * edge)[..., None] + band[..., None]
    return f


class Hair:
    """One hairstyle: a cap and its locks, with two shades of painted lock (for variety)."""

    def __init__(self, base, seed, shine=0.24, cap_shine=None, tie=None):
        self.m, self.a, self.seed = Mesh(), Atlas(), seed
        self.rng = np.random.default_rng(seed)
        R_CAP, R_L1, R_L2, R_TIE = (0, 0, 512, 160), (0, 160, 256, 352), (256, 160, 192, 352), (448, 160, 64, 352)
        self.a.paint(R_CAP, hair_paint(base, seed, shine if cap_shine is None else cap_shine, grooves=24, tip_light=0.1))
        self.a.paint(R_L1, hair_paint(base, seed + 1, shine))
        self.a.paint(R_L2, hair_paint(base * 0.9, seed + 2, shine * 0.8, grooves=2))
        self.a.paint(R_TIE, tie if tie is not None else fill(base * 0.5))
        self.cap_uv, self.uvs, self.tie_uv = region(R_CAP), (region(R_L1), region(R_L2)), region(R_TIE)
        self.count = 0

    def cap(self, bottom, prof=CAP, off=0.0):
        cap(self.m, self.cap_uv, bottom, off, prof)

    def lock(self, spine, w, h, nu=3, under=0.35):
        lock(self.m, self.uvs[self.count % 2], spine, w, h, nu, under)
        self.count += 1

    def u(self, a, b):
        return float(self.rng.uniform(a, b))


def around(th, front, side, back, front_width=1.3):
    """A height that goes front (theta = 0) -> side (+-90 degrees) -> back (180), smoothly."""
    c = math.cos(th)
    if c >= 0:
        k = min(1.0, (1 - c) / (1 - math.cos(front_width)))
        return front + (side - front) * (k * k * (3 - 2 * k))
    return side + (back - side) * (-c)


def wrap(th):
    """theta into -pi..pi (so 0 is the face and +-pi the back)."""
    return (th + math.pi) % TAU - math.pi


def combed_back(h, n, tie, prof=CAP, w=0.12, front=0.97, lift=0.0, spread=0.12, tie_z=-0.43):
    """Locks from all round the hairline (and a second row from the top), combed back over the
    cap to the nape at height `tie`: for ponytails, braids and slicked-back hair."""
    T = np.array((0.0, tie, tie_z))
    for row, (cnt, v_add) in enumerate(((n, 0.0), (n // 2, -0.45))):
        for k in range(cnt):
            th0 = -2.6 + 5.2 * (k + 0.5) / cnt + h.u(-0.06, 0.06)
            v0 = (front if abs(th0) < 1.4 else front + 0.12 * (abs(th0) - 1.4)) + v_add
            p0, _ = cap_point(th0, v0, -0.012, prof)
            cf = max(0.0, math.cos(th0)) * (1 if row == 0 else 0.5)
            lf = lift * cf * (1 if row == 0 else 0)
            p1 = p0 + np.array((0.0, 0.3 * cf + 0.04 + lf, -0.12 - 0.1 * cf))
            p2 = np.array((p0[0] * 0.6, tie + 0.27 + 0.2 * cf + lf * 0.5, -0.33))
            p3 = T + np.array((p0[0] * spread, 0.02, 0.0))
            sp = [keep_out(p, 0.022 + 0.01 * row, prof) for p in bezier(p0, p1, p2, p3, 13)]
            h.lock(sp, taper(w * h.u(0.9, 1.15), 0.25, 0.5), taper(0.05, 0.25, 0.5))


def buzz_cut():
    m, a = Mesh(), Atlas()
    R_ALL = (0, 0, 512, 512)
    a.paint(R_ALL, stubble(rgb("#3b2a22"), 101))
    prof = (2.52, 2.75, 0.38, 1.0)   # close to the head, but round over the top
    cap(m, region(R_ALL), lambda th: around(th, 2.57, 2.27, 2.16), 0.0, prof, seg=56, rings=18)
    return finish(m, a, "buzz-cut", "hair", "Short Buzz Cut",
                  "A neat, very short buzz cut that hugs the head, with a crisp hairline. Goes with everything.")


def pixie_cut():
    h = Hair(rgb("#e2b45c"), 111, shine=0.3)
    prof = (2.5, 2.77, 0.39, 1.0)
    h.cap(lambda th: around(th, 2.53, 2.3, 2.2), prof)
    # short layers all over, swept towards the character's left (+X) and forward
    for k in range(30):
        th0 = h.u(-math.pi, math.pi)
        v0 = h.u(0.0, 0.75)
        sweep = 0.55 + 0.25 * math.cos(th0)   # most sweep over the forehead
        th1 = th0 + sweep
        front = math.cos(wrap(th1))
        v1 = min(1.05 if front > 0.5 else 1.35, v0 + h.u(0.55, 0.8))
        h.lock(path_on_cap(lerp(th0, th1), eased(v0, v1, 1.3), lifted(-0.01, 0.035, h.u(0.03, 0.06)), prof=prof),
               taper(h.u(0.1, 0.13)), taper(0.05))
    for k in range(9):   # the fringe: pointed tips over the forehead, longer on the left
        th0 = -0.9 + 1.5 * k / 8
        h.lock(path_on_cap(lerp(th0, th0 + 0.5), eased(0.45, 1.0 + 0.08 * (k / 8), 1.4), lifted(-0.01, 0.03, 0.04), prof=prof),
               taper(0.1, 0.3), taper(0.045))
    return finish(h.m, h.a, "pixie-cut", "hair", "Golden Pixie Cut",
                  "A short golden pixie cut in soft, swept layers, with a pointed fringe brushed over to one side.")


def messy_hair():
    h = Hair(rgb("#6b4a2b"), 171, shine=0.2)
    h.cap(lambda th: around(th, 2.52, 2.3, 2.18))
    for k in range(46):   # tufts every which way, mostly down and out, tips sticking out
        th0 = h.u(-math.pi, math.pi)
        v0 = math.sqrt(h.u(0.0, 0.7))
        th1 = th0 + h.u(-0.6, 0.6)
        v1 = v0 + h.u(0.35, 0.65)
        if math.cos(wrap(th1)) > 0.45: v1 = min(v1, 1.04)   # keep the eyes clear
        h.lock(path_on_cap(lerp(th0, th1), eased(v0, v1, 1.2), lifted(-0.01, 0.04, h.u(0.05, 0.11)), prof=CAP),
               taper(h.u(0.09, 0.13), 0.3), taper(0.05, 0.3))
    for k in range(7):   # a few strays standing up on top
        th0, v0 = h.u(-math.pi, math.pi), h.u(0.05, 0.35)
        p, n = cap_point(th0, v0, -0.01)
        d = n + np.array((h.u(-0.4, 0.4), 0.5, h.u(-0.5, 0.2)))
        d /= np.linalg.norm(d)
        L = h.u(0.13, 0.2)
        h.lock(bezier(p, p + d * L * 0.4, p + d * L * 0.8 + np.array((0, -0.02, -0.03)), p + d * L + np.array((0, -0.05, -0.05)), 8),
               taper(0.08, 0.2), taper(0.04, 0.2))
    return finish(h.m, h.a, "messy-hair", "hair", "Messy Bedhead",
                  "Soft brown hair in a just-woke-up mess of tufts and flicks.")


def spiky_hair():
    h = Hair(rgb("#cfe3f2"), 181, shine=0.32)
    h.cap(lambda th: around(th, 2.53, 2.32, 2.2))
    for k in range(16):   # a flat layer under the spikes
        th0 = h.u(-math.pi, math.pi)
        v0 = h.u(0.1, 0.6)
        v1 = min(v0 + 0.6, 1.05 if math.cos(th0) > 0.4 else 1.3)
        h.lock(path_on_cap(lerp(th0, th0 + h.u(-0.2, 0.2)), lerp(v0, v1), lifted(-0.01, 0.03, 0.05)),
               taper(0.12), taper(0.045))
    rows = [(0.08, 5, 0.27), (0.35, 9, 0.27), (0.62, 11, 0.25), (0.88, 13, 0.2)]
    for v0, cnt, L0 in rows:   # spikes in rings, swept up and back
        for k in range(cnt):
            th0 = wrap(TAU * (k + 0.5 * (cnt % 2)) / cnt + v0 * 2)
            p, n = cap_point(th0, v0, -0.015)
            back = np.array((0.0, 0.55 if v0 < 0.5 else 0.25, -0.45))
            if math.cos(th0) > 0.5 and v0 > 0.5: back = np.array((0.0, 0.7, -0.1))   # the front ones flick up
            d = n + back
            d /= np.linalg.norm(d)
            L = L0 * h.u(0.85, 1.15)
            bend = np.array((0.0, -0.06, -0.05)) * L / 0.3
            h.lock(bezier(p, p + d * L * 0.35, p + d * L * 0.75 + bend * 0.5, p + d * L + bend, 9),
                   lambda t, w0=h.u(0.11, 0.14): w0 * (1 - t) ** 1.1, lambda t: 0.065 * (1 - t) ** 1.1)
    return finish(h.m, h.a, "spiky-hair", "hair", "Frosty Spikes",
                  "Icy, silver-blue hair in big spikes swept up and back.")


def curtain_bangs():
    h = Hair(rgb("#9c3d1f"), 141, shine=0.26)
    h.cap(lambda th: around(th, 2.6, 2.25, 2.05))

    def end_h(th):   # where each lock ends: above the shoulders at the sides, lower at the back
        c = math.cos(th)
        return 1.8 if c < -0.65 else 2.05

    # under layer: long straight locks all round the sides and back
    for k in range(22):
        th0 = wrap(0.85 + (TAU - 1.7) * (k + 0.5) / 22)
        hh = end_h(th0) + h.u(-0.03, 0.03)
        h.lock(path_on_cap(lerp(th0, th0 * 1.0), eased(0.3, v_at(hh), 1.0), lifted(-0.01, 0.02, 0.05), n=13),
               taper(0.15, 0.1, 0.6), taper(0.045, 0.1, 0.6))
    # top layer: from the middle parting down both sides
    for side in (-1, 1):
        for k in range(9):
            th0 = side * (0.15 + 2.7 * k / 8)
            th1 = side * max(abs(th0) * 1.05, 0.9)
            hh = end_h(th1) + 0.04 + h.u(-0.03, 0.03)
            h.lock(path_on_cap(lerp(th0, th1), eased(0.12 + 0.2 * (1 - k / 8) ** 2, v_at(hh), 1.35),
                               lifted(-0.01, 0.035, 0.06), n=13),
                   taper(0.14, 0.15, 0.6), taper(0.05, 0.15, 0.6))
        # the curtains: from the parting, out across the forehead and down beside the face
        for k in range(3):
            th0 = side * (0.06 + 0.1 * k)
            h.lock(path_on_cap(lerp(th0, side * (0.75 + 0.12 * k)), lambda t, k=k: 0.55 + (v_at(2.15 + 0.05 * k) - 0.55) * t ** 2.2,
                               lifted(-0.01, 0.045, 0.06), n=13),
                   taper(0.12, 0.25, 0.7), taper(0.05, 0.2, 0.7))
    return finish(h.m, h.a, "curtain-bangs", "hair", "Copper Curtain Bangs",
                  "Long, straight copper hair, parted in the middle, with curtain bangs that sweep out to frame the face.")


def side_fringe():
    h = Hair(rgb("#3a2340"), 191, shine=0.3)
    h.cap(lambda th: around(th, 2.58, 2.25, 2.12))
    for k in range(20):   # jaw length all round the sides and back, tips flicked out
        th0 = wrap(1.0 + (TAU - 2.0) * (k + 0.5) / 20)
        hh = 2.1 + h.u(-0.03, 0.03) - 0.05 * max(0.0, -math.cos(th0))
        h.lock(path_on_cap(lerp(th0, th0), eased(h.u(0.2, 0.45), v_at(hh), 1.1), lifted(-0.01, 0.025, 0.09), n=12),
               taper(0.14, 0.15, 0.7), taper(0.05, 0.15, 0.7))
    for k in range(10):   # the crown, combed over from the parting on the left
        th0 = 1.2 + h.u(-0.15, 0.15)
        th1 = h.u(-2.6, 2.6)
        h.lock(path_on_cap(lerp(th0, th1), eased(0.35, 1.1 + 0.4 * (abs(th1) > 1.2), 1.2), lifted(-0.01, 0.035, 0.05), n=11),
               taper(0.14, 0.2, 0.7), taper(0.05, 0.2, 0.7))
    for k in range(6):   # the long fringe: from the parting, across the forehead (above the eyes),
        #                  down past the right side of the face
        th0 = 1.15 - 0.08 * k
        th1 = -0.7 - 0.07 * k
        h.lock(path_on_cap(lerp(th0, th1), lambda t, k=k: 0.5 + 0.5 * t + max(0.0, t - 0.75) * (v_at(2.2 + 0.03 * k) - 1.0) * 4,
                           lifted(-0.01, 0.05, 0.05), n=13),
               taper(0.13, 0.3, 0.7), taper(0.055, 0.2, 0.7))
    return finish(h.m, h.a, "side-fringe", "hair", "Sweeping Side Fringe",
                  "Dark plum hair with a long fringe that sweeps right across the forehead, and flicked-out ends.")


def low_ponytail():
    h = Hair(rgb("#5a3520"), 121, shine=0.24, tie=velvet(rgb("#d6336c"), 123, False))
    prof = (2.5, 2.76, 0.39, 1.0)
    h.cap(lambda th: around(th, 2.53, 2.25, 2.22), prof)
    combed_back(h, 22, 2.27, prof)
    tie = np.array((0.0, 2.27, -0.44))
    sphere(h.m, tuple(tie), 0.075, 14, h.tie_uv, squash=(1.0, 0.75, 0.75))
    for k in range(8):   # the tail: a bunch of locks hanging from the tie, down the back
        a = TAU * k / 8
        off = np.array((0.035 * math.cos(a), 0.03 * math.sin(a), 0.0))
        x = h.u(-0.05, 0.05)
        end = np.array((x * 2, 1.6 + h.u(-0.04, 0.04), -0.43))
        h.lock(bezier(tie + off, tie + off + np.array((0, -0.06, -0.14)), np.array((x, 1.95, -0.55)), end, 12),
               taper(0.07, 0.4, 0.8), taper(0.05, 0.3, 0.8), under=0.8)
    return finish(h.m, h.a, "low-ponytail", "hair", "Low Ponytail",
                  "Chestnut brown hair pulled back into a long, low ponytail with a pink tie.")


def back_braid():
    blond = rgb("#efe2c0")
    h = Hair(blond, 151, shine=0.3, tie=velvet(rgb("#3b6fd6"), 153, False))
    R_BRAID = (448, 160, 64, 176)
    prof = (2.5, 2.76, 0.39, 1.0)
    h.cap(lambda th: around(th, 2.53, 2.25, 2.2), prof)
    combed_back(h, 22, 2.24, prof)
    # the braid: plump segments down the back, leaning one way then the other, smaller towards the end
    y, n = 2.22, 8
    for k in range(n):
        size = 0.075 - 0.0035 * k
        lean = 0.03 * (1 if k % 2 else -1)
        z = -0.45 - 0.02 * math.sin(k / n * math.pi)
        h.lock(bezier((-lean * 2, y + size, z + 0.01), (-lean, y + size * 0.3, z - 0.03), (lean, y - size * 0.6, z - 0.03),
                      (lean * 2, y - size * 1.4, z + 0.01), 7),
               lambda t, s=size: s * 1.1 * math.sin(math.pi * (0.1 + 0.8 * t)) + 0.01, lambda t, s=size: s * 0.7 * math.sin(math.pi * (0.1 + 0.8 * t)),
               nu=4, under=0.9)
        y -= size * 1.5
    sphere(h.m, (0.0, y + 0.04, -0.44), 0.05, 12, h.tie_uv, squash=(1.0, 0.6, 0.9))
    for k in range(5):   # a little tassel below the tie
        a = TAU * k / 5
        p0 = np.array((0.02 * math.cos(a), y + 0.02, -0.44 + 0.02 * math.sin(a)))
        h.lock(bezier(p0, p0 + (0, -0.05, -0.01), p0 + (0.03 * math.cos(a), -0.12, -0.02), p0 + (0.05 * math.cos(a), -0.2, 0.0), 7),
               taper(0.05, 0.3), taper(0.035, 0.3), under=0.8)
    return finish(h.m, h.a, "back-braid", "hair", "Platinum Back Braid",
                  "Platinum blonde hair in one long braid down the back, tied off with a blue band.")


def slicked_back():
    h = Hair(rgb("#141414"), 161, shine=0.5)
    prof = (2.5, 2.8, 0.39, 1.0)
    h.cap(lambda th: around(th, 2.6, 2.3, 2.14), prof)
    combed_back(h, 18, 2.2, prof, w=0.13, front=0.93, lift=0.05, spread=1.1, tie_z=-0.44)
    for k in range(9):   # the ends at the nape, flicking out a little
        x = -0.3 + 0.6 * k / 8
        p0 = keep_out(np.array((x, 2.32, -0.4)), 0.02, prof)
        h.lock(bezier(p0, p0 + (0, -0.05, -0.01), p0 + (x * 0.1, -0.1, -0.02), p0 + (x * 0.15, -0.13, -0.045), 7),
               taper(0.1, 0.2, 0.8), taper(0.035, 0.2, 0.8))
    return finish(h.m, h.a, "slicked-back", "hair", "Glossy Slicked Back",
                  "Shiny black hair combed straight back, with a little lift at the front.")


def long_locs():
    dark = rgb("#2a1a12")

    def loc(s, t):   # twisted rope: diagonal bands, a little lighter at the tips
        tw = np.sin((s * 3 + t * 22) * TAU) * 0.5 + 0.5
        tips = np.clip((t - 0.8) * 5, 0, 1) * 0.25
        return dark * (0.75 + 0.35 * tw + vnoise(s, t, 30, 132, 2) * 0.1)[..., None] + (rgb("#7a4a24") * tips[..., None])
    h = Hair(dark, 131, shine=0.12)
    h.a.paint((0, 160, 448, 352), loc)
    h.cap(lambda th: around(th, 2.55, 2.3, 2.25))
    n = 26
    for k in range(n):   # locs from all over the top, over the cap and down past the shoulders
        th0 = wrap(0.55 + (TAU - 1.1) * (k + 0.5) / n + h.u(-0.05, 0.05))
        c = math.cos(th0)
        hh = (1.55 if c < -0.6 else 2.05) + h.u(-0.05, 0.05)
        r = h.u(0.038, 0.046)
        h.lock(path_on_cap(lerp(th0, th0), eased(h.u(0.05, 0.35), v_at(hh), 1.0), lifted(0.0, 0.03, 0.05 + 0.03 * (c > -0.6)), n=14),
               lambda t, r=r: r * (1 - 0.35 * t), lambda t, r=r: r * (1 - 0.35 * t), nu=5, under=1.0)
    for k in range(10):   # and a few shorter ones falling forward over the top, clear of the face
        th0 = h.u(-0.55, 0.55)
        h.lock(path_on_cap(lerp(th0, th0 * 1.8), eased(0.05, 1.02, 1.0), lifted(0.0, 0.03, 0.04), n=10),
               lambda t: 0.042 * (1 - 0.3 * t), lambda t: 0.042 * (1 - 0.3 * t), nu=5, under=1.0)
    return finish(h.m, h.a, "long-locs", "hair", "Long Locs",
                  "Long dark locs that fall from the crown down past the shoulders, with sun-lightened tips.")


def pigtails():
    h = Hair(rgb("#2b211d"), 201, shine=0.3, tie=velvet(rgb("#3fc5a0"), 203, False))
    h.cap(lambda th: around(th, 2.55, 2.3, 2.2))
    tie_th, tie_v = 1.75, v_at(2.45)
    for side in (-1, 1):
        ties = cap_point(side * tie_th, tie_v, 0.03)[0]
        for k in range(10):   # from the middle parting down to the tie on this side
            th0 = side * (0.1 + 3.0 * k / 9)
            h.lock(path_on_cap(lerp(th0, side * tie_th), lambda t: 0.08 + (tie_v - 0.08) * t ** 1.2, lifted(-0.01, 0.03, 0.0), n=11),
                   taper(0.12, 0.2, 0.5), taper(0.045, 0.2, 0.5))
        sphere(h.m, tuple(ties), 0.06, 12, h.tie_uv)
        for k in range(9):   # the pigtail: a bunch of locks springing out and down
            a = TAU * k / 9
            jit = np.array((0.0, 0.03 * math.sin(a), 0.035 * math.cos(a)))
            p0 = ties + jit + np.array((side * 0.02, 0, 0))
            end = np.array((side * (0.68 + h.u(-0.04, 0.04)), 2.06 + h.u(-0.02, 0.03), ties[2] + 0.09 * math.cos(a)))
            h.lock(bezier(p0, p0 + np.array((side * 0.16, 0.08, 0)), end + np.array((side * 0.03, 0.22, 0)), end, 11),
                   taper(0.09, 0.45, 0.8), taper(0.055, 0.3, 0.8), under=0.8)
    for k in range(11):   # a straight fringe, clear of the eyes
        th0 = -0.95 + 1.9 * k / 10
        h.lock(path_on_cap(lerp(th0, th0 * 1.05), eased(0.4, 1.06, 1.3), lifted(-0.01, 0.035, 0.025)),
               taper(0.1, 0.25, 0.8), taper(0.045, 0.2, 0.8))
    return finish(h.m, h.a, "pigtails", "hair", "Bouncy Pigtails",
                  "Dark brown hair in two bouncy pigtails with mint bobbles, and a straight fringe.")


def propeller_beanie():
    m, a = Mesh(), Atlas()
    R_CAP, R_BRIM, R_PROP = (0, 0, 512, 320), (0, 320, 256, 192), (256, 320, 256, 192)
    panels = [rgb("#e23b3b"), rgb("#f2c230"), rgb("#2f7fd8"), rgb("#2fae5a")]

    def cap(s, t):
        k = (np.floor(s * 4).astype(int)) % 4
        col = np.stack([np.choose(k, [c[i] for c in panels]) for i in range(3)], -1)
        seam = np.abs((s * 4) % 1 - 0.5) > 0.48
        col[seam] *= 0.55
        return col * (0.92 + vnoise(s, t, 14, 171, 2) * 0.08)[..., None]
    a.paint(R_CAP, cap)
    a.paint(R_BRIM, velvet(rgb("#2f7fd8"), 172, False))
    a.paint(R_PROP, metal(rgb("#d8dde3"), 173))
    prof = [(0.0, 0.33), (0.12, 0.31), (0.24, 0.26), (0.33, 0.17), (0.385, 0.07), (0.4, 0.0)]
    lathe(m, prof[::-1], 48, region(R_CAP), center=(0, 2.52, 0))
    # a short brim at the front
    grid(m, lambda i, j: ((0.36 + 0.16 * j) * math.sin((i / 16 - 0.5) * 1.6), 2.53 - 0.03 * j,
                          (0.36 + 0.16 * j) * math.cos((i / 16 - 0.5) * 1.6)), 16, 1, region(R_BRIM))
    # the stalk, a hub and two propeller blades with a twist
    lathe(m, [(0.025, 0.0), (0.025, 0.14), (0.05, 0.14), (0.05, 0.18), (0.0, 0.19)], 16, region(R_PROP), center=(0, 2.84, 0))
    for side in (1, -1):
        grid(m, lambda i, j, side=side: (side * (0.05 + 0.34 * i / 8), 3.0 + side * 0.02 * (j - 0.5) * (1 - i / 10),
                                         (j - 0.5) * (0.12 - 0.04 * i / 8)), 8, 1, region(R_PROP))
    return finish(m, a, "propeller-beanie", "hat", "Propeller Beanie",
                  "A rainbow-panelled beanie with a little brim and a spinny silver propeller on top.")


def graduation_cap():
    m, a = Mesh(), Atlas()
    R_BLACK, R_GOLD = (0, 0, 512, 384), (0, 384, 512, 128)
    a.paint(R_BLACK, velvet(rgb("#1c1c22"), 181, False))
    a.paint(R_GOLD, lambda s, t: rgb("#e3b341") * (0.85 + 0.25 * np.sin(s * TAU * 20) ** 2 + vnoise(s, t, 30, 182, 2) * 0.05)[..., None])
    lathe(m, [(0.405, 0.0), (0.405, 0.12), (0.38, 0.17), (0.0, 0.18)], 40, region(R_BLACK), center=(0, 2.52, 0))
    # the flat square board on top, turned a little so a corner points forward
    ang = math.radians(45)
    hw = 0.48
    corners = [(hw * math.cos(ang + k * math.pi / 2) * math.sqrt(2), hw * math.sin(ang + k * math.pi / 2) * math.sqrt(2)) for k in range(4)]
    for y, flip in ((2.72, False), (2.69, True)):
        verts = [(x, y, z) for x, z in corners]
        f = [[0, 1, 2, 3]] if not flip else [[3, 2, 1, 0]]
        uvp = region(R_BLACK)
        m.piece(verts, f, [[uvp(0, 0), uvp(1, 0), uvp(1, 1), uvp(0, 1)]] if not flip else [[uvp(0, 1), uvp(1, 1), uvp(1, 0), uvp(0, 0)]], orient=True)
    for k in range(4):
        x0, z0 = corners[k]; x1, z1 = corners[(k + 1) % 4]
        uvp = region(R_BLACK)
        m.piece([(x0, 2.72, z0), (x1, 2.72, z1), (x1, 2.69, z1), (x0, 2.69, z0)], [[0, 1, 2, 3]],
                [[uvp(0, 0), uvp(1, 0), uvp(1, 1), uvp(0, 1)]], orient=True)
    # the button and the gold tassel hanging over the side
    sphere(m, (0, 2.735, 0), 0.03, 12, region(R_GOLD), squash=(1, 0.5, 1))
    cord = [(0.0, 2.735, 0.0), (0.17, 2.73, 0.17), (0.3, 2.725, 0.3), (0.35, 2.7, 0.35), (0.36, 2.6, 0.36)]
    tube(m, cord, lambda t: 0.012, 8, region(R_GOLD))
    lathe(m, [(0.0, 0.0), (0.035, 0.01), (0.03, 0.12), (0.045, 0.16), (0.0, 0.17)][::-1], 14, region(R_GOLD), center=(0.36, 2.43, 0.36))
    return finish(m, a, "graduation-cap", "hat", "Graduation Cap",
                  "A black graduation cap with a flat square top and a gold tassel. For every big day.")


def straw_sun_hat():
    m, a = Mesh(), Atlas()
    R_STRAW, R_RIBBON = (0, 0, 512, 400), (0, 400, 512, 112)
    a.paint(R_STRAW, woven(rgb("#e7c982"), 191))
    a.paint(R_RIBBON, velvet(rgb("#f08a9b"), 192, False))
    # a wide, softly drooping brim and a rounded crown
    prof = [(0.0, 0.3), (0.2, 0.29), (0.33, 0.24), (0.39, 0.12), (0.4, 0.02), (0.55, 0.0), (0.75, -0.04), (0.88, -0.1), (0.9, -0.13)]
    lathe(m, prof[::-1], 64, region(R_STRAW), center=(0, 2.54, 0), bumps=lambda th, j: 1 + (0.03 * math.sin(th * 3) if j < 3 else 0))
    lathe(m, [(0.405, 0.02), (0.408, 0.07), (0.4, 0.11)], 48, region(R_RIBBON), center=(0, 2.54, 0))
    return finish(m, a, "straw-sun-hat", "hat", "Straw Sun Hat",
                  "A wide woven straw sun hat with a soft, floppy brim and a pink ribbon. Beach days!")


def trapper_hat():
    m, a = Mesh(), Atlas()
    R_LEATHER, R_FUR = (0, 0, 512, 256), (0, 256, 512, 256)
    a.paint(R_LEATHER, velvet(rgb("#7a4b2a"), 201))
    a.paint(R_FUR, fur(rgb("#efe3cc"), 202))
    lathe(m, [(0.0, 0.3), (0.2, 0.28), (0.33, 0.21), (0.4, 0.1), (0.41, 0.0)][::-1], 48, region(R_LEATHER), center=(0, 2.53, 0))
    # the fluffy turned-up front, and the ear flaps
    lathe(m, [(0.41 + 0.07 * math.cos(TAU * j / 16), 0.07 * math.sin(TAU * j / 16)) for j in range(17)], 40,
          region(R_FUR), center=(0, 2.56, 0), bumps=lumps(203, 0.07, 9))
    for side in (1, -1):
        def P(i, j, side=side):
            th = side * (math.pi / 2) + (i / 6 - 0.5) * 0.9
            r = 0.43 + 0.006 * j
            return (r * math.sin(th), 2.53 - 0.36 * (j / 6), r * math.cos(th) - 0.02)
        grid(m, P, 6, 6, region(R_FUR))
    return finish(m, a, "trapper-hat", "hat", "Fuzzy Trapper Hat",
                  "A warm brown trapper hat with a cream fluffy front and big floppy ear flaps.")


def golden_halo():
    m, a = Mesh(), Atlas()
    R_GOLD = (0, 0, 512, 512)
    a.paint(R_GOLD, sparkle(lambda s, t: rgb("#ffd75e") * (1.0 + 0.2 * np.cos(t * TAU))[..., None], 211, 0.01))
    prof = [(0.27 + 0.035 * math.cos(TAU * j / 16), 0.035 * math.sin(TAU * j / 16)) for j in range(17)]
    lathe(m, prof, 48, region(R_GOLD), center=(0, 2.9, -0.02))
    return finish(m, a, "golden-halo", "hat", "Golden Halo", "A glowing golden halo that floats just above your head.",
                  material="Neon")


def froggy_beanie():
    m, a = Mesh(), Atlas()
    R_GREEN, R_EYE = (0, 0, 512, 384), (0, 384, 512, 128)
    green = rgb("#58b33c")

    def knit_face(s, t):
        col = knit([green, green * 0.92], 30, 221)(s, t)
        # a big smile across the front, near the rim (a lathe starts at the front, where s = 0 and
        # 1 meet; t = 0 is the rim here)
        f = np.minimum(s, 1 - s)
        smile = (np.abs(t - (0.13 + 0.1 * (f / 0.12) ** 2)) < 0.02) & (f < 0.12)
        col[smile] = rgb("#2b5a1d")
        cheek = np.hypot((f - 0.15) * 3, (t - 0.24)) < 0.05
        col[cheek] = rgb("#f29ab0")
        return col
    a.paint(R_GREEN, knit_face)

    def eye(s, t):   # (a sphere starts at the front too: s = 0 and 1 meet there; t = 0 at the bottom)
        f = np.minimum(s, 1 - s) * 2
        d = np.hypot(f, (t - 0.55) * 1.3)
        col = np.where((d < 0.42)[..., None], rgb("#fbfbf6"), green)
        pupil = np.hypot(f, (t - 0.55) * 1.3) < 0.2
        col[pupil] = rgb("#151515")
        return col
    a.paint(R_EYE, eye)
    lathe(m, [(0.0, 0.32), (0.18, 0.3), (0.31, 0.23), (0.39, 0.12), (0.41, 0.0)][::-1], 48, region(R_GREEN), center=(0, 2.52, 0))
    for side in (1, -1):
        sphere(m, (side * 0.16, 2.84, 0.17), 0.1, 18, region(R_EYE), squash=(1, 0.95, 0.9))
    return finish(m, a, "froggy-beanie", "hat", "Froggy Beanie", "A knitted green frog beanie with big googly eyes and a happy smile.")


def flower_crown():
    m, a = Mesh(), Atlas()
    R_VINE, R_PETAL, R_LEAF = (0, 0, 512, 128), (0, 128, 384, 384), (384, 128, 128, 384)
    a.paint(R_VINE, lambda s, t: rgb("#6b8f3a") * (0.8 + 0.3 * np.sin((s * 40 + t * 3) * TAU) ** 2)[..., None])

    def petal(s, t):
        d = np.hypot(s - 0.5, t - 0.5)
        return mix(rgb("#ffe38a"), rgb("#ffffff"), np.clip((d - 0.08) * 6, 0, 1)) * (1.0 - 0.25 * np.clip(d - 0.3, 0, 1))[..., None]
    a.paint(R_PETAL, petal)
    a.paint(R_LEAF, lambda s, t: mix(rgb("#4f9a3a"), rgb("#8ccf5a"), t) * (0.9 + 0.1 * np.cos(s * TAU * 3))[..., None])
    ring = [(0.395 * math.sin(TAU * k / 48), 2.58 + 0.015 * math.sin(TAU * k / 12), 0.395 * math.cos(TAU * k / 48)) for k in range(49)]
    tube(m, ring, lambda t: 0.022, 8, region(R_VINE))
    petals = lambda th: 0.55 + 0.45 * abs(math.cos(th * 2.5))   # five round petals
    for k in range(9):
        th = TAU * k / 9
        c = (0.41 * math.sin(th), 2.6, 0.41 * math.cos(th))
        big = 1.0 if k == 0 else 0.8
        flat_shape(m, petals, 60, c, 0.09 * big, 0.02, region(R_PETAL, 512), region(R_LEAF, 512), facing=(math.sin(th), 0.5, math.cos(th)))
        lf = th + TAU / 18
        tube(m, [(0.4 * math.sin(lf), 2.575, 0.4 * math.cos(lf)), (0.43 * math.sin(lf + 0.12), 2.6, 0.43 * math.cos(lf + 0.12))],
             lambda t: 0.028 * math.sin(math.pi * (0.15 + 0.85 * t)) + 0.004, 8, region(R_LEAF), shape=(1.0, 0.3))
    return finish(m, a, "flower-crown", "hat", "Daisy Flower Crown", "A ring of leafy vines with nine little white daisies all round.")


# --- accessories ------------------------------------------------------------------------------
def outline_R(points):
    """A closed outline (points around (0, 0), in order) -> its radius at an angle (measured from
    +x, counter-clockwise), for flat_shape. The outline must be seen whole from (0, 0)."""
    pts = [np.array(p, float) for p in points]

    def R(th):
        d = np.array((math.cos(th), math.sin(th)))
        best = 0.0
        for k in range(len(pts)):
            a, b = pts[k], pts[(k + 1) % len(pts)]
            e = b - a
            den = d[0] * -e[1] + d[1] * e[0]
            if abs(den) < 1e-12: continue
            r = (a[0] * -e[1] + a[1] * e[0]) / den      # along the ray
            u = (d[0] * a[1] - d[1] * a[0]) / den        # along the edge
            if r > 0 and -1e-9 <= u <= 1 + 1e-9: best = max(best, r)
        return best
    return R


def heart_points(n=96):
    """A heart (point down), about 1 across, centred on (0, 0)."""
    pts = []
    for k in range(n):
        t = TAU * k / n
        pts.append((16 * math.sin(t) ** 3 / 17, (13 * math.cos(t) - 5 * math.cos(2 * t) - 2 * math.cos(3 * t) - math.cos(4 * t)) / 17 + 0.1))
    return pts


def heart_shades():
    m, a = Mesh(), Atlas()
    R_LENS, R_FRAME = (0, 0, 384, 384), (384, 0, 128, 512)

    R = outline_R(heart_points())
    a.paint(R_LENS, lambda s, t: mix(rgb("#ff5c9e"), rgb("#5b0f2a"), np.clip(t * 1.1, 0, 1)) * 1.0)
    a.paint(R_FRAME, fill(rgb("#ff4f93")))
    for side in (1, -1):
        flat_shape(m, R, 72, (side * 0.15, 2.38, 0.39), 0.13, 0.03, region(R_LENS, 512), region(R_FRAME, 512))
    tube(m, [(-0.05, 2.41, 0.395), (0.0, 2.43, 0.4), (0.05, 2.41, 0.395)], lambda t: 0.012, 8, region(R_FRAME, 512))
    for side in (1, -1):
        tube(m, [(side * 0.27, 2.41, 0.385), (side * 0.37, 2.41, 0.3), (side * 0.385, 2.41, 0.05), (side * 0.375, 2.35, -0.05)],
             lambda t: 0.012, 8, region(R_FRAME, 512))
    return finish(m, a, "heart-shades", "faceacc", "Heart Shades", "Bright pink heart-shaped sunglasses. Instant good mood.")


def monocle():
    m, a = Mesh(), Atlas()
    R_GOLD, R_GLASS = (0, 0, 512, 256), (0, 256, 512, 256)
    a.paint(R_GOLD, metal(rgb("#d9a93a"), 231, brushed=False))
    a.paint(R_GLASS, lambda s, t: mix(rgb("#e8f4ff"), rgb("#9fc3e0"), t) * 1.0)
    c = (-0.15, 2.39, 0.385)   # over the right eye (the character's right is -X)
    prof = [(0.085 + 0.013 * math.cos(TAU * j / 12), 0.013 * math.sin(TAU * j / 12)) for j in range(13)]

    def P(i, j):   # a ring facing forward: the lathe turns about Y, so build it about Z by hand
        th = TAU * i / 32
        r, z = prof[j]
        return (c[0] + r * math.cos(th), c[1] + r * math.sin(th), c[2] + z)
    grid(m, P, 32, 12, region(R_GOLD))
    sphere(m, (c[0], c[1], c[2] - 0.003), 0.085, 20, region(R_GLASS), squash=(1, 1, 0.08))
    chain = [(c[0] - 0.08, c[1] - 0.03, c[2] - 0.01)]
    for k in range(1, 11):
        t = k / 10
        chain.append((c[0] - 0.08 - 0.15 * t, c[1] - 0.03 - 0.42 * math.sin(t * math.pi * 0.5), c[2] - 0.04 - 0.12 * t))
    tube(m, chain, lambda t: 0.008, 6, region(R_GOLD))
    return finish(m, a, "monocle", "faceacc", "Gold Monocle", "A fancy gold-rimmed monocle on a fine gold chain. Most distinguished.")


def ski_goggles():
    m, a = Mesh(), Atlas()
    R_LENS, R_STRAP, R_FRAME = (0, 0, 512, 192), (0, 192, 512, 192), (0, 384, 512, 128)

    def lens(s, t):
        col = mix(rgb("#ffd23a"), rgb("#e2462f"), t)
        col = mix(col, rgb("#7a2fd0"), np.clip((t - 0.6) * 2.5, 0, 1))
        shine = np.exp(-((s - t * 0.4 - 0.25) / 0.05) ** 2) * 0.5
        return col + shine[..., None]
    a.paint(R_LENS, lens)
    a.paint(R_STRAP, stripes_across([rgb("#20242c"), rgb("#20242c"), rgb("#3fb6c9")], 9, 241))
    a.paint(R_FRAME, fill(rgb("#f4f4f4")))
    # one wide curved lens over the eyes, a white frame round it, and a strap round the head
    span = 1.15

    def L(i, j):
        th = (i / 20 - 0.5) * span
        return (0.395 * math.sin(th), 2.32 + 0.13 * j, 0.395 * math.cos(th))
    grid(m, L, 20, 1, region(R_LENS))
    for y in (2.315, 2.455):
        tube(m, [(0.4 * math.sin((k / 20 - 0.5) * span), y, 0.4 * math.cos((k / 20 - 0.5) * span)) for k in range(21)],
             lambda t: 0.016, 8, region(R_FRAME))
    strap = [(0.4 * math.sin(th), 2.385, 0.4 * math.cos(th)) for th in np.linspace(span / 2, TAU - span / 2, 30)]
    tube(m, strap, lambda t: 0.06, 10, region(R_STRAP), shape=(0.25, 1.0), twist_up=(0, 1, 0))
    return finish(m, a, "ski-goggles", "faceacc", "Sunset Ski Goggles", "Big ski goggles with a mirrored sunset lens and a striped strap.")


def striped_scarf():
    m, a = Mesh(), Atlas()
    R_WRAP, R_TAIL = (0, 0, 512, 256), (0, 256, 512, 256)
    stripes = [rgb("#2a4fa8"), rgb("#2a4fa8"), rgb("#f3efe4"), rgb("#f2b632"), rgb("#f3efe4")]
    a.paint(R_WRAP, knit(stripes, 30, 251))

    def tail(s, t):   # stripes, then a fringe at the end
        col = knit(stripes, 12, 252)(s, t)
        fringe = (t > 0.88) & (np.sin(s * TAU * 18) > 0.1)
        col[(t > 0.88) & ~fringe] = col[(t > 0.88) & ~fringe] * 0.55
        return col
    a.paint(R_TAIL, tail)
    loop = [(0.4 * math.sin(TAU * k / 48), 2.02 + 0.03 * math.cos(TAU * k / 48), 0.28 * math.cos(TAU * k / 48)) for k in range(49)]
    tube(m, loop, lambda t: 0.085, 14, region(R_WRAP), shape=(1.0, 1.3), twist_up=(0, 1, 0))
    for side, length in ((1, 0.7), (-1, 0.5)):
        tail_pts = [(side * (0.13 + 0.03 * t), 2.0 - length * t, 0.3 + 0.06 * math.sin(t * math.pi) + 0.02 * (side < 0))
                    for t in np.linspace(0, 1, 15)]
        tube(m, tail_pts, lambda t: 0.08, 12, region(R_TAIL), shape=(1.4, 0.38), caps=True, twist_up=(0, 0, 1))
    return finish(m, a, "striped-scarf", "neck", "Cozy Striped Scarf",
                  "A chunky knitted scarf in navy, cream and sunny yellow stripes, with two fringed ends down the front.")


def pearl_necklace():
    m, a = Mesh(), Atlas()
    R_PEARL, R_CLASP = (0, 0, 512, 384), (0, 384, 512, 128)

    def pearl(s, t):
        sheen = 0.9 + 0.12 * np.cos(t * TAU) + 0.06 * np.sin(s * TAU * 3)
        tint = mix(rgb("#fdf8f1"), rgb("#f1dfe8"), (np.sin(s * TAU) * 0.5 + 0.5) * 0.5)
        return tint * sheen[..., None]
    a.paint(R_PEARL, pearl)
    a.paint(R_CLASP, metal(rgb("#e0b14a"), 261, brushed=False))
    n = 30
    for k in range(n):
        th = TAU * k / n
        front = max(0.0, math.cos(th))
        p = (0.34 * math.sin(th), 2.0 - 0.13 * front ** 2, 0.25 * math.cos(th) + 0.02 * front)
        sphere(m, p, 0.034 if front < 0.7 else 0.04, 12, region(R_PEARL))
    sphere(m, (0.0, 1.85, 0.3), 0.05, 14, region(R_CLASP), squash=(1, 1.3, 0.6))
    return finish(m, a, "pearl-necklace", "neck", "Pearl Necklace", "A string of shiny pearls with a little gold drop at the front.")


def robot_buddy():
    m, a = Mesh(), Atlas()
    R_BODY, R_FACE, R_GLOW = (0, 0, 384, 384), (384, 0, 128, 256), (384, 256, 128, 256)
    steel = rgb("#8fa3b8")
    a.paint(R_BODY, metal(steel, 271))

    def face(s, t):
        col = np.broadcast_to(rgb("#1d2633"), s.shape + (3,)).copy()
        for ex in (0.3, 0.7):
            col[np.hypot(s - ex, t - 0.4) < 0.11] = rgb("#7ff0ff")
        col[(np.abs(t - 0.72) < 0.04) & (np.abs(s - 0.5) < 0.18)] = rgb("#7ff0ff")
        return col
    a.paint(R_FACE, face)
    a.paint(R_GLOW, fill(rgb("#ff5a4a")))
    sx = 0.74   # on the left shoulder (+X)
    body = region(R_BODY)
    box(m, (sx, 2.13, 0.0), (0.2, 0.18, 0.16), lambda side: body)
    box(m, (sx, 2.33, 0.0), (0.22, 0.17, 0.18), lambda side: region(R_FACE) if side == "front" else body)
    tube(m, [(sx, 2.415, 0.0), (sx, 2.5, 0.0)], lambda t: 0.01, 6, body)
    sphere(m, (sx, 2.52, 0.0), 0.028, 12, region(R_GLOW))
    for side in (1, -1):
        tube(m, [(sx + side * 0.1, 2.18, 0.0), (sx + side * 0.15, 2.12, 0.04), (sx + side * 0.16, 2.06, 0.07)], lambda t: 0.02, 8, body, caps=True)
        box(m, (sx + side * 0.05, 2.02, 0.0), (0.06, 0.06, 0.1), lambda s: body)
    return finish(m, a, "robot-buddy", "shoulder", "Robot Buddy",
                  "A little boxy robot pal with glowing blue eyes who rides on your shoulder.")


def retro_jetpack():
    m, a = Mesh(), Atlas()
    R_TANK, R_TRIM, R_FLAME = (0, 0, 512, 320), (0, 320, 256, 192), (256, 320, 256, 192)

    def tank(s, t):
        col = metal(rgb("#c8ccd2"), 281)(s, t)
        band = (np.abs(t - 0.3) < 0.05) | (np.abs(t - 0.7) < 0.05)
        col[band] = rgb("#d6342c")
        return col
    a.paint(R_TANK, tank)
    a.paint(R_TRIM, fill(rgb("#d6342c")))
    a.paint(R_FLAME, lambda s, t: mix(rgb("#fff3a0"), rgb("#ff6a1a"), t) * 1.0)
    for side in (1, -1):
        c = (side * 0.17, 1.2, -0.43)
        lathe(m, [(0.0, 0.83), (0.06, 0.82), (0.11, 0.76), (0.13, 0.66), (0.13, 0.18), (0.1, 0.08), (0.06, 0.0)][::-1], 24,
              region(R_TANK), center=c)
        lathe(m, [(0.06, 0.0), (0.08, -0.08), (0.07, -0.09)], 16, region(R_TRIM), center=c)
        lathe(m, [(0.06, -0.09), (0.04, -0.2), (0.0, -0.3)], 14, region(R_FLAME), center=c)
        flat_shape(m, lambda th: 0.6 + 0.4 * abs(math.cos(th)) ** 3, 24, (side * 0.31, 1.36, -0.43), 0.12, 0.02,
                   region(R_TRIM), region(R_TRIM), facing=(0, 0, 1))
    box(m, (0.0, 1.62, -0.33), (0.5, 0.08, 0.1), lambda side: region(R_TRIM))
    return finish(m, a, "retro-jetpack", "waist", "Retro Jetpack",
                  "Two shiny silver fuel tanks on your back with red trim and little flames. (Just for looks: no flying!)")


def angel_wings():
    m, a = Mesh(), Atlas()
    R_FEATHER = (0, 0, 512, 512)

    def feather(s, t):
        rows = (t * 6) % 1.0
        scallop = np.abs(np.sin(s * TAU * 5)) * 0.15
        edge = np.clip((rows - scallop) * 4, 0, 1)
        return mix(rgb("#d9dde6"), rgb("#ffffff"), 0.5 + 0.5 * edge) * (0.95 + vnoise(s, t, 40, 291, 2) * 0.05)[..., None]
    a.paint(R_FEATHER, feather)

    # a wing seen from behind (x out from the back, y up, the root at (0, 0)): the leading edge
    # arches up and out to the tip, then long feathers point down along the trailing edge
    lead = [(0.0, 0.05), (0.15, 0.3), (0.35, 0.48), (0.6, 0.58), (0.85, 0.6), (1.0, 0.52)]
    tips = [(1.03, 0.3), (0.97, 0.06), (0.87, -0.14), (0.74, -0.3), (0.6, -0.42), (0.45, -0.5), (0.3, -0.52), (0.17, -0.45), (0.07, -0.3)]
    mid = np.array((0.5, 0.12))
    trail = []
    for k, tp in enumerate(tips):
        trail.append(tp)
        if k + 1 < len(tips):   # the notch between two feathers, a little in towards the middle
            q = (np.array(tp) + np.array(tips[k + 1])) / 2
            trail.append(tuple(q + (mid - q) * 0.18))
    wing = [(x - mid[0], y - mid[1]) for x, y in lead + trail + [(0.0, -0.12)]]
    scale = 0.95
    for side in (1, -1):
        pts = [(-side * x, y) for x, y in wing]   # (facing backwards turns x round: out is -x)
        flat_shape(m, outline_R(pts), 200, (side * (0.12 + mid[0] * scale), 1.72 + mid[1] * scale, -0.36), scale, 0.04,
                   region(R_FEATHER), region(R_FEATHER), facing=(side * 0.3, 0, -1))
    return finish(m, a, "angel-wings", "waist", "Feathery Angel Wings", "A pair of soft white feathered wings for your back.")


def hero_cape():
    m, a = Mesh(), Atlas()
    R_CLOTH, R_CLASP = (0, 0, 512, 448), (0, 448, 512, 64)

    def cloth(s, t):
        col = velvet(rgb("#c81e2b"), 301)(s, t)
        trim = (s < 0.03) | (s > 0.97) | (t > 0.97)
        col[trim] = rgb("#f2c030")
        return col
    a.paint(R_CLOTH, cloth)
    a.paint(R_CLASP, metal(rgb("#f2c030"), 302, brushed=False))

    def P(i, j):   # from the shoulders down the back, flaring out, with soft folds
        s, t = i / 24, j / 16
        w = 0.5 + 0.28 * t
        x = (s - 0.5) * 2 * w
        z = -0.28 - 0.09 * t - 0.035 * math.sin(s * TAU * 3) * t
        if t < 0.08:   # wrapped over the top of the shoulders
            z = -0.28 + (0.08 - t) * 2.2
        return (x, 2.0 - 1.55 * t, z)
    grid(m, P, 24, 16, region(R_CLOTH))
    for side in (1, -1):
        sphere(m, (side * 0.32, 1.98, 0.02), 0.05, 14, region(R_CLASP), squash=(1, 1, 0.5))
    return finish(m, a, "hero-cape", "waist", "Hero Cape", "A flowing red hero cape with a gold trim and gold clasps at the shoulders.")


BUILDERS = [buzz_cut, pixie_cut, low_ponytail, long_locs, curtain_bangs, back_braid, slicked_back,
            messy_hair, spiky_hair, pigtails, side_fringe,
            propeller_beanie, graduation_cap, straw_sun_hat, trapper_hat, golden_halo, froggy_beanie, flower_crown,
            heart_shades, monocle, ski_goggles, striped_scarf, pearl_necklace, robot_buddy, retro_jetpack, angel_wings, hero_cape]


# --- pictures -----------------------------------------------------------------------------------
PARTS = {"Head": ((0.72, 0.65, 0.72), (0, 2.325, 0), "#f5cd3c"), "Torso": ((1, 1, 0.5), (0, 1.5, 0), "#2f6fd0"),
         "Left Arm": ((0.5, 1, 0.5), (0.75, 1.5, 0), "#f5cd3c"), "Right Arm": ((0.5, 1, 0.5), (-0.75, 1.5, 0), "#f5cd3c"),
         "Left Leg": ((0.5, 1, 0.5), (0.25, 0.5, 0), "#3c9a4c"), "Right Leg": ((0.5, 1, 0.5), (-0.25, 0.5, 0), "#3c9a4c")}


def character(only=None):
    """The normal character (assets/models/player.obj), each part in its own colour, as one
    textured mesh for the renderer."""
    text = (ROOT / "assets/models/player.obj").read_text()
    verts, groups, cur = [], {}, None
    for line in text.splitlines():
        if line.startswith("o "): cur = line[2:].strip()
        elif line.startswith("v "): verts.append([float(x) for x in line.split()[1:4]])
        elif line.startswith("f "): groups.setdefault(cur, []).append([int(t.split("/")[0]) - 1 for t in line.split()[1:]])
    m, a = Mesh(), Atlas(64)
    for k, (name, (size, pos, col)) in enumerate(PARTS.items()):
        if only and name not in only: continue
        faces = groups.get(name.replace(" ", "_"), groups.get(name, []))
        used = sorted({i for f in faces for i in f})
        if not used: continue
        idx = {q: n for n, q in enumerate(used)}
        v = np.array([verts[q] for q in used])
        lo, hi = v.min(0), v.max(0)
        v = (v - (lo + hi) / 2) / (hi - lo) * np.array(size) + np.array(pos)
        cell = (k * 10, 0, 8, 8)
        a.paint(cell, fill(rgb(col)))
        uv = region(cell, 64)(0.5, 0.5)
        m.piece(v.tolist(), [[idx[q] for q in f] for f in faces], [[uv] * len(f) for f in faces], orient=False)
    return m, a


def merged(parts):
    """Several (mesh, atlas) as one mesh and one atlas: the atlases side by side."""
    sizes = [a.size for _, a in parts]
    W, H = sum(sizes), max(sizes)
    big = Atlas(1)
    big.size = max(W, H)
    big.px = np.ones((big.size, big.size, 3)) * 0.5
    m = Mesh()
    x0 = 0
    for mesh, atlas in parts:
        s = atlas.size
        big.px[0:s, x0:x0 + s] = atlas.px
        base = len(m.v)
        m.v += mesh.v
        m.f += [[k + base for k in f] for f in mesh.f]
        for face in mesh.uv:   # u, v of the small atlas -> of the big one (v = 1 at the top)
            m.uv.append([((x0 + u * s) / big.size, 1 - ((1 - v) * s) / big.size) for u, v in face])
        x0 += s
    return m, big


def picture(item, worn=False, size=512, back=False):
    only = {"hat": ["Head"], "hair": ["Head"], "faceacc": ["Head"], "neck": ["Head", "Torso"],
            "shoulder": ["Head", "Torso", "Left Arm", "Right Arm"]}.get(item["kind"])
    mesh, atlas = (merged([character(only), (item["mesh"], item["atlas"])]) if worn else (item["mesh"], item["atlas"]))
    if back:
        flip = Mesh()
        flip.v = [(-x, y, -z) for x, y, z in mesh.v]
        flip.f, flip.uv = mesh.f, mesh.uv
        mesh = flip
    return X.render({"mesh": mesh, "atlas": atlas}, size=size)


def main():
    for b in BUILDERS: b()
    ids = [it["id"] for it in ITEMS]
    assert len(ids) == len(set(ids)), "item ids are different"
    out = {"format": "gbitems", "version": 1, "event": "Wardrobe",
           "note": "Made by tools/make_wardrobe_items.py (meshes and textures made in code). Don't edit by hand.",
           "decals": DECALS, "items": []}
    for it in ITEMS:
        out["items"].append({k: it[k] for k in ("id", "kind", "name", "description", "price", "accessory")})
    OUT.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(out, separators=(",", ":"))
    OUT.write_text(text)
    print(f"wrote {OUT.relative_to(ROOT)}: {len(out['items'])} items, {len(DECALS)} textures, {len(text) // 1024} KB")
    for it in ITEMS:
        print(f"  {it['id']}: {it['kind']}, {len(it['mesh'].v)} points, {len(it['mesh'].f)} faces")
    if "--preview" in sys.argv:
        d = Path(sys.argv[sys.argv.index("--preview") + 1])
        d.mkdir(parents=True, exist_ok=True)
        only = sys.argv[sys.argv.index("--only") + 1].split(",") if "--only" in sys.argv else None
        for it in ITEMS:
            key = it["id"][len(PREFIX):]
            if only and key not in only: continue
            picture(it).save(d / (key + ".png"))
            picture(it, worn=True, size=420).save(d / (key + "-worn.png"))
            picture(it, worn=True, size=420, back=True).save(d / (key + "-worn-back.png"))
        print("pictures in", d)


if __name__ == "__main__":
    main()
