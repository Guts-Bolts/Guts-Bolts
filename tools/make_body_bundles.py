#!/usr/bin/env python3
"""Builds assets/bundles/body-bundles.gbitems: body bundles (new shapes for the torso, arms and
legs) that any shirt and pants fit on, like the classic body packages. Every shape is made
here, point by point (no imported models, no AI pictures), and each part comes with its own
UV map on the 585 x 559 clothing template, so a shirt's sleeves land on the sleeves and a
pants' legs on the legs. Hands, hooks and pegs that stick out of a sleeve or a trouser leg go
on the template's bottom box (usually see-through), so they show the body colour.

    python3 tools/make_body_bundles.py                 rebuild the items file
    python3 tools/make_body_bundles.py --preview DIR   also draw each body wearing a test pattern

Both servers read the file the same way as the Christmas one (worker/server.js and
src/server/Server.cpp, addEventItems). The engine cuts these B6 parts into the fifteen B15
parts when someone wears them on a B15 character (Player::applyBody, splitForB15).

Units are studs from the feet; the character faces +Z, so its right side is -X. The classic
body: torso 1 x 1 x 0.5 from 1.0 to 2.0 up, arms 0.5 wide at x = +-0.75, legs 0.5 wide at
x = +-0.25 from 0 to 1.0 up. Shapes can bulge past those boxes a little, but the joints stay
where they are (shoulders at the top of the arms, hips at the top of the legs).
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
OUT = ROOT / "assets/bundles/body-bundles.gbitems"
TAU = math.pi * 2

# --- the clothing template (the same boxes as src/scene/PlayerModel.cpp) ----------------
TW, TH = 585.0, 559.0
TORSO = {"front": (231, 74, 128, 128), "back": (427, 74, 128, 128), "right": (165, 74, 64, 128),
         "left": (361, 74, 64, 128), "up": (231, 8, 128, 64), "down": (231, 204, 128, 64)}
RIGHT = {"front": (217, 355, 64, 128), "back": (85, 355, 64, 128), "right": (151, 355, 64, 128),
         "left": (19, 355, 64, 128), "up": (217, 289, 64, 64), "down": (217, 485, 64, 64)}
LEFT = {"front": (308, 355, 64, 128), "back": (440, 355, 64, 128), "right": (506, 355, 64, 128),
        "left": (374, 355, 64, 128), "up": (308, 289, 64, 64), "down": (308, 485, 64, 64)}
BOXES = {"Torso": TORSO, "Right Arm": RIGHT, "Right Leg": RIGHT, "Left Arm": LEFT, "Left Leg": LEFT}
CAP_BAND, CAP_FLAT = 0.1, 0.95   # (PlayerModel.cpp kCapBand / kCapFlat)


class Part:
    """One body part: points (studs) and faces, each face tagged "cloth" (on the template
    like the body) or "end" (a hand, hook or peg: the template's bottom box)."""

    def __init__(self):
        self.v, self.f, self.tag = [], [], []

    def add(self, verts, faces, tag="cloth"):
        base = len(self.v)
        self.v += [tuple(map(float, p)) for p in verts]
        self.f += [[base + k for k in f] for f in faces]
        self.tag += [tag] * len(faces)


def smooth01(t):
    return t * t * (3 - 2 * t)


def section_ring(s, seg):
    """A rounded-box slice: s = (y, hx, hz, cx, cz, power). Power 1 = an ellipse, smaller = boxier."""
    y, hx, hz, cx, cz, p = s
    out = []
    for i in range(seg):
        th = TAU * (i + 0.5) / seg
        c, n = math.cos(th), math.sin(th)
        out.append((cx + math.copysign(abs(c) ** p, c) * hx, y, cz + math.copysign(abs(n) ** p, n) * hz))
    return out


def loft(part, keys, seg=24, steps=4, tag="cloth", cap_top=True, cap_bottom=True):
    """A closed tube through key slices (top first), eased between them so it's smooth.
    Each key: (y, hx, hz, cx, cz, power)."""
    rows = []
    for k in range(len(keys) - 1):
        a, b = np.array(keys[k], float), np.array(keys[k + 1], float)
        n = steps if k < len(keys) - 2 else steps + 1
        for j in range(n):
            t = j / steps
            e = smooth01(t)
            s = a + (b - a) * e
            s[0] = a[0] + (b[0] - a[0]) * t   # (heights evenly, sizes eased)
            rows.append(tuple(s))
    verts, faces = [], []
    for r in rows: verts += section_ring(r, seg)
    k = lambda i, j: j * seg + (i % seg)
    for j in range(len(rows) - 1):
        for i in range(seg):
            faces.append([k(i, j), k(i + 1, j), k(i + 1, j + 1), k(i, j + 1)])
    if cap_top:
        top = rows[0]
        verts.append((top[3], top[0] + 0.0, top[4]))
        c = len(verts) - 1
        faces += [[c, k(i + 1, 0), k(i, 0)] for i in range(seg)]
    if cap_bottom:
        bot = rows[-1]
        verts.append((bot[3], bot[0], bot[4]))
        c = len(verts) - 1
        j = len(rows) - 1
        faces += [[c, k(i, j), k(i + 1, j)] for i in range(seg)]
    part.add(verts, orient(verts, faces), tag)


def orient(verts, faces):
    """Faces pointing outwards (the way the lighting expects)."""
    v = np.array(verts)
    c = v.mean(0)
    score = 0.0
    for f in faces:
        a, b, d = v[f[0]], v[f[1]], v[f[2]]
        score += float(np.dot(np.cross(b - a, d - a), v[f].mean(0) - c))
    return faces if score >= 0 else [list(reversed(f)) for f in faces]


def blob(part, center, size, seg=20, rings=12, power=0.6, tag="end"):
    """A rounded lump (a fist, a mitten, a knee ball)."""
    hx, hy, hz = (s / 2 for s in size)
    sg = lambda x: math.copysign(abs(x) ** power, x)
    verts = []
    for j in range(1, rings):
        ph = math.pi * j / rings
        for i in range(seg):
            th = TAU * i / seg
            verts.append((center[0] + sg(math.sin(ph) * math.cos(th)) * hx, center[1] + sg(math.cos(ph)) * hy,
                          center[2] + sg(math.sin(ph) * math.sin(th)) * hz))
    verts += [(center[0], center[1] + hy, center[2]), (center[0], center[1] - hy, center[2])]
    top, bot = len(verts) - 2, len(verts) - 1
    k = lambda i, j: j * seg + (i % seg)
    faces = []
    for j in range(rings - 2):
        for i in range(seg):
            faces.append([k(i, j), k(i + 1, j), k(i + 1, j + 1), k(i, j + 1)])
    faces += [[top, k(i + 1, 0), k(i, 0)] for i in range(seg)]
    faces += [[bot, k(i, rings - 2), k(i + 1, rings - 2)] for i in range(seg)]
    part.add(verts, orient(verts, faces), tag)


def bent_tube(part, spine, radius, seg=12, tag="end"):
    """A thin round tube along spine points (a hook), closed at both ends."""
    pts = [np.array(p, float) for p in spine]
    n = len(pts)
    verts = []
    side_prev = None
    for k in range(n):
        d = pts[min(k + 1, n - 1)] - pts[max(k - 1, 0)]
        d /= np.linalg.norm(d)
        ref = np.array([1.0, 0, 0]) if abs(d[0]) < 0.9 else np.array([0, 0, 1.0])
        side = np.cross(d, ref) if side_prev is None else side_prev - d * np.dot(side_prev, d)
        side /= np.linalg.norm(side)
        up = np.cross(side, d)
        side_prev = side
        r = radius(k / (n - 1))
        for i in range(seg):
            th = TAU * i / seg
            verts.append(tuple(pts[k] + r * (math.cos(th) * side + math.sin(th) * up)))
    k_ = lambda i, j: j * seg + (i % seg)
    faces = [[k_(i, j), k_(i + 1, j), k_(i + 1, j + 1), k_(i, j + 1)] for j in range(n - 1) for i in range(seg)]
    for end in (0, n - 1):
        verts.append(tuple(pts[end]))
        c = len(verts) - 1
        faces += [[c, k_(i + 1, end), k_(i, end)] if end == 0 else [c, k_(i, end), k_(i + 1, end)] for i in range(seg)]
    # (a curled tube has no single middle, so orient by each ring's own centre)
    v = np.array(verts)
    fixed = []
    for f in faces:
        a, b, d = v[f[0]], v[f[1]], v[f[2]]
        nrm = np.cross(b - a, d - a)
        mid = v[f].mean(0)
        near = pts[int(np.argmin([np.linalg.norm(mid - q) for q in pts]))]
        fixed.append(f if np.dot(nrm, mid - near) >= 0 else list(reversed(f)))
    part.add(verts, fixed, tag)


# --- UV map: the same layout as PlayerModel.cpp layOut, plus "end" faces -----------------
def face_normal(P, f):
    n = np.zeros(3)
    for i in range(len(f)):
        a, b = P[f[i]], P[f[(i + 1) % len(f)]]
        n += np.array([(a[1] - b[1]) * (a[2] + b[2]), (a[2] - b[2]) * (a[0] + b[0]), (a[0] - b[0]) * (a[1] + b[1])])
    l = np.linalg.norm(n)
    return n / l if l > 1e-12 else np.array([0, 1.0, 0])


def lay_out(P, faces, tags, L):
    """P: unit-space points. Cloth faces: on the side of the box they face (the box = the
    cloth's own bounds). End faces: the bottom box, seen from below."""
    cloth = sorted({i for f, t in zip(faces, tags) if t == "cloth" for i in f})
    lo, hi = P[cloth].min(0), P[cloth].max(0)
    span = np.maximum(hi - lo, 1e-6)
    elo, ehi = P.min(0), P.max(0)
    espan = np.maximum(ehi - elo, 1e-6)
    uvs = []
    to_uv = lambda r, s, t: ((r[0] + 0.5 + s * (r[2] - 1)) / TW, 1 - (r[1] + 0.5 + t * (r[3] - 1)) / TH)
    for f, tag in zip(faces, tags):
        if tag == "end":
            uv = []
            for i in f:
                q = (P[i] - elo) / espan
                uv.append(to_uv(L["down"], float(q[0]), float(1 - q[2])))
            uvs.append(uv)
            continue
        n = face_normal(P, f)
        a = np.abs(n)
        mid = np.mean([(P[i] - lo) / span - 0.5 for i in f], axis=0)
        cap = a[1] >= CAP_FLAT and (mid[1] > 0.5 - CAP_BAND if n[1] > 0 else mid[1] < CAP_BAND - 0.5)
        if not cap and a[0] < 1e-4 and a[2] < 1e-4:
            n = np.array([mid[0], 0, mid[2]]); a = np.abs(n)
        uv = []
        for i in f:
            p = np.clip((P[i] - lo) / span, 0, 1) - 0.5
            if cap:
                r, s, t = (L["up"], p[0] + 0.5, p[2] + 0.5) if n[1] > 0 else (L["down"], p[0] + 0.5, 0.5 - p[2])
            elif a[0] >= a[2]:
                r, s, t = (L["right"], p[2] + 0.5, 0.5 - p[1]) if n[0] < 0 else (L["left"], 0.5 - p[2], 0.5 - p[1])
            else:
                r, s, t = (L["front"], p[0] + 0.5, 0.5 - p[1]) if n[2] > 0 else (L["back"], 0.5 - p[0], 0.5 - p[1])
            uv.append(to_uv(r, float(s), float(t)))
        uvs.append(uv)
    return uvs


def body_json(name, part):
    v = np.array(part.v)
    lo, hi = v.min(0), v.max(0)
    size = np.maximum(hi - lo, 0.1)
    center = (lo + hi) / 2
    unit = (v - center) / size
    uvs = lay_out(unit, part.f, part.tag, BOXES[name])
    r3 = lambda x: round(float(x), 3)   # (a millimetre at most: plenty, and a smaller file)
    r4 = lambda x: round(float(x), 4)
    return {"v": [r3(x) for p in unit for x in p], "f": part.f, "size": [r4(x) for x in size],
            "pos": [r4(x) for x in center], "smooth": True,
            "uv": [[r3(x) for c in face for x in c] for face in uvs]}


# --- the bodies -------------------------------------------------------------------------
def S(y, hx, hz, cx=0.0, cz=0.0, p=0.5):
    return (y, hx, hz, cx, cz, p)


def mirror(keys):
    return [(y, hx, hz, -cx, cz, p) for (y, hx, hz, cx, cz, p) in keys]


def body(torso, arm, leg, right_arm=None, right_leg=None, extras=None):
    """torso/arm/leg: functions filling a Part, for the left side (+X); the right side is the
    mirror image unless right_arm / right_leg say otherwise."""
    parts = {}
    for name, fn, side in (("Torso", torso, 0), ("Left Arm", arm, 1), ("Right Arm", right_arm or arm, -1),
                           ("Left Leg", leg, 1), ("Right Leg", right_leg or leg, -1)):
        p = Part()
        fn(p, side)
        parts[name] = p
    return {name: body_json(name, p) for name, p in parts.items()}


def X(side, x):
    return side * x


# Salty Sea Dog: a long sailor's shirt, puffy sleeves with wide cuffs, a hook for a right
# hand and a wooden peg for a left leg.
def sea_dog():
    def torso(p, _):
        loft(p, [S(2.02, 0.44, 0.22), S(1.92, 0.52, 0.26), S(1.6, 0.5, 0.27, cz=0.01), S(1.2, 0.44, 0.24),
                 S(0.98, 0.5, 0.27), S(0.86, 0.54, 0.29)])

    def sleeve(p, side):
        x = X(side, 0.77)
        loft(p, [S(2.03, 0.22, 0.21, x), S(1.85, 0.27, 0.25, x), S(1.55, 0.24, 0.23, x), S(1.38, 0.22, 0.22, x),
                 S(1.22, 0.33, 0.3, x, 0.02, 0.8), S(1.16, 0.34, 0.31, x, 0.02, 0.8)])

    def left_arm(p, side):
        sleeve(p, side)
        blob(p, (X(side, 0.78), 1.05, 0.02), (0.3, 0.26, 0.3), power=0.55)

    def right_arm(p, side):
        sleeve(p, side)
        x = X(side, 0.78)
        loft(p, [S(1.17, 0.1, 0.1, x, 0.02, 1), S(1.05, 0.1, 0.1, x, 0.02, 1)], seg=16, tag="end")
        spine = []
        for k in range(17):   # a hook: down, then curling forward and up
            a = math.pi * 1.25 * k / 16
            spine.append((x, 1.0 - 0.1 * math.sin(a) - 0.06, 0.02 + 0.1 - 0.1 * math.cos(a)))
        spine = [(x, 1.06, 0.02)] + spine
        bent_tube(p, spine, lambda t: 0.035 * (1 - 0.6 * t) + 0.012, seg=10)

    def leg(p, side):     # trousers and a big boot
        x = X(side, 0.25)
        loft(p, [S(1.0, 0.25, 0.25, x), S(0.6, 0.24, 0.25, x), S(0.38, 0.27, 0.28, x, 0.01), S(0.12, 0.27, 0.3, x, 0.04),
                 S(0.0, 0.26, 0.33, x, 0.07)])

    def peg_leg(p, side):  # trousers to the knee, then a wooden peg
        x = X(side, 0.25)
        loft(p, [S(1.0, 0.25, 0.25, x), S(0.62, 0.24, 0.25, x), S(0.48, 0.25, 0.26, x), S(0.44, 0.2, 0.2, x)])
        loft(p, [S(0.46, 0.12, 0.12, x, 0, 1), S(0.3, 0.1, 0.1, x, 0, 1), S(0.06, 0.07, 0.07, x, 0, 1),
                 S(0.0, 0.08, 0.08, x, 0, 1)], seg=16, tag="end")
    return body(torso, left_arm, peg_leg, right_arm=right_arm, right_leg=leg)


# Heavyweight: broad shoulders, a big chest and a narrow waist, thick arms with fists, big shoes.
def heavyweight():
    def torso(p, _):
        loft(p, [S(2.04, 0.46, 0.24), S(1.95, 0.6, 0.3), S(1.72, 0.6, 0.31, cz=0.03), S(1.4, 0.5, 0.27, cz=0.01),
                 S(1.12, 0.43, 0.25), S(0.98, 0.45, 0.26)])

    def arm(p, side):
        x = X(side, 0.84)
        loft(p, [S(2.06, 0.24, 0.24, x), S(1.92, 0.29, 0.28, x), S(1.6, 0.25, 0.25, x), S(1.38, 0.23, 0.23, x),
                 S(1.18, 0.21, 0.22, x), S(1.08, 0.24, 0.25, x, 0.01, 0.4), S(0.9, 0.24, 0.25, x, 0.01, 0.4)])

    def leg(p, side):
        x = X(side, 0.26)
        loft(p, [S(1.0, 0.26, 0.27, x), S(0.62, 0.25, 0.27, x), S(0.3, 0.23, 0.25, x), S(0.16, 0.27, 0.33, x, 0.06, 0.4),
                 S(0.0, 0.27, 0.34, x, 0.07, 0.4)])
    return body(torso, arm, leg)


# Block Pal: a boxy toy-like body, mitten hands with a thumb, round chunky shoes.
def block_pal():
    def torso(p, _):
        loft(p, [S(2.0, 0.42, 0.24, p=0.25), S(1.97, 0.5, 0.26, p=0.25), S(1.2, 0.46, 0.25, p=0.25),
                 S(1.0, 0.46, 0.25, p=0.25)])

    def arm(p, side):
        x = X(side, 0.74)
        loft(p, [S(2.0, 0.2, 0.2, x, p=0.3), S(1.95, 0.23, 0.23, x, p=0.3), S(1.25, 0.21, 0.21, x, p=0.3),
                 S(1.2, 0.2, 0.2, x, p=0.3)])
        blob(p, (X(side, 0.75), 1.07, 0.03), (0.26, 0.28, 0.32), power=0.5)            # the mitten
        blob(p, (X(side, 0.75) - side * 0.12, 1.11, 0.1), (0.1, 0.14, 0.11), power=0.7)  # the thumb (inside)

    def leg(p, side):
        x = X(side, 0.25)
        loft(p, [S(1.0, 0.24, 0.24, x, p=0.3), S(0.28, 0.22, 0.22, x, p=0.3), S(0.24, 0.21, 0.21, x, p=0.3)])
        blob(p, (x, 0.13, 0.08), (0.46, 0.26, 0.62), power=0.55, tag="cloth")           # the shoe
    return body(torso, arm, leg)


# Round Buddy: a big round tummy, short arms with round hands, little legs and round feet.
def round_buddy():
    def torso(p, _):
        loft(p, [S(2.02, 0.36, 0.22, p=0.9), S(1.85, 0.56, 0.36, cz=0.04, p=0.85), S(1.5, 0.66, 0.46, cz=0.1, p=0.85),
                 S(1.15, 0.58, 0.4, cz=0.06, p=0.85), S(0.96, 0.4, 0.26, p=0.9)])

    def arm(p, side):
        x = X(side, 0.86)
        loft(p, [S(2.0, 0.18, 0.18, x, p=0.9), S(1.9, 0.22, 0.22, x, p=0.9), S(1.5, 0.2, 0.2, x, p=0.9),
                 S(1.35, 0.2, 0.2, x, p=0.9)])
        blob(p, (x, 1.25, 0.0), (0.3, 0.28, 0.3), power=0.9)

    def leg(p, side):
        x = X(side, 0.27)
        loft(p, [S(1.0, 0.25, 0.25, x, p=0.9), S(0.4, 0.22, 0.22, x, p=0.9), S(0.25, 0.22, 0.22, x, p=0.9)])
        blob(p, (x, 0.13, 0.06), (0.44, 0.26, 0.56), power=0.85, tag="cloth")
    return body(torso, arm, leg)


# Noodle: tall and thin, long skinny arms and legs.
def noodle():
    def torso(p, _):
        loft(p, [S(2.0, 0.3, 0.17), S(1.93, 0.37, 0.19), S(1.5, 0.33, 0.18), S(1.08, 0.3, 0.17), S(0.98, 0.32, 0.18)])

    def arm(p, side):
        x = X(side, 0.55)
        loft(p, [S(2.0, 0.14, 0.14, x, p=0.8), S(1.92, 0.15, 0.15, x, p=0.8), S(1.2, 0.12, 0.12, x, p=0.8),
                 S(1.0, 0.13, 0.13, x, p=0.8), S(0.86, 0.11, 0.12, x, p=0.8)])

    def leg(p, side):
        x = X(side, 0.17)
        loft(p, [S(1.0, 0.16, 0.16, x, p=0.8), S(0.5, 0.13, 0.13, x, p=0.8), S(0.12, 0.12, 0.13, x, p=0.8),
                 S(0.06, 0.14, 0.24, x, 0.07, 0.6), S(0.0, 0.14, 0.25, x, 0.08, 0.6)])
    return body(torso, arm, leg)


# Iron Guard: armour shapes: a chest plate, a skirt of plates, big round shoulder guards,
# wide gauntlets, knee guards and pointed boots.
def iron_guard():
    def torso(p, _):
        loft(p, [S(2.03, 0.42, 0.22), S(1.94, 0.53, 0.28), S(1.65, 0.52, 0.31, cz=0.04, p=0.7), S(1.3, 0.45, 0.27, cz=0.02, p=0.7),
                 S(1.1, 0.44, 0.25), S(1.04, 0.52, 0.29), S(0.84, 0.58, 0.33)])

    def arm(p, side):
        x = X(side, 0.8)
        loft(p, [S(2.12, 0.08, 0.1, x - side * 0.02, p=1), S(2.08, 0.28, 0.27, x, p=0.9), S(1.94, 0.35, 0.33, x, p=0.9),
                 S(1.78, 0.33, 0.31, x, p=0.9), S(1.72, 0.22, 0.22, x), S(1.4, 0.21, 0.21, x), S(1.3, 0.21, 0.21, x),
                 S(1.18, 0.29, 0.29, x, 0, 0.7), S(1.12, 0.29, 0.29, x, 0, 0.7)])
        blob(p, (x, 1.02, 0.01), (0.3, 0.24, 0.3), power=0.45)

    def leg(p, side):
        x = X(side, 0.26)
        loft(p, [S(1.0, 0.25, 0.25, x), S(0.62, 0.24, 0.25, x), S(0.56, 0.25, 0.29, x, 0.04, 0.8), S(0.46, 0.25, 0.3, x, 0.05, 0.8),
                 S(0.4, 0.24, 0.25, x), S(0.18, 0.25, 0.26, x), S(0.08, 0.26, 0.36, x, 0.08, 0.6), S(0.0, 0.24, 0.38, x, 0.1, 0.6)])
    return body(torso, arm, leg)


# Robo Frame: a machine body: a box chest on a thin waist, ball shoulders and joints,
# block arms ending in clamp hands, block legs on flat feet.
def robo_frame():
    def torso(p, _):
        loft(p, [S(2.0, 0.44, 0.24, p=0.2), S(1.96, 0.52, 0.28, p=0.2), S(1.45, 0.5, 0.28, p=0.2), S(1.38, 0.3, 0.2, p=0.6),
                 S(1.2, 0.26, 0.17, p=0.6), S(1.12, 0.42, 0.24, p=0.25), S(0.98, 0.44, 0.25, p=0.25)])

    def arm(p, side):
        x = X(side, 0.8)
        blob(p, (x, 1.88, 0.0), (0.36, 0.34, 0.36), power=0.9, tag="cloth")      # shoulder ball
        loft(p, [S(1.74, 0.14, 0.14, x, p=0.3), S(1.48, 0.14, 0.14, x, p=0.3)])
        blob(p, (x, 1.45, 0.0), (0.24, 0.2, 0.24), power=0.9, tag="cloth")      # elbow
        loft(p, [S(1.4, 0.2, 0.2, x, p=0.25), S(1.12, 0.22, 0.22, x, p=0.25), S(1.08, 0.18, 0.18, x, p=0.25)])
        for dz in (-1, 1):   # the clamp's two fingers
            loft(p, [S(1.09, 0.06, 0.05, x, dz * 0.1, 0.4), S(0.98, 0.06, 0.06, x, dz * 0.12, 0.4),
                     S(0.9, 0.05, 0.05, x, dz * 0.07, 0.4)], seg=12, tag="end")

    def leg(p, side):
        x = X(side, 0.26)
        loft(p, [S(1.0, 0.24, 0.24, x, p=0.25), S(0.62, 0.22, 0.22, x, p=0.25), S(0.58, 0.18, 0.18, x, p=0.25)])
        blob(p, (x, 0.53, 0.0), (0.26, 0.18, 0.26), power=0.9, tag="cloth")     # knee
        loft(p, [S(0.48, 0.22, 0.22, x, p=0.25), S(0.14, 0.24, 0.24, x, p=0.25), S(0.12, 0.26, 0.34, x, 0.06, 0.2),
                 S(0.0, 0.27, 0.36, x, 0.07, 0.2)])
    return body(torso, arm, leg)


# Mystic Robe: a long robe flaring out past the hips, wide bell sleeves, the legs as the
# robe's lower half.
def mystic_robe():
    def torso(p, _):
        loft(p, [S(2.02, 0.4, 0.22), S(1.93, 0.5, 0.26), S(1.5, 0.48, 0.26), S(1.15, 0.5, 0.28), S(0.85, 0.58, 0.33),
                 S(0.72, 0.6, 0.35)])

    def arm(p, side):
        x = X(side, 0.78)
        loft(p, [S(2.02, 0.21, 0.21, x), S(1.88, 0.25, 0.25, x), S(1.5, 0.27, 0.27, x), S(1.2, 0.33, 0.33, x, 0.02, 0.9),
                 S(1.02, 0.36, 0.36, x, 0.04, 0.9), S(0.98, 0.35, 0.35, x, 0.04, 0.9)])
        blob(p, (x, 1.0, 0.03), (0.22, 0.2, 0.22), power=0.6)

    def leg(p, side):
        x = X(side, 0.27)
        loft(p, [S(1.0, 0.27, 0.28, x), S(0.5, 0.29, 0.31, x), S(0.08, 0.31, 0.34, x, 0.01), S(0.0, 0.3, 0.33, x, 0.01)])
    return body(torso, arm, leg)


BUNDLES = [   # id, name, price, description, the body
    ("sea-dog", "Salty Sea Dog", 200,
     "Arr! A long sailor's shirt, puffy sleeves with wide cuffs, a hook for a hand and a wooden peg leg. Wear any shirt and pants on it.", sea_dog),
    ("heavyweight", "Heavyweight", 250,
     "Broad shoulders, a big chest, thick arms with fists and big shoes. Wear any shirt and pants on it.", heavyweight),
    ("block-pal", "Block Pal", 150,
     "A boxy toy-style body with mitten hands and chunky round shoes. Wear any shirt and pants on it.", block_pal),
    ("round-buddy", "Round Buddy", 150,
     "A big round tummy, short arms with round hands and little round feet. Wear any shirt and pants on it.", round_buddy),
    ("noodle", "Noodle", 100,
     "Tall and thin, with long skinny arms and legs. Wear any shirt and pants on it.", noodle),
    ("iron-guard", "Iron Guard", 300,
     "Armour shapes: a chest plate, big round shoulder guards, wide gauntlets, knee guards and pointed boots. Wear any shirt and pants on it.", iron_guard),
    ("robo-frame", "Robo Frame", 250,
     "A machine body: ball joints, block arms with clamp hands, and flat robot feet. Wear any shirt and pants on it.", robo_frame),
    ("mystic-robe", "Mystic Robe", 200,
     "A long robe that flares out past the hips and wide bell sleeves, for wizards and monks. Wear any shirt and pants on it.", mystic_robe),
]


def build():
    items = []
    for key, name, price, desc, make in BUNDLES:
        items.append({"id": "item-body-" + key, "kind": "bundle", "name": name, "description": desc, "price": price,
                      "bundle": {"items": [], "body": make()}})
    return items


# --- pictures: a small software renderer (the body wearing a test pattern, and the classic head) ---
def checker_template():
    """A blue checker over every box (like a UV test), see-through elsewhere."""
    px = np.zeros((int(TH), int(TW), 4))
    yy, xx = np.mgrid[0:int(TH), 0:int(TW)]
    chk = ((xx // 8 + yy // 8) % 2).astype(float)
    col = np.stack([0.25 + 0.15 * chk, 0.45 + 0.4 * chk, 0.95 - 0.05 * chk], -1)
    for boxes in (TORSO, RIGHT, LEFT):
        for name, (x, y, w, h) in boxes.items():
            if name == "down" and boxes is not TORSO: continue   # (hands and pegs: body colour)
            px[y:y + h, x:x + w, :3] = col[y:y + h, x:x + w]
            px[y:y + h, x:x + w, 3] = 1
    return px


def load_head():
    text = (ROOT / "assets/models/player.obj").read_text()
    verts, faces, cur = [], [], None
    for line in text.splitlines():
        if line.startswith("o "): cur = line[2:].strip()
        elif line.startswith("v "): verts.append([float(x) for x in line.split()[1:4]])
        elif line.startswith("f ") and cur == "Head":
            faces.append([int(t.split("/")[0]) - 1 for t in line.split()[1:]])
    used = sorted({i for f in faces for i in f})
    m = {q: n for n, q in enumerate(used)}
    v = np.array([verts[q] for q in used]) * 0.5
    lo, hi = v.min(0), v.max(0)
    v = (v - (lo + hi) / 2) / (hi - lo) * np.array([0.72, 0.65, 0.72]) + np.array([0, 2.325, 0])
    return v, [[m[q] for q in f] for f in faces]


def render(body_parts, size=512, view=(0.55, 0.3, 1.0), colors=None):
    tex = checker_template()
    colors = colors or {"Head": (0.96, 0.8, 0.65), "Torso": (0.96, 0.8, 0.65), "Left Arm": (0.96, 0.8, 0.65),
                        "Right Arm": (0.96, 0.8, 0.65), "Left Leg": (0.96, 0.8, 0.65), "Right Leg": (0.96, 0.8, 0.65)}
    tris = []   # (3 points, 3 uvs or None, colour)
    hv, hf = load_head()
    for f in hf:
        for i in range(1, len(f) - 1):
            tris.append((hv[[f[0], f[i], f[i + 1]]], None, np.array(colors["Head"])))
    for name, j in body_parts.items():
        u = np.array(j["v"]).reshape(-1, 3) * np.array(j["size"]) + np.array(j["pos"])
        for f, uv in zip(j["f"], j["uv"]):
            uvp = np.array(uv).reshape(-1, 2)
            for i in range(1, len(f) - 1):
                tris.append((u[[f[0], f[i], f[i + 1]]], uvp[[0, i, i + 1]], np.array(colors[name])))
    W = size * 2
    eye_dir = np.array(view, float); eye_dir /= np.linalg.norm(eye_dir)
    c = np.array([0, 1.3, 0]); fwd = -eye_dir
    right = np.cross(fwd, [0, 1, 0]); right /= np.linalg.norm(right); up = np.cross(right, fwd)
    dist = 7.5; eye = c + eye_dir * dist
    f_ = (W / 2) / (1.75 / dist)
    img = np.zeros((W, W, 3)); img[:] = (0.95, 0.96, 0.97)
    zb = np.full((W, W), np.inf)
    light = np.array([0.4, 0.8, 0.6]); light /= np.linalg.norm(light)
    for P, uv, col in tris:
        rel = P - eye; cz = rel @ fwd
        x = W / 2 + (rel @ right) / cz * f_; y = W / 2 - (rel @ up) / cz * f_
        area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])
        if abs(area) < 1e-9: continue
        n = np.cross(P[1] - P[0], P[2] - P[0]); n /= (np.linalg.norm(n) or 1)
        if n @ fwd > 0: n = -n
        x0, x1 = int(max(0, np.floor(x.min()))), int(min(W - 1, np.ceil(x.max())))
        y0, y1 = int(max(0, np.floor(y.min()))), int(min(W - 1, np.ceil(y.max())))
        if x0 > x1 or y0 > y1: continue
        py, px = np.mgrid[y0:y1 + 1, x0:x1 + 1] + 0.5
        w0 = ((x[1] - px) * (y[2] - py) - (x[2] - px) * (y[1] - py)) / area
        w1 = ((x[2] - px) * (y[0] - py) - (x[0] - px) * (y[2] - py)) / area
        w2 = 1 - w0 - w1
        inside = (w0 >= -1e-6) & (w1 >= -1e-6) & (w2 >= -1e-6)
        if not inside.any(): continue
        depth = w0 * cz[0] + w1 * cz[1] + w2 * cz[2]
        sub = zb[y0:y1 + 1, x0:x1 + 1]
        ok = inside & (depth < sub)
        if not ok.any(): continue
        base = np.broadcast_to(col, ok.shape + (3,)).copy()
        if uv is not None:
            u = w0 * uv[0, 0] + w1 * uv[1, 0] + w2 * uv[2, 0]
            v = w0 * uv[0, 1] + w1 * uv[1, 1] + w2 * uv[2, 1]
            tx = np.clip((u * TW).astype(int), 0, int(TW) - 1); ty = np.clip(((1 - v) * TH).astype(int), 0, int(TH) - 1)
            t = tex[ty, tx]
            base = base * (1 - t[..., 3:]) + t[..., :3] * t[..., 3:]
        shade = 0.45 + 0.6 * max(0.0, float(n @ light))
        img[y0:y1 + 1, x0:x1 + 1][ok] = np.clip(base[ok] * shade, 0, 1)
        sub[ok] = depth[ok]
    return Image.fromarray((img * 255).astype(np.uint8)).resize((size, size), Image.LANCZOS)


def main():
    items = build()
    out = {"format": "gbitems", "version": 1, "event": "Body bundles",
           "note": "Made by tools/make_body_bundles.py (shapes made in code). Don't edit by hand.",
           "decals": [], "items": items}
    OUT.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(out, separators=(",", ":"))
    OUT.write_text(text)
    print(f"wrote {OUT.relative_to(ROOT)}: {len(items)} bundles, {len(text) // 1024} KB")
    for it in items:
        b = it["bundle"]["body"]
        print(f"  {it['id']}: " + ", ".join(f"{k} {len(v['v']) // 3}" for k, v in b.items()))
    if "--preview" in sys.argv:
        d = Path(sys.argv[sys.argv.index("--preview") + 1])
        d.mkdir(parents=True, exist_ok=True)
        for it in items:
            front = render(it["bundle"]["body"])
            back = render(it["bundle"]["body"], view=(-0.6, 0.25, -1.0))
            pic = Image.new("RGB", (1024, 512)); pic.paste(front, (0, 0)); pic.paste(back, (512, 0))
            pic.save(d / (it["id"][len("item-body-"):] + ".png"))
        print("pictures in", d)


if __name__ == "__main__":
    main()
