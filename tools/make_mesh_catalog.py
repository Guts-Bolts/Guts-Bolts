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


def hair_cap(mesh, uv_out, uv_in, uv_rim, tufts=None, front=1.05, side=1.62, back=2.2, R=0.41, H=0.37, bump=None,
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
        p, _ = proj((math.sin(a) * math.sin(th), HEAD_Y + math.cos(a), math.sin(a) * math.cos(th)))
        if bump:
            k = bump(th, a)
            p = np.array((p[0] * k, p[1], p[2] * k))
        return tuple(p)
    thick(mesh, P, seg, rings, min(depth, 0.012), uv_out, uv_in, uv_rim, head_axis, inside=False)   # (thin: no helmet rim)
    # short, uneven tufts along the edge, longer at the sideburns, so it's never one straight rim
    r = np.random.default_rng(int(1000 * (front + side + back)) + seg)
    for k in range(24):
        th = math.pi + TAU * (k + r.uniform(-0.3, 0.3)) / 24
        e = edge(th)
        burn = 0.12 if 1.0 < abs(((th + math.pi) % TAU) - math.pi) < 1.35 else 0.0
        a0, _ = at(th, e - 0.16)
        a1, _ = at(th + r.uniform(-0.05, 0.05), e + r.uniform(0.02, 0.14) + burn)
        pts, outs = over(a0, a1, 5, lambda u: 0.006 + 0.004 * math.sin(math.pi * u))
        uv = (lambda a_, b_, base=tufts: base(a_, 0.45 + 0.55 * b_)) if tufts else uv_out   # (the lock paint past its dark root)
        add_lock(mesh, pts, outs, taper(r.uniform(0.05, 0.075), root=0.9), taper(0.01, root=0.9), uv, seg=4, under=0.2)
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
# Every hair is built like a real stylised hair mesh: a dark cap that hugs the head (it only
# shows in the gaps, like shadow between the locks) and lots of soft, rounded locks on top,
# each a flattened tube that tapers to a point and is painted with strands, a shine band and
# a darker underside.


# (The dome is tools/hair_cap.py's scalp, the same as the wardrobe hairs': it hugs the head,
#  with a soft dome on top. It used to be a squarer shape that stood off the head, and the hair
#  looked boxy, like a helmet.)
import hair_cap as HC   # noqa: E402

LOCK_PLUMP = 1.0    # how much thicker than drawn add_lock makes a lock (the hairs set more, below)


def hair_style(make):
    """For the hairs: their locks a little thinner than drawn, so the hair sits close to the head."""
    def run():
        global LOCK_PLUMP
        LOCK_PLUMP = 0.85
        try: return make()
        finally: LOCK_PLUMP = 1.0
    run.__name__ = make.__name__
    return run


def proj(q, lift=0.0, cy=HEAD_Y, **_):
    """Push a point out (or in) onto the hair dome along the line from the head's middle;
    returns (point lifted `lift` off the dome, the dome's outward normal there)."""
    c = np.array((0.0, cy, 0.0))
    return HC.ray(c, np.array(q, float) - c, lift * 0.5 if lift > 0 else lift)   # (half the lift they were drawn with: close to the head)


def at(th, aa, lift=0.0, **kw):
    """The dome point at angle th round the head (0 = the face, +pi/2 = the character's left)
    and aa down from the top (0 = the crown, about 1.05 = the front hairline, 1.75 = the ears)."""
    q = np.array((math.sin(aa) * math.sin(th), HEAD_Y + math.cos(aa), math.sin(aa) * math.cos(th)))
    return proj(q, lift, **kw)


def over(a, b, n, lift, mid=None, **kw):
    """A path over the dome from point a to point b (through `mid` if given), lifted lift(u)."""
    a, b = np.array(a, float), np.array(b, float)
    pts, outs = [], []
    for k in range(n):
        u = k / (n - 1)
        q = (1 - u) ** 2 * a + 2 * u * (1 - u) * np.array(mid, float) + u * u * b if mid is not None else a + (b - a) * u
        p, o = proj(q, lift(u), **kw)
        pts.append(p); outs.append(o)
    return pts, outs


def taper(w0, root=0.75, point=1.0, blunt=False):
    """How wide a lock is along its length: fuller just after the root, then to a point."""
    def w(u):
        body = root + (1 - root) * math.sin(min(1.0, u * 2.2) * math.pi / 2)
        end = (1 - u ** 3) ** 0.5 if blunt else (1 - u) ** (0.6 * point)
        return w0 * body * end + 0.003
    return w


def add_lock(m, pts, outs, w, t, uv, seg=6, under=0.4):
    """One lock of hair along pts: a flat, rounded tube, w(u) wide and t(u) thick (u = 0 at the
    root, 1 at the tip), its flat side facing outs (the way away from the head). The texture's
    s goes round it (0.5 = the outside, the side you see) and t along it."""
    pts = [np.array(p, float) for p in pts]
    n = len(pts)
    rings, frames = [], []
    for k in range(n):
        tg = pts[min(k + 1, n - 1)] - pts[max(k - 1, 0)]
        tg /= np.linalg.norm(tg) or 1
        o = np.array(outs[k], float)
        o = o - tg * np.dot(o, tg)
        if np.linalg.norm(o) < 1e-6:
            o = np.cross(tg, (1.0, 0, 0)) if abs(tg[0]) < 0.9 else np.cross(tg, (0, 1.0, 0))
        o /= np.linalg.norm(o)
        sd = np.cross(tg, o)
        u = k / (n - 1)
        ww, tt = w(u), t(u) * LOCK_PLUMP
        ring = []
        for i in range(seg + 1):
            a = -math.pi / 2 + TAU * i / seg
            c, s = math.cos(a), math.sin(a)
            ring.append(pts[k] + sd * ww * c + o * tt * (s if s > 0 else under * s))
        rings.append(ring)
    verts = [tuple(map(float, p)) for r in rings for p in r]
    idx = lambda k, i: k * (seg + 1) + i
    faces, uvs = [], []
    for k in range(n - 1):
        mid = (pts[k] + pts[k + 1]) / 2
        for i in range(seg):
            f = [idx(k, i), idx(k, i + 1), idx(k + 1, i + 1), idx(k + 1, i)]
            u = [uv(i / seg, k / (n - 1)), uv((i + 1) / seg, k / (n - 1)),
                 uv((i + 1) / seg, (k + 1) / (n - 1)), uv(i / seg, (k + 1) / (n - 1))]
            P = [verts[x] for x in f]
            if np.dot(newell(P), np.mean(P, axis=0) - mid) < 0:
                f.reverse(); u.reverse()
            faces.append(f); uvs.append(u)
    # close both ends (a fan from the middle), so a lock that starts off the head isn't hollow
    for k, away in ((0, pts[0] - pts[1]), (n - 1, pts[-1] - pts[-2])):
        if w(k / (n - 1)) < 0.006: continue          # (a sharp tip needs no lid)
        c0 = len(verts)
        verts.append(tuple(map(float, pts[k])))
        for i in range(seg):
            f = [c0, idx(k, i + 1), idx(k, i)]
            u = [uv(0.5, k / (n - 1)), uv((i + 1) / seg, k / (n - 1)), uv(i / seg, k / (n - 1))]
            P = [verts[x] for x in f]
            if np.dot(newell(P), away) < 0:
                f.reverse(); u.reverse()
            faces.append(f); uvs.append(u)
    m.piece(verts, faces, uvs, orient=False)


def hang(start, out, y_end, n, to=None, swing=None):
    """A path that falls from `start` (on the dome) straight down to height y_end, easing over
    to `to` = (x, z) (for example out in front of the shoulder, or behind the back)."""
    s = np.array(start, float)
    tx, tz = to if to is not None else (s[0], s[2])
    pts, outs = [], []
    for k in range(n):
        u = k / (n - 1)
        e = min(1.0, u / 0.45) if to is not None else u
        e = e * e * (3 - 2 * e)
        p = np.array((s[0] + (tx - s[0]) * e, s[1] + (y_end - s[1]) * u, s[2] + (tz - s[2]) * e))
        if swing: p = p + np.array(swing(u))
        o = np.array((p[0], 0.0, p[2]))
        o = o / (np.linalg.norm(o) or 1) * 0.8 + np.array(out, float) * 0.2 * (1 - u)
        pts.append(p); outs.append(o)
    return pts, outs


def lock_tex(base, seed, shine=0.32, root=0.72, tips=1.12, waves=0.0, contrast=1.0):
    """The paint for a lock: fine strands along it, lit on the outside and dark underneath,
    darker at the root, a soft shine band and slightly lighter tips."""
    def f(s, t):
        sw = s + waves * np.sin(t * TAU * 2.5) * 0.04
        strands = vnoise(sw * 2.0, t * 0.08, 70, seed, 3) * 0.5 + 0.5
        fine = vnoise(sw * 4.0, t * 0.05, 160, seed + 3, 2) * 0.5 + 0.5
        side = 0.5 + 0.5 * np.cos((s - 0.5) * TAU)                      # 1 on the outside, 0 underneath
        k = (0.5 + 0.5 * side ** 0.8) * (0.8 + 0.16 * strands + 0.1 * fine)
        groove = np.exp(-((np.abs(s - 0.5) - 0.36) / 0.05) ** 2) * 0.18   # the dark crease along each edge
        k *= 1 - groove * contrast
        k *= root + (1 - root) * np.clip(t / 0.25, 0, 1)
        k *= 1 + (tips - 1) * np.clip((t - 0.6) / 0.4, 0, 1)
        band = np.exp(-((t - shine) / 0.09) ** 2) * side ** 3 * (0.55 + 0.45 * strands)
        col = base * k[..., None]
        return col + np.array([1.0, 0.96, 0.9]) * (0.22 + 0.25 * base.mean()) * band[..., None]
    return f


def cap_tex(base, seed):
    """The cap under the locks: darker, with strands, so the gaps read as shadow and depth."""
    return hair(base * 0.72, seed, shine=-1, root=0.88)


def hair_atlas(col, seed, **kw):
    a = Atlas()
    R_LOCK, R_CAP, R_EXTRA = (0, 0, 512, 320), (0, 320, 320, 192), (320, 320, 192, 192)
    a.paint(R_LOCK, lock_tex(col, seed, **kw))
    a.paint(R_CAP, cap_tex(col, seed + 1))
    return a, region(R_LOCK), region(R_CAP), R_EXTRA


@hair_style
def spiky_hair():
    m = Mesh()
    col = rgb("#7a4e2e")
    a, L, C, _ = hair_atlas(col, 101, shine=0.3, tips=1.25)
    hair_cap(m, C, C, C, tufts=L, front=1.0, side=1.5, back=2.05)
    r = np.random.default_rng(7)
    # a layer of short locks from the crown down to a jagged hairline all round
    crown, _ = at(math.pi, 0.25, 0.0)
    for k in range(20):
        th = math.pi + TAU * (k + 0.5) / 20
        f = math.cos(th)
        aa = 1.12 + 0.45 * (1 - max(f, 0)) + 0.35 * max(-f, 0) + r.uniform(-0.05, 0.05)
        e, _ = at(th, aa, 0.005)
        pts, outs = over(crown, e, 8, lambda u: 0.01 + 0.035 * math.sin(math.pi * u), mid=(crown + e) / 2 + (0, 0.2, 0))
        add_lock(m, pts, outs, taper(0.085), taper(0.03, root=0.9), L)
    # big spikes sweeping up and back from the top
    spikes = [(0.0, 0.55, 0.5), (0.55, 0.6, 0.46), (-0.55, 0.6, 0.46), (1.1, 0.75, 0.42), (-1.1, 0.75, 0.42),
              (0.0, 0.15, 0.48), (1.6, 0.95, 0.36), (-1.6, 0.95, 0.36), (2.3, 0.75, 0.4), (-2.3, 0.75, 0.4),
              (math.pi, 0.6, 0.44), (2.8, 1.15, 0.34), (-2.8, 1.15, 0.34), (2.0, 1.25, 0.3), (-2.0, 1.25, 0.3)]
    for th, aa, ln in spikes:
        base, nrm = at(th, aa, -0.02)
        side = np.array((math.cos(th), 0.0, -math.sin(th)))
        d = nrm * 0.75 + np.array((0, 0.55, -0.4)) * (1.0 if math.cos(th) > -0.2 else 0.4)
        d /= np.linalg.norm(d)
        ln *= r.uniform(0.9, 1.08)
        pts = [base + d * ln * u + np.array((0, -0.12, -0.1)) * u * u * ln for u in np.linspace(0, 1, 8)]
        add_lock(m, pts, [side] * 8, taper(0.095, root=0.95, point=0.8), taper(0.07, root=0.95, point=0.8), L, under=0.8)
    # the fringe: pointy locks hanging over the forehead
    for k in range(7):
        th = (k - 3) * 0.26
        root, _ = at(th * 0.6, 0.55)
        e, _ = at(th + 0.06 * (k - 3), 1.2 + 0.07 * (k % 2), 0.02)
        pts, outs = over(root, e, 8, lambda u: 0.015 + 0.04 * math.sin(math.pi * u * 0.8))
        add_lock(m, pts, outs, taper(0.075), taper(0.032), L)
    finish(m, a, "item-mesh-spiky-hair", "hair", "Spiky Hero Hair",
           "Big brown spikes swept up and back, like the hero of a cartoon. A real mesh, made by Guts.", 75, material="Plastic")


@hair_style
def long_hair():
    m = Mesh()
    col = rgb("#5e4338")
    a, L, C, _ = hair_atlas(col, 111, shine=0.18, root=0.8, tips=1.08, waves=0.2)
    hair_cap(m, C, C, C, tufts=L, reach=lambda th: 1.05 + 0.5 * (1 - abs(math.cos(th))) ** 0.7 + 0.9 * max(0.0, -math.cos(th)) ** 0.5)
    r = np.random.default_rng(11)
    # parted in the middle: locks start along the part and flow down each side
    for side in (1, -1):
        K = 12
        for k in range(K):
            v = k / (K - 1)
            # where it starts on the part (front of the head to the crown and down the back a little)
            pa = 1.0 - 1.5 * v
            root, _ = at(0.0 if pa >= 0 else math.pi, abs(pa) + 0.02, -0.01)
            root = root + np.array((side * 0.012, 0, 0))
            if k < 3:      # the front ones frame the face and fall in front of the shoulders
                th_e = side * math.radians(64 + 9 * k)
                to = (side * (0.36 + 0.03 * k), 0.31 - 0.02 * k)
                y_end = 1.58 + r.uniform(-0.04, 0.04)
            else:          # the rest fall behind the shoulders, down the back
                th_e = side * math.radians(100 + 78 * (k - 3) / (K - 4))
                to = (side * 0.42 * abs(math.sin(th_e)) * 0.85, min(-0.33, 0.43 * math.cos(th_e)))
                y_end = 1.42 + r.uniform(-0.06, 0.05) + 0.04 * (k % 2)
            e, ne = at(th_e, 1.72, 0.03)
            mid = (root + e) / 2 + np.array((side * 0.1, 0.12, 0))
            p1, o1 = over(root, e, 7, lambda u: 0.012 + 0.03 * u, mid=mid)
            p2, o2 = hang(e, ne, y_end, 7, to=to, swing=lambda u: (0, 0, 0))
            pts, outs = p1 + p2[1:], o1 + o2[1:]
            add_lock(m, pts, outs, taper(0.09, root=0.7, point=0.6), taper(0.03, root=0.9, point=0.6), L)
    finish(m, a, "item-mesh-long-hair", "hair", "Long Straight Hair",
           "Long, glossy dark hair parted in the middle, falling past the shoulders. A real mesh, made by Guts.", 85, material="Plastic")


def ring_around(m, center, axis, radius, thick, uv, seg=16, tseg=6):
    """A ring (a hair tie) round `axis` at `center`."""
    ax = np.array(axis, float); ax /= np.linalg.norm(ax)
    e1 = np.cross(ax, (1.0, 0, 0)) if abs(ax[0]) < 0.9 else np.cross(ax, (0, 1.0, 0))
    e1 /= np.linalg.norm(e1); e2 = np.cross(ax, e1)
    c = np.array(center, float)
    pts = [c + radius * (math.cos(TAU * i / seg) * e1 + math.sin(TAU * i / seg) * e2) for i in range(seg + 1)]
    outs = [p - c for p in pts]
    add_lock(m, pts, outs, lambda u: thick * 1.3, lambda u: thick, uv, seg=tseg, under=1.0)


@hair_style
def ponytail():
    m = Mesh()
    col = rgb("#e2b860")
    a, L, C, R_EXTRA = hair_atlas(col, 121, shine=0.3, root=0.85, tips=1.1, waves=0.3)
    a.paint(R_EXTRA, plastic(rgb("#d8232a"), 123))
    band = region(R_EXTRA)
    hair_cap(m, C, C, C, tufts=L, front=0.95, side=1.45, back=2.0)
    tie, nt = at(math.pi, 0.62, 0.02)
    # pulled back tight: flat locks from the hairline all running back to the tie
    for k in range(22):
        th = TAU * (k + 0.5) / 22 - math.pi
        f = math.cos(th)
        aa = 1.02 + 0.5 * (1 - max(f, 0)) + 0.45 * max(-f, 0)
        if abs(abs(th) - math.pi) < 0.5: aa = min(aa, 1.55)
        h, _ = at(th, aa, 0.0)
        mid = (h + tie) / 2 + np.array((0, 0.22, 0))
        pts, outs = over(h, tie, 9, lambda u: 0.0 + 0.024 * math.sin(math.pi * u) ** 0.7, mid=mid)
        pts.reverse(); outs.reverse()     # (the root at the tie, the end at the hairline)
        add_lock(m, pts, outs, lambda u: 0.045 + 0.045 * u ** 0.7, lambda u: 0.018, L)
    # the tail: a bundle of locks from the tie, out, swinging down and twisting a little
    spine = lambda u: tie + np.array((0.035 * math.sin(u * 3.5), 0.05 * math.sin(u * math.pi) - 0.9 * u ** 1.5,
                                      -0.07 - 0.26 * math.sin(u * 1.7)))
    for j in range(10):
        ph = TAU * j / 10
        pts, outs = [], []
        for k in range(11):
            u = k / 10
            c = spine(u)
            tg = spine(min(1, u + 0.02)) - spine(max(0, u - 0.02)); tg /= np.linalg.norm(tg)
            e1 = np.cross(tg, (1.0, 0, 0)); e1 /= np.linalg.norm(e1); e2 = np.cross(tg, e1)
            a2 = ph + 1.2 * u
            rad = 0.03 + 0.1 * math.sin(min(1.0, u * 2.2) * math.pi * 0.75) * (1 - 0.55 * u) + 0.02 * u ** 3
            off = math.cos(a2) * e1 + math.sin(a2) * e2
            pts.append(c + off * rad); outs.append(off)
        add_lock(m, pts, outs, taper(0.075, root=0.6, point=0.8), taper(0.045, root=0.8, point=0.8), L, under=0.7)
    d0 = spine(0.04) - spine(0.0)
    ring_around(m, spine(0.03), d0, 0.05, 0.018, band)
    finish(m, a, "item-mesh-ponytail", "hair", "High Ponytail",
           "Golden blonde hair pulled back into a bouncy high ponytail with a red hair tie. A real mesh, made by Guts.", 75, material="Plastic")


@hair_style
def afro():
    m, a = Mesh(), Atlas()
    col = rgb("#7a4e2e")
    R_PUFF, R_IN = (0, 0, 512, 448), (0, 448, 512, 64)

    def curls(s, t):   # lots of tight little coils, lighter on top
        n = vnoise(s, t, 40, 131, 3) * 0.5 + 0.5
        c = np.sin(s * TAU * 70 + vnoise(s, t, 12, 132) * 7) * np.sin(t * TAU * 45 + vnoise(s, t, 12, 133) * 7)
        light = 1.08 - 0.3 * t
        return col * (light * (0.68 + 0.3 * n + 0.13 * c))[..., None]
    a.paint(R_PUFF, curls)
    a.paint(R_IN, fill(col * 0.55))
    P = region(R_PUFF)
    # a soft cloud: a round puff whose outline is made of overlapping round clumps of curls
    r = np.random.default_rng(13)
    blobs = []
    for k in range(64):
        z = 1 - 2 * (k + 0.5) / 64
        ph = k * 2.39996 + r.uniform(-0.2, 0.2)
        q = math.sqrt(1 - z * z)
        blobs.append((np.array((q * math.sin(ph), z, q * math.cos(ph))), r.uniform(0.7, 1.0)))

    def cloud(d):
        return 0.075 * max(w * math.exp((float(np.dot(d, c)) - 1) / 0.022) for c, w in blobs)

    def reach(th):
        f = math.cos(th)
        return 1.18 + 0.5 * (1 - max(f, 0)) + 0.42 * max(-f, 0)
    seg, rings = 56, 20
    cen = np.array((0.0, 2.42, -0.04))

    def Pt(i, j):
        th = math.pi + TAU * i / seg
        aa = reach(th) * j / rings
        rr, y = supershape(aa, R=0.47, H=0.47, power=2.0, cy=2.44)
        d = np.array((math.sin(aa) * math.sin(th), math.cos(aa), math.sin(aa) * math.cos(th)))
        edge = j / rings
        k = (1 + cloud(d) / 0.5) * (1 - 0.16 * edge ** 3)
        return (rr * k * math.sin(th), 2.44 + (y - 2.44) * (1 + cloud(d) / 0.5), rr * k * math.cos(th) - 0.04)
    thick(m, Pt, seg, rings, 0.1, P, P, P, lambda p: cen, inside=False)
    finish(m, a, "item-mesh-afro", "hair", "Cloud Afro",
           "A big, round, soft afro, puffy like a cloud and full of tight little curls. A real mesh, made by Guts.", 90, material="Plastic")


@hair_style
def swept_hair():
    m = Mesh()
    col = rgb("#c0602a")
    a, L, C, _ = hair_atlas(col, 141, shine=0.3, root=0.78, tips=1.15)
    hair_cap(m, C, C, C, tufts=L, front=0.78, side=1.42, back=2.05)
    r = np.random.default_rng(14)
    # the back and the sides: short layered locks from the crown, with pointed ends at the nape
    crown, _ = at(math.pi, 0.35, -0.005)
    for k in range(13):
        th = math.radians(70 + 220 * k / 12)
        f = math.cos(th)
        aa = 1.55 + 0.45 * max(-f, 0) + r.uniform(-0.05, 0.05)
        e, _ = at(th, aa, 0.004)
        pts, outs = over(crown, e, 8, lambda u: 0.01 + 0.03 * math.sin(math.pi * u), mid=(crown + e) / 2 + (0, 0.18, 0))
        add_lock(m, pts, outs, taper(0.095), taper(0.03, root=0.9), L)
    for k in range(4):
        root, _ = at(math.radians(42), 0.3, -0.01)
        e, _ = at(math.pi + math.radians(-50 + 33 * k), 0.95, 0.01)
        pts, outs = over(root, e, 7, lambda u: 0.01 + 0.035 * math.sin(math.pi * u))
        add_lock(m, pts, outs, taper(0.1), taper(0.032), L)
    # the side part on the left; locks sweep from it across the top to the right...
    for k in range(9):
        v = k / 8
        root, _ = at(math.radians(42), 1.0 - 0.85 * v, -0.01)
        th_e = -math.radians(30 + 75 * v)
        aa_e = 1.25 + 0.3 * v
        e, _ = at(th_e, aa_e, 0.015)
        top, _ = at((math.radians(42) + th_e) / 2, 0.35 + 0.3 * (1 - v), 0.0)
        pts, outs = over(root, e, 10, lambda u: 0.01 + 0.06 * math.sin(math.pi * u) ** 0.8, mid=top)
        add_lock(m, pts, outs, taper(0.1, root=0.8), taper(0.036, root=0.9), L)
    # ...and a few short ones fall from it down the left side
    for k in range(4):
        v = k / 3
        root, _ = at(math.radians(42), 1.0 - 0.8 * v, -0.01)
        e, _ = at(math.radians(72 + 22 * v), 1.5, 0.01)
        pts, outs = over(root, e, 7, lambda u: 0.01 + 0.03 * math.sin(math.pi * u))
        add_lock(m, pts, outs, taper(0.085), taper(0.03), L)
    finish(m, a, "item-mesh-swept-hair", "hair", "Side Swept Fringe",
           "Copper-ginger hair with a deep side part and a fringe swept across the forehead. A real mesh, made by Guts.", 70, material="Plastic")


@hair_style
def space_buns():
    m = Mesh()
    col = rgb("#f06aa8")
    a, L, C, R_EXTRA = hair_atlas(col, 151, shine=0.35, root=0.85)

    def coil(s, t):   # the wound strands of the bun
        sw = vnoise(s * 0.3, t * 6, 50, 152, 3) * 0.5 + 0.5
        return col * (0.62 + 0.25 * sw)[..., None]
    a.paint(R_EXTRA, coil)
    hair_cap(m, C, C, C, tufts=L, front=1.05, side=1.55, back=2.05)
    for side in (1, -1):
        bc = np.array((side * 0.25, 2.62, -0.05))
        # locks from the hairline pulled up into the bun
        for k in range(11):
            th = side * math.radians(8 + 172 * k / 10)
            f = math.cos(th)
            aa = 1.05 + 0.5 * (1 - max(f, 0)) + 0.45 * max(-f, 0)
            h, _ = at(th, aa, 0.0)
            target, _ = proj(bc, 0.0)
            pts, outs = over(h, target, 9, lambda u: 0.004 + 0.025 * math.sin(math.pi * u) ** 0.7)
            pts.reverse(); outs.reverse()
            add_lock(m, pts, outs, taper(0.075, root=0.9, point=0.5), taper(0.022, root=1.0, point=0.5), L)
        # the bun: a ball wound round with a thick coil of hair
        top, nb = proj(bc, 0.0)
        cen = top + nb * 0.08
        sphere(m, tuple(cen), 0.12, 10, C)
        ax = nb * 0.7 + np.array((side * 0.3, 0.7, 0)); ax /= np.linalg.norm(ax)
        e1 = np.cross(ax, (0, 0, 1.0)); e1 /= np.linalg.norm(e1); e2 = np.cross(ax, e1)
        pts, outs = [], []
        N = 46
        for k in range(N):
            u = k / (N - 1)
            ph = TAU * 3.0 * u
            lat = -0.5 + (math.pi / 2 - 0.05 + 0.5) * u ** 0.85
            d = math.cos(lat) * (math.cos(ph) * e1 + math.sin(ph) * e2) + math.sin(lat) * ax
            pts.append(cen + d * 0.135); outs.append(d)
        add_lock(m, pts, outs, lambda u: 0.055 * (1 - 0.6 * u ** 2) + 0.004, lambda u: 0.04 * (1 - 0.5 * u ** 2) + 0.004,
                 region(R_EXTRA), under=0.6)
    back_top, _ = at(math.pi, 0.45, 0.0)
    for k in range(5):
        th = math.pi + math.radians(-28 + 14 * k)
        h, _ = at(th, 2.0, 0.0)
        pts, outs = over(h, back_top, 9, lambda u: 0.004 + 0.025 * math.sin(math.pi * u) ** 0.7)
        pts.reverse(); outs.reverse()
        add_lock(m, pts, outs, taper(0.08, root=0.9, point=0.5), taper(0.022, root=1.0, point=0.5), L)
    # two wisps in front of the ears
    for side in (1, -1):
        root, n0 = at(side * math.radians(70), 1.3, -0.01)
        pts, outs = hang(root, n0, 2.18, 6, swing=lambda u, s=side: (s * 0.03 * u, 0, 0.02 * u))
        add_lock(m, pts, outs, taper(0.04), taper(0.02), L)
    finish(m, a, "item-mesh-space-buns", "hair", "Space Buns",
           "Bubblegum pink hair twisted up into two round buns on top. A real mesh, made by Guts.", 70, material="Plastic")


@hair_style
def mohawk():
    m, a = Mesh(), Atlas()
    col = rgb("#d4161f")
    R_FIN = (0, 0, 512, 512)
    a.paint(R_FIN, lock_tex(col, 161, shine=0.35, root=0.6, tips=1.3))
    F = region(R_FIN)
    r = np.random.default_rng(16)
    # a short strip down the middle of the head (no helmet: the sides are shaved to the skin)...
    for k in range(11):
        v = k / 10
        aa0 = 0.95 - 2.9 * v
        for dx in (-0.045, 0.045):
            p0, _ = at(0.0 if aa0 >= 0 else math.pi, abs(aa0), 0.004, R=0.385, H=0.35, power=3.0)
            aa1 = aa0 - 0.32
            p1, _ = at(0.0 if aa1 >= 0 else math.pi, abs(aa1), 0.012, R=0.385, H=0.35, power=3.0)
            p0, p1 = p0 + (dx, 0, 0), p1 + (dx * 1.1, 0, 0)
            pts, outs = over(p0, p1, 5, lambda u: 0.012 + 0.014 * math.sin(math.pi * u), R=0.385, H=0.35, power=3.0)
            add_lock(m, pts, outs, taper(0.06, root=0.9), taper(0.016), F)
    # ...and the tall fin: rows of flat locks standing up along it, leaning back
    for layer, (dx, scale) in enumerate(((0.0, 1.0), (0.022, 0.8), (-0.022, 0.8))):
        K = 14 if layer == 0 else 11
        for k in range(K):
            v = k / (K - 1)
            aa = 0.9 - 2.75 * v - (0.08 if layer else 0)
            th = 0.0 if aa >= 0 else math.pi
            base, nrm = at(th, abs(aa), -0.03, R=0.385, H=0.35, power=3.0)
            base = base + np.array((dx, 0, 0))
            ln = (0.18 + 0.32 * math.sin(math.pi * min(1, v * 1.25)) ** 0.8) * scale * r.uniform(0.9, 1.1)
            d = nrm + np.array((0, 0.25, -0.55)); d /= np.linalg.norm(d)
            pts = [base + d * ln * u + np.array((0, -0.05, -0.08)) * u * u for u in np.linspace(0, 1, 7)]
            add_lock(m, pts, [(1.0, 0, 0)] * 7, taper(0.11, root=1.0, point=0.9), taper(0.035, root=1.0, point=0.9), F,
                     under=1.0)
    finish(m, a, "item-mesh-mohawk", "hair", "Red Mohawk",
           "A tall, spiky, bright red mohawk over freshly shaved sides. A real mesh, made by Guts.", 80, material="Plastic")


@hair_style
def bob_cut():
    m = Mesh()
    col = rgb("#62463a")
    a, L, C, _ = hair_atlas(col, 171, shine=0.25, root=0.85, tips=1.05)

    def reach(th):
        f = math.cos(th)
        return 1.06 if f > 0.6 else 1.06 + (2.05 - 1.06) * min(1, (0.6 - f) / 0.75) ** 0.6
    hair_cap(m, C, C, C, tufts=L, reach=reach, R=0.42, H=0.38, seg=40, rings=12, depth=0.05)
    r = np.random.default_rng(17)
    crown, _ = at(math.pi, 0.3, -0.01)
    # all round: smooth locks from the crown down to the jaw, the ends tucked in under
    K = 24
    for k in range(K):
        th = math.radians(50 + 260 * k / (K - 1))
        e, ne = at(th, 1.68, 0.03)
        mid = (crown + e) / 2 + np.array((0, 0.2, 0))
        p1, o1 = over(crown, e, 8, lambda u: 0.012 + 0.035 * u, mid=mid)
        tuck = -np.array((math.sin(th), 0, math.cos(th))) * 0.05
        p2, o2 = hang(e, ne, 2.03 + r.uniform(-0.015, 0.015), 4, swing=lambda u, tk=tuck: tuple(tk * u * u + np.array((0, 0, 0))))
        pts, outs = p1 + p2[1:], o1 + o2[1:]
        add_lock(m, pts, outs, taper(0.1, root=0.8, blunt=True), taper(0.035, root=0.9, blunt=True), L)
    # straight-cut bangs from the crown forward over the forehead
    for k in range(9):
        th = math.radians(-52 + 104 * k / 8)
        e, _ = at(th, 1.08, 0.02)
        root, _ = at(th * 0.3, 0.25, -0.01)
        pts, outs = over(root, e, 8, lambda u: 0.012 + 0.045 * math.sin(math.pi * u * 0.75), mid=(root + e) / 2 + (0, 0.12, 0))
        add_lock(m, pts, outs, taper(0.085, root=0.85, blunt=True), taper(0.03, root=0.9, blunt=True), L)
    finish(m, a, "item-mesh-bob", "hair", "Bob Cut",
           "A sleek dark bob with straight-cut bangs, ending at the jaw. A real mesh, made by Guts.", 70, material="Plastic")


# --- hair, batch two ---------------------------------------------------------------------------
def flicked(pts, outs, amount, start=0.6):
    """Lift the end of a lock off the head (a flick or a curl): amount = how far at the tip."""
    n = len(pts)
    res = []
    for k, (p, o) in enumerate(zip(pts, outs)):
        u = k / (n - 1)
        e = max(0.0, (u - start) / (1 - start)) ** 2
        res.append(np.array(p) + np.array(o) * amount * e)
    return res


def fan_locks(m, L, root, ends, w0, t0, n=8, lift=None, flick=0.0, rise=0.18, blunt=False, rng=None, point=1.0):
    """Locks from one root point (a crown, a part) out to each (th, aa) end, over the dome."""
    lift = lift or (lambda u: 0.012 + 0.035 * math.sin(math.pi * u))
    for th, aa in ends:
        e, _ = at(th, aa, 0.006)
        pts, outs = over(root, e, n, lift, mid=(np.array(root) + e) / 2 + np.array((0, rise, 0)))
        f = flick * (rng.uniform(0.6, 1.2) if rng is not None else 1.0)
        if f: pts = flicked(pts, outs, f)
        add_lock(m, pts, outs, taper(w0, blunt=blunt, point=point), taper(t0, root=0.9, blunt=blunt, point=point), L)


def crown_cover(m, L, th, aa, count=7, reach=0.5, w0=0.085, t0=0.03):
    """Short locks spiralling out of the crown, so no cap shows where the long locks meet."""
    root, _ = at(th, aa, -0.004)
    q0 = root - np.array((0, HEAD_Y, 0))
    for k in range(count):
        ang = TAU * k / count
        # a direction along the dome, round the crown
        n = q0 / np.linalg.norm(q0)
        e1 = np.cross(n, (0, 0, 1.0)) if abs(n[2]) < 0.9 else np.cross(n, (1.0, 0, 0))
        e1 /= np.linalg.norm(e1); e2 = np.cross(n, e1)
        d = math.cos(ang) * e1 + math.sin(ang) * e2
        e, _ = proj(root + d * reach * 0.42 + np.cross(n, d) * 0.08, 0.02)
        pts, outs = over(root, e, 6, lambda u: 0.016 + 0.03 * math.sin(math.pi * u))
        add_lock(m, pts, outs, taper(w0), taper(t0), L)


def tail_bundle(m, L, spine, count=10, rad=None, w0=0.075, t0=0.045, twist=1.2, n=11):
    """A bundle of locks along spine(u) (a ponytail, a pigtail), twisting a little."""
    rad = rad or (lambda u: 0.03 + 0.1 * math.sin(min(1.0, u * 2.2) * math.pi * 0.75) * (1 - 0.55 * u) + 0.02 * u ** 3)
    for j in range(count):
        ph = TAU * j / count
        pts, outs = [], []
        for k in range(n):
            u = k / (n - 1)
            c = spine(u)
            tg = spine(min(1, u + 0.02)) - spine(max(0, u - 0.02)); tg /= np.linalg.norm(tg)
            e1 = np.cross(tg, (1.0, 0, 0)) if abs(tg[0]) < 0.9 else np.cross(tg, (0, 0, 1.0))
            e1 /= np.linalg.norm(e1); e2 = np.cross(tg, e1)
            a2 = ph + twist * u
            off = math.cos(a2) * e1 + math.sin(a2) * e2
            pts.append(c + off * rad(u)); outs.append(off)
        add_lock(m, pts, outs, taper(w0, root=0.6, point=0.8), taper(t0, root=0.8, point=0.8), L, under=0.7)


def coil_bun(m, base, nrm, tilt, uv_coil, uv_fill, r=0.135, turns=3.0):
    """A bun: a ball wound round with a thick coil of hair, sitting on the head at base."""
    cen = base + nrm * (r * 0.6)
    sphere(m, tuple(cen), r * 0.9, 10, uv_fill)
    ax = nrm * 0.7 + np.array(tilt, float); ax /= np.linalg.norm(ax)
    e1 = np.cross(ax, (0, 0, 1.0)) if abs(ax[2]) < 0.9 else np.cross(ax, (1.0, 0, 0))
    e1 /= np.linalg.norm(e1); e2 = np.cross(ax, e1)
    pts, outs = [], []
    N = 46
    for k in range(N):
        u = k / (N - 1)
        ph = TAU * turns * u
        lat = -0.5 + (math.pi / 2 - 0.05 + 0.5) * u ** 0.85
        d = math.cos(lat) * (math.cos(ph) * e1 + math.sin(ph) * e2) + math.sin(lat) * ax
        pts.append(cen + d * r); outs.append(d)
    add_lock(m, pts, outs, lambda u: r * 0.41 * (1 - 0.6 * u ** 2) + 0.004, lambda u: r * 0.3 * (1 - 0.5 * u ** 2) + 0.004,
             uv_coil, under=0.6)


def pulled_back(m, L, target, ths, aa_of, lift_top=0.024, w=(0.045, 0.045)):
    """Flat locks from the hairline (at each angle th) all running to one point (a tie, a bun)."""
    for th in ths:
        h, _ = at(th, aa_of(th), 0.0)
        mid = (h + target) / 2 + np.array((0, 0.2, 0))
        pts, outs = over(h, target, 9, lambda u: lift_top * math.sin(math.pi * u) ** 0.7, mid=mid)
        pts.reverse(); outs.reverse()
        add_lock(m, pts, outs, lambda u, w=w: w[0] + w[1] * u ** 0.7, lambda u: 0.018, L)


def coil_tex(col, seed):
    def f(s, t):
        sw = vnoise(s * 0.3, t * 6, 50, seed, 3) * 0.5 + 0.5
        return col * (0.62 + 0.25 * sw)[..., None]
    return f


@hair_style
def messy_curls():
    m = Mesh()
    col = rgb("#b98a4e")
    a, L, C, _ = hair_atlas(col, 181, shine=0.35, tips=1.18, waves=0.4)
    hair_cap(m, C, C, C, tufts=L, front=1.0, side=1.5, back=2.0)
    r = np.random.default_rng(18)
    # two crowns so the locks go every which way, with springy flicked-up ends
    for ci, (cth, caa) in enumerate(((math.pi, 0.3), (0.4, 0.35))):
        root, _ = at(cth, caa, -0.005)
        ends = []
        for k in range(14):
            th = math.pi + TAU * (k + 0.5 * ci + r.uniform(-0.2, 0.2)) / 14
            f = math.cos(th)
            aa = 1.1 + 0.4 * (1 - max(f, 0)) + 0.3 * max(-f, 0) + r.uniform(-0.08, 0.06)
            if ci == 1 and f < -0.2: continue
            ends.append((th, aa))
        fan_locks(m, L, root, ends, 0.085, 0.034, flick=0.07, rng=r, rise=0.22)
    # a top layer of short curls standing up a bit
    for k in range(10):
        th = r.uniform(-math.pi, math.pi); aa = r.uniform(0.15, 0.75)
        root, _ = at(th, aa, -0.005)
        e, _ = at(th + r.uniform(-0.6, 0.6), aa + 0.45, 0.02)
        pts, outs = over(root, e, 7, lambda u: 0.02 + 0.05 * math.sin(math.pi * u))
        pts = flicked(pts, outs, 0.09, 0.4)
        add_lock(m, pts, outs, taper(0.075), taper(0.032), L)
    finish(m, a, "item-mesh-messy-curls", "hair", "Messy Curls",
           "Dark blonde hair in big messy curls that flick out every which way. A real mesh, made by Guts.", 70, material="Plastic")


@hair_style
def braided_pigtails():
    m = Mesh()
    col = rgb("#b5532f")
    a, L, C, R_EXTRA = hair_atlas(col, 191, shine=0.3, root=0.82)
    a.paint(R_EXTRA, plastic(rgb("#f6d24a"), 192, 0.3))
    band = region(R_EXTRA)
    hair_cap(m, C, C, C, tufts=L, front=1.0, side=1.6, back=2.1)
    for side in (1, -1):
        tie = np.array((side * 0.4, 2.14, -0.14))
        # from a middle part, down each side to a tie behind the ear
        for k in range(10):
            v = k / 9
            pa = 1.0 - 1.6 * v
            root, _ = at(0.0 if pa >= 0 else math.pi, abs(pa) + 0.02, -0.01)
            root = root + np.array((side * 0.012, 0, 0))
            tgt, _ = proj(tie, 0.02)
            mid = (root + tgt) / 2 + np.array((side * 0.12, 0.1, 0))
            pts, outs = over(root, tgt, 9, lambda u: 0.012 + 0.03 * math.sin(math.pi * u), mid=mid)
            add_lock(m, pts, outs, taper(0.085, root=0.8, point=0.5), taper(0.03, root=0.9, point=0.5), L)
        for k in range(9):        # the back of the head, from the middle of the back to the tie
            th = side * math.radians(178 if k % 2 == 0 else 150)
            h, _ = at(th, 2.0 - 0.13 * k, 0.0)
            tgt, _ = proj(tie, 0.015)
            pts, outs = over(h, tgt, 7, lambda u: 0.006 + 0.025 * math.sin(math.pi * u))
            pts.reverse(); outs.reverse()
            add_lock(m, pts, outs, lambda u: 0.05 + 0.055 * u ** 0.7, lambda u: 0.02, L)
        # a lock down the middle of the back covers the seam where the two sides meet
        top, _ = at(math.pi + side * 0.12, 0.9 + 0.3 * (side > 0), -0.004)
        low, _ = at(math.pi + side * 0.05, 2.05, 0.0)
        pts, outs = over(top, low, 8, lambda u: 0.012 + 0.02 * math.sin(math.pi * u))
        add_lock(m, pts, outs, lambda u: 0.11, lambda u: 0.022, L)
        # the braid: three strands plaited round a line hanging in front of the shoulder
        a0 = np.array((side * 0.43, 2.12, -0.1)); c1 = np.array((side * 0.46, 2.1, 0.36))
        c2 = np.array((side * 0.42, 2.02, 0.45)); a3 = np.array((side * 0.4, 1.5, 0.37))
        spine = lambda u, a0=a0, c1=c1, c2=c2, a3=a3: ((1 - u) ** 3 * a0 + 3 * u * (1 - u) ** 2 * c1
                                                      + 3 * u * u * (1 - u) * c2 + u ** 3 * a3)
        for j in range(3):
            pts, outs = [], []
            for k in range(24):
                u = k / 23
                c = spine(u)
                tg = spine(min(1, u + 0.02)) - spine(max(0, u - 0.02)); tg /= np.linalg.norm(tg)
                e1 = np.cross(tg, (1.0, 0, 0)); e1 /= np.linalg.norm(e1); e2 = np.cross(tg, e1)
                ph = TAU * 4.5 * u + j * TAU / 3
                off = math.cos(ph) * e1 + math.sin(ph) * e2 * 0.6
                rr = 0.042 * (1 - 0.35 * u)
                pts.append(c + off * rr); outs.append(off + tg * 0.3)
            add_lock(m, pts, outs, lambda u: 0.045 * (1 - 0.3 * u), lambda u: 0.035 * (1 - 0.3 * u), L, under=0.8)
        ring_around(m, spine(0.02), spine(0.05) - spine(0.0), 0.05, 0.016, band)
        ring_around(m, spine(0.9), spine(0.92) - spine(0.88), 0.038, 0.014, band)
        # the little tuft below the bottom tie
        end = spine(0.9)
        d = spine(1.0) - spine(0.88); d /= np.linalg.norm(d)
        tail_bundle(m, L, lambda u, end=end, d=d: end + d * 0.17 * u, count=6,
                    rad=lambda u: 0.02 + 0.04 * u, w0=0.035, t0=0.022, twist=0.3, n=6)
    finish(m, a, "item-mesh-braided-pigtails", "hair", "Braided Pigtails",
           "Auburn hair parted in the middle and plaited into two braids with yellow hair ties. A real mesh, made by Guts.", 85,
           material="Plastic")


@hair_style
def long_wavy():
    m = Mesh()
    col = rgb("#9a6a42")
    a, L, C, _ = hair_atlas(col, 201, shine=0.22, root=0.8, tips=1.12, waves=0.6)
    hair_cap(m, C, C, C, tufts=L, reach=lambda th: 1.05 + 0.5 * (1 - abs(math.cos(th))) ** 0.7 + 0.9 * max(0.0, -math.cos(th)) ** 0.5)
    r = np.random.default_rng(20)
    part = math.radians(28)          # a side part, over to the left
    for side in (1, -1):
        K = 12 if side < 0 else 11
        for k in range(K):
            v = k / (K - 1)
            pa = 1.0 - 1.5 * v
            root, _ = at(part * (1 - v) if pa >= 0 else math.pi, abs(pa) + 0.02, -0.01)
            if k < 3:
                th_e = side * math.radians(62 + 9 * k)
                to = (side * (0.37 + 0.03 * k), 0.31 - 0.02 * k)
                y_end = 1.5 + r.uniform(-0.04, 0.04)
            else:
                th_e = side * math.radians(100 + 78 * (k - 3) / (K - 4))
                to = (side * 0.42 * abs(math.sin(th_e)) * 0.85, min(-0.34, 0.43 * math.cos(th_e)))
                y_end = 1.32 + r.uniform(-0.06, 0.05)
            e, ne = at(th_e, 1.72, 0.03)
            mid = (root + e) / 2 + np.array((side * 0.1, 0.14, 0))
            p1, o1 = over(root, e, 7, lambda u: 0.014 + 0.035 * u, mid=mid)
            rad = np.array((e[0], 0, e[2])); rad /= np.linalg.norm(rad)
            ph = r.uniform(0, 1)
            p2, o2 = hang(e, ne, y_end, 9, to=to,
                          swing=lambda u, rad=rad, ph=ph: tuple(rad * 0.045 * math.sin((u * 2.6 + ph * 0.3) * math.pi) * min(1, u * 3)))
            add_lock(m, p1 + p2[1:], o1 + o2[1:], taper(0.095, root=0.7, point=0.6), taper(0.032, root=0.9, point=0.6), L)
    finish(m, a, "item-mesh-long-wavy", "hair", "Long Wavy Hair",
           "Long chestnut hair with a side part and soft waves all the way down the back. A real mesh, made by Guts.", 85,
           material="Plastic")


@hair_style
def man_bun():
    m = Mesh()
    col = rgb("#7a5234")
    a, L, C, R_EXTRA = hair_atlas(col, 211, shine=0.3, root=0.85)
    a.paint(R_EXTRA, coil_tex(col, 212))
    hair_cap(m, C, C, C, tufts=L, front=0.98, side=1.5, back=2.0)
    top, nt = at(math.pi, 0.42, 0.0)
    pulled_back(m, L, top, [TAU * (k + 0.5) / 24 - math.pi for k in range(24)],
                lambda th: min(1.02 + 0.5 * (1 - max(math.cos(th), 0)) + 0.45 * max(-math.cos(th), 0), 1.95))
    coil_bun(m, top, nt, (0, 0.3, -0.3), region(R_EXTRA), C, r=0.125, turns=2.6)
    finish(m, a, "item-mesh-man-bun", "hair", "Top Knot Bun",
           "Brown hair pulled back smooth and tied up in a round bun at the back of the head. A real mesh, made by Guts.", 70,
           material="Plastic")


@hair_style
def big_quiff():
    m = Mesh()
    col = rgb("#6e4a32")
    a, L, C, _ = hair_atlas(col, 221, shine=0.4, root=0.78, tips=1.1)
    hair_cap(m, C, C, C, tufts=L, front=0.95, side=1.45, back=1.95)
    r = np.random.default_rng(22)
    # short, neat back and sides
    crown, _ = at(math.pi, 0.12, -0.01)
    ends = [(math.radians(55 + 250 * k / 19), 1.5 + 0.35 * max(0, -math.cos(math.radians(55 + 250 * k / 19)))) for k in range(20)]
    fan_locks(m, L, crown, ends, 0.09, 0.03, lift=lambda u: 0.01 + 0.13 * (1 - u) ** 2.2 + 0.02 * math.sin(math.pi * u), blunt=True)
    # the quiff: big locks from the hairline swept up high and back over the top, over a
    # soft rounded filler so nothing shows through underneath
    ss = lambda e0, e1, x: min(1.0, max(0.0, (x - e0) / (e1 - e0))) ** 2 * (3 - 2 * min(1.0, max(0.0, (x - e0) / (e1 - e0))))
    lift = lambda u: 0.01 + 0.17 * ss(0.0, 0.3, u) * (1 - ss(0.45, 1.0, u)) * (1 - 0.0 * u)
    top0, n0 = at(0.0, 0.32, 0.0)
    sphere(m, tuple(top0 - n0 * 0.02), 0.24, 14, L, squash=(1.05, 0.55, 0.8))
    for layer in range(2):
        for k in range(9 - layer):
            th = math.radians(-36 + 72 * (k + 0.5 * layer) / 8)
            root, _ = at(th, 1.02, -0.005)
            e, _ = at(math.pi + th * 0.5, 0.5, -0.01)
            top, _ = at(th * 0.6, 0.1, 0.0)
            pts, outs = over(root, e, 12, (lambda u: lift(u) * 0.75) if layer else lift, mid=top)
            add_lock(m, pts, outs, taper(0.1, root=0.85), taper(0.045, root=0.9), L)
    finish(m, a, "item-mesh-big-quiff", "hair", "Big Quiff",
           "Short neat sides and a big glossy quiff swept up high and back. A real mesh, made by Guts.", 75, material="Plastic")


@hair_style
def midnight_fringe():
    m = Mesh()
    col = rgb("#3e4c86")
    a, L, C, _ = hair_atlas(col, 231, shine=0.32, root=0.75, tips=1.2)
    hair_cap(m, C, C, C, tufts=L, front=1.0, side=1.6, back=2.1)
    r = np.random.default_rng(23)
    # layered, pointy back and sides, flicking out at the ends
    crown, _ = at(math.pi, 0.3, -0.01)
    ends = []
    for k in range(18):
        th = math.radians(55 + 250 * k / 17)
        ends.append((th, 1.7 + 0.3 * max(0, -math.cos(th)) + r.uniform(-0.06, 0.06)))
    fan_locks(m, L, crown, ends, 0.09, 0.03, flick=0.05, rng=r, rise=0.2)
    crown_cover(m, L, math.pi, 0.3)
    crown_cover(m, L, -math.radians(45), 0.4, count=6, reach=0.4)
    # the long fringe swept from the right over one eye
    part, _ = at(-math.radians(45), 0.4, -0.01)
    for k in range(8):
        v = k / 7
        e, _ = at(math.radians(-25 + 85 * v), 1.25 + 0.35 * v - 0.12 * abs(v - 0.45), 0.03)
        pts, outs = over(part, e, 10, lambda u: 0.015 + 0.05 * math.sin(math.pi * u) ** 0.8)
        add_lock(m, pts, outs, taper(0.095, root=0.8, point=0.8), taper(0.034, root=0.9), L)
    finish(m, a, "item-mesh-midnight-fringe", "hair", "Midnight Fringe",
           "Deep midnight blue hair with layered points and a long fringe swept over one eye. A real mesh, made by Guts.", 80,
           material="Plastic")


@hair_style
def twin_tails():
    m = Mesh()
    col = rgb("#7cc8f0")
    a, L, C, R_EXTRA = hair_atlas(col, 241, shine=0.35, root=0.85, tips=1.1)
    a.paint(R_EXTRA, plastic(rgb("#ff5aa5"), 242, 0.3))
    band = region(R_EXTRA)
    hair_cap(m, C, C, C, tufts=L, front=1.0, side=1.5, back=2.05)
    for side in (1, -1):
        tie, nt = proj(np.array((side * 0.33, 2.6, -0.12)), 0.02)
        pulled_back(m, L, tie, [side * math.radians(10 + 170 * k / 11) for k in range(12)],
                    lambda th: min(1.0 + 0.5 * (1 - max(math.cos(th), 0)) + 0.45 * max(-math.cos(th), 0), 1.95),
                    lift_top=0.026)
        spine = lambda u, tie=tie, s=side: tie + np.array((s * (0.07 * math.sin(u * 2.2) + 0.05 * u),
                                                            0.05 * math.sin(u * math.pi) - 1.05 * u ** 1.3,
                                                            -0.06 - 0.26 * math.sin(min(1.0, u * 2.0) * math.pi / 2)))
        tail_bundle(m, L, spine, count=9)
        ring_around(m, spine(0.03), spine(0.05) - spine(0.0), 0.05, 0.018, band)
    # a short fringe
    root, _ = at(0, 0.4, -0.01)
    fan_locks(m, L, root, [(math.radians(-40 + 80 * k / 6), 1.18 + 0.05 * (k % 2)) for k in range(7)], 0.075, 0.03)
    finish(m, a, "item-mesh-twin-tails", "hair", "Twin Tails",
           "Sky blue hair in two long, bouncy pigtails tied high with pink ties. A real mesh, made by Guts.", 85, material="Plastic")


@hair_style
def shaggy_surfer():
    m = Mesh()
    col = rgb("#e0b86a")
    a, L, C, _ = hair_atlas(col, 251, shine=0.35, root=0.7, tips=1.18, waves=0.3)
    hair_cap(m, C, C, C, tufts=L, front=1.02, side=1.65, back=2.15)
    r = np.random.default_rng(25)
    crown, _ = at(math.pi, 0.25, -0.01)
    # the under layer: down to the neck all round, scruffy pointed ends
    for layer, (n_, aa0, w0) in enumerate(((20, 1.95, 0.095), (16, 1.55, 0.09))):
        ends = []
        for k in range(n_):
            th = math.radians(50 + 260 * (k + 0.5 * layer) / n_)
            ends.append((th, aa0 + 0.2 * max(0, -math.cos(th)) + r.uniform(-0.08, 0.08)))
        fan_locks(m, L, crown, ends, w0, 0.03, flick=0.045, rng=r, rise=0.22,
                  lift=lambda u, l=layer: 0.014 + 0.012 * l + 0.035 * math.sin(math.pi * u))
    crown_cover(m, L, math.pi, 0.25)
    # the front: messy locks falling over the forehead from a middle part
    root, _ = at(0, 0.45, -0.01)
    ends = [(math.radians(-58 + 116 * k / 7) + r.uniform(-0.05, 0.05), 1.22 + 0.08 * abs(k - 3.5) / 3.5 + r.uniform(0, 0.06))
            for k in range(8)]
    fan_locks(m, L, root, ends, 0.08, 0.032, flick=0.03, rng=r)
    finish(m, a, "item-mesh-shaggy-surfer", "hair", "Shaggy Surfer",
           "Sun-bleached sandy hair, long, shaggy and scruffy, down to the neck. A real mesh, made by Guts.", 75, material="Plastic")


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


def star_shape(r_out, r_in=0.5, round_=0.06, n=400):
    """A real five-point star with one point straight up, its tips a little rounded: radius(angle)."""
    corners = []
    for k in range(10):
        a = math.pi / 2 + k * math.pi / 5
        r = r_out if k % 2 == 0 else r_out * r_in
        corners.append((r * math.cos(a), r * math.sin(a)))
    raw = []
    for i in range(n):
        th = TAU * i / n
        d = np.array((math.cos(th), math.sin(th)))
        for k in range(10):   # where the ray from the middle crosses the outline
            p, q = np.array(corners[k]), np.array(corners[(k + 1) % 10])
            m = np.array([d, p - q]).T
            if abs(np.linalg.det(m)) < 1e-12: continue
            t, u = np.linalg.solve(m, p)
            if t > 0 and -1e-9 <= u <= 1 + 1e-9:
                raw.append(t); break
    raw = np.array(raw)
    w = max(1, int(n * round_ / 2))   # soften the tips and dips with a small rolling average
    soft = np.array([np.mean(np.take(raw, range(i - w, i + w + 1), mode="wrap")) for i in range(n)])
    return lambda th: float(np.interp(th % TAU, np.linspace(0, TAU, n, endpoint=False), soft, period=TAU))


def star_shades():
    m, a = Mesh(), Atlas(256)
    R_FRAME, R_LENS = (0, 0, 256, 128), (0, 128, 256, 128)
    a.paint(R_FRAME, plastic(rgb("#e8202a"), 291, 0.3))

    def lens(s, t):
        return mix(rgb("#1b1530"), rgb("#7a4fd6"), np.clip(t * 1.2, 0, 1)) + 0.25 * np.exp(-((s - t - 0.1) / 0.08) ** 2)[..., None]
    a.paint(R_LENS, lens)
    fr, ln = region(R_FRAME, 256), region(R_LENS, 256)
    frame, glass = star_shape(0.17, 0.52, 0.05), star_shape(0.135, 0.5, 0.06)
    cx, cy = 0.172, 2.36
    tip = 0.17 * math.cos(math.radians(18))   # how far the side points reach
    for side in (1, -1):
        flat_shape(m, frame, 64, (side * cx, cy, 0.40), 1.0, 0.04, fr, fr)
        flat_shape(m, glass, 64, (side * cx, cy, 0.423), 1.0, 0.008, ln, fr)
        # the arm starts inside the outer side point, goes round the side of the head and hooks behind the ear
        sx, sy = side * (cx + tip - 0.03), cy + 0.17 * math.sin(math.radians(18))
        arm = [(sx, sy, 0.40), (side * 0.37, sy, 0.36), (side * 0.385, sy, 0.22), (side * 0.385, sy - 0.01, 0.0),
               (side * 0.375, sy - 0.06, -0.07)]
        tube(m, arm, lambda t: 0.016, 8, fr, caps=True)
    # the bridge joins the two inner side points
    by = cy + 0.17 * math.sin(math.radians(18))
    bx = cx - tip + 0.03
    bridge = [(bx * u, by + 0.025 * (1 - u * u), 0.405 + 0.01 * (1 - u * u)) for u in np.linspace(-1, 1, 9)]
    tube(m, bridge, lambda t: 0.017, 8, fr, caps=True)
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
def logo_on(base_fn, col, cx, cy, scale, stretch):
    """The bolt logo on a texture whose s is `stretch` times longer (in studs) than its t."""
    mask_fn = bolt_logo(fill(np.zeros(3)), np.ones(3), cx=0.5, cy=cy, scale=scale)

    def f(s, t):
        c = base_fn(s, t)
        mk = mask_fn((s - cx) * stretch + 0.5, t)[..., 0] > 0.5
        c[mk] = col
        return c
    return f


# --- hats, batch two ---------------------------------------------------------------------------
def lathe_hat(m, prof, uv, uv_in, seg=56, shape=None, cy=2.53, depth=0.02, zs=1.05):
    """A hat turned from a profile [(radius, height above the band)], outside to the middle of the top;
    shape(th, j, r, y) can bend each point. Made with some thickness so the brim shows from below."""
    def P(i, j):
        th = math.pi + TAU * i / seg
        r, y = prof[j]
        if shape: r, y = shape(th, j, r, y)
        return (r * math.sin(th), cy + y, r * math.cos(th) * zs)
    thick(m, P, seg, len(prof) - 1, depth, uv, uv_in, uv, lambda p: np.array((0, cy + 0.07, 0)), rims=("top",))


def silk(base, seed):
    def f(s, t):
        sheen = 0.18 * np.exp(-((s % 0.25 - 0.12) / 0.05) ** 2)
        return base * (0.9 + vnoise(s, t, 20, seed, 2) * 0.05)[..., None] + sheen[..., None]
    return f


def top_hat():
    m, a = Mesh(), Atlas()
    R_HAT, R_BAND, R_IN = (0, 0, 512, 384), (0, 384, 512, 96), (0, 480, 512, 32)
    a.paint(R_HAT, silk(rgb("#3b3335"), 501))
    a.paint(R_BAND, silk(rgb("#c8121b"), 502))
    a.paint(R_IN, fill(rgb("#1a1a1e")))
    prof = [(0.64, 0.05), (0.62, 0.02), (0.55, 0.0), (0.41, 0.0), (0.4, 0.03), (0.39, 0.3), (0.4, 0.55), (0.41, 0.6),
            (0.38, 0.62), (0.001, 0.62)]

    def shape(th, j, r, y):
        if j <= 2: y += 0.06 * abs(math.sin(th)) ** 2 * (2 - j) / 2    # the brim curls up at the sides
        return r, y
    lathe_hat(m, prof, region(R_HAT), region(R_IN), shape=shape)
    lathe(m, [(0.41, 0.03), (0.414, 0.045), (0.408, 0.15), (0.404, 0.165)], 56, region(R_BAND), center=(0, 2.53, 0))
    finish(m, a, "item-mesh-top-hat", "hat", "Tall Top Hat",
           "A very tall, very smart charcoal top hat with a red silk band. A real mesh, made by Guts.", 90)


def tricorn():
    m, a = Mesh(), Atlas()
    R_HAT, R_IN = (0, 0, 512, 448), (0, 448, 512, 64)

    def felt_trim(s, t):
        col = felt(rgb("#3b302b"), 511, 0.08)(s, t)
        trim = t < 0.16
        col[trim] = rgb("#d9a93a") * (0.9 + 0.15 * np.sin(s[trim] * TAU * 30))[..., None]
        return col
    a.paint(R_HAT, felt_trim)
    a.paint(R_IN, fill(rgb("#1e1c22")))
    prof = [(0.72, 0.0), (0.66, -0.01), (0.55, -0.01), (0.42, 0.0), (0.41, 0.04), (0.405, 0.2), (0.37, 0.32),
            (0.26, 0.37), (0.001, 0.38)]

    def shape(th, j, r, y):
        if j <= 3:
            up = 1 - abs(math.cos(1.5 * th))      # three corners (front, back left, back right) stay low
            k = (3 - j) / 3
            y += 0.34 * up ** 1.2 * k ** 0.7
            r *= 1 + 0.12 * abs(math.cos(1.5 * th)) ** 6 * k - 0.12 * up * k
        return r, y
    lathe_hat(m, prof, region(R_HAT), region(R_IN), shape=shape, depth=0.025)
    finish(m, a, "item-mesh-tricorn", "hat", "Pirate Tricorn",
           "A black three-cornered pirate captain's hat with gold trim round the brim. Arr! A real mesh, made by Guts.", 85)


def royal_crown():
    m, a = Mesh(), Atlas()
    R_GOLD, R_RUBY, R_SAPH, R_VEL = (0, 0, 512, 256), (0, 256, 256, 128), (256, 256, 256, 128), (0, 384, 512, 128)
    a.paint(R_GOLD, metal(rgb("#f0bf3a"), 521, brushed=False, shine=0.55))
    a.paint(R_RUBY, plastic(rgb("#d1121f"), 522, 0.5))
    a.paint(R_SAPH, plastic(rgb("#1f5fd6"), 523, 0.5))
    a.paint(R_VEL, velvet(rgb("#8a1420"), 524))
    g = region(R_GOLD)
    # the band, a velvet cap inside it, and eight points with little balls on top
    lathe(m, [(0.37, 0.0), (0.385, 0.01), (0.39, 0.16), (0.375, 0.17), (0.36, 0.16), (0.355, 0.0)], 48, g, center=(0, 2.52, 0))
    sphere(m, (0, 2.6, 0), 0.355, 24, region(R_VEL), squash=(1, 0.5, 1))
    for k in range(8):
        th = TAU * k / 8
        base = np.array((0.38 * math.sin(th), 2.68, 0.38 * math.cos(th)))
        tip = base + np.array((0.04 * math.sin(th), 0.2 if k % 2 == 0 else 0.15, 0.04 * math.cos(th)))
        cone(m, tuple(base), tuple(tip), 0.06, g, seg=8, n=3)
        sphere(m, tuple(tip + (0, 0.02, 0)), 0.028, 8, g)
        gem = np.array((0.395 * math.sin(th + TAU / 16), 2.6, 0.395 * math.cos(th + TAU / 16)))
        sphere(m, tuple(gem), 0.035, 10, region(R_RUBY if k % 2 == 0 else R_SAPH), squash=(1, 1.2, 0.6))
    sphere(m, (0, 2.82, 0), 0.05, 10, g)
    finish(m, a, "item-mesh-royal-crown", "hat", "Royal Crown",
           "A shining gold crown with red velvet inside and rubies and sapphires round the band. A real mesh, made by Guts.", 150,
           material="Metal")


def party_hat():
    m, a = Mesh(), Atlas()
    R_CONE, R_POM = (0, 0, 512, 384), (0, 384, 512, 128)

    def stripes(s, t):
        k = ((s * 6 + t * 3) % 1.0)
        col = np.where((k < 0.5)[..., None], rgb("#e3141d"), rgb("#ffd21f"))
        dots = (((s * 18) % 1 - 0.5) ** 2 + ((t * 9) % 1 - 0.5) ** 2) < 0.03
        col[dots] = rgb("#ffffff")
        return col * (0.92 + 0.1 * np.sin(s * math.pi))[..., None]
    a.paint(R_CONE, stripes)
    a.paint(R_POM, felt(rgb("#3bb0ff"), 531, 0.15))
    k0 = len(m.v)
    lathe(m, [(0.27, 0.0), (0.2, 0.18), (0.1, 0.38), (0.004, 0.52)], 28, region(R_CONE), center=(0, 0, 0))
    # tip it a little to one side, on top of the head
    ang = math.radians(12)
    m.v[k0:] = [(x * math.cos(ang) - y * math.sin(ang) + 0.06, 2.62 + x * math.sin(ang) + y * math.cos(ang), z)
                for x, y, z in m.v[k0:]]
    tip = (-0.52 * math.sin(ang) + 0.06, 2.62 + 0.52 * math.cos(ang), 0)
    sphere(m, tip, 0.065, 12, region(R_POM), bumps=lumps(53, 0.12, 8))
    finish(m, a, "item-mesh-party-hat", "hat", "Party Hat",
           "A striped red and yellow party hat with a fluffy blue pompom, worn at a jaunty angle. A real mesh, made by Guts.", 30)


def bucket_hat():
    m, a = Mesh(), Atlas()
    R_HAT, R_IN = (0, 0, 512, 448), (0, 448, 512, 64)

    def canvas(s, t):
        weave = 0.05 * np.sin(s * TAU * 120) * np.sin(t * TAU * 90)
        stitch = (np.abs(((t * 9) % 1.0) - 0.5) < 0.03) & (t < 0.45)
        col = rgb("#c4ad7c") * (0.92 + weave + vnoise(s, t, 12, 541, 2) * 0.05)[..., None]
        col[stitch] *= 0.8
        return col
    a.paint(R_HAT, canvas)
    a.paint(R_IN, fill(rgb("#8a774e")))
    prof = [(0.6, -0.14), (0.55, -0.1), (0.47, -0.04), (0.41, 0.0), (0.405, 0.05), (0.4, 0.2), (0.36, 0.3),
            (0.25, 0.34), (0.001, 0.35)]
    lathe_hat(m, prof, region(R_HAT), region(R_IN), depth=0.022,
              shape=lambda th, j, r, y: (r * (1 + 0.03 * math.sin(th * 3) * (j <= 2)), y))
    finish(m, a, "item-mesh-bucket-hat", "hat", "Bucket Hat",
           "A soft sandy canvas bucket hat with a floppy brim and rows of stitching. A real mesh, made by Guts.", 45)


def hard_hat():
    m, a = Mesh(), Atlas()
    R_SHELL, R_IN = (0, 0, 512, 448), (0, 448, 512, 64)
    a.paint(R_SHELL, logo_on(plastic(rgb("#ffc400"), 551, 0.3), rgb("#c8121b"), 0.5, 0.58, 0.3, 2.8))
    a.paint(R_IN, fill(rgb("#2b2b2b")))
    prof = [(0.6, -0.02), (0.56, 0.0), (0.44, 0.02), (0.42, 0.04), (0.41, 0.12), (0.39, 0.26), (0.33, 0.36),
            (0.2, 0.42), (0.001, 0.44)]

    def shape(th, j, r, y):
        f = math.cos(th)
        if j <= 2:   # a long peak at the front, a short lip round the rest
            k = (2 - j) / 2
            r = 0.42 + (r - 0.42) * (0.35 + 0.75 * max(f, 0) ** 2)
            y -= 0.04 * max(f, 0) * k
        return r, y
    lathe_hat(m, prof, region(R_SHELL), region(R_IN), shape=shape, depth=0.025)
    # the ridge over the top, front to back
    ridge = [(0, 2.53 + 0.44 * math.cos(a_) + 0.012, 0.36 * math.sin(a_)) for a_ in np.linspace(-1.0, 1.0, 12)]
    tube(m, ridge, lambda t: 0.035, 10, region(R_SHELL), shape=(0.6, 1.0), caps=True)
    finish(m, a, "item-mesh-hard-hat", "hat", "Builder's Hard Hat",
           "A bright yellow safety hard hat with a ridge on top and the red bolt on the front. A real mesh, made by Guts.", 40)


def cat_ears():
    m, a = Mesh(), Atlas(256)
    R_FUR, R_PINK = (0, 0, 256, 160), (0, 160, 256, 96)

    def fur(s, t):
        return rgb("#2d2a33") * (0.85 + 0.3 * (vnoise(s * 3, t * 0.4, 50, 561, 3) * 0.5 + 0.5))[..., None] + 0.08
    a.paint(R_FUR, fur)
    a.paint(R_PINK, felt(rgb("#f49ac1"), 562, 0.1))
    F, P = region(R_FUR, 256), region(R_PINK, 256)
    # a thin headband over the top...
    band = [(0.42 * math.sin(a_), 2.3 + 0.39 * math.cos(a_), 0.04) for a_ in np.linspace(-1.75, 1.75, 18)]
    tube(m, band, lambda t: 0.022, 8, F, shape=(0.6, 1.0), caps=True, twist_up=(0, 0, 1))
    # ...and two pointy ears, flat at the back, with pink inside
    for side in (1, -1):
        base = np.array((side * 0.25, 2.64, 0.04))
        tip = base + np.array((side * 0.1, 0.26, -0.02))
        pts = [base + (tip - base) * u for u in np.linspace(0, 1, 6)]
        add_lock(m, pts, [(0, 0, 1.0)] * 6, lambda u: 0.11 * (1 - u) ** 0.9 + 0.004, lambda u: 0.035 * (1 - u) + 0.004, F, under=0.6)
        inner = [p + np.array((0, 0.01, 0.025)) for p in pts[:5]]
        add_lock(m, inner, [(0, 0, 1.0)] * 5, lambda u: 0.065 * (1 - u) ** 0.9 + 0.003, lambda u: 0.012, P, under=0.3)
    finish(m, a, "item-mesh-cat-ears", "hat", "Cat Ears",
           "A headband with two soft black cat ears, pink inside. Meow. A real mesh, made by Guts.", 40, material="Plastic")


# --- accessories, batch two --------------------------------------------------------------------
def aviators():
    m, a = Mesh(), Atlas(256)
    R_GOLD, R_LENS = (0, 0, 256, 96), (0, 96, 256, 160)
    a.paint(R_GOLD, metal(rgb("#e2b648"), 571, brushed=False, shine=0.5))

    def lens(s, t):
        col = mix(rgb("#1d2a22"), rgb("#5e7a5c"), np.clip(t * 1.1, 0, 1))
        return col + 0.3 * np.exp(-((s + t - 0.75) / 0.06) ** 2)[..., None]
    a.paint(R_LENS, lens)
    G, LN = region(R_GOLD, 256), region(R_LENS, 256)
    # a teardrop: wider at the top outer corner, coming down to a round bottom
    drop = lambda th: 0.1 * (1 + 0.16 * math.sin(th) - 0.16 * math.cos(2 * th) + 0.22 * math.exp(-((th % TAU - 0.55) / 0.6) ** 2)
                             + 0.12 * math.exp(-((th % TAU - 4.7) / 0.5) ** 2))
    for side in (1, -1):
        c = np.array((side * 0.165, 2.36, 0.41))
        R = lambda th, side=side: drop(th if side > 0 else math.pi - th)
        flat_shape(m, R, 48, tuple(c), 1.0, 0.008, LN, G)
        rim = [c + np.array((R(t) * math.cos(t) * 1.04, R(t) * math.sin(t) * 1.04, 0.002)) for t in np.linspace(0, TAU, 33)]
        tube(m, rim, lambda t: 0.009, 6, G)
        sx = side * (0.165 + 0.11)
        arm = [(sx, 2.4, 0.405), (side * 0.37, 2.4, 0.36), (side * 0.385, 2.4, 0.2), (side * 0.385, 2.39, 0.0),
               (side * 0.375, 2.34, -0.07)]
        tube(m, arm, lambda t: 0.009, 6, G, caps=True)
    for y, bow in ((2.44, 0.012), (2.4, 0.0)):   # the double bridge
        tube(m, [(-0.065, y, 0.41), (0, y + bow, 0.415), (0.065, y, 0.41)], lambda t: 0.008, 6, G, caps=True)
    finish(m, a, "item-mesh-aviators", "faceacc", "Aviator Shades",
           "Cool gold-rimmed aviator sunglasses with dark green teardrop lenses. A real mesh, made by Guts.", 45, material="Metal")


def rounded_box(m, center, half, uv, power=0.25, seg=16):
    """A soft box (a superellipsoid): half = half sizes; power near 0 = boxy, 1 = round."""
    cx, cy, cz = center
    hx, hy, hz = half
    sg = lambda v, e: math.copysign(abs(v) ** e, v)

    def P(i, j):
        th = TAU * i / seg
        ph = -math.pi / 2 + math.pi * j / (seg // 2)
        cp, sp = math.cos(ph), math.sin(ph)
        return (cx + hx * sg(cp, power) * sg(math.sin(th), power), cy + hy * sg(sp, power),
                cz + hz * sg(cp, power) * sg(math.cos(th), power))
    grid(m, P, seg, seg // 2, uv)


def backpack():
    m, a = Mesh(), Atlas()
    R_CANVAS, R_STRAP, R_FLAP = (0, 0, 512, 256), (0, 256, 256, 256), (256, 256, 256, 256)

    def canvas(s, t):
        weave = 0.04 * np.sin(s * TAU * 140) * np.sin(t * TAU * 110)
        return rgb("#c8955a") * (0.9 + weave + vnoise(s, t, 10, 581, 2) * 0.06)[..., None]
    a.paint(R_CANVAS, canvas)
    a.paint(R_STRAP, leather(rgb("#6a3f22"), 582))

    def flap(s, t):
        col = canvas(s, t) * 0.85
        buckle = (np.abs(s - 0.5) < 0.06) & (t > 0.7)
        col[buckle] = rgb("#d9c27a")
        return col
    a.paint(R_FLAP, flap)
    C, S, Fl = region(R_CANVAS), region(R_STRAP), region(R_FLAP)
    rounded_box(m, (0, 1.52, -0.42), (0.3, 0.36, 0.15), C)
    rounded_box(m, (0, 1.35, -0.58), (0.2, 0.14, 0.05), C, power=0.35)        # the front pocket
    rounded_box(m, (0, 1.78, -0.45), (0.31, 0.12, 0.16), Fl, power=0.3)       # the flap on top
    sphere(m, (0, 1.95, -0.45), 0.04, 8, S, squash=(1.6, 1, 0.6))            # the carry loop
    for side in (1, -1):   # the straps: over the shoulder and down the front
        strap = [(side * 0.2, 1.85, -0.3), (side * 0.22, 2.04, -0.15), (side * 0.22, 2.05, 0.1), (side * 0.22, 1.95, 0.27),
                 (side * 0.22, 1.6, 0.275), (side * 0.25, 1.3, 0.27), (side * 0.25, 1.25, 0.15), (side * 0.24, 1.25, -0.27)]
        tube(m, strap, lambda t: 0.035, 6, S, shape=(1.0, 0.35), caps=True, twist_up=(1, 0, 0))
    finish(m, a, "item-mesh-backpack", "neck", "Explorer Backpack",
           "A tan canvas explorer's backpack with brown leather straps and a front pocket. A real mesh, made by Guts.", 70,
           material="Plastic")


def dragon_wings():
    m, a = Mesh(), Atlas()
    R_SKIN, R_BONE = (0, 0, 512, 384), (0, 384, 512, 128)

    def skin(s, t):
        veins = np.abs(vnoise(s, t, 9, 591, 3)) < 0.04
        col = rgb("#b51d27") * (0.85 + 0.2 * t + vnoise(s, t, 30, 592, 2) * 0.05)[..., None]
        col[veins] *= 0.7
        return col
    a.paint(R_SKIN, skin)
    a.paint(R_BONE, leather(rgb("#5a1218"), 593))
    SK, BO = region(R_SKIN), region(R_BONE)
    for side in (1, -1):
        root = np.array((side * 0.15, 1.75, -0.3))
        elbow = root + np.array((side * 0.45, 0.35, -0.18))
        tips = [elbow + np.array((side * 0.55, 0.35, -0.1)), elbow + np.array((side * 0.62, -0.05, -0.08)),
                elbow + np.array((side * 0.5, -0.45, -0.05)), elbow + np.array((side * 0.25, -0.75, 0.0))]
        tube(m, [root, (root + elbow) / 2 + (0, 0.06, 0), elbow], lambda t: 0.04 - 0.01 * t, 8, BO, caps=True)
        for tp in tips:
            tube(m, [elbow, (elbow + tp) / 2 + (0, 0.04, 0), tp], lambda t: 0.028 * (1 - t) + 0.006, 6, BO, caps=True)
        cone(m, tuple(tips[0]), tuple(tips[0] + np.array((side * 0.08, 0.1, 0))), 0.02, BO, seg=6, n=2)
        # the skin between the fingers (and between the last finger and the back), its edge scalloped in
        rims = [tips[0], tips[1], tips[2], tips[3], root + np.array((0, -0.25, 0.02))]
        for k in range(len(rims) - 1):
            p0, p1 = rims[k], rims[k + 1]

            def P(i, j, p0=p0, p1=p1):
                u, v = i / 8, j / 6
                edge = p0 + (p1 - p0) * u
                mid = (p0 + p1) / 2
                edge = edge + (elbow - mid) * 0.28 * math.sin(math.pi * u)    # the scallop
                return elbow + (edge - elbow) * v + np.array((0, 0, -0.015 * math.sin(math.pi * v)))
            for flip in (1, -1):   # both sides of the skin, a hair apart
                oriented_grid(m, lambda i, j, P=P, flip=flip: tuple(P(i, j) + np.array((0, 0, -0.004 * flip))), 8, 6, SK,
                              lambda c, flip=flip: np.array((0, 0, -flip)))
    finish(m, a, "item-mesh-dragon-wings", "waist", "Dragon Wings",
           "Big red dragon wings with dark bones and veined skin, spread out from your back. A real mesh, made by Guts.", 140,
           material="Plastic")


def parrot():
    m, a = Mesh(), Atlas()
    R_RED, R_BLUE, R_YEL, R_BEAK, R_EYE = (0, 0, 512, 256), (0, 256, 256, 128), (256, 256, 256, 128), (0, 384, 384, 128), (384, 384, 128, 128)

    def feathers(col, seed):
        def f(s, t):
            rows = np.abs(((t * 10 + np.sin(s * TAU * 6) * 0.1) % 1.0) - 0.5) < 0.06
            c = col * (0.88 + 0.12 * (vnoise(s, t, 40, seed, 2) * 0.5 + 0.5))[..., None]
            c[rows] *= 0.85
            return c
        return f
    a.paint(R_RED, feathers(rgb("#d8202a"), 601))
    a.paint(R_BLUE, feathers(rgb("#1f62d0"), 602))
    a.paint(R_YEL, feathers(rgb("#f6c21a"), 603))
    a.paint(R_BEAK, plastic(rgb("#e9e2d0"), 604, 0.2))
    a.paint(R_EYE, fill(rgb("#111111")))
    RD, BL, YL = region(R_RED), region(R_BLUE), region(R_YEL)
    sh = np.array((-0.55, 2.0, 0.0))     # on the right shoulder (the character's right is -X)
    sphere(m, tuple(sh + (0, 0.17, 0)), 0.11, 16, RD, squash=(0.85, 1.25, 0.95))
    sphere(m, tuple(sh + (0, 0.36, 0.03)), 0.085, 16, RD)
    beak = [sh + (0, 0.37, 0.1), sh + (0, 0.35, 0.15), sh + (0, 0.3, 0.16)]
    add_lock(m, beak, [(0, 1.0, 0)] * 3, lambda u: 0.035 * (1 - u) + 0.005, lambda u: 0.035 * (1 - u) + 0.005, region(R_BEAK), under=1.0)
    for side in (1, -1):
        sphere(m, tuple(sh + (side * 0.06, 0.38, 0.07)), 0.014, 8, region(R_EYE))
        # wings folded along the sides: blue with a yellow edge
        pts = [sh + (side * 0.09, 0.24 - 0.2 * u, -0.02 - 0.05 * u) for u in np.linspace(0, 1, 6)]
        add_lock(m, pts, [(side * 1.0, 0, 0)] * 6, taper(0.07, root=0.9), taper(0.025), BL, under=0.8)
        pts = [p + np.array((side * 0.01, -0.03, -0.01)) for p in pts]
        add_lock(m, pts, [(side * 1.0, 0, 0)] * 6, taper(0.045, root=0.9), taper(0.02), YL, under=0.8)
    for k, (dx, ln) in enumerate(((-0.025, 0.32), (0.0, 0.38), (0.025, 0.3))):   # the long tail
        pts = [sh + (dx * (1 + u), 0.08 - ln * u, -0.06 - 0.12 * u) for u in np.linspace(0, 1, 7)]
        add_lock(m, pts, [(0, 0.3, -1.0)] * 7, taper(0.04, root=0.8, point=0.6), taper(0.015), RD if k != 1 else BL)
    m.v = [tuple(sh + (np.array(p) - sh) * 1.25) for p in m.v]
    finish(m, a, "item-mesh-parrot", "shoulder", "Parrot Pal",
           "A bright red, blue and yellow parrot that perches on your right shoulder. Pieces of eight! A real mesh, made by Guts.",
           80, material="Plastic")


def moustache():
    m, a = Mesh(), Atlas(256)
    R_HAIR = (0, 0, 256, 256)
    a.paint(R_HAIR, lock_tex(rgb("#6a4429"), 611, shine=0.35, root=0.9))
    H = region(R_HAIR, 256)
    c = np.array((0, 2.255, 0.375))
    for side in (1, -1):
        pts, outs = [], []
        for k in range(14):
            u = k / 13
            # out along the lip, then curling up into a loop at the end
            x = -0.01 + 0.17 * u
            ang = max(0.0, (u - 0.5) / 0.5) ** 0.8 * 5.0
            r = 0.034 * (1 - 0.35 * max(0.0, (u - 0.5) / 0.5))
            px = x + r * math.sin(ang) - (0 if ang == 0 else 0)
            py = -0.02 * math.sin(u * math.pi) + r * (1 - math.cos(ang))
            pz = -0.04 * u ** 2
            pts.append(c + np.array((side * px, py, pz))); outs.append((0, 0.1, 1.0))
        add_lock(m, pts, outs, lambda u: 0.05 * (1 - 0.8 * u) + 0.006, lambda u: 0.024 * (1 - 0.6 * u) + 0.005, H, under=0.6)
    finish(m, a, "item-mesh-moustache", "faceacc", "Curly Moustache",
           "A grand brown handlebar moustache that curls up at both ends. Very distinguished. A real mesh, made by Guts.", 35,
           material="Plastic")


# --- gear, batch two ---------------------------------------------------------------------------
LIGHT_SCRIPT = """-- Flashlight: click to switch the light on and off.
local tool = script.Parent
local light = Instance.new("PointLight")
light.Brightness = 3
light.Range = 18
light.Color = Color3.new(1, 0.95, 0.8)
light.Enabled = false
light.Parent = tool.Handle

tool.Activated:Connect(function()
    light.Enabled = not light.Enabled
    Sounds.Play("click", tool.Handle.Position, 0.6)
end)

tool.Unequipped:Connect(function()
    light.Enabled = false
end)
"""

SODA_SCRIPT = """-- Bolt Cola: hold it and you run faster. Click for a fizzy sip.
local tool = script.Parent
local humanoid, oldSpeed

tool.Equipped:Connect(function()
    humanoid = tool.Parent:FindFirstChild("Humanoid")
    if humanoid then
        oldSpeed = humanoid.WalkSpeed
        humanoid.WalkSpeed = oldSpeed * 1.5
    end
end)

tool.Unequipped:Connect(function()
    if humanoid and oldSpeed then humanoid.WalkSpeed = oldSpeed end
    humanoid = nil
end)

tool.Activated:Connect(function()
    Sounds.Play("coin", tool.Handle.Position, 0.4)
end)
"""

GUITAR_SCRIPT = """-- Electric Guitar: click to play a chord and send music notes floating up.
local tool = script.Parent
local ready = true
local colors = { Color3.new(1, 0.3, 0.3), Color3.new(0.3, 0.8, 1), Color3.new(1, 0.85, 0.2) }

tool.Activated:Connect(function()
    if not ready then return end
    ready = false
    Sounds.Play("win", tool.Handle.Position, 0.5)
    local notes = {}
    for i = 1, 6 do
        local n = Instance.new("Part")
        n.Name = "Note"
        n.Shape = Enum.PartType.Ball
        n.Size = Vector3.new(0.2, 0.2, 0.2)
        n.Color = colors[(i % #colors) + 1]
        n.Material = Enum.Material.Neon
        n.Anchored = true
        n.CanCollide = false
        n.Position = tool.Handle.Position + Vector3.new(0, 0.5, 0)
        n.Parent = workspace
        notes[i] = { part = n, way = Vector3.new((math.random() - 0.5) * 0.6, 0.6 + math.random() * 0.4, (math.random() - 0.5) * 0.6) }
    end
    for step = 1, 40 do
        for i, nt in ipairs(notes) do
            nt.part.Position = nt.part.Position + nt.way * 0.08 + Vector3.new(math.sin(step * 0.4 + i) * 0.03, 0, 0)
            nt.part.Transparency = step / 40
        end
        task.wait(1 / 30)
    end
    for _, nt in ipairs(notes) do nt.part:Destroy() end
    ready = true
end)
"""


def cutlass():
    m, a = Mesh(), Atlas()
    R_BLADE, R_GUARD, R_GRIP = (0, 0, 512, 256), (0, 256, 256, 256), (256, 256, 256, 256)

    def blade(s, t):
        edge = np.abs(s - 0.5) * 2
        return mix(rgb("#eef1f4"), rgb("#97a2ae"), edge ** 2) * (0.92 + vnoise(s, t, 30, 621, 2) * 0.05)[..., None]
    a.paint(R_BLADE, blade)
    a.paint(R_GUARD, metal(rgb("#d8a834"), 622, brushed=False, shine=0.45))
    a.paint(R_GRIP, leather(rgb("#3a2414"), 623))
    tube(m, [(0, -0.28, 0), (0, 0.0, 0), (0, 0.2, 0)], lambda t: 0.05, 10, region(R_GRIP), caps=True)
    sphere(m, (0, -0.31, 0), 0.06, 10, region(R_GUARD))
    # a curved basket guard round the knuckles
    guard = [(0, 0.24, 0.0), (0, 0.2, -0.12), (0, 0.0, -0.17), (0, -0.2, -0.13), (0, -0.28, -0.03)]
    tube(m, guard, lambda t: 0.035, 8, region(R_GUARD), shape=(1.6, 0.5), caps=True, twist_up=(1, 0, 0))
    tube(m, [(-0.12, 0.25, 0), (0.12, 0.25, 0)], lambda t: 0.035, 8, region(R_GUARD), caps=True)
    nu, nv = 8, 16

    def B(i, j):
        t = j / nv
        w = 0.09 * (1 - t ** 4) + 0.025 * math.sin(t * math.pi)   # wider near the end, then the point
        bend = -0.25 * t ** 2                                    # the curve (towards the back)
        th = TAU * i / nu
        return (0.022 * (1 - t ** 4) * math.sin(th), 0.28 + 1.6 * t, bend + w * math.cos(th) + w * 0.6)
    def mid(c):
        t = min(1.0, max(0.0, (c[1] - 0.28) / 1.6))
        w = 0.09 * (1 - t ** 4) + 0.025 * math.sin(t * math.pi)
        return np.array((c[0], 0, c[2] - (-0.25 * t ** 2 + 0.6 * w)))
    oriented_grid(m, B, nu, nv, region(R_BLADE), mid)
    finish_gear(m, a, "item-mesh-cutlass", "Pirate Cutlass",
                "A curved pirate's cutlass with a gold basket guard. Click to swing! A real mesh, made by Guts.",
                130, "Click to swing!", (0, -0.1, 0),
                SWORD_SCRIPT.format(name="Pirate Cutlass", damage=22, sound="hit", cooldown=0.45, knock=16), material="Metal")


def flashlight():
    m, a = Mesh(), Atlas()
    R_BODY, R_HEAD, R_LENS = (0, 0, 512, 256), (0, 256, 256, 256), (256, 256, 256, 256)

    def body(s, t):
        grip = np.abs(((t * 18) % 1.0) - 0.5) < 0.2
        col = rgb("#2a2a2e") * (0.95 + vnoise(s, t, 20, 631, 2) * 0.05)[..., None]
        col[grip & (t > 0.2) & (t < 0.8)] *= 0.7
        return col
    a.paint(R_BODY, body)
    a.paint(R_HEAD, plastic(rgb("#ffc400"), 632, 0.3))
    a.paint(R_LENS, lambda s, t: mix(rgb("#ffffff"), rgb("#fff0b0"), np.clip(np.hypot(s - 0.5, t - 0.5) * 2, 0, 1)))
    # pointing forward (-Z) out of the hand
    k0 = len(m.v)
    lathe(m, [(0.001, -0.25), (0.05, -0.25), (0.055, -0.2), (0.055, 0.25), (0.08, 0.32), (0.1, 0.42), (0.1, 0.46)], 18,
          region(R_BODY))
    lathe(m, [(0.1, 0.46), (0.085, 0.47), (0.001, 0.47)], 18, region(R_LENS))
    lathe(m, [(0.06, 0.24), (0.082, 0.31), (0.102, 0.41), (0.104, 0.465)], 18, region(R_HEAD))
    f0 = len(m.f)
    m.v[k0:] = [(x, z, -y) for x, y, z in m.v[k0:]]
    finish_gear(m, a, "item-mesh-flashlight", "Flashlight",
                "A sturdy black and yellow flashlight. Click to switch the light on and off. A real mesh, made by Guts.",
                45, "Click for light", (0, 0, 0.05), LIGHT_SCRIPT)


def bolt_cola():
    m, a = Mesh(), Atlas()
    R_CAN, R_TOP = (0, 0, 512, 384), (0, 384, 512, 128)

    def label(s, t):
        col = np.where((np.abs(t - 0.5) < 0.18)[..., None], rgb("#f5f5f5"), rgb("#d8141d"))
        col = col * (0.9 + 0.15 * np.sin(s * TAU * 2))[..., None]
        col = logo_on(lambda s2, t2: col, rgb("#d8141d"), 0.25, 0.5, 0.3, 1.6)(s, t)
        return logo_on(lambda s2, t2: col, rgb("#d8141d"), 0.75, 0.5, 0.3, 1.6)(s, t)
    a.paint(R_CAN, label)
    a.paint(R_TOP, metal(rgb("#c9ced4"), 641, brushed=True, shine=0.4))
    lathe(m, [(0.001, -0.2), (0.07, -0.2), (0.09, -0.18), (0.09, 0.17), (0.075, 0.2)], 20, region(R_CAN))
    lathe(m, [(0.075, 0.2), (0.07, 0.195), (0.001, 0.19)], 20, region(R_TOP))
    tube(m, [(0, 0.2, 0.02), (0, 0.205, -0.03)], lambda t: 0.012, 6, region(R_TOP), shape=(1.5, 0.4), caps=True)
    m.v = [(x * 1.3, y * 1.3, z * 1.3) for x, y, z in m.v]
    finish_gear(m, a, "item-mesh-bolt-cola", "Bolt Cola",
                "An ice cold can of fizzy Bolt Cola. Hold it and you run faster! A real mesh, made by Guts.",
                50, "Hold it to run faster", (0, 0, 0), SODA_SCRIPT)


def cookie():
    m, a = Mesh(), Atlas()
    R_TOP = (0, 0, 512, 448)
    r = np.random.default_rng(651)
    chips = r.uniform(0.12, 0.88, (14, 2))

    def dough(s, t):
        col = rgb("#d39a52") * (0.88 + 0.15 * (vnoise(s, t, 20, 652, 3) * 0.5 + 0.5))[..., None]
        for px, py in chips:
            col[((s - px) ** 2 + (t - py) ** 2) < 0.0018] = rgb("#3a2114")
        return col
    a.paint(R_TOP, dough)
    a.paint((0, 448, 512, 64), felt(rgb("#b9773a"), 654, 0.15))
    edge = lumps(653, 0.06, 7)
    # a fat round cookie, lumpy round the edge, standing up in the hand (its face to the front)
    flat_shape(m, lambda th: 0.2 * edge(th, 0), 40, (0, 0, 0), 1.0, 0.055, region(R_TOP), region((0, 448, 512, 64)),
               facing=(0, 0, -1))
    finish_gear(m, a, "item-mesh-cookie", "Choc Chip Cookie",
                "A big homemade chocolate chip cookie. Click to munch it and get some health back. A real mesh, made by Guts.",
                30, "Click to eat", (0, -0.12, 0), FOOD_SCRIPT.format(name="Choc Chip Cookie", heal=8, bites=4))


def guitar():
    m, a = Mesh(), Atlas()
    R_BODY, R_NECK, R_PARTS = (0, 0, 512, 300), (0, 320, 256, 192), (256, 320, 256, 192)

    def body(s, t):
        burst = np.clip(np.hypot(s - 0.5, t - 0.55) * 2.2, 0, 1)
        return mix(rgb("#ff3b2f"), rgb("#5a0d12"), burst ** 2) + 0.12 * np.exp(-((s - t) / 0.05) ** 2)[..., None]
    a.paint(R_BODY, body)
    a.paint(R_NECK, wood(rgb("#7a4a26"), 661))
    a.paint(R_PARTS, metal(rgb("#d9dde2"), 662, brushed=False, shine=0.5))
    # the body: a rounded double-cutaway shape, flat front and back (faces forward, -Z)
    a.paint((0, 300, 256, 20), fill(rgb("#3a0a0e")))
    def outline(th):   # two round bouts (big below, small above) with a waist, and a dip for the neck
        d = np.array((math.cos(th), math.sin(th)))
        r = 0.0
        for (cx, cy), rad in (((0, -0.1), 0.25), ((0, 0.16), 0.18)):
            c = np.array((cx, cy))
            b = np.dot(d, c)
            disc = b * b - (np.dot(c, c) - rad * rad)
            if disc >= 0: r = max(r, b + math.sqrt(disc))
        return r - 0.07 * math.exp(-((th % TAU - math.pi / 2) / 0.2) ** 2)
    flat_shape(m, outline, 72, (0, 0.0, 0), 1.0, 0.09, region(R_BODY), region((0, 300, 256, 20)), facing=(0, 0, -1))
    # the neck and the head
    tube(m, [(0, 0.1, -0.02), (0, 0.95, -0.02)], lambda t: 0.035, 8, region(R_NECK), shape=(1.0, 0.5), caps=True, twist_up=(0, 0, 1))
    tube(m, [(0, 0.95, 0), (0.02, 1.13, -0.01)], lambda t: 0.055 - 0.01 * t, 8, region(R_NECK), shape=(1.0, 0.35), caps=True,
         twist_up=(0, 0, 1))
    for k in range(3):   # the tuning pegs
        sphere(m, (0.075, 1.0 + 0.05 * k, 0), 0.015, 6, region(R_PARTS))
        sphere(m, (-0.045, 1.0 + 0.05 * k, 0), 0.015, 6, region(R_PARTS))
    for y in (-0.1, 0.05):   # pickups
        tube(m, [(-0.08, y, -0.05), (0.08, y, -0.05)], lambda t: 0.018, 6, region(R_PARTS), shape=(1, 0.4), caps=True)
    m.v = [(x, y, z) for x, y, z in m.v]
    finish_gear(m, a, "item-mesh-guitar", "Electric Guitar",
                "A red sunburst electric guitar. Click to play a chord and send music notes floating up. A real mesh, made by Guts.",
                110, "Click to rock!", (0, 0.45, 0), GUITAR_SCRIPT)


MAKERS = [spiky_hair, long_hair, ponytail, afro, swept_hair, space_buns, mohawk, bob_cut,
          bolt_cap, cowboy_hat, fedora, knit_beanie, viking_helmet, wizard_hat, chef_hat, headphones,
          round_glasses, star_shades, bolt_chain, bow_tie, rubber_duck, fox_tail,
          bolt_blade, lumber_axe, pizza_slice, ice_cream, red_balloon, sparkle_wand, squeaky_hammer,
          # batch two
          messy_curls, braided_pigtails, long_wavy, man_bun, big_quiff, midnight_fringe, twin_tails, shaggy_surfer,
          top_hat, tricorn, royal_crown, party_hat, bucket_hat, hard_hat, cat_ears,
          aviators, backpack, dragon_wings, parrot, moustache,
          cutlass, flashlight, bolt_cola, cookie, guitar]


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
