#!/usr/bin/env python3
"""Builds assets/catalog/mesh-catalog.gbitems: a big batch of everyday catalog items (hairs,
hats, face and body accessories, and gear) that are each ONE real mesh with its own painted
texture, like classic Roblox hats. Every point and every pixel is made here, in code: no AI
pictures and no imported models. Run it from the repository root:

    python3 tools/make_mesh_catalog.py                 rebuild the items file
    python3 tools/make_mesh_catalog.py --preview DIR   also draw a picture of each item

Both servers read the file (worker/server.js and src/server/Server.cpp, addEventItems), the
same way as the Christmas 2026 items (tools/make_christmas_2026.py, whose mesh and texture
helpers this reuses):
  decals  the textures, as Decal items (the items point at them with "gb:<id>")
  items   the accessories (hair, hat, faceacc, neck, shoulder, waist) and the gear (a Tool
          with a mesh Handle and a little script), all on sale in the catalog

Units are studs, measured from the character's feet; the character faces +Z. The head is
0.72 wide and 0.65 tall, centred 2.325 up (its top is at about 2.6 to 2.65). The torso is 1
wide, 0.5 deep, from 1.0 to 2.0 up. Accessories are worn the same on B6 and B15 bodies: the
game fits hats and hair to the Head and neck/shoulder/waist things to the torso.

Gear: the whole Handle is the mesh. Its long side (+Y) is what points up when the arm is held
out, and -Z is forward, like Roblox's tools; gripPos is the point on it that sits in the hand.
"""
import base64
import io
import json
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from make_christmas_2026 import (TAU, Atlas, Mesh, fill, flat_shape, grid, knit, lathe, lumps, mix, region,  # noqa: E402
                                 render, rgb, sparkle, sphere, tube, velvet, vnoise)

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets/catalog/mesh-catalog.gbitems"
HEAD_Y = 2.30      # the middle of the hair cap (a touch below the head's middle, so it hugs the top)

ITEMS, DECALS = [], []


# --- shapes ----------------------------------------------------------------------------------
def newell(pts):
    """A polygon's normal (works for quads with a squashed corner too)."""
    n = np.zeros(3)
    for a, b in zip(pts, list(pts[1:]) + [pts[0]]):
        n[0] += (a[1] - b[1]) * (a[2] + b[2])
        n[1] += (a[2] - b[2]) * (a[0] + b[0])
        n[2] += (a[0] - b[0]) * (a[1] + b[1])
    return n


def oriented_grid(mesh, P, nu, nv, uv, want):
    """Like grid(), but every face is turned to face want(point) (outwards for that piece)."""
    verts = [tuple(map(float, P(i, j))) for j in range(nv + 1) for i in range(nu + 1)]
    k = lambda i, j: j * (nu + 1) + i
    faces, uvs = [], []
    for j in range(nv):
        for i in range(nu):
            f = [k(i, j), k(i + 1, j), k(i + 1, j + 1), k(i, j + 1)]
            u = [uv(i / nu, j / nv), uv((i + 1) / nu, j / nv), uv((i + 1) / nu, (j + 1) / nv), uv(i / nu, (j + 1) / nv)]
            pts = [verts[x] for x in f]
            n = newell(pts)
            if np.dot(n, want(np.mean(pts, axis=0))) < 0:
                f.reverse(); u.reverse()
            faces.append(f); uvs.append(u)
    mesh.piece(verts, faces, uvs, orient=False)


def strip(mesh, outer, inner, uv, want):
    """A band of quads joining two rows of points (the edge of a thick sheet)."""
    n = len(outer) - 1
    P = lambda i, j: outer[i] if j == 0 else inner[i]
    oriented_grid(mesh, P, n, 1, uv, want)


def thick(mesh, P, nu, nv, depth, uv_out, uv_in, uv_rim, out_from, rims=("bottom",), inside=True):
    """A sheet with some thickness: outside P(i, j), inside pushed `depth` back towards
    out_from(point) (the middle of the head, say), and closed along the chosen edges.
    inside=False leaves the inside out (for a cap the head fills: nobody can see it, and
    the file is smaller); the edge still shows the thickness."""
    def inner(i, j):
        p = np.array(P(i, j), float)
        d = p - out_from(p)
        return p - depth * d / (np.linalg.norm(d) or 1)
    away = lambda c: c - out_from(c)
    oriented_grid(mesh, P, nu, nv, uv_out, away)
    if inside: oriented_grid(mesh, inner, nu, nv, uv_in, lambda c: -away(c))
    rows = {"bottom": [(i, nv) for i in range(nu + 1)], "top": [(i, 0) for i in range(nu + 1)],
            "left": [(0, j) for j in range(nv + 1)], "right": [(nu, j) for j in range(nv + 1)]}
    for name in rims:
        idx = rows[name]
        o = [tuple(map(float, P(*a))) for a in idx]
        n = [tuple(map(float, inner(*a))) for a in idx]
        # the rim faces away from the rest of the sheet
        ref = {"bottom": (0, -1), "top": (0, 1), "left": (1, 0), "right": (-1, 0)}[name]
        mid = [np.array(P(min(nu, max(0, a[0] + ref[0])), min(nv, max(0, a[1] + ref[1]))), float) for a in idx]
        cen = np.mean(mid, axis=0)
        strip(mesh, o, n, uv_rim, lambda c, cen=cen, o=o: c - cen if np.linalg.norm(c - cen) > 1e-6 else np.array(o[0]) - cen)


def head_axis(p):
    return np.array((0.0, HEAD_Y, 0.0))


def supershape(a, R=0.41, H=0.37, power=3.0, cy=HEAD_Y):
    """A rounded, boxy dome (like the head, a bit bigger): a = 0 at the top to pi at the bottom.
    Returns (radius out from the middle, height)."""
    e = 2.0 / power
    c, s = math.cos(a), math.sin(a)
    return R * abs(s) ** e, cy + H * math.copysign(abs(c) ** e, c)


def hair_cap(mesh, uv_out, uv_in, uv_rim, front=1.05, side=1.62, back=2.2, R=0.41, H=0.37, bump=None,
             reach=None, seg=40, rings=13, depth=0.035):
    """The cap every hair starts from: hugs the head, leaves the face open. reach(th) can
    replace the default edge (how far down from the top it goes at each angle, 0..pi)."""
    def edge(th):
        if reach: return reach(th)
        f = math.cos(th)   # 1 at the front, -1 at the back
        return side + (front - side) * max(f, 0) ** 1.4 - (back - side) * min(f, 0) * abs(min(f, 0)) ** 0.2

    def P(i, j):
        th = math.pi + TAU * i / seg   # (the seam at the back)
        a = edge(th) * j / rings
        r, y = supershape(a, R, H)
        if bump: r *= bump(th, a)
        return (r * math.sin(th), y, r * math.cos(th))
    thick(mesh, P, seg, rings, depth, uv_out, uv_in, uv_rim, head_axis, inside=False)
    return P


def cone(mesh, base, tip, r0, uv, seg=10, n=6, bend=None):
    """A spike or lock: a tube from base to tip that narrows to a point. bend(t) adds a sideways offset."""
    b, t = np.array(base, float), np.array(tip, float)
    pts = []
    for k in range(n + 1):
        u = k / n
        p = b + (t - b) * u
        if bend is not None: p = p + np.array(bend(u))
        pts.append(tuple(p))
    tube(mesh, pts, lambda u: r0 * (1 - u) ** 0.9 + 0.004, seg, uv, caps=True)


# --- textures --------------------------------------------------------------------------------
def hair(base, seed, shine=0.35, root=0.75, tips=1.0, waves=0.0):
    """Hair: thin strands running down (t), darker at the roots, a soft shiny band."""
    def f(s, t):
        sw = s + waves * np.sin(t * TAU * 3 + s * 9) * 0.01
        strands = vnoise(sw * 3, t * 0.15, 90, seed, 3) * 0.5 + 0.5
        clumps = vnoise(sw, t * 0.3, 14, seed + 1, 2) * 0.5 + 0.5
        k = 0.72 + 0.22 * strands + 0.12 * clumps
        k *= root + (1 - root) * np.clip(t * 3, 0, 1)                # darker where it grows from
        k *= 1 + (tips - 1) * np.clip((t - 0.7) / 0.3, 0, 1)
        band = np.exp(-((t - shine) / 0.07) ** 2) * (0.35 + 0.25 * strands)
        col = base * k[..., None]
        return col + (np.array([1.0, 0.97, 0.9]) * 0.35 * band[..., None]) * (0.4 + base.mean())
    return f


def felt(base, seed, rough=0.08):
    def f(s, t):
        n = vnoise(s, t, 10, seed) * rough + vnoise(s, t, 60, seed + 1, 2) * rough * 0.6
        return base * (1 + n)[..., None]
    return f


def leather(base, seed):
    def f(s, t):
        crease = np.abs(vnoise(s, t, 9, seed, 3)) * 0.25
        grain = vnoise(s, t, 80, seed + 1, 2) * 0.06
        return base * (1 - crease + grain)[..., None]
    return f


def metal(base, seed, brushed=True, shine=0.25):
    def f(s, t):
        lines = vnoise(s * 0.2, t * 6, 40, seed, 2) * 0.06 if brushed else 0
        glow = shine * np.exp(-((t - 0.3) / 0.18) ** 2)
        return base * (0.85 + lines + glow)[..., None] + glow[..., None] * 0.25
    return f


def wood(base, seed):
    def f(s, t):
        rings = np.sin((s * 9 + vnoise(s, t, 4, seed) * 2.5) * TAU) * 0.08
        return base * (1 + rings + vnoise(s, t, 50, seed + 1, 2) * 0.05)[..., None]
    return f


def plastic(base, seed=0, shine=0.18):
    def f(s, t):
        g = shine * np.exp(-((t - 0.25) / 0.2) ** 2)
        return base * (0.92 + vnoise(s, t, 8, seed, 2) * 0.04)[..., None] + g[..., None]
    return f


def stars(base_fn, star_col, seed, count=26, size=0.035):
    r = np.random.default_rng(seed)
    pts = r.uniform(0.05, 0.95, (count, 2))
    sizes = r.uniform(0.6, 1.4, count) * size

    def f(s, t):
        col = base_fn(s, t)
        for (px, py), sz in zip(pts, sizes):
            dx, dy = s - px, (t - py)
            ang = np.arctan2(dy, dx)
            rr = np.hypot(dx, dy)
            lim = sz * (0.45 + 0.55 * np.abs(np.cos(ang * 2.5)) ** 3)   # a five-point star
            col[rr < lim] = star_col
        return col
    return f


def bolt_logo(base_fn, logo_col, cx=0.5, cy=0.5, scale=0.3):
    """The Guts&Bolts lightning bolt, drawn flat (a zig-zag)."""
    poly = np.array([(0.15, -0.5), (-0.2, 0.05), (0.02, 0.05), (-0.15, 0.5), (0.22, -0.08), (0.0, -0.08), (0.15, -0.5)])

    def inside(x, y):
        c = np.zeros_like(x, bool)
        for (x1, y1), (x2, y2) in zip(poly[:-1], poly[1:]):
            cond = ((y1 > y) != (y2 > y)) & (x < (x2 - x1) * (y - y1) / (y2 - y1 + 1e-9) + x1)
            c ^= cond
        return c

    def f(s, t):
        col = base_fn(s, t)
        m = inside((s - cx) / scale, (t - cy) / scale)
        col[m] = logo_col
        return col
    return f


# --- finishing an item -----------------------------------------------------------------------
def pack_mesh(mesh):
    v = np.array(mesh.v)
    lo, hi = v.min(0), v.max(0)
    size = np.maximum(hi - lo, 0.02)
    center = (lo + hi) / 2
    unit = (v - center) / size
    r3 = lambda x: round(float(x), 3)
    data = {"v": [r3(x) for p in unit for x in p], "f": mesh.f,
            "uv": [[r3(x) for c in face for x in c] for face in mesh.uv], "smooth": True}
    return data, center, size


def add_decal(item_id, name, atlas, quality):
    decal_id = "decal-" + item_id[len("item-"):]
    buf = io.BytesIO()
    atlas.image().save(buf, "JPEG", quality=quality, optimize=True)
    DECALS.append({"id": decal_id, "name": name + " Texture", "description": "The texture of the " + name + ".",
                   "data": base64.b64encode(buf.getvalue()).decode()})
    return decal_id


def finish(mesh, atlas, item_id, kind, name, desc, price, quality=84, material="SmoothPlastic"):
    """An accessory: the mesh -> one MeshPart (points -0.5..0.5, sized and placed by the part)."""
    data, center, size = pack_mesh(mesh)
    decal_id = add_decal(item_id, name, atlas, quality)
    r4 = lambda x: round(float(x), 4)
    part = {"id": 2, "name": name.replace(" ", "").replace("'", ""), "kind": "Part", "shape": "Mesh",
            "pos": [r4(c) for c in center], "rot": [0, 0, 0], "size": [r4(c) for c in size], "mesh": data,
            "color": [1, 1, 1], "material": material, "texture": "gb:" + decal_id, "anchored": True, "canCollide": False}
    acc = {"format": "gbaccessory", "version": 1, "kind": kind,
           "node": {"id": 1, "name": part["name"], "kind": "Model", "pos": [0, 0, 0], "rot": [0, 0, 0], "size": [1, 1, 1],
                    "children": [part]}}
    ITEMS.append({"id": item_id, "kind": kind, "name": name, "description": desc, "price": price, "accessory": acc,
                  "mesh": mesh, "atlas": atlas})


def finish_gear(mesh, atlas, item_id, name, desc, price, tip, grip, script, quality=84, material="SmoothPlastic"):
    """Gear: a Tool holding one mesh Handle (the whole thing) and its script. grip = the point
    (in the mesh's own coordinates) that sits in the hand."""
    data, center, size = pack_mesh(mesh)
    decal_id = add_decal(item_id, name, atlas, quality)
    r4 = lambda x: round(float(x), 4)
    tool_name = name.replace(" ", "").replace("'", "")
    handle = {"id": 2, "name": "Handle", "kind": "Part", "shape": "Mesh", "pos": [0, 0, 0], "rot": [0, 0, 0],
              "size": [r4(c) for c in size], "mesh": data, "color": [1, 1, 1], "material": material,
              "texture": "gb:" + decal_id, "anchored": False, "canCollide": False}
    code = {"id": 3, "name": tool_name + "Script", "kind": "Script", "pos": [0, 0, 0], "rot": [0, 0, 0], "size": [1, 1, 1],
            "source": script, "enabled": True}
    tool = {"id": 1, "name": tool_name, "kind": "Tool", "pos": [0, 0, 0], "rot": [0, 0, 0], "size": [1, 1, 1],
            "toolTip": tip, "canBeDropped": True, "starterTool": False,
            "gripPos": [r4(g - c) for g, c in zip(grip, center)], "children": [handle, code]}
    gear = {"format": "gbmodel", "version": 1, "nodes": [tool]}
    ITEMS.append({"id": item_id, "kind": "gear", "name": name, "description": desc, "price": price, "gear": gear,
                  "mesh": mesh, "atlas": atlas})


# --- hair ------------------------------------------------------------------------------------
def spiky_hair():
    m, a = Mesh(), Atlas()
    col = rgb("#6a4429")
    R_CAP, R_SPIKE, R_IN = (0, 0, 512, 256), (0, 256, 384, 256), (384, 256, 128, 256)
    a.paint(R_CAP, hair(col, 101, shine=0.3))
    a.paint(R_SPIKE, hair(col, 102, shine=0.45, root=0.9, tips=1.25))
    a.paint(R_IN, fill(col * 0.45))
    cap = hair_cap(m, region(R_CAP), region(R_IN), region(R_IN), front=1.0, side=1.5, back=2.05,
                   bump=lambda th, a: 1 + 0.025 * math.sin(th * 11) * min(1, a * 2))
    r = np.random.default_rng(7)
    # big spikes sweeping up and back, smaller ones round the sides, a fringe of short points
    spikes = [(0, 0.15, 0.55, 0.13), (0.5, 0.25, 0.5, 0.12), (-0.5, 0.25, 0.5, 0.12), (1.0, 0.5, 0.45, 0.11),
              (-1.0, 0.5, 0.45, 0.11), (2.4, 0.5, 0.45, 0.12), (-2.4, 0.5, 0.45, 0.12), (math.pi, 0.45, 0.5, 0.13),
              (1.6, 0.85, 0.38, 0.1), (-1.6, 0.85, 0.38, 0.1), (2.0, 1.1, 0.34, 0.09), (-2.0, 1.1, 0.34, 0.09),
              (2.8, 1.2, 0.4, 0.1), (-2.8, 1.2, 0.4, 0.1), (math.pi, 1.0, 0.42, 0.11)]
    for th, aa, ln, rad in spikes:
        rr, y = supershape(aa)
        base = np.array((rr * math.sin(th), y, rr * math.cos(th))) * np.array((0.92, 1, 0.92)) + np.array((0, -0.02 * (1 - 0.92), 0))
        out = base - np.array((0, HEAD_Y, 0)); out /= np.linalg.norm(out)
        d = out + np.array((0, 0.55, 0)) - np.array((0, 0, 0.45)) * (math.cos(th) > -0.3)
        d /= np.linalg.norm(d)
        cone(m, base, base + d * ln * r.uniform(0.85, 1.1), rad, region(R_SPIKE), seg=9, n=5,
             bend=lambda u, d=d: (0, -0.06 * u * u, -0.05 * u * u))
    for k in range(7):   # the fringe
        th = (k - 3) * 0.24
        rr, y = supershape(1.0)
        base = np.array((rr * math.sin(th), y + 0.03, rr * math.cos(th) * 1.02))
        cone(m, base, base + np.array((0.03 * (k - 3), -0.17 - 0.03 * (k % 2), 0.07)), 0.06, region(R_SPIKE), seg=8, n=4)
    finish(m, a, "item-mesh-spiky-hair", "hair", "Spiky Hero Hair",
           "Big brown spikes swept up and back, like the hero of a cartoon. A real mesh, made by Guts.", 75)


def long_hair():
    m, a = Mesh(), Atlas()
    col = rgb("#2e2a33")
    R_CAP, R_LONG, R_IN = (0, 0, 512, 192), (0, 192, 512, 256), (0, 448, 512, 64)
    a.paint(R_CAP, hair(col, 111, shine=0.4))
    a.paint(R_LONG, hair(col, 112, shine=0.2, root=1.0, waves=0.3))
    a.paint(R_IN, fill(col * 0.5))
    # parted in the middle: the front edge dips down at the sides of the face
    hair_cap(m, region(R_CAP), region(R_IN), region(R_IN),
             reach=lambda th: 1.05 + 0.5 * (1 - abs(math.cos(th))) ** 0.7 + 0.9 * max(0.0, -math.cos(th)) ** 0.5,
             bump=lambda th, a: 1 + 0.03 * (1 - abs(math.cos(th / 2))) * 0)
    # the long curtain: from just above the ears round the back, straight down past the shoulders
    seg, rows = 40, 12
    th0, th1 = math.radians(62), math.radians(298)

    def P(i, j):
        th = th0 + (th1 - th0) * i / seg
        t = j / rows
        y = 2.36 - 0.9 * t
        r = 0.43 + 0.07 * t ** 1.3 + 0.012 * math.sin(th * 13 + t * 3)
        zpush = -0.04 * t   # hangs a little back, off the shoulders
        return (r * math.sin(th), y - 0.04 * abs(math.sin(th * 9)) * t ** 4, r * math.cos(th) * 0.92 + zpush)
    thick(m, P, seg, rows, 0.06, region(R_LONG), region(R_IN), region(R_IN), lambda p: np.array((0, p[1], -0.02)),
          rims=("bottom", "left", "right"))
    # front locks over each shoulder
    for side in (1, -1):
        spine = [(side * (0.40 + 0.02 * t), 2.42 - 0.72 * t, 0.12 - 0.02 * t + 0.03 * math.sin(t * 3)) for t in np.linspace(0, 1, 12)]
        tube(m, spine, lambda t: 0.075 - 0.03 * t ** 2, 12, region(R_LONG), shape=(0.85, 1.1), caps=True, twist_up=(0, 0, 1))
    finish(m, a, "item-mesh-long-hair", "hair", "Long Straight Hair",
           "Long, glossy black hair parted in the middle, falling past the shoulders. A real mesh, made by Guts.", 85)


def ponytail():
    m, a = Mesh(), Atlas()
    col = rgb("#e2b860")
    R_CAP, R_TAIL, R_BAND, R_IN = (0, 0, 512, 224), (0, 224, 384, 288), (384, 224, 128, 160), (384, 384, 128, 128)
    a.paint(R_CAP, hair(col, 121, shine=0.35, root=0.85))
    a.paint(R_TAIL, hair(col, 122, shine=0.25, root=0.95, tips=1.1, waves=0.5))
    a.paint(R_BAND, plastic(rgb("#d8232a"), 123))
    a.paint(R_IN, fill(col * 0.5))
    # pulled back tight: a smooth cap with lines running back from the forehead
    hair_cap(m, region(R_CAP), region(R_IN), region(R_IN), front=0.95, side=1.45, back=2.0)
    # the tail: from high on the back of the head, out and swinging down
    spine = []
    for k in range(18):
        t = k / 17
        spine.append((0.03 * math.sin(t * 4), 2.62 + 0.1 * math.sin(t * math.pi * 0.8) - 1.05 * t ** 1.5, -0.38 - 0.3 * math.sin(t * 1.6)))
    tube(m, spine, lambda t: 0.065 + 0.1 * math.sin(min(1.0, t * 1.4 + 0.1) * math.pi * 0.9) * (1 - t) ** 0.5 + 0.008, 14,
         region(R_TAIL), caps=True)
    # the hair tie where it starts
    lathe(m, [(0.075, -0.035), (0.085, -0.02), (0.085, 0.02), (0.075, 0.035)], 16, region(R_BAND), center=(0, 0, 0))
    # (lathed round the up axis: move it onto the tail's start, tipped back)
    k0 = len(m.v) - 17 * 4
    p0 = np.array(spine[1]); d = np.array(spine[2]) - np.array(spine[0]); d /= np.linalg.norm(d)
    up = np.array((0, 1.0, 0)); ax = np.cross(up, d); s = np.linalg.norm(ax); c = float(np.dot(up, d))
    ax = ax / (s or 1); K = np.array([[0, -ax[2], ax[1]], [ax[2], 0, -ax[0]], [-ax[1], ax[0], 0]])
    Rm = np.eye(3) + K * s + K @ K * (1 - c)
    m.v[k0:] = [tuple(Rm @ np.array(p) + p0) for p in m.v[k0:]]
    finish(m, a, "item-mesh-ponytail", "hair", "High Ponytail",
           "Golden blonde hair pulled back into a bouncy high ponytail with a red hair tie. A real mesh, made by Guts.", 75)


def afro():
    m, a = Mesh(), Atlas()
    col = rgb("#55351f")
    R_PUFF, R_IN = (0, 0, 512, 448), (0, 448, 512, 64)

    def curls(s, t):
        n = vnoise(s, t, 40, 131, 3) * 0.5 + 0.5
        c = np.sin(s * TAU * 60 + vnoise(s, t, 10, 132) * 6) * np.sin(t * TAU * 40 + vnoise(s, t, 10, 133) * 6)
        return col * (0.7 + 0.35 * n + 0.12 * c)[..., None]
    a.paint(R_PUFF, curls)
    a.paint(R_IN, fill(col * 0.6))
    bump = lumps(5, 0.07, 9)

    def reach(th):
        f = math.cos(th)
        return 1.25 + 0.4 * (1 - max(f, 0)) + 0.35 * max(-f, 0)
    seg, rings = 44, 16

    def P(i, j):
        th = math.pi + TAU * i / seg   # (the seam at the back)
        aa = reach(th) * j / rings
        r, y = supershape(aa, R=0.56, H=0.55, power=2.1, cy=2.48)
        k = bump(th, j * 0.9) * (1 + 0.03 * math.sin(th * 17 + j))
        # pulled in close round the face and down at the edge
        edge = j / rings
        pull = 1 - 0.3 * edge ** 4
        return (r * k * pull * math.sin(th), y, r * k * pull * math.cos(th) - 0.05)
    thick(m, P, seg, rings, 0.12, region(R_PUFF), region(R_IN), region(R_IN), lambda p: np.array((0, 2.45, -0.05)), inside=False)
    finish(m, a, "item-mesh-afro", "hair", "Cloud Afro",
           "A big, round, soft afro with tight little curls all over. A real mesh, made by Guts.", 90)


def swept_hair():
    m, a = Mesh(), Atlas()
    col = rgb("#b5501f")
    R_CAP, R_FRINGE, R_IN = (0, 0, 512, 256), (0, 256, 512, 192), (0, 448, 512, 64)
    a.paint(R_CAP, hair(col, 141, shine=0.4, root=0.8))
    a.paint(R_FRINGE, hair(col, 142, shine=0.3, root=1.0, tips=1.15))
    a.paint(R_IN, fill(col * 0.5))
    # fuller on top, a side part on the left
    hair_cap(m, region(R_CAP), region(R_IN), region(R_IN), front=0.95, side=1.5, back=2.05,
             bump=lambda th, aa: 1 + 0.06 * math.exp(-((aa - 0.45) / 0.35) ** 2) + 0.018 * math.sin(th * 14))
    # the fringe: a thick swoop from the part across the forehead to the right
    seg, rows = 22, 6

    def P(i, j):
        u = i / seg                               # across the forehead, left (part) to right
        th = math.radians(55 - 120 * u)
        t = j / rows                              # from the root down to the tip
        aa = 0.35 + 0.85 * t + 0.2 * u * t
        r, y = supershape(aa, R=0.44 + 0.03 * math.sin(u * math.pi), H=0.4)
        lift = 0.05 * math.sin(t * math.pi) * (1 - u * 0.5)
        return (r * math.sin(th), y + lift, r * math.cos(th) + 0.02 * math.sin(t * math.pi))
    thick(m, P, seg, rows, 0.045, region(R_FRINGE), region(R_IN), region(R_IN), head_axis, rims=("bottom", "left", "right"))
    finish(m, a, "item-mesh-swept-hair", "hair", "Side Swept Fringe",
           "Copper-ginger hair with a deep side part and a fringe swept across the forehead. A real mesh, made by Guts.", 70)


def space_buns():
    m, a = Mesh(), Atlas()
    col = rgb("#f06aa8")
    R_CAP, R_BUN, R_IN = (0, 0, 512, 256), (0, 256, 384, 256), (384, 256, 128, 256)
    a.paint(R_CAP, hair(col, 151, shine=0.35, root=0.85))

    def bun(s, t):   # wound round and round: strands going round the bun
        sw = vnoise(s * 0.2, t * 4, 60, 152, 3) * 0.5 + 0.5
        return col * (0.78 + 0.25 * sw + 0.15 * np.exp(-((t - 0.35) / 0.12) ** 2))[..., None]
    a.paint(R_BUN, bun)
    a.paint(R_IN, fill(col * 0.5))
    hair_cap(m, region(R_CAP), region(R_IN), region(R_IN), front=1.05, side=1.55, back=2.05)
    for side in (1, -1):
        c = np.array((side * 0.27, 2.66, -0.05))
        sphere(m, tuple(c), 0.17, 20, region(R_BUN), squash=(1, 0.9, 1), bumps=lumps(9 + side, 0.05, 7))
    # two short wisps in front of the ears
    for side in (1, -1):
        spine = [(side * (0.385 + 0.015 * t), 2.42 - 0.14 * t, 0.2 + 0.02 * t) for t in np.linspace(0, 1, 6)]
        tube(m, spine, lambda t: 0.035 * (1 - t) + 0.006, 8, region(R_CAP), caps=True)
    finish(m, a, "item-mesh-space-buns", "hair", "Space Buns",
           "Bubblegum pink hair twisted up into two round buns on top. A real mesh, made by Guts.", 70)


def mohawk():
    m, a = Mesh(), Atlas()
    col = rgb("#d4161f")
    R_FIN, R_SHAVE, R_IN = (0, 0, 512, 320), (0, 320, 384, 192), (384, 320, 128, 192)
    a.paint(R_FIN, hair(col, 161, shine=0.5, root=0.6, tips=1.3))

    def stubble(s, t):
        n = vnoise(s, t, 120, 162, 2) * 0.5 + 0.5
        return rgb("#3a2621") * (0.55 + 0.4 * n)[..., None]
    a.paint(R_SHAVE, stubble)
    a.paint(R_IN, fill(col * 0.4))
    # a very thin shaved shell, and the tall fin down the middle
    hair_cap(m, region(R_SHAVE), region(R_IN), region(R_IN), front=0.95, side=1.5, back=2.0, R=0.385, H=0.35, depth=0.01)
    for k in range(9):
        aa = -0.0 + 2.0 * k / 8 - 0.95   # from the front of the top over to the back
        th = 0.0 if aa >= 0 else math.pi
        aa = abs(aa)
        rr, y = supershape(aa, R=0.38, H=0.35)
        base = np.array((0, y, rr * math.cos(th)))
        out = base - np.array((0, HEAD_Y, 0)); out /= np.linalg.norm(out)
        ln = 0.42 * math.sin(math.pi * (k + 1) / 10) + 0.12
        flat = lambda u: (0, 0, 0)
        spine = [tuple(base + out * ln * u + np.array((0, 0, -0.05 * u * u))) for u in np.linspace(0, 1, 6)]
        tube(m, spine, lambda u: 0.1 * (1 - u) ** 0.8 + 0.004, 10, region(R_FIN), shape=(0.35, 1.0), caps=True,
             twist_up=(0, 0, 1) if abs(out[1]) > 0.7 else (0, 1, 0))
    finish(m, a, "item-mesh-mohawk", "hair", "Red Mohawk",
           "A tall, spiky, bright red mohawk over freshly shaved sides. A real mesh, made by Guts.", 80)


def bob_cut():
    m, a = Mesh(), Atlas()
    col = rgb("#3a3131")
    R_CAP, R_IN = (0, 0, 512, 448), (0, 448, 512, 64)
    a.paint(R_CAP, hair(col, 171, shine=0.3, root=0.95))
    a.paint(R_IN, fill(col * 0.5))

    def reach(th):
        f = math.cos(th)
        # straight bangs at the brow, then down to the jaw all the way round
        return 1.06 if f > 0.6 else 1.06 + (2.05 - 1.06) * min(1, (0.6 - f) / 0.75) ** 0.6

    def bump(th, aa):
        flare = 1 + 0.12 * max(0, aa - 1.2) ** 1.3      # flicks out a little at the bottom
        return flare * (1 + 0.012 * math.sin(th * 16))
    hair_cap(m, region(R_CAP), region(R_IN), region(R_IN), reach=reach, bump=bump, R=0.42, H=0.38, seg=48, rings=15, depth=0.05)
    finish(m, a, "item-mesh-bob", "hair", "Bob Cut",
           "A sleek black bob with straight-cut bangs, ending at the jaw. A real mesh, made by Guts.", 70)


# --- hats ------------------------------------------------------------------------------------
def bolt_cap():
    m, a = Mesh(), Atlas()
    R_CROWN, R_BRIM, R_UNDER, R_BTN = (0, 0, 512, 320), (0, 320, 320, 192), (320, 320, 128, 192), (448, 320, 64, 192)
    red, white = rgb("#d0141c"), rgb("#f7f5f0")

    def crown(s, t):
        col = felt(red, 201, 0.06)(s, t)
        seams = (np.abs(((s * 6) % 1.0) - 0.5) > 0.485)          # six panels
        col[seams] *= 0.72
        holes = (np.abs(((s * 6) % 1.0) - 0.5) < 0.035) & (np.abs(t - 0.45) < 0.02)
        col[holes] = red * 0.35
        return col
    # the logo on the front panel (the crown's seam, s = 0 / 1, is at the back, so s = 0.5 is the front)
    a.paint(R_CROWN, bolt_logo(crown, white, cx=0.5, cy=0.55, scale=0.13))
    a.paint(R_BRIM, felt(red * 0.95, 202, 0.05))
    a.paint(R_UNDER, fill(rgb("#2b2b2e")))
    a.paint(R_BTN, felt(red, 203))
    # the crown: a soft dome over the top of the head (front at th = 0)
    seg, rings = 48, 12

    def P(i, j):
        th = math.pi + TAU * i / seg   # (the seam at the back)
        aa = 1.28 * j / rings
        r, y = supershape(aa, R=0.405, H=0.33, power=2.6, cy=2.38)
        return (r * math.sin(th), y, r * math.cos(th) * 1.03)
    thick(m, P, seg, rings, 0.02, region(R_CROWN), region(R_UNDER), region(R_UNDER), lambda p: np.array((0, 2.38, 0)), inside=False)
    # the brim: a curved bill out the front
    nu, nv = 24, 6
    yb = supershape(1.28, R=0.405, H=0.33, power=2.6, cy=2.38)[1]

    def B(i, j):
        u = i / nu
        th = math.radians(-78 + 156 * u)
        t = j / nv
        r0 = supershape(1.28, R=0.405, H=0.33, power=2.6, cy=2.38)[0]
        reach = 0.34 * math.cos(th) ** 0.6
        x = r0 * math.sin(th) * (1 - 0.15 * t)
        z = r0 * math.cos(th) * 1.03 + reach * t
        y = yb - 0.02 * t - 0.035 * abs(math.sin(th)) * t     # curves down at the sides
        return (x, y, z)
    thick(m, B, nu, nv, 0.025, region(R_BRIM), region(R_UNDER), region(R_UNDER), lambda p: p - np.array((0, 1.0, 0)),
          rims=("bottom", "left", "right"))
    sphere(m, (0, 2.38 + 0.33 + 0.005, 0), 0.035, 10, region(R_BTN), squash=(1, 0.5, 1))
    finish(m, a, "item-mesh-bolt-cap", "hat", "Bolt Cap",
           "A red six-panel baseball cap with the white Guts&Bolts bolt on the front. A real mesh, made by Guts.", 50)


def cowboy_hat():
    m, a = Mesh(), Atlas()
    R_HAT, R_BAND = (0, 0, 512, 384), (0, 384, 512, 128)
    brown = rgb("#8a5a33")

    def body(s, t):
        return leather(brown, 211)(s, t) * (0.9 + 0.15 * np.sin(t * math.pi))[..., None]
    a.paint(R_HAT, body)

    def band(s, t):
        col = leather(rgb("#3a2414"), 212)(s, t)
        stud = (np.abs(((s * 16) % 1.0) - 0.5) < 0.08) & (np.abs(t - 0.5) < 0.18)
        col[stud] = rgb("#d9c27a")
        return col
    a.paint(R_BAND, band)
    seg = 56
    # profile from the brim's edge in to the crown's top (radius, height above the band)
    prof = [(0.82, 0.07), (0.78, 0.035), (0.66, 0.0), (0.5, -0.01), (0.41, 0.0), (0.405, 0.04), (0.40, 0.22),
            (0.38, 0.34), (0.33, 0.38), (0.16, 0.35), (0.12, 0.34), (0.001, 0.37)]

    def P(i, j):
        th = math.pi + TAU * i / seg   # (the seam at the back)
        r, y = prof[j]
        if j <= 3:   # brim: rolled up at the sides, down at front and back
            y += 0.13 * abs(math.sin(th)) ** 1.5 * ((3 - j) / 3) ** 1.4 - 0.02 * abs(math.cos(th))
            r *= 1 - 0.1 * abs(math.sin(th))
        if j >= 8:   # the pinch: a dent down the middle of the crown
            y -= 0.07 * math.cos(th) ** 2 * (j - 7) / 4 * (1 if j < 11 else 1.4)
        return (r * math.sin(th), 2.53 + y, r * math.cos(th) * 1.05)
    thick(m, P, seg, len(prof) - 1, 0.02, region(R_HAT), region((0, 0, 512, 64)), region(R_HAT),
          lambda p: np.array((0, 2.6, 0)), rims=("top",))
    lathe(m, [(0.408, 0.04), (0.412, 0.06), (0.412, 0.11), (0.406, 0.13)], seg, region(R_BAND), center=(0, 2.53, 0))
    # (squash the band the same way as the crown)
    finish(m, a, "item-mesh-cowboy-hat", "hat", "Dusty Cowboy Hat",
           "A worn brown leather cowboy hat with a rolled brim and a studded band. A real mesh, made by Guts.", 80)


def fedora():
    m, a = Mesh(), Atlas()
    R_HAT, R_BAND = (0, 0, 512, 384), (0, 384, 512, 128)
    grey = rgb("#4b4f57")
    a.paint(R_HAT, felt(grey, 221, 0.07))

    def band(s, t):
        col = felt(rgb("#16171a"), 222, 0.04)(s, t)
        feather = (np.abs(s - 0.62) < 0.04) & (t > 0.15)
        col[feather] = rgb("#c82027") * (0.8 + 0.2 * t[feather])[..., None]
        return col
    a.paint(R_BAND, band)
    seg = 56
    prof = [(0.66, 0.035), (0.6, 0.01), (0.5, -0.005), (0.41, 0.0), (0.405, 0.03), (0.395, 0.26), (0.37, 0.38),
            (0.3, 0.42), (0.15, 0.37), (0.001, 0.38)]

    def P(i, j):
        th = math.pi + TAU * i / seg   # (the seam at the back)
        r, y = prof[j]
        if j <= 2:   # snap brim: down at the front, up at the back
            y += -0.06 * max(0, math.cos(th)) ** 2 * (2 - j) / 2 + 0.05 * max(0, -math.cos(th)) * (2 - j) / 2
        if j >= 6:   # the centre dent and two pinches at the front
            y -= 0.06 * (j - 5) / 4 * (0.6 + 0.4 * math.cos(th) ** 2)
            r *= 1 - 0.12 * max(0, math.cos(th)) ** 6
        return (r * math.sin(th), 2.53 + y, r * math.cos(th) * 1.06)
    thick(m, P, seg, len(prof) - 1, 0.018, region(R_HAT), region((0, 0, 512, 64)), region(R_HAT),
          lambda p: np.array((0, 2.6, 0)), rims=("top",))
    lathe(m, [(0.402, 0.03), (0.41, 0.045), (0.41, 0.1), (0.4, 0.115)], seg, region(R_BAND), center=(0, 2.53, 0))
    finish(m, a, "item-mesh-fedora", "hat", "Classic Fedora",
           "A smart charcoal grey felt fedora with a black band and a little red feather. A real mesh, made by Guts.", 70)


def knit_beanie():
    m, a = Mesh(), Atlas()
    R_KNIT, R_CUFF, R_POM, R_IN = (0, 0, 512, 256), (0, 256, 512, 128), (0, 384, 384, 128), (384, 384, 128, 128)
    red, white = rgb("#c9141c"), rgb("#f4f1ea")
    a.paint(R_KNIT, knit([red, red, red, red, white, red, red, red], 24, 231))

    def rib(s, t):
        k = np.abs(np.sin(s * math.pi * 60))
        return red * (0.75 + 0.3 * k + vnoise(s, t, 40, 232, 2) * 0.05)[..., None]
    a.paint(R_CUFF, rib)

    def pom(s, t):
        n = vnoise(s, t, 40, 233, 3) * 0.5 + 0.5
        return white * (0.78 + 0.25 * n)[..., None]
    a.paint(R_POM, pom)
    a.paint(R_IN, fill(red * 0.5))
    seg, rings = 48, 14

    def P(i, j):
        th = math.pi + TAU * i / seg   # (the seam at the back)
        aa = 1.42 * j / rings
        r, y = supershape(aa, R=0.43, H=0.42, power=2.4, cy=2.36)
        r *= 1 + 0.015 * math.sin(th * 24) * (j > rings * 0.4)
        return (r * math.sin(th), y, r * math.cos(th))
    thick(m, P, seg, rings, 0.03, region(R_KNIT), region(R_IN), region(R_IN), lambda p: np.array((0, 2.36, 0)), inside=False)
    # folded cuff
    yb = supershape(1.42, R=0.43, H=0.42, power=2.4, cy=2.36)[1]
    lathe(m, [(0.425, yb - 0.01), (0.45, yb + 0.0), (0.458, yb + 0.06), (0.455, yb + 0.12), (0.43, yb + 0.135)], seg,
          region(R_CUFF), center=(0, 0, 0))
    sphere(m, (0, 2.36 + 0.42 + 0.06, 0), 0.13, 22, region(R_POM), bumps=lumps(23, 0.12, 8))
    finish(m, a, "item-mesh-knit-beanie", "hat", "Red Knit Beanie",
           "A cosy red knitted beanie with a white stripe, a folded cuff and a fluffy pompom. A real mesh, made by Guts.", 45)


def viking_helmet():
    m, a = Mesh(), Atlas()
    R_DOME, R_BAND, R_HORN = (0, 0, 512, 256), (0, 256, 256, 256), (256, 256, 256, 256)
    steel = rgb("#9aa1a8")
    a.paint(R_DOME, metal(steel, 241, brushed=True))

    def band(s, t):
        col = metal(rgb("#b88a3a"), 242, brushed=False)(s, t)
        rivet = (np.abs(((s * 18) % 1.0) - 0.5) < 0.12) & (np.abs(t - 0.5) < 0.16)
        col[rivet] = rgb("#f2d68a")
        return col
    a.paint(R_BAND, band)

    def horn(s, t):
        k = np.clip(t, 0, 1)
        base = mix(rgb("#efe4c8"), rgb("#7a6446"), k ** 1.5)
        ridges = np.sin(t * TAU * 10) * 0.05
        return base * (1 + ridges + vnoise(s, t, 30, 243, 2) * 0.05)[..., None]
    a.paint(R_HORN, horn)
    seg, rings = 48, 12

    def P(i, j):
        th = math.pi + TAU * i / seg   # (the seam at the back)
        aa = 1.45 * j / rings
        r, y = supershape(aa, R=0.425, H=0.4, power=2.2, cy=2.36)
        return (r * math.sin(th), y, r * math.cos(th))
    thick(m, P, seg, rings, 0.025, region(R_DOME), region(R_DOME), region(R_BAND), lambda p: np.array((0, 2.36, 0)), inside=False)
    yb = supershape(1.45, R=0.425, H=0.4, power=2.2, cy=2.36)[1]
    lathe(m, [(0.42, yb - 0.01), (0.445, yb), (0.445, yb + 0.08), (0.42, yb + 0.09)], seg, region(R_BAND), center=(0, 0, 0))
    # a ridge over the top, front to back
    arch = []
    for u in np.linspace(-1.35, 1.35, 25):
        r, y = supershape(abs(u), R=0.425, H=0.4, power=2.2, cy=2.36)
        arch.append((0, y + 0.012, math.copysign(r + 0.012, u)))
    tube(m, arch, lambda t: 0.032, 8, region(R_BAND), shape=(1.0, 0.6), caps=True)
    # the horns: out of the sides, up and forwards
    for side in (1, -1):
        spine = []
        for k in range(13):
            t = k / 12
            spine.append((side * (0.38 + 0.32 * math.sin(t * 1.4)), 2.55 + 0.42 * t ** 1.5, 0.02 + 0.12 * math.sin(t * 2.2)))
        tube(m, spine, lambda t: 0.1 * (1 - t) ** 0.9 + 0.008, 14, region(R_HORN), caps=True)
    finish(m, a, "item-mesh-viking-helmet", "hat", "Viking Helmet",
           "A brushed steel viking helmet with a brass band, rivets and two big curving horns. A real mesh, made by Guts.", 100)


def wizard_hat():
    m, a = Mesh(), Atlas()
    R_CONE, R_BRIM, R_BAND = (0, 0, 512, 320), (0, 320, 384, 192), (384, 320, 128, 192)
    purple = rgb("#3a1f6b")
    a.paint(R_CONE, stars(velvet(purple, 251), rgb("#ffd54a"), 252, count=34, size=0.03))
    a.paint(R_BRIM, stars(velvet(purple * 0.9, 253, False), rgb("#ffd54a"), 254, count=18, size=0.035))
    a.paint(R_BAND, felt(rgb("#e0b23a"), 255))
    spine = []
    for k in range(25):
        t = k / 24
        spine.append((0.0, 2.58 + 0.95 * t - 0.12 * t ** 3, -0.02 - 0.35 * t ** 3))
    tube(m, spine, lambda t: 0.4 * (1 - t) ** 1.05 + 0.012, 32, region(R_CONE))
    seg = 56
    prof = [(0.8, 0.0), (0.7, 0.02), (0.55, 0.03), (0.41, 0.03)]

    def P(i, j):
        th = math.pi + TAU * i / seg   # (the seam at the back)
        r, y = prof[j]
        y += 0.04 * math.sin(th * 3) * (3 - j) / 3     # a floppy, wavy brim
        return (r * math.sin(th), 2.56 + y, r * math.cos(th))
    thick(m, P, seg, 3, 0.02, region(R_BRIM), region(R_BRIM), region(R_BRIM), lambda p: np.array((0, 3.0, 0)), rims=("top",))
    lathe(m, [(0.405, 0.0), (0.41, 0.02), (0.395, 0.1), (0.385, 0.12)], seg, region(R_BAND), center=(0, 2.585, -0.01))
    finish(m, a, "item-mesh-wizard-hat", "hat", "Starry Wizard Hat",
           "A tall, bent purple wizard hat covered in little gold stars, with a floppy brim. A real mesh, made by Guts.", 90)


def chef_hat():
    m, a = Mesh(), Atlas()
    R_PUFF, R_BAND = (0, 0, 512, 320), (0, 320, 512, 192)
    white = rgb("#f6f6f3")
    a.paint(R_PUFF, felt(white, 261, 0.05))

    def band(s, t):
        col = felt(white * 0.97, 262, 0.03)(s, t)
        pleat = np.abs(np.sin(s * math.pi * 40))
        return col * (0.88 + 0.12 * pleat)[..., None]
    a.paint(R_BAND, band)
    seg = 56
    lathe(m, [(0.41, 0.0), (0.42, 0.02), (0.44, 0.3), (0.45, 0.34)], seg, region(R_BAND), center=(0, 2.52, 0))
    # the puffy top: a fat mushroom with big soft folds
    bump = lumps(26, 0.06, 6)
    prof = [(0.45, 0.33), (0.55, 0.38), (0.6, 0.46), (0.58, 0.56), (0.48, 0.63), (0.3, 0.67), (0.001, 0.68)]

    def P(i, j):
        th = math.pi + TAU * i / seg   # (the seam at the back)
        r, y = prof[j]
        r *= 1 + 0.07 * math.cos(th * 8) * min(1, j / 2) * (1 if j < 6 else 0.5)
        return (r * math.sin(th), 2.52 + y, r * math.cos(th))
    oriented_grid(m, P, seg, len(prof) - 1, region(R_PUFF), lambda c: c - np.array((0, 2.85, 0)))
    finish(m, a, "item-mesh-chef-hat", "hat", "Chef's Toque",
           "A tall, puffy white chef's hat with a pleated band. A real mesh, made by Guts.", 55)


def headphones():
    m, a = Mesh(), Atlas()
    R_BAND, R_CUP, R_PAD = (0, 0, 512, 192), (0, 192, 256, 320), (256, 192, 256, 320)
    a.paint(R_BAND, plastic(rgb("#1c1d21"), 271))

    def cup(s, t):
        col = plastic(rgb("#d3141d"), 272, 0.25)(s, t)
        ring = np.abs(t - 0.5) < 0.04
        col[ring] = rgb("#f4f4f4")
        return col
    a.paint(R_CUP, cup)
    a.paint(R_PAD, leather(rgb("#2a2a2e"), 273))
    arch = [(0.47 * math.cos(math.pi * k / 30), 2.36 + 0.36 * math.sin(math.pi * k / 30) ** 0.8, 0.0) for k in range(31)]
    tube(m, arch, lambda t: 0.035, 12, region(R_BAND), shape=(1.0, 0.45), caps=True, twist_up=(0, 0, 1))
    for side in (1, -1):
        # the cup: a fat disc turned to face sideways, the cushion against the head
        for prof, reg in (([(0.001, 0.0), (0.15, 0.0), (0.175, 0.02), (0.18, 0.07), (0.16, 0.1), (0.001, 0.1)], R_CUP),
                          ([(0.17, -0.06), (0.175, -0.03), (0.17, 0.0), (0.06, 0.0), (0.05, -0.05)], R_PAD)):
            k0 = len(m.v)
            lathe(m, prof, 28, region(reg), center=(0, 0, 0))
            out = []
            for x, y, z in m.v[k0:]:
                # the lathe's up axis becomes the sideways axis
                out.append((side * (0.43 + y), 2.33 + x, z))
            m.v[k0:] = out
            if side < 0:   # (mirrored: flip faces back the right way)
                for fi in range(len(m.f) - 28 * (len(prof) - 1), len(m.f)):
                    m.f[fi] = list(reversed(m.f[fi])); m.uv[fi] = list(reversed(m.uv[fi]))
    finish(m, a, "item-mesh-headphones", "hat", "Studio Headphones",
           "Big red and black over-ear headphones with soft cushions. A real mesh, made by Guts.", 65)


# --- face and body accessories ---------------------------------------------------------------
def round_glasses():
    m, a = Mesh(), Atlas(256)
    a.paint((0, 0, 256, 256), metal(rgb("#c9a24a"), 281, brushed=False, shine=0.4))
    reg = region((0, 0, 256, 256), 256)
    z = 0.39
    for side in (1, -1):
        ring = [(side * 0.15 + 0.115 * math.cos(TAU * k / 32), 2.36 + 0.105 * math.sin(TAU * k / 32), z + 0.01 * math.cos(TAU * k / 32) * side) for k in range(33)]
        tube(m, ring, lambda t: 0.014, 8, reg)
        arm = [(side * 0.27, 2.37, z), (side * 0.37, 2.38, z - 0.06), (side * 0.385, 2.38, z - 0.25), (side * 0.38, 2.34, z - 0.4)]
        tube(m, arm, lambda t: 0.011, 6, reg, caps=True)
    bridge = [(-0.04, 2.39, z + 0.02), (0, 2.41, z + 0.03), (0.04, 2.39, z + 0.02)]
    tube(m, bridge, lambda t: 0.011, 6, reg, caps=True)
    finish(m, a, "item-mesh-round-glasses", "faceacc", "Round Glasses",
           "Thin round gold-rimmed glasses. Very clever looking. A real mesh, made by Guts.", 35, material="Metal")


def star_shades():
    m, a = Mesh(), Atlas(256)
    R_FRAME, R_LENS = (0, 0, 256, 128), (0, 128, 256, 128)
    a.paint(R_FRAME, plastic(rgb("#e8202a"), 291, 0.3))

    def lens(s, t):
        return mix(rgb("#1b1530"), rgb("#7a4fd6"), np.clip(t * 1.2, 0, 1)) + 0.25 * np.exp(-((s - t - 0.1) / 0.08) ** 2)[..., None]
    a.paint(R_LENS, lens)
    star = lambda th: 0.13 * (0.55 + 0.45 * abs(math.cos(th * 2.5 + math.pi / 2)) ** 2.2) / (0.55 + 0.45)
    for side in (1, -1):
        flat_shape(m, lambda th: star(th) * 1.18, 60, (side * 0.17, 2.37, 0.4), 1.0, 0.04, region(R_FRAME, 256), region(R_FRAME, 256))
        flat_shape(m, star, 60, (side * 0.17, 2.37, 0.425), 1.0, 0.012, region(R_LENS, 256), region(R_FRAME, 256))
        arm = [(side * 0.31, 2.38, 0.39), (side * 0.385, 2.38, 0.3), (side * 0.385, 2.38, 0.0), (side * 0.38, 2.34, -0.05)]
        tube(m, arm, lambda t: 0.014, 6, region(R_FRAME, 256), caps=True)
    box_bridge = [(-0.06, 2.42, 0.41), (0.06, 2.42, 0.41)]
    tube(m, box_bridge, lambda t: 0.018, 6, region(R_FRAME, 256), caps=True)
    finish(m, a, "item-mesh-star-shades", "faceacc", "Star Shades",
           "Party sunglasses with red star-shaped frames and purple lenses. A real mesh, made by Guts.", 40)


def bolt_chain():
    m, a = Mesh(), Atlas(256)
    R_GOLD, R_BOLT = (0, 0, 256, 128), (0, 128, 256, 128)
    a.paint(R_GOLD, metal(rgb("#e1b33c"), 301, brushed=False, shine=0.5))
    a.paint(R_BOLT, metal(rgb("#f0c64a"), 302, brushed=False, shine=0.6))
    g = region(R_GOLD, 256)
    # chunky links all the way round the neck and down onto the chest
    n = 30
    pts = []
    for k in range(n + 1):
        u = k / n
        th = TAU * u
        y = 2.0 - 0.32 * max(0, math.cos(th)) ** 3 + 0.02
        pts.append((0.33 * math.sin(th), y, 0.27 * math.cos(th) + 0.02 * max(0, math.cos(th))))
    for k in range(n):
        p, q = np.array(pts[k]), np.array(pts[k + 1])
        mid = (p + q) / 2
        d = q - p; L = np.linalg.norm(d); d /= L
        side = np.cross(d, (0, 1, 0)) if k % 2 == 0 else np.array((0, 1.0, 0)) - d * d[1]
        side /= np.linalg.norm(side) or 1
        ring = [tuple(mid + d * math.cos(TAU * j / 12) * L * 0.62 + side * math.sin(TAU * j / 12) * 0.028) for j in range(13)]
        tube(m, ring, lambda t: 0.009, 6, g)
    # the bolt pendant (thick, standing up on the chest)
    poly = [(0.15, -0.5), (-0.2, 0.05), (0.02, 0.05), (-0.15, 0.5), (0.22, -0.08), (0.0, -0.08)]
    poly = [(x * 0.22, y * 0.22) for x, y in poly]
    c = np.array((0, 1.62, 0.29))
    for zs in (1, -1):
        verts = [tuple(c + (x, -y, zs * 0.015)) for x, y in poly]
        # (a fan from the middle point is fine for this zig-zag: split in two convex halves)
        tris = [[0, 1, 5], [1, 2, 5], [2, 4, 5], [2, 3, 4]]
        if zs < 0: tris = [list(reversed(t)) for t in tris]
        b = region(R_BOLT, 256)
        uvs = [[b(0.5 + poly[i][0] * 2, 0.5 + poly[i][1] * 2) for i in t] for t in tris]
        # make sure they face out of their side
        fixed = []
        for t, u in zip(tris, uvs):
            pts3 = [verts[i] for i in t]
            if np.dot(newell(pts3), (0, 0, zs)) < 0: t, u = list(reversed(t)), list(reversed(u))
            fixed.append((t, u))
        m.piece(verts, [t for t, _ in fixed], [u for _, u in fixed], orient=False)
    ring = [tuple(c + (0, 0.13 + 0.03 * math.sin(TAU * j / 12), 0.03 * math.cos(TAU * j / 12))) for j in range(13)]
    tube(m, ring, lambda t: 0.008, 6, g)
    # the bolt's thin side walls
    for i in range(len(poly)):
        x0, y0 = poly[i]; x1, y1 = poly[(i + 1) % len(poly)]
        q = [tuple(c + (x0, -y0, 0.015)), tuple(c + (x1, -y1, 0.015)), tuple(c + (x1, -y1, -0.015)), tuple(c + (x0, -y0, -0.015))]
        out = np.array((y1 - y0, x1 - x0, 0.0)) * np.array((-1, -1, 0)) * -1
        mid = np.mean(q, axis=0) - c
        f = [0, 1, 2, 3]
        if np.dot(newell(q), mid * np.array((1, 1, 0))) < 0: f.reverse()
        bb = region(R_GOLD, 256)
        m.piece(q, [f], [[bb(0, 0), bb(1, 0), bb(1, 1), bb(0, 1)]], orient=False)
    finish(m, a, "item-mesh-bolt-chain", "neck", "Gold Bolt Chain",
           "A heavy gold chain with a shiny gold lightning bolt hanging on the chest. A real mesh, made by Guts.", 120, material="Metal")


def bow_tie():
    m, a = Mesh(), Atlas(256)
    R_BOW, R_KNOT = (0, 0, 256, 192), (0, 192, 256, 64)

    def satin(s, t):
        col = rgb("#c8121b") * (0.85 + 0.25 * np.sin(t * math.pi) + 0.08 * np.sin(s * TAU * 3))[..., None]
        dots = (((s * 10) % 1 - 0.5) ** 2 + ((t * 7.5) % 1 - 0.5) ** 2) < 0.04
        col[dots] = rgb("#f6f0e6")
        return col
    a.paint(R_BOW, satin)
    a.paint(R_KNOT, felt(rgb("#a50f17"), 311))
    c = np.array((0, 1.94, 0.27))
    for side in (1, -1):
        # each wing: a puffy bow lobe, wide at the end, pinched at the knot
        def P(i, j, side=side):
            u = i / 10            # from the knot out to the end
            th = TAU * j / 16
            h = 0.035 + 0.075 * math.sin(u * math.pi * 0.62) ** 1.2
            d = 0.012 + 0.03 * math.sin(u * math.pi * 0.8)
            return tuple(c + (side * (0.02 + 0.17 * u), h * math.sin(th) * (1 + 0.15 * u * math.cos(th * 2)), d * math.cos(th)))
        oriented_grid(m, lambda j, i, P=P: P(i, j), 16, 10, region(R_BOW, 256),
                      lambda p, side=side: (p - c) * np.array((0.0, 1, 1)) + np.array((side * 0.001, 0, 0)))
        # close the end
        end = [P(10, j) for j in range(17)]
        tube(m, [tuple(c + (side * 0.19, 0, 0)), tuple(c + (side * 0.191, 0, 0))], lambda t: 0.0005, 4, region(R_BOW, 256))
        mesh_end = [tuple(c + (side * 0.19, 0, 0))] + end[:-1]
        tri = [[0, 1 + k, 1 + (k + 1) % 16] for k in range(16)]
        tri = [t if np.dot(newell([mesh_end[q] for q in t]), (side, 0, 0)) > 0 else list(reversed(t)) for t in tri]
        b = region(R_BOW, 256)
        m.piece(mesh_end, tri, [[b(0.9, 0.5)] * 3 for _ in tri], orient=False)
    sphere(m, tuple(c + (0, 0, 0.02)), 0.045, 12, region(R_KNOT, 256), squash=(0.8, 1.1, 0.7))
    finish(m, a, "item-mesh-bow-tie", "neck", "Red Bow Tie",
           "A dapper red bow tie with little white polka dots. A real mesh, made by Guts.", 30)


def rubber_duck():
    m, a = Mesh(), Atlas(256)
    R_BODY, R_BEAK, R_EYE = (0, 0, 256, 192), (0, 192, 192, 64), (192, 192, 64, 64)
    a.paint(R_BODY, plastic(rgb("#ffd21f"), 321, 0.3))
    a.paint(R_BEAK, plastic(rgb("#ff8a1c"), 322, 0.2))
    a.paint(R_EYE, fill(rgb("#111111")))
    sh = np.array((0.55, 1.99, 0.02))   # on top of the left shoulder (character's left is +X)
    sphere(m, tuple(sh + (0, 0.13, -0.01)), 0.15, 22, region(R_BODY, 256), squash=(0.95, 0.72, 1.25))
    tail = [tuple(sh + (0, 0.16, -0.17)), tuple(sh + (0, 0.25, -0.24))]
    cone(m, tail[0], tail[1], 0.07, region(R_BODY, 256), seg=10, n=3)
    sphere(m, tuple(sh + (0, 0.31, 0.09)), 0.1, 18, region(R_BODY, 256))
    beak = [tuple(sh + (0, 0.29, 0.17)), tuple(sh + (0, 0.28, 0.26))]
    tube(m, beak, lambda t: 0.045 * (1 - t) + 0.02, 10, region(R_BEAK, 256), shape=(1.0, 0.45), caps=True)
    for side in (1, -1):
        sphere(m, tuple(sh + (side * 0.065, 0.34, 0.165)), 0.018, 8, region(R_EYE, 256))
    m.v = [tuple(sh + (np.array(p) - sh) * 1.45) for p in m.v]   # (made small, worn bigger)
    finish(m, a, "item-mesh-rubber-duck", "shoulder", "Rubber Duck Buddy",
           "A little yellow rubber duck that rides along on your shoulder. Squeak! A real mesh, made by Guts.", 60)


def fox_tail():
    m, a = Mesh(), Atlas()
    R_TAIL = (0, 0, 512, 512)
    orange, white = rgb("#e8731e"), rgb("#f7f2ea")

    def fur(s, t):
        k = np.clip((t - 0.72) / 0.1, 0, 1)
        col = mix(orange, white, k)
        strands = vnoise(s * 3, t * 0.4, 70, 331, 3) * 0.5 + 0.5
        return col * (0.75 + 0.3 * strands)[..., None]
    a.paint(R_TAIL, fur)
    # out from the small of the back, sweeping back and curling up, fat and bushy in the middle
    spine = []
    for k in range(24):
        t = k / 23
        spine.append((0.08 * math.sin(t * 3.5), 1.1 + 0.15 * t + 0.75 * t ** 2.2, -0.24 - 0.75 * math.sin(t * 1.35)))
    tube(m, spine, lambda t: 0.045 + 0.17 * math.sin(min(1.0, t ** 0.75 * 1.02) * math.pi) ** 1.1,
         20, region(R_TAIL), caps=True)
    finish(m, a, "item-mesh-fox-tail", "waist", "Fox Tail",
           "A big bushy orange fox tail with a white tip, worn at the waist. A real mesh, made by Guts.", 75)


# --- gear ------------------------------------------------------------------------------------
SWORD_SCRIPT = """-- {name}: click to swing. A hit takes {damage} health from other players (and zombies).
local tool = script.Parent
local handle = tool.Handle
local swinging = false
local hitThisSwing = {{}}

tool.Activated:Connect(function()
    if swinging then return end
    swinging = true
    hitThisSwing = {{}}
    Sounds.Play("{sound}", handle.Position)
    task.wait({cooldown})
    swinging = false
end)

handle.Touched:Connect(function(hit)
    if not swinging then return end
    local character = hit.Parent
    local humanoid = character and character:FindFirstChild("Humanoid")
    -- Not yourself, and only once per swing.
    if not humanoid or character == tool.Parent or hitThisSwing[character] then return end
    hitThisSwing[character] = true
    local push = hit.Position - handle.Position
    if push.Magnitude < 0.001 then push = Vector3.new(0, 0, 1) else push = push.Unit end
    humanoid:TakeDamage({damage}, {{ Instance = hit, Position = hit.Position, Normal = -push }}, push * {knock})
end)
"""

FOOD_SCRIPT = """-- {name}: click to take a bite. Each bite gives back {heal} health; {bites} bites and it's gone
-- (until you respawn).
local tool = script.Parent
local bites = {bites}
local busy = false

tool.Activated:Connect(function()
    local character = tool.Parent
    local humanoid = character and character:FindFirstChild("Humanoid")
    if busy or not humanoid or bites <= 0 then return end
    busy = true
    Sounds.Play("coin", tool.Handle.Position, 0.5)
    humanoid.Health = math.min(humanoid.MaxHealth, humanoid.Health + {heal})
    bites = bites - 1
    tool.Handle.Size = tool.Handle.Size * 0.85
    task.wait(0.6)
    if bites <= 0 then tool:Destroy() end
    busy = false
end)
"""

BALLOON_SCRIPT = """-- Red Balloon: hold it to float: you jump three times as high and fall slowly.
local tool = script.Parent
local humanoid, oldJump

tool.Equipped:Connect(function()
    humanoid = tool.Parent:FindFirstChild("Humanoid")
    if humanoid then
        oldJump = humanoid.JumpHeight
        humanoid.JumpHeight = oldJump * 3
    end
end)

tool.Unequipped:Connect(function()
    if humanoid and oldJump then humanoid.JumpHeight = oldJump end
    humanoid = nil
end)
"""

WAND_SCRIPT = """-- Sparkle Wand: click for a puff of glowing sparkles that float up and fade away.
local tool = script.Parent
local ready = true
local colors = { Color3.new(1, 0.85, 0.3), Color3.new(1, 0.4, 0.7), Color3.new(0.5, 0.8, 1), Color3.new(1, 1, 1) }

tool.Activated:Connect(function()
    if not ready then return end
    ready = false
    Sounds.Play("win", tool.Handle.Position, 0.4)
    local tip = tool.Handle.Position + tool.Handle.CFrame.UpVector * 0.6
    local sparks = {}
    for i = 1, 12 do
        local s = Instance.new("Part")
        s.Name = "Sparkle"
        s.Shape = Enum.PartType.Ball
        s.Size = Vector3.new(0.15, 0.15, 0.15)
        s.Color = colors[(i % #colors) + 1]
        s.Material = Enum.Material.Neon
        s.Anchored = true
        s.CanCollide = false
        s.Position = tip
        s.Parent = workspace
        sparks[i] = { part = s, way = Vector3.new(math.random() - 0.5, math.random() * 0.6 + 0.3, math.random() - 0.5) }
    end
    for step = 1, 30 do
        for _, sp in ipairs(sparks) do
            sp.part.Position = sp.part.Position + sp.way * 0.12
            sp.part.Transparency = step / 30
        end
        task.wait(1 / 30)
    end
    for _, sp in ipairs(sparks) do sp.part:Destroy() end
    ready = true
end)
"""


def bolt_blade():
    m, a = Mesh(), Atlas()
    R_BLADE, R_GUARD, R_GRIP, R_GEM = (0, 0, 512, 256), (0, 256, 256, 256), (256, 256, 192, 256), (448, 256, 64, 256)

    def blade(s, t):
        edge = np.abs(s - 0.5) * 2
        col = mix(rgb("#e9edf2"), rgb("#9aa6b4"), edge ** 2)
        core = np.abs(s - 0.5) < 0.05
        col[core] = rgb("#e33a3a")   # a red glowing groove down the middle
        return col * (0.92 + vnoise(s, t, 30, 401, 2) * 0.05 + 0.1 * np.exp(-((t - 0.3) / 0.2) ** 2))[..., None]
    a.paint(R_BLADE, blade)
    a.paint(R_GUARD, metal(rgb("#c8141d"), 402, brushed=False, shine=0.3))

    def grip(s, t):
        wrap = np.abs(((t * 14 + s * 1.0) % 1.0) - 0.5) < 0.38
        return np.where(wrap[..., None], rgb("#2a2a2e"), rgb("#f2f2f2")) * (0.9 + vnoise(s, t, 30, 403, 2) * 0.06)[..., None]
    a.paint(R_GRIP, grip)
    a.paint(R_GEM, plastic(rgb("#ffd54a"), 404, 0.4))
    # the grip along +Y, a crossguard, then a long blade with a point
    tube(m, [(0, -0.3, 0), (0, 0.0, 0), (0, 0.22, 0)], lambda t: 0.055, 12, region(R_GRIP), caps=True)
    sphere(m, (0, -0.34, 0), 0.07, 12, region(R_GEM))
    # crossguard shaped like a bolt's wings
    guard = [(-0.32, 0.36, 0), (-0.18, 0.26, 0), (0, 0.27, 0), (0.18, 0.26, 0), (0.32, 0.36, 0)]
    tube(m, guard, lambda t: 0.06 - 0.03 * abs(t - 0.5), 10, region(R_GUARD), shape=(1.0, 0.6), caps=True, twist_up=(0, 0, 1))
    nu, nv = 8, 14

    def B(i, j):
        t = j / nv
        w = 0.11 * (1 - t ** 3)          # narrows to a point at the top
        th = TAU * i / nu
        return (w * math.cos(th), 0.3 + 2.0 * t, 0.028 * (1 - t ** 3) * math.sin(th) + 0.0001)
    oriented_grid(m, B, nu, nv, region(R_BLADE), lambda c: c * np.array((1, 0, 1)) + np.array((0, 0, 0.0001)))
    finish_gear(m, a, "item-mesh-bolt-blade", "Bolt Blade",
                "A long steel sword with a glowing red groove and a red bolt-shaped guard. Click to swing! A real mesh, made by Guts.",
                150, "Click to swing!", (0, -0.12, 0),
                SWORD_SCRIPT.format(name="Bolt Blade", damage=25, sound="hit", cooldown=0.5, knock=18), material="Metal")


def lumber_axe():
    m, a = Mesh(), Atlas()
    R_WOOD, R_HEAD, R_EDGE = (0, 0, 256, 512), (256, 0, 256, 320), (256, 320, 256, 192)
    a.paint(R_WOOD, wood(rgb("#9b6a3c"), 411))
    a.paint(R_HEAD, metal(rgb("#cf1f26"), 412, brushed=False, shine=0.25))
    a.paint(R_EDGE, metal(rgb("#d9dde2"), 413, brushed=True, shine=0.4))
    tube(m, [(0, -0.35, 0), (0, 0.3, 0.01), (0, 1.25, 0)], lambda t: 0.05 - 0.008 * t, 10, region(R_WOOD), caps=True)
    # the axe head: a wedge out the front (-Z), red with a silver edge
    nu, nv = 10, 8

    def H(i, j):
        u = i / nu                     # from the back of the head to the cutting edge
        th = TAU * j / nv
        h = 0.11 + 0.17 * u ** 1.6     # taller towards the edge
        w = 0.06 * (1 - u) + 0.006     # thinner towards the edge
        return (w * math.sin(th), 1.08 + h * math.cos(th) - 0.02 * u, -0.05 - 0.4 * u)
    oriented_grid(m, H, nu, nv, region(R_HEAD), lambda c: (c - np.array((0, 1.08, c[2]))) + np.array((0, 0, 0)))
    edge = [(0, 1.08 - 0.27, -0.455), (0, 1.08, -0.47), (0, 1.08 + 0.27, -0.455)]
    tube(m, edge, lambda t: 0.012, 6, region(R_EDGE), caps=True)
    sphere(m, (0, 1.08, 0.05), 0.07, 10, region(R_HEAD), squash=(0.8, 1.2, 1.0))
    finish_gear(m, a, "item-mesh-lumber-axe", "Lumber Axe",
                "A red-headed lumberjack's axe on a long wooden handle. Click to chop! A real mesh, made by Guts.",
                120, "Click to chop!", (0, -0.15, 0),
                SWORD_SCRIPT.format(name="Lumber Axe", damage=30, sound="hit", cooldown=0.8, knock=24), material="Wood")


def pizza_slice():
    m, a = Mesh(), Atlas()
    R_TOP, R_CRUST, R_UNDER = (0, 0, 512, 320), (0, 320, 512, 96), (0, 416, 512, 96)
    cheese, sauce, pep = rgb("#ffcc4a"), rgb("#c8361b"), rgb("#a8201c")
    r = np.random.default_rng(421)
    pepp = r.uniform(0.15, 0.85, (7, 2))

    def top(s, t):
        n = vnoise(s, t, 14, 422, 3)
        col = mix(cheese, sauce, np.clip(-n * 3 - 0.2, 0, 1) * 0.8)
        col = col * (0.9 + 0.15 * (vnoise(s, t, 50, 423, 2) * 0.5 + 0.5))[..., None]
        for px, py in pepp:
            d = np.hypot(s - px, t - py)
            col[d < 0.07] = pep * (0.85 + 0.3 * (d[d < 0.07] / 0.07))[..., None]
        return col
    a.paint(R_TOP, top)
    a.paint(R_CRUST, felt(rgb("#d9963f"), 424, 0.15))
    a.paint(R_UNDER, felt(rgb("#e6b36a"), 425, 0.1))
    # a triangle, point up (+Y), lying flat facing forward (-Z is its top side)
    W, L, T = 0.42, 0.9, 0.04
    nu, nv = 8, 10

    def side(zs):
        def P(i, j):
            t = j / nv
            u = i / nu - 0.5
            droop = -0.04 * math.sin(t * math.pi * 0.8) * (1 - abs(u) * 2) * 0  # (flat is fine)
            return (u * W * (1 - t), -0.15 + L * t, zs * T / 2 + droop)
        return P
    top_reg = region(R_TOP)
    oriented_grid(m, side(-1), nu, nv, top_reg, lambda c: np.array((0, 0, -1.0)))
    oriented_grid(m, side(1), nu, nv, region(R_UNDER), lambda c: np.array((0, 0, 1.0)))
    for edge in (0, nu):
        sgn = -1 if edge == 0 else 1
        strip(m, [side(-1)(edge, j) for j in range(nv + 1)], [side(1)(edge, j) for j in range(nv + 1)], region(R_UNDER),
              lambda c, sgn=sgn: np.array((sgn, 0.45, 0.0)))
    # the crust: a puffy roll along the wide end
    crust = [(-W / 2 - 0.02, -0.16, 0), (0, -0.19, 0), (W / 2 + 0.02, -0.16, 0)]
    tube(m, crust, lambda t: 0.055, 12, region(R_CRUST), caps=True)
    finish_gear(m, a, "item-mesh-pizza-slice", "Pizza Slice",
                "A hot slice of pepperoni pizza. Click to take a bite and get some health back. A real mesh, made by Guts.",
                40, "Click to eat", (0, -0.1, 0.02), FOOD_SCRIPT.format(name="Pizza Slice", heal=15, bites=4))


def ice_cream():
    m, a = Mesh(), Atlas()
    R_CONE, R_SCOOP1, R_SCOOP2, R_TOP = (0, 0, 512, 192), (0, 192, 256, 256), (256, 192, 256, 256), (0, 448, 512, 64)

    def waffle(s, t):
        a1 = np.abs(((s * 10 + t * 6) % 1.0) - 0.5) < 0.08
        a2 = np.abs(((s * 10 - t * 6) % 1.0) - 0.5) < 0.08
        col = rgb("#d69a4c") * (0.95 + vnoise(s, t, 30, 431, 2) * 0.06)[..., None]
        col[a1 | a2] *= 0.75
        return col
    a.paint(R_CONE, waffle)
    a.paint(R_SCOOP1, felt(rgb("#f7a6c4"), 432, 0.08))      # strawberry
    a.paint(R_SCOOP2, felt(rgb("#fff4df"), 433, 0.06))      # vanilla

    def sprinkles(s, t):
        col = felt(rgb("#5a3220"), 434, 0.06)(s, t)
        r = np.random.default_rng(435)
        for _ in range(80):
            px, py = r.uniform(0, 1, 2)
            c = [rgb("#ff3b3b"), rgb("#3bb0ff"), rgb("#ffe14a"), rgb("#4ade80")][r.integers(4)]
            col[(np.abs(s - px) < 0.012) & (np.abs(t - py) < 0.08)] = c
        return col
    a.paint(R_TOP, sprinkles)
    lathe(m, [(0.003, -0.4), (0.06, -0.25), (0.13, 0.12), (0.15, 0.16), (0.12, 0.17)], 20, region(R_CONE))
    sphere(m, (0, 0.27, 0), 0.165, 20, region(R_SCOOP2), bumps=lumps(43, 0.05, 6))
    sphere(m, (0, 0.5, 0), 0.15, 20, region(R_SCOOP1), bumps=lumps(44, 0.05, 6))
    sphere(m, (0, 0.66, 0), 0.075, 14, region(R_TOP), squash=(1, 0.7, 1))
    finish_gear(m, a, "item-mesh-ice-cream", "Ice Cream Cone",
                "A double scoop of vanilla and strawberry in a waffle cone. Click to lick it and get some health back. A real mesh, made by Guts.",
                35, "Click to eat", (0, -0.15, 0), FOOD_SCRIPT.format(name="Ice Cream Cone", heal=10, bites=5))


def red_balloon():
    m, a = Mesh(), Atlas()
    R_BALL, R_STRING = (0, 0, 512, 384), (0, 384, 512, 128)

    def rubber(s, t):
        col = rgb("#e0141d") * (0.85 + 0.2 * np.sin(t * math.pi))[..., None]
        hl = np.exp(-(((s - 0.15) / 0.06) ** 2 + ((t - 0.3) / 0.1) ** 2)) * 0.6
        return col + hl[..., None]
    a.paint(R_BALL, rubber)
    a.paint(R_STRING, fill(rgb("#f2f2f2")))
    # string up from the hand, then the balloon (a fat egg, the knot at the bottom)
    string = [(0.015 * math.sin(t * 7), -0.1 + 2.3 * t, 0.02 * math.sin(t * 4)) for t in np.linspace(0, 1, 16)]
    tube(m, string, lambda t: 0.012, 6, region(R_STRING), caps=True)
    prof = [(0.0, 0.0), (0.05, 0.02), (0.25, 0.12), (0.4, 0.33), (0.45, 0.55), (0.42, 0.78), (0.3, 0.94), (0.001, 1.0)]
    lathe(m, prof, 28, region(R_BALL), center=(0, 2.2, 0))
    lathe(m, [(0.001, -0.06), (0.04, -0.04), (0.03, 0.0), (0.03, 0.02)], 10, region(R_BALL), center=(0, 2.2, 0))
    finish_gear(m, a, "item-mesh-red-balloon", "Red Balloon",
                "A shiny red balloon on a string. Hold it and you jump three times as high! A real mesh, made by Guts.",
                60, "Hold it to float", (0, 0.0, 0), BALLOON_SCRIPT)


def sparkle_wand():
    m, a = Mesh(), Atlas()
    R_STICK, R_STAR = (0, 0, 512, 192), (0, 192, 512, 320)

    def stick(s, t):
        k = ((t * 12 + s * 2) % 1.0) < 0.5
        return np.where(k[..., None], rgb("#f5f5f5"), rgb("#d0141d")) * (0.92 + 0.1 * np.sin(s * math.pi))[..., None]
    a.paint(R_STICK, stick)
    a.paint(R_STAR, sparkle(lambda s, t: mix(rgb("#fff4b0"), rgb("#ffc21a"), np.clip(np.hypot(s - 0.5, t - 0.5) * 2, 0, 1)), 441, 0.01))
    tube(m, [(0, -0.3, 0), (0, 0.6, 0)], lambda t: 0.03 - 0.008 * t, 10, region(R_STICK), caps=True)
    star = lambda th: 0.2 * (0.45 + 0.55 * abs(math.cos(th * 2.5 + math.pi / 2)) ** 2.5)
    flat_shape(m, star, 80, (0, 0.82, 0), 1.0, 0.06, region(R_STAR), region((0, 192, 64, 64)))
    finish_gear(m, a, "item-mesh-sparkle-wand", "Sparkle Wand",
                "A candy-striped magic wand with a golden star. Click for a puff of glowing sparkles. A real mesh, made by Guts.",
                80, "Click for sparkles", (0, -0.1, 0), WAND_SCRIPT)


def squeaky_hammer():
    m, a = Mesh(), Atlas()
    R_HEAD, R_CAPS, R_STICK = (0, 0, 512, 256), (0, 256, 256, 256), (256, 256, 256, 256)
    a.paint(R_HEAD, plastic(rgb("#e3141d"), 451, 0.3))
    a.paint(R_CAPS, plastic(rgb("#ffd21f"), 452, 0.3))

    def stick(s, t):
        k = ((t * 8) % 1.0) < 0.5
        return np.where(k[..., None], rgb("#f5f5f5"), rgb("#2f7de1")) * (0.92 + 0.1 * np.sin(s * math.pi))[..., None]
    a.paint(R_STICK, stick)
    tube(m, [(0, -0.35, 0), (0, 0.85, 0)], lambda t: 0.045, 10, region(R_STICK), caps=True)
    # a fat squishy drum lying across the top (along Z), with yellow ends
    prof = [(0.001, -0.3), (0.12, -0.3), (0.16, -0.27), (0.17, -0.2), (0.18, 0.0), (0.17, 0.2), (0.16, 0.27), (0.12, 0.3), (0.001, 0.3)]
    k0 = len(m.v); f0 = len(m.f)
    lathe(m, prof, 24, region(R_HEAD))
    m.v[k0:] = [(x, 1.0 + z, y) for x, y, z in m.v[k0:]]   # (turned to lie along Z)
    # (that turn mirrors it: flip the faces back)
    for fi in range(f0, len(m.f)):
        m.f[fi] = list(reversed(m.f[fi])); m.uv[fi] = list(reversed(m.uv[fi]))
    for zs in (1, -1):
        sphere(m, (0, 1.0, zs * 0.3), 0.125, 16, region(R_CAPS), squash=(1, 1, 0.35))
    finish_gear(m, a, "item-mesh-squeaky-hammer", "Squeaky Hammer",
                "A giant red and yellow toy hammer. Click to bonk people with a boing! Doesn't hurt much. A real mesh, made by Guts.",
                50, "Click to bonk!", (0, -0.15, 0),
                SWORD_SCRIPT.format(name="Squeaky Hammer", damage=5, sound="boing", cooldown=0.6, knock=40))


# ---------------------------------------------------------------------------------------------
MAKERS = [spiky_hair, long_hair, ponytail, afro, swept_hair, space_buns, mohawk, bob_cut,
          bolt_cap, cowboy_hat, fedora, knit_beanie, viking_helmet, wizard_hat, chef_hat, headphones,
          round_glasses, star_shades, bolt_chain, bow_tie, rubber_duck, fox_tail,
          bolt_blade, lumber_axe, pizza_slice, ice_cream, red_balloon, sparkle_wand, squeaky_hammer]


def main():
    only = sys.argv[sys.argv.index("--only") + 1].split(",") if "--only" in sys.argv else None
    for make in MAKERS:
        if only and make.__name__ not in only: continue
        make()
    out = {"format": "gbitems", "version": 1, "event": "Mesh catalog",
           "note": "Made by tools/make_mesh_catalog.py (meshes and textures made in code). Don't edit by hand.",
           "decals": DECALS, "items": []}
    for it in ITEMS:
        e = {k: it[k] for k in ("id", "kind", "name", "description", "price", "accessory", "gear") if k in it}
        out["items"].append(e)
    text = json.dumps(out, separators=(",", ":"))
    if not only:
        OUT.parent.mkdir(parents=True, exist_ok=True)
        OUT.write_text(text)
        print(f"wrote {OUT.relative_to(ROOT)}: {len(out['items'])} items, {len(DECALS)} textures, {len(text) // 1024} KB")
    for it in ITEMS:
        print(f"  {it['id']}: {len(it['mesh'].v)} points, {len(it['mesh'].f)} faces")
    if "--preview" in sys.argv:
        d = Path(sys.argv[sys.argv.index("--preview") + 1])
        d.mkdir(parents=True, exist_ok=True)
        for it in ITEMS:
            name = it["id"][len("item-mesh-"):]
            render(it).save(d / (name + ".png"))
            it["atlas"].image().save(d / (name + "-texture.png"))
        print("pictures in", d)


if __name__ == "__main__":
    main()
