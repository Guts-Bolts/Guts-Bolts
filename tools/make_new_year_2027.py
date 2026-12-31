#!/usr/bin/env python3
"""Builds assets/new-year/new-year-2027.gbitems: the New Year 2027 set. Party hats, a 2027 top
hat, a glitter crown, firework and countdown accessories, and three outfits (a sequin jacket, a
2027 hoodie and glitter pants). Like the Christmas 2026 items and the wardrobe, every accessory is
one real mesh (made here, point by point) with its own painted texture (also made here, pixel by
pixel), and the clothes are painted on the shirt and pants template: no AI pictures, no imported
models, nobody else's designs. Run it from the repository root:

    python3 tools/make_new_year_2027.py                 rebuild the items file
    python3 tools/make_new_year_2027.py --preview DIR   also draw each item, alone and worn

Both servers read the file (worker/server.js and src/server/Server.cpp, addEventItems):
  decals  the accessories' textures, as Decal items (each item's part points at its own with "gb:<id>")
  items   the accessories and the clothes (free: staff can set a price on each item's page)

Units are studs, measured from the character's feet; the character faces +Z, so its right
side is -X. The head is 0.72 wide and 0.65 tall, centred 2.325 up (its top is at about 2.65);
the face is on its front (z = 0.36), the eyes about 2.38 up, the mouth about 2.22. The torso is
1 wide and 0.5 deep, from 1.0 to 2.0 up (the neck is at 2.0).

The shape helpers and the small software renderer are the Christmas 2026 ones
(tools/make_christmas_2026.py), so all the sets look and fit the same.
"""
import base64
import importlib.util
import io
import json
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "assets/new-year/new-year-2027.gbitems"
PREFIX = "item-ny27-"


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


X = _load("xmas", "tools/make_christmas_2026.py")
W = _load("wardrobe", "tools/make_wardrobe_items.py")
Mesh, Atlas, region, grid, lathe, sphere, tube, box, flat_shape, lumps = (
    X.Mesh, X.Atlas, X.region, X.grid, X.lathe, X.sphere, X.tube, X.box, X.flat_shape, X.lumps)
vnoise, rgb, mix, fill, velvet, fur, knit, sparkle = X.vnoise, X.rgb, X.mix, X.fill, X.velvet, X.fur, X.knit, X.sparkle
Template, T_TORSO, T_RIGHT, T_LEFT = X.Template, X.T_TORSO, X.T_RIGHT, X.T_LEFT
metal = W.metal
TAU = math.pi * 2

GOLD, GOLD_DARK, SILVER = rgb("#f2c14e"), rgb("#b8862a"), rgb("#d9dee6")
NAVY, MIDNIGHT, BLACK = rgb("#1b2a5c"), rgb("#121833"), rgb("#16151a")
MAGENTA, CYAN, WHITE = rgb("#e8429a"), rgb("#3fd0e8"), rgb("#f7f5ef")

ITEMS, DECALS = [], []


# --- helpers ---------------------------------------------------------------------------------
def font(size):
    for path in ("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/Library/Fonts/Arial Bold.ttf",
                 "C:/Windows/Fonts/arialbd.ttf"):
        if Path(path).exists():
            return ImageFont.truetype(path, size)
    return ImageFont.load_default()


def text_mask(text, aspect=2.5, height=0.7, res=256):
    """Lettering as a mask over a place (s across, t down, both 0..1): mask(s, t) -> 0..1, the
    text centred and `height` of the place tall. aspect = the place's width / height."""
    w, h = int(res * aspect), res
    img = Image.new("L", (w, h), 0)
    d = ImageDraw.Draw(img)
    size = int(h * height)
    f = font(size)
    while size > 8:
        f = font(size)
        box_ = d.textbbox((0, 0), text, font=f)
        if box_[2] - box_[0] <= w * 0.92: break
        size -= 4
    box_ = d.textbbox((0, 0), text, font=f)
    tw, th = box_[2] - box_[0], box_[3] - box_[1]
    d.text(((w - tw) / 2 - box_[0], (h - th) / 2 - box_[1]), text, font=f, fill=255)
    m = np.asarray(img, float) / 255

    def mask(s, t):
        x = np.clip((s * w).astype(int), 0, w - 1)
        y = np.clip((t * h).astype(int), 0, h - 1)
        return m[y, x]
    return mask


def put(col, mask, color):
    """col with color painted over it where mask (0..1) says."""
    k = np.clip(mask, 0, 1)[..., None]
    return col * (1 - k) + color * k


def glitter(base, seed, density=0.03, amount=0.45):
    """Sequins: the base colour with little bright and dark flecks."""
    def f(s, t):
        n = vnoise(s, t, 90, seed, 1)
        flick = np.clip((n - 0.25) * 3, 0, 1) * amount - np.clip((-n - 0.4) * 3, 0, 1) * 0.25
        col = base * (0.92 + vnoise(s, t, 8, seed + 1, 2) * 0.08 + flick)[..., None]
        return sparkle(lambda s2, t2: col.copy(), seed + 2, density)(s, t)
    return f


def star_R(points=5, inner=0.45, turn=math.pi / 2, sharp=3):
    """A rounded star outline (radius at an angle), one point straight up."""
    return lambda th: inner + (1 - inner) * abs(math.cos(points / 2 * (th - turn))) ** sharp


def burst_R(points=12, inner=0.35):
    return lambda th: inner + (1 - inner) * abs(math.cos(points / 2 * th)) ** 6


def front_s(s):
    """A lathe's or sphere's s (0 and 1 meet at the front) -> 0..1 with the front at 0.5."""
    return (s + 0.5) % 1.0


def oriented_grid(mesh, P, nu, nv, uv, outward):
    """Like grid, but each face is turned to face outward(point) (for thin walls and rims)."""
    verts = [P(i, j) for j in range(nv + 1) for i in range(nu + 1)]
    k = lambda i, j: j * (nu + 1) + i
    faces, uvs = [], []
    for j in range(nv):
        for i in range(nu):
            f = [k(i, j), k(i + 1, j), k(i + 1, j + 1), k(i, j + 1)]
            u = [uv(i / nu, j / nv), uv((i + 1) / nu, j / nv), uv((i + 1) / nu, (j + 1) / nv), uv(i / nu, (j + 1) / nv)]
            a, b, c = (np.array(verts[q]) for q in f[:3])
            n = np.cross(b - a, c - a)
            mid = np.mean([verts[q] for q in f], axis=0)
            if np.dot(n, outward(mid)) < 0:
                f, u = f[::-1], u[::-1]
            faces.append(f)
            uvs.append(u)
    mesh.piece(verts, faces, uvs, orient=False)


def finish(mesh, atlas, key, kind, name, desc, quality=88, material="SmoothPlastic"):
    """The mesh -> one MeshPart (points from -0.5 to 0.5, sized and placed by the part), its
    texture -> a Decal, and the accessory file the catalog item holds (like the wardrobe ones)."""
    item_id = PREFIX + key
    v = np.array(mesh.v)
    lo, hi = v.min(0), v.max(0)
    size = np.maximum(hi - lo, 0.02)
    center = (lo + hi) / 2
    unit = (v - center) / size
    decal_id = "decal-ny27-" + key
    buf = io.BytesIO()
    atlas.image().save(buf, "JPEG", quality=quality, optimize=True)
    DECALS.append({"id": decal_id, "name": name + " Texture", "description": "The texture of the " + name + " (New Year 2027).",
                   "data": base64.b64encode(buf.getvalue()).decode()})
    r4 = lambda x: round(float(x), 4)
    r3 = lambda x: round(float(x), 3)
    part = {"id": 2, "name": "".join(ch for ch in name if ch.isalnum()), "kind": "Part", "shape": "Mesh",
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


def clothing(tp, key, kind, name, desc):
    item = {"id": PREFIX + key, "kind": kind, "name": name, "description": desc, "price": 0,
            "image": base64.b64encode(tp.png()).decode(), "template": tp}
    ITEMS.append(item)
    return item


# --- hats ------------------------------------------------------------------------------------
def party_hat():
    m, a = Mesh(), Atlas()
    R_CONE, R_POM, R_TRIM = (0, 0, 512, 384), (0, 384, 256, 128), (256, 384, 256, 128)
    year = text_mask("2027", aspect=1.6, height=0.62)

    def cone(s, t):   # t = 0 at the rim, 1 at the tip
        fs = front_s(s)
        stripe = ((s * 10 + t * 3) % 1.0) < 0.32
        col = np.where(stripe[..., None], GOLD * 1.0, MIDNIGHT * 1.6)
        col = glitter(rgb("#ffffff"), 311, 0.0, 0.3)(s, t) * col
        # "2027" in white on the front, low down where the cone is widest
        inside = (np.abs(fs - 0.5) < 0.16) & (t < 0.42)
        lt = (0.42 - t) / 0.42   # (t runs up the cone; the picture's rows run down)
        txt = np.where(inside, year((fs - 0.34) / 0.32, lt), 0)
        col[inside] = MIDNIGHT * 1.6
        return put(col, txt, WHITE)
    a.paint(R_CONE, cone)
    a.paint(R_POM, sparkle(fur(GOLD * 1.05, 312), 313, 0.02))
    a.paint(R_TRIM, glitter(GOLD, 314))
    base, top = 2.6, 3.12
    prof = [(0.27 * (1 - k / 12), (top - base) * k / 12) for k in range(13)]
    lathe(m, prof, 48, region(R_CONE), center=(0, base, 0))
    # a thick tinsel rim and a fluffy tinsel pom-pom on the tip
    rim = [(0.275 * math.sin(TAU * k / 48), base + 0.01, 0.275 * math.cos(TAU * k / 48)) for k in range(49)]
    tube(m, rim, lambda t: 0.03 * (1 + 0.15 * math.sin(t * TAU * 24)), 10, region(R_TRIM))
    sphere(m, (0, top + 0.03, 0), 0.075, 24, region(R_POM), bumps=lumps(315, 0.22, 9))
    return finish(m, a, "party-hat", "hat", "2027 Party Hat",
                  "A tall glittery party hat in midnight blue and gold stripes, with 2027 on the front and a fluffy gold tinsel pom-pom.")


def top_hat():
    m, a = Mesh(), Atlas()
    R_SILK, R_BAND, R_TOP = (0, 0, 512, 320), (0, 320, 512, 128), (0, 448, 512, 64)
    year = text_mask("2027", aspect=4.5, height=0.66)

    def silk(s, t):
        sheen = 0.7 + 0.5 * np.exp(-((((s * 4) % 1.0) - 0.3) / 0.12) ** 2)
        return BLACK * (1.6 * sheen + vnoise(s, t, 40, 321, 2) * 0.2)[..., None]
    a.paint(R_SILK, silk)

    def band(s, t):
        fs = front_s(s)
        col = glitter(GOLD, 322)(s, t)
        inside = np.abs(fs - 0.5) < 0.2
        txt = np.where(inside, year((fs - 0.3) / 0.4, 1 - t), 0)   # (t runs up the band)
        return put(col, txt, MIDNIGHT)
    a.paint(R_BAND, band)
    a.paint(R_TOP, lambda s, t: BLACK * 1.5 + 0 * s[..., None])
    base, r = 2.55, 0.38
    lathe(m, [(0.38, -0.005), (0.55, 0.0), (0.585, 0.02), (0.56, 0.045), (0.4, 0.04)], 48, region(R_TOP), center=(0, base, 0))
    lathe(m, [(r, 0.04), (r - 0.01, 0.2), (r + 0.005, 0.45), (r + 0.01, 0.53)], 48, region(R_SILK), center=(0, base, 0))
    lathe(m, [(r + 0.01, 0.53), (r - 0.02, 0.545), (0.0, 0.55)], 48, region(R_TOP), center=(0, base, 0))
    lathe(m, [(r + 0.008, 0.05), (r + 0.004, 0.17)], 48, region(R_BAND), center=(0, base, 0))
    # a little gold star pinned to the side of the band
    flat_shape(m, star_R(), 60, (0.3, base + 0.11, 0.27), 0.075, 0.015, region(R_BAND, 512), region(R_BAND, 512), facing=(0.75, 0, 0.66))
    return finish(m, a, "top-hat", "hat", "2027 Top Hat",
                  "A shiny black silk top hat with a sparkly gold band that says 2027, and a little gold star on the side.")


def countdown_top_hat():
    """Script's own top hat model (assets/new-year/countdown-top-hat.obj): its shape as it is, fitted
    to the head, with new u,v of our own (crown, band, brim, top) and a 2027 texture painted here."""
    m, a = Mesh(), Atlas()
    R_WALL, R_BAND, R_BRIM, R_TOP = (0, 0, 512, 224), (0, 224, 512, 96), (0, 320, 256, 192), (256, 320, 256, 192)
    year = text_mask("2027", aspect=3.2, height=0.72)

    def wall(s, t):   # glossy black, with gold confetti dots and a sheen
        col = BLACK * (1.5 + 0.6 * np.exp(-((((s * 4) % 1.0) - 0.3) / 0.1) ** 2))[..., None]
        r = np.random.default_rng(441)
        for _ in range(70):
            cs, ct, rad = r.uniform(0, 1), r.uniform(0.05, 0.95), r.uniform(0.006, 0.012)
            dot = np.hypot((s - cs) * 4, t - ct) < rad * 4
            col[dot] = [GOLD, SILVER, MAGENTA, CYAN][_ % 4] * 1.0
        return col
    a.paint(R_WALL, wall)

    def band(s, t):   # gold glitter, "2027" in midnight blue on the front (s = 0.75) and on the back (0.25)
        col = glitter(GOLD, 442, 0.05, 0.6)(s, t)
        for c in (0.75, 0.25):
            inside = np.abs(s - c) < 0.11
            txt = np.where(inside, year((s - c + 0.11) / 0.22, t), 0)
            col = put(col, txt, MIDNIGHT)
        return col
    a.paint(R_BAND, band)
    a.paint(R_BRIM, lambda s, t: put(BLACK * (1.5 + 0 * s[..., None]), (np.hypot(s - 0.5, t - 0.5) > 0.47).astype(float), GOLD))
    a.paint(R_TOP, lambda s, t: BLACK * (1.5 + 0.4 * np.exp(-(np.hypot(s - 0.4, t - 0.4) / 0.2) ** 2))[..., None])

    v, vn, faces = [], [], []
    for line in (ROOT / "assets/new-year/countdown-top-hat.obj").read_text().splitlines():
        p = line.split()
        if not p: continue
        if p[0] == "v": v.append([float(x) for x in p[1:4]])
        elif p[0] == "vn": vn.append([float(x) for x in p[1:4]])
        elif p[0] == "f": faces.append([[int(x) for x in q.split("/")] for q in p[1:]])
    v, vn = np.array(v), np.array(vn)
    # Fit it: centred, the crown snug round the head (the head is a cylinder 0.72 across; the
    # model's crown is an oval about 1.1 wide and 1.3 deep, so it's narrowed more front to back to
    # come out round), sitting down over the top of the head with the brim just above the eyebrows.
    SX, SY, SZ, BASE = 0.645, 0.62, 0.55, 2.47
    lo, hi = v.min(0), v.max(0)
    mid = (lo + hi) / 2
    orig = np.column_stack([v[:, 0] - mid[0], v[:, 1] - lo[1], v[:, 2] - mid[2]])   # (the model's own units, for sorting)
    pts = np.column_stack([orig[:, 0] * SX, orig[:, 1] * SY + BASE, orig[:, 2] * SZ])
    ytop = pts[:, 1].max()
    brim_r = np.hypot(pts[:, 0], pts[:, 2]).max()
    ang = lambda p: (math.atan2(p[0], p[2]) / TAU + 0.75) % 1.0   # 0.75 at the front, 0.25 at the back, the seam at the side
    m.v = [tuple(p) for p in pts]
    sorted_faces = []
    for f in faces:
        ids = [q[0] - 1 for q in f]
        O = orig[ids]
        n = np.cross(O[1] - O[0], O[2] - O[0])
        if np.dot(n, vn[[q[2] - 1 for q in f]].mean(0)) < 0:   # (a few faces are wound the wrong way)
            ids = ids[::-1]; O = O[::-1]
        P = pts[ids]
        r = np.hypot(O[:, 0], O[:, 2])
        ny = n[1] / (np.linalg.norm(n) or 1)
        span = O[:, 1].max() - O[:, 1].min()
        # Sorted in the model's own units (it leans a little, so by where each face's corners are):
        # the top above 0.64, the crown's wall the tall faces, the brim out past 0.74 or flat and low.
        if O[:, 1].min() > 0.64: kind = "top"
        elif span > 0.43: kind = "wall"
        elif r.max() > 0.74 or (abs(ny) > 0.6 and O[:, 1].mean() < 0.21): kind = "brim"
        else: kind = "band"
        sorted_faces.append((kind, ids, P))
    ys = {k: [p[1] for kind, ids, P in sorted_faces if kind == k for p in P] for k in ("wall", "band")}
    for kind, ids, P in sorted_faces:
        m.f.append(ids)
        if kind in ("wall", "band"):
            us = [ang(p) for p in P]
            us = [u + round(us[0] - u) for u in us]   # (no jump across the seam at the back)
            y0, y1 = min(ys[kind]), max(ys[kind])
            uv = region(R_WALL if kind == "wall" else R_BAND)
            m.uv.append([uv(min(max(u, 0.0), 1.0), (y1 - p[1]) / (y1 - y0)) for u, p in zip(us, P)])
        else:
            uv = region(R_TOP if kind == "top" else R_BRIM)
            rr = 0.45 if kind == "top" else brim_r
            m.uv.append([uv(0.5 + p[0] / (2 * rr), 0.5 - p[2] / (2 * rr)) for p in P])
    print("  countdown top hat faces:", {k: sum(1 for kind, _, _ in sorted_faces if kind == k) for k in ("top", "brim", "wall", "band")},
          "band", round(min(ys["band"]), 3), "to", round(max(ys["band"]), 3))
    return finish(m, a, "countdown-top-hat", "hat", "Countdown Top Hat",
                  "A glossy black top hat sprinkled with gold, silver, pink and blue confetti, with a gold glitter band that says 2027 front and back.")


def glitter_crown():
    m, a = Mesh(), Atlas()
    R_GOLD, R_RED, R_BLUE, R_GREEN = (0, 0, 512, 384), (0, 384, 128, 128), (128, 384, 128, 128), (256, 384, 128, 128)
    R_INNER = (384, 384, 128, 128)
    a.paint(R_GOLD, glitter(GOLD, 331, 0.04, 0.6))
    a.paint(R_RED, lambda s, t: mix(rgb("#ff6b6b"), rgb("#9b0d1e"), t) * 1.0)
    a.paint(R_BLUE, lambda s, t: mix(rgb("#7fb8ff"), rgb("#16378f"), t) * 1.0)
    a.paint(R_GREEN, lambda s, t: mix(rgb("#8ff0a8"), rgb("#0e6a34"), t) * 1.0)
    a.paint(R_INNER, fill(rgb("#7a1e3a")))
    base, r_out, r_in, n = 2.6, 0.33, 0.30, 96
    h = lambda th: 0.11 + 0.15 * abs(math.cos(3.5 * th)) ** 4   # 7 points, the middle one at the front

    def wall(r):
        return lambda i, j: (r * math.sin(TAU * i / n), base + h(TAU * i / n) * j / 4, r * math.cos(TAU * i / n))
    out = lambda p: np.array((p[0], 0, p[2]))
    oriented_grid(m, wall(r_out), n, 4, region(R_GOLD), out)
    oriented_grid(m, wall(r_in), n, 4, region(R_INNER), lambda p: -out(p))
    # the top edge and the bottom edge between the two walls
    for top in (True, False):
        def P(i, j, top=top):
            th = TAU * i / n
            r = r_out + (r_in - r_out) * j
            return (r * math.sin(th), base + (h(th) if top else 0), r * math.cos(th))
        oriented_grid(m, P, n, 1, region(R_GOLD), (lambda p: np.array((0, 1, 0))) if top else (lambda p: np.array((0, -1, 0))))
    # a gold ball on each point, and jewels round the band
    for k in range(7):
        th = TAU * k / 7
        sphere(m, ((r_out - 0.015) * math.sin(th), base + 0.27, (r_out - 0.015) * math.cos(th)), 0.025, 12, region(R_GOLD))
    gems = [R_RED, R_BLUE, R_GREEN]
    for k in range(14):
        th = TAU * k / 14
        sphere(m, ((r_out + 0.005) * math.sin(th), base + 0.055, (r_out + 0.005) * math.cos(th)), 0.03, 14,
               region(gems[k % 3]), squash=(1, 1, 1))
    return finish(m, a, "glitter-crown", "hat", "Glitter Crown 2027",
                  "A sparkly gold glitter crown with seven points and red, blue and green jewels all the way round. Ring in the new year like royalty.")


def firework_headband():
    m, a = Mesh(), Atlas()
    R_BAND, R_WIRE, R_GOLD, R_PINK, R_BLUE = (0, 0, 512, 128), (0, 128, 512, 128), (0, 256, 256, 256), (256, 256, 128, 256), (384, 256, 128, 256)
    a.paint(R_BAND, glitter(rgb("#2b2440"), 341, 0.02, 0.5))
    a.paint(R_WIRE, metal(SILVER, 342))

    def burst(c):
        def f(s, t):
            d = np.hypot(s - 0.5, t - 0.5) * 2
            ang = np.arctan2(t - 0.5, s - 0.5)
            rays = np.abs(np.cos(ang * 6)) ** 8
            col = mix(c * 1.25, c * 0.7, np.clip(d, 0, 1))
            col = put(col, np.clip(1 - d * 3, 0, 1), WHITE)
            return sparkle(lambda s2, t2: col * (0.85 + 0.3 * rays)[..., None], 343, 0.02)(s, t)
        return f
    a.paint(R_GOLD, burst(GOLD))
    a.paint(R_PINK, burst(MAGENTA))
    a.paint(R_BLUE, burst(CYAN))
    # the band over the top of the head, ear to ear
    arc = [(0.37 * math.cos(math.pi * k / 24), 2.34 + 0.35 * math.sin(math.pi * k / 24), 0.02) for k in range(25)]
    tube(m, arc, lambda t: 0.025, 10, region(R_BAND), shape=(1.0, 0.5), caps=True, twist_up=(0, 0, 1))
    # three springy wires, each with a firework burst on the end
    bursts = [(-0.22, 3.08, 0.05, R_PINK, 0.15), (0.0, 3.2, 0.0, R_GOLD, 0.17), (0.22, 3.08, 0.05, R_BLUE, 0.15)]
    for x, y, z, reg, size in bursts:
        root = np.array((x * 0.7, 2.68, 0.02))
        tip = np.array((x, y - size * 0.6, z))
        pts = []
        for k in range(41):   # a coil spring from the band up to the burst
            u = k / 40
            c = root + (tip - root) * u
            pts.append(tuple(c + np.array((0.022 * math.cos(u * TAU * 6), 0, 0.022 * math.sin(u * TAU * 6))) * (u > 0.1) * (u < 0.92)))
        tube(m, pts, lambda t: 0.007, 6, region(R_WIRE))
        flat_shape(m, burst_R(), 96, (x, y, z), size, 0.02, region(reg), region(reg))
        sphere(m, (x, y, z), 0.03, 12, region(reg))
    return finish(m, a, "firework-headband", "hat", "Firework Headband",
                  "A glittery headband with three bouncy springs, each topped with a firework burst in gold, pink and blue.")


# --- face, neck, shoulder and back -------------------------------------------------------------
def star_glasses():
    m, a = Mesh(), Atlas()
    R_LENS, R_FRAME, R_SIGN = (0, 0, 256, 256), (256, 0, 256, 256), (0, 256, 512, 256)
    a.paint(R_LENS, lambda s, t: mix(rgb("#5b3aa8"), rgb("#140a2e"), np.clip(np.hypot(s - 0.4, t - 0.35) * 1.6, 0, 1)) * 1.0)
    a.paint(R_FRAME, glitter(GOLD, 351, 0.05, 0.6))
    year = text_mask("2027", aspect=2.6, height=0.74)
    a.paint(R_SIGN, lambda s, t: put(glitter(GOLD, 352, 0.05, 0.6)(s, t), year(s, t), MIDNIGHT))
    for side in (1, -1):
        c = (side * 0.15, 2.38, 0.385)
        flat_shape(m, star_R(sharp=2), 90, (c[0], c[1], c[2] - 0.005), 0.15, 0.03, region(R_FRAME, 512), region(R_FRAME, 512))
        flat_shape(m, star_R(sharp=2), 90, (c[0], c[1], c[2] + 0.012), 0.11, 0.008, region(R_LENS, 512), region(R_LENS, 512))
    tube(m, [(-0.05, 2.41, 0.395), (0.0, 2.43, 0.4), (0.05, 2.41, 0.395)], lambda t: 0.012, 8, region(R_FRAME, 512))
    # the big "2027" on top, held up over the bridge
    box(m, (0.0, 2.56, 0.392), (0.34, 0.13, 0.025), lambda side: region(R_SIGN) if side in ("front", "back") else region(R_FRAME))
    for side in (1, -1):
        tube(m, [(side * 0.06, 2.42, 0.395), (side * 0.09, 2.5, 0.392)], lambda t: 0.008, 6, region(R_FRAME, 512))
        tube(m, [(side * 0.29, 2.41, 0.385), (side * 0.345, 2.41, 0.3), (side * 0.36, 2.41, 0.05), (side * 0.355, 2.35, -0.05)],
             lambda t: 0.012, 8, region(R_FRAME, 512))
    return finish(m, a, "star-glasses", "faceacc", "2027 Star Glasses",
                  "Gold glitter star-shaped party glasses with purple lenses and a big 2027 sign on top.")


def party_blower():
    m, a = Mesh(), Atlas()
    R_PAPER, R_MOUTH, R_FEATHER = (0, 0, 512, 384), (0, 384, 256, 128), (256, 384, 256, 128)

    def paper(s, t):
        k = np.floor(t * 14).astype(int) % 2
        col = np.where((k == 0)[..., None], MAGENTA * 1.0, GOLD * 1.0)
        return sparkle(lambda s2, t2: col * (0.9 + vnoise(s, t, 20, 361, 2) * 0.1)[..., None], 362, 0.01)(s, t)
    a.paint(R_PAPER, paper)
    a.paint(R_MOUTH, metal(rgb("#f7f7f7"), 363, brushed=False))
    a.paint(R_FEATHER, fur(CYAN, 364))
    mouth = np.array((0.0, 2.2, 0.37))
    lathe_pts = [(0.0, 0.0), (0.022, 0.0), (0.022, 0.07), (0.03, 0.08), (0.0, 0.085)]

    def P(i, j):   # the mouthpiece, pointing forward (a lathe about Z, built by hand)
        th = TAU * i / 16
        r, z = lathe_pts[j]
        return tuple(mouth + np.array((r * math.sin(th), r * math.cos(th), z)))
    grid(m, P, 16, len(lathe_pts) - 1, region(R_MOUTH))
    # the paper tube: straight out a little, then rolling down into a curl
    spine = [tuple(mouth + np.array((0, 0, 0.08 + 0.16 * k / 6))) for k in range(7)]
    c = mouth + np.array((0, -0.085, 0.24))
    for k in range(1, 48):
        u = k / 47
        ang = u * TAU * 1.7
        rad = 0.085 * (1 - 0.6 * u)
        spine.append(tuple(c + np.array((0.004 * u, rad * math.cos(ang), rad * math.sin(ang)))))
    tube(m, spine, lambda t: 0.024 * (1 - 0.25 * t), 12, region(R_PAPER), shape=(1.3, 0.45), caps=True, twist_up=(1, 0, 0))
    # a little feathery tuft where the paper meets the mouthpiece
    sphere(m, tuple(mouth + np.array((0, 0, 0.085))), 0.035, 14, region(R_FEATHER), bumps=lumps(365, 0.3, 8))
    return finish(m, a, "party-blower", "faceacc", "Party Blower",
                  "A curly pink and gold party blower with a fluffy blue tuft, ready to toot at midnight.")


def tinsel_boa():
    m, a = Mesh(), Atlas()
    R_TINSEL = (0, 0, 512, 512)

    def tinsel(s, t):
        strands = vnoise(s * 3, t, 80, 371, 2)
        col = mix(GOLD_DARK, GOLD * 1.15, np.clip(strands * 1.5 + 0.5, 0, 1))
        silver = vnoise(s, t, 6, 372, 2) > 0.25
        col[silver] = (SILVER * (0.8 + 0.4 * (strands[silver] * 0.5 + 0.5))[..., None])
        return sparkle(lambda s2, t2: col, 373, 0.03)(s, t)
    a.paint(R_TINSEL, tinsel)
    fluff = lambda t: 0.07 * (1 + 0.22 * math.sin(t * TAU * 55) * math.sin(t * TAU * 7 + 1))
    loop = [(0.42 * math.sin(TAU * k / 64), 2.03 + 0.03 * math.cos(TAU * k / 64), 0.3 * math.cos(TAU * k / 64)) for k in range(65)]
    tube(m, loop, fluff, 12, region(R_TINSEL), twist_up=(0, 1, 0))
    for side, length in ((1, 0.62), (-1, 0.52)):
        pts = [(side * (0.16 + 0.05 * math.sin(u * math.pi)), 2.0 - length * u, 0.31 + 0.05 * math.sin(u * math.pi)) for u in np.linspace(0, 1, 24)]
        tube(m, pts, lambda t: fluff(t) * (1 - 0.3 * t), 12, region(R_TINSEL), caps=True)
    return finish(m, a, "tinsel-boa", "neck", "Gold Tinsel Boa",
                  "A big fluffy boa of shimmering gold and silver tinsel, wrapped round your neck with two ends hanging down the front.")


def countdown_clock():
    m, a = Mesh(), Atlas()
    R_FACE, R_CASE, R_BELL, R_FEET = (0, 0, 256, 256), (256, 0, 256, 256), (0, 256, 256, 256), (256, 256, 256, 256)

    def face(s, t):
        x, y = s - 0.5, t - 0.5
        d = np.hypot(x, y) * 2
        col = mix(WHITE, rgb("#e9e4d8"), np.clip(d, 0, 1))
        ang = np.arctan2(x, -y)   # 0 straight up, clockwise
        ticks = (d > 0.78) & (d < 0.9) & (np.abs(((ang / TAU * 12) % 1.0) - 0.5) > 0.45)
        col[ticks] = BLACK * 1.0
        def hand(a0, length, width):
            ax, ay = math.sin(a0), -math.cos(a0)
            along = x * ax + y * ay
            across = np.abs(x * -ay + y * ax)
            return (along > -0.03) & (along < length) & (across < width)
        col[hand(-TAU / 12 * 0.08, 0.27, 0.025)] = BLACK * 1.0      # the hour hand, just before twelve
        col[hand(-TAU / 60 * 1.0, 0.38, 0.016)] = BLACK * 1.0       # the minute hand at 11:59
        col[hand(TAU * 0.83, 0.36, 0.008)] = rgb("#d6262e")          # the second hand, counting down
        col[d < 0.07] = GOLD_DARK
        yr = text_mask("2027", aspect=2.4, height=0.8)
        inside = (np.abs(x) < 0.18) & (y > 0.12) & (y < 0.27)
        col[inside] = put(col[inside], yr((x[inside] + 0.18) / 0.36, (y[inside] - 0.12) / 0.15), MAGENTA)
        return col
    a.paint(R_FACE, face)
    a.paint(R_CASE, glitter(rgb("#d22d3d"), 381, 0.01, 0.3))
    a.paint(R_BELL, metal(GOLD, 382, brushed=False))
    a.paint(R_FEET, fill(BLACK * 1.5))
    cx, cy, cz = 0.74, 2.24, 0.0   # on the left shoulder (+X)
    flat_shape(m, lambda th: 1.0, 48, (cx, cy, cz), 0.15, 0.1, region(R_CASE), region(R_CASE))
    flat_shape(m, lambda th: 1.0, 48, (cx, cy, cz + 0.052), 0.125, 0.006, region(R_FACE), region(R_CASE))
    ring = [(cx + 0.13 * math.cos(TAU * k / 48), cy + 0.13 * math.sin(TAU * k / 48), cz + 0.055) for k in range(49)]
    tube(m, ring, lambda t: 0.012, 8, region(R_BELL))   # (a gold ring round the face)
    for side in (1, -1):   # the two bells, the hammer between them, and two little feet
        sphere(m, (cx + side * 0.09, cy + 0.16, cz), 0.06, 18, region(R_BELL), squash=(1, 0.75, 1))
        tube(m, [(cx + side * 0.05, cy + 0.12, cz), (cx + side * 0.08, cy + 0.15, cz)], lambda t: 0.008, 6, region(R_BELL))
        tube(m, [(cx + side * 0.07, cy - 0.12, cz), (cx + side * 0.1, cy - 0.2, cz)], lambda t: 0.014, 8, region(R_FEET), caps=True)
    tube(m, [(cx, cy + 0.15, cz), (cx, cy + 0.215, cz)], lambda t: 0.008, 6, region(R_BELL))
    sphere(m, (cx, cy + 0.22, cz), 0.018, 10, region(R_BELL))
    return finish(m, a, "countdown-clock", "shoulder", "Midnight Countdown Clock",
                  "A little red alarm clock with gold bells that rides on your shoulder, its hands one minute from midnight.")


def balloon_bunch():
    m, a = Mesh(), Atlas()
    regions = [(0, 0, 256, 256), (256, 0, 256, 256), (0, 256, 256, 256), (256, 256, 256, 256)]
    colors = [GOLD, SILVER, GOLD, SILVER]
    digits = "2027"
    for k, (reg, c, dgt) in enumerate(zip(regions, colors, digits)):
        mask = text_mask(dgt, aspect=1.0, height=0.8)

        def foil(s, t, c=c, mask=mask, k=k):
            fs = front_s(s)
            shine = 0.75 + 0.45 * np.exp(-(((fs - 0.4) / 0.12) ** 2 + ((t - 0.62) / 0.12) ** 2))
            col = c * (shine + vnoise(s, t, 12, 391 + k, 2) * 0.06)[..., None]
            # the digit on the front (the sphere's t runs bottom to top: the picture is turned up)
            inside = (np.abs(fs - 0.5) < 0.17) & (t > 0.25) & (t < 0.8)
            txt = np.where(inside, mask((fs - 0.33) / 0.34, 1 - (t - 0.25) / 0.55), 0)
            return put(col, txt, MIDNIGHT if c is SILVER else rgb("#8a1f4a"))
        a.paint(reg, foil)
    a.paint((0, 248, 512, 8), fill(WHITE))   # (string: a thin strip between the balloons)
    knot = np.array((0.0, 1.55, -0.32))
    for k, reg in enumerate(regions):
        x = -0.45 + 0.3 * k
        y = 3.02 + (0.1 if k in (1, 2) else 0.0)
        z = -0.42 - 0.04 * (k in (1, 2))
        c = (x, y, z)
        sphere(m, c, 0.14, 24, region(reg), squash=(1, 1.15, 0.85))
        lathe(m, [(0.0, -0.21), (0.03, -0.19), (0.012, -0.16)], 10, region(reg), center=c)
        tube(m, [tuple(np.array(c) + np.array((0, -0.2, 0))), tuple((np.array(c) + knot) / 2 + np.array((0, 0, -0.03))), tuple(knot)],
             lambda t: 0.005, 5, region((0, 248, 512, 8)))
    return finish(m, a, "balloon-bunch", "waist", "2027 Balloon Bunch",
                  "Four shiny gold and silver foil balloons, 2, 0, 2 and 7, tied to your back and floating up behind your head.")


# --- clothes (the shirt and pants template) --------------------------------------------------
def sequin_jacket():
    tp = Template()
    seq = glitter(rgb("#20264d"), 401, 0.05, 0.7)
    lapel = glitter(GOLD, 402, 0.05, 0.6)

    def torso(side):
        def f(s, t):
            col = seq(s, t)
            if side == "FRONT":
                x = np.abs(s - 0.5)
                shirt = x < 0.24 - 0.24 * np.clip((t - 0.05) / 0.6, 0, 1) + 0.02
                col[shirt] = WHITE * 0.97
                lap = (x < 0.34 - 0.2 * t) & ~shirt & (t < 0.62)
                col[lap] = lapel(s, t)[lap]
                # a black bow tie at the collar
                bx, by = s - 0.5, t - 0.08
                bow = (np.abs(by) < 0.06 + np.abs(bx) * 0.5) & (np.abs(bx) < 0.13)
                col[bow] = BLACK * 1.1
                col[(np.abs(bx) < 0.025) & (np.abs(by) < 0.05)] = BLACK * 1.6
                for bt in (0.72, 0.86):   # gold buttons
                    col[np.hypot((s - 0.5) * 2, t - bt) < 0.045] = GOLD * 1.05
                col[(np.abs(s - 0.5) < 0.006) & (t > 0.62)] = BLACK * 0.8
            if side == "BACK":
                col = put(col, text_mask("2027", aspect=1.0, height=0.3)(s, t * 1.4 - 0.05), GOLD)
            return col
        return f
    for side, rect in T_TORSO.items():
        tp.paint(rect, torso(side) if side not in ("UP", "DOWN") else seq)

    def arm(s, t):
        col = seq(s, t)
        cuff = (t > 0.8) & (t < 0.92)
        col[cuff] = lapel(s, t)[cuff]
        col[t >= 0.92] = WHITE * 0.97
        return col
    for boxes in (T_RIGHT, T_LEFT):
        for side, rect in boxes.items():
            if side == "DOWN": continue   # (the hands keep the body colour)
            tp.paint(rect, seq if side == "UP" else arm)
    return clothing(tp, "sequin-jacket", "shirt", "Midnight Sequin Jacket",
                    "A dazzling midnight-blue sequin jacket with gold lapels and cuffs, a white shirt, a black bow tie and 2027 in gold on the back.")


def hoodie_2027():
    tp = Template()
    cloth = velvet(rgb("#5a2d91"), 411, streaks=False)
    year = text_mask("2027", aspect=1.0, height=0.36)
    happy = text_mask("HAPPY", aspect=1.0, height=0.2)
    new_year = text_mask("NEW YEAR", aspect=1.0, height=0.14)

    def bursts(s, t, col, seed):
        r = np.random.default_rng(seed)
        for _ in range(4):
            bx, by, rad = r.choice([r.uniform(0.07, 0.13), r.uniform(0.87, 0.93)]), r.uniform(0.1, 0.55), r.uniform(0.05, 0.07)
            d = np.hypot(s - bx, t - by)
            ang = np.arctan2(t - by, s - bx)
            ray = (np.abs(np.cos(ang * 5)) > 0.92) & (d < rad) & (d > rad * 0.25)
            col[ray] = [GOLD, CYAN, MAGENTA][_ % 3] * 1.0
        return col

    def torso(side):
        def f(s, t):
            col = cloth(s, t)
            col[t > 0.9] = col[t > 0.9] * 0.8   # the ribbed waistband
            col[(t > 0.9) & ((s * 40) % 1.0 < 0.3)] *= 0.85
            if side == "FRONT":
                col = bursts(s, t, col, 412)
                col = put(col, year(s, t * 1.25), GOLD)
                pocket = (t > 0.62) & (t < 0.88) & (np.abs(s - 0.5) < 0.3 - (0.88 - t) * 0.3)
                col[pocket] *= 0.82
                edge = pocket & ~((t > 0.64) & (np.abs(s - 0.5) < 0.28 - (0.88 - t) * 0.3))
                col[edge] *= 0.75
                for sx in (0.42, 0.58):   # the drawstrings
                    cord = (np.abs(s - sx) < 0.012) & (t < 0.2)
                    col[cord] = WHITE * 0.95
                    col[np.hypot(s - sx, (t - 0.21) * 0.8) < 0.02] = SILVER
            if side == "BACK":
                col = put(col, happy(s, t * 1.3 + 0.214), GOLD)
                col = put(col, new_year(s, t * 1.3 - 0.02), WHITE)
                col = put(col, year(s, t * 1.2 - 0.268), GOLD)
            return col
        return f
    for side, rect in T_TORSO.items():
        tp.paint(rect, torso(side) if side not in ("UP", "DOWN") else cloth)

    def arm(s, t):
        col = cloth(s, t)
        rib = t > 0.86
        col[rib] *= 0.8
        col[rib & ((s * 20) % 1.0 < 0.3)] *= 0.85
        col[(np.abs(t - 0.62) < 0.03)] = GOLD * 1.0   # a gold stripe round each sleeve
        return col
    for boxes in (T_RIGHT, T_LEFT):
        for side, rect in boxes.items():
            if side == "DOWN": continue
            tp.paint(rect, cloth if side == "UP" else arm)
    return clothing(tp, "hoodie", "shirt", "2027 Hoodie",
                    "A cosy purple hoodie with a big gold 2027 and fireworks on the front, HAPPY NEW YEAR on the back, a pocket and drawstrings.")


def glitter_pants():
    tp = Template()
    cloth = glitter(BLACK * 1.5, 421, 0.02, 0.35)
    stripe = glitter(GOLD, 422, 0.05, 0.6)

    def leg(side):
        def f(s, t):
            col = cloth(s, t)
            # gold glitter that thickens towards the feet
            dust = vnoise(s, t, 60, 423 + len(side), 1) + t * 0.9 > 0.95
            col[dust] = stripe(s, t)[dust]
            if side in ("R", "L"):   # a gold stripe down the outside of each leg
                col[np.abs(s - 0.5) < 0.14] = stripe(s, t)[np.abs(s - 0.5) < 0.14]
            shoe = t > 0.86
            col[shoe] = BLACK * (1.2 + 0.5 * np.exp(-((s[shoe] - 0.35) / 0.15) ** 2))[..., None]
            return col
        return f
    for boxes in (T_RIGHT, T_LEFT):
        for side, rect in boxes.items():
            if side == "UP": tp.paint(rect, cloth)
            elif side == "DOWN": tp.paint(rect, lambda s, t: BLACK * 1.2 + 0 * s[..., None])
            else: tp.paint(rect, leg(side))
    return clothing(tp, "glitter-pants", "pants", "Gold Glitter Pants",
                    "Black party pants with gold glitter that gets thicker towards your shiny black shoes, and a gold stripe down each side.")


BUILDERS = [party_hat, top_hat, countdown_top_hat, glitter_crown, firework_headband,
            star_glasses, party_blower, tinsel_boa, countdown_clock, balloon_bunch,
            sequin_jacket, hoodie_2027, glitter_pants]


# --- pictures -----------------------------------------------------------------------------------
def picture(item, worn=False, size=512, back=False):
    if "template" in item:   # clothes: the picture itself
        return Image.open(io.BytesIO(base64.b64decode(item["image"])))
    if worn:
        return W.picture(item, worn=True, size=size, back=back)
    return X.render({"mesh": item["mesh"], "atlas": item["atlas"]}, size=size)


def main():
    for b in BUILDERS: b()
    ids = [it["id"] for it in ITEMS]
    assert len(ids) == len(set(ids)), "item ids are different"
    out = {"format": "gbitems", "version": 1, "event": "New Year 2027",
           "note": "Made by tools/make_new_year_2027.py (meshes, textures and clothes made in code). Don't edit by hand.",
           "decals": DECALS, "items": []}
    for it in ITEMS:
        out["items"].append({k: it[k] for k in ("id", "kind", "name", "description", "price", "accessory", "image") if k in it})
    OUT.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(out, separators=(",", ":"))
    OUT.write_text(text)
    print(f"wrote {OUT.relative_to(ROOT)}: {len(out['items'])} items, {len(DECALS)} textures, {len(text) // 1024} KB")
    for it in ITEMS:
        print(f"  {it['id']}: {it['kind']}" + (f", {len(it['mesh'].v)} points, {len(it['mesh'].f)} faces" if "mesh" in it else ""))
    if "--preview" in sys.argv:
        d = Path(sys.argv[sys.argv.index("--preview") + 1])
        d.mkdir(parents=True, exist_ok=True)
        only = sys.argv[sys.argv.index("--only") + 1].split(",") if "--only" in sys.argv else None
        for it in ITEMS:
            key = it["id"][len(PREFIX):]
            if only and key not in only: continue
            picture(it).save(d / (key + ".png"))
            if "mesh" in it:
                picture(it, worn=True, size=420).save(d / (key + "-worn.png"))
                picture(it, worn=True, size=420, back=True).save(d / (key + "-worn-back.png"))
        print("pictures in", d)


if __name__ == "__main__":
    main()
