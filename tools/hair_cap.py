"""The scalp that mesh hair is built on (tools/make_wardrobe_items.py and tools/make_mesh_catalog.py).

The character's head is a round-topped cylinder: 0.36 studs round, its flat top 2.65 up, the
top edge rounded off with a 0.1 radius. Hair that floats a long way off it reads as a helmet, so
the cap follows the head itself, only a little way out (a touch more on the crown, for a soft
dome), and everything else (locks, spikes, tails) is laid on top of it.

A point on the cap is given by theta (0 = the face, +pi/2 = the character's left) and v: 0 at
the crown, 1 where the rounded top edge meets the side (2.55 up), more is further down the side
(each 0.1 of v past 1 is 0.05 studs).
"""
import math

import numpy as np

HEAD_TOP, RIM_Y, RIM_R, SIDE_R = 2.65, 2.55, 0.10, 0.36
FLAT = SIDE_R - RIM_R                 # the flat part of the top, out to the rounded edge
ARC = FLAT + RIM_R * math.pi / 2      # crown to the side, along the head
HEAD_C = np.array((0.0, 2.325, 0.0))


def gap(v):
    """How far the cap sits off the head: close at the sides, a little more over the top and
    its rounded edge, so the top is a soft dome and not the head's flat top."""
    return 0.008 + 0.024 * max(0.0, 1.0 - min(1.0, v) ** 2)


def _profile(v):
    """(distance out from the head's axis, height, outward normal (dr, dy)) on the head itself."""
    if v <= 1.0:
        s = v * ARC
        if s <= FLAT:
            return s, HEAD_TOP, (0.0, 1.0)
        a = (s - FLAT) / RIM_R
        return FLAT + RIM_R * math.sin(a), RIM_Y + RIM_R * math.cos(a), (math.sin(a), math.cos(a))
    return SIDE_R, RIM_Y - 0.5 * (v - 1.0), (1.0, 0.0)


def _back(th):
    return 1.0 + 0.03 * max(0.0, -math.cos(th))   # a touch fuller at the back, like a skull


def point(th, v, off=0.0):
    """The cap point (and its outward direction) at theta, v, moved `off` further out."""
    r, y, (nr, ny) = _profile(max(0.0, v))
    g = gap(v) + off
    r, y = r + nr * g, y + ny * g
    r *= _back(th)
    s, c = math.sin(th), math.cos(th)
    return np.array((r * s, y, r * c)), np.array((nr * s, ny, nr * c))


def v_at(h):
    """The v at height h (on the side, or round the top edge)."""
    if h <= RIM_Y: return 1.0 + (RIM_Y - h) / 0.5
    a = math.acos(min(1.0, (h - RIM_Y) / RIM_R))
    return min(1.0, (FLAT + RIM_R * a) / ARC)


# The cap's outline, as a polyline in (distance out, height), for pushing points out of it.
_VS = np.concatenate([np.linspace(0, 1, 60), np.linspace(1.0, 4.0, 40)[1:]])
_OUT = np.array([[_profile(v)[0] + _profile(v)[2][0] * gap(v), _profile(v)[1] + _profile(v)[2][1] * gap(v)] for v in _VS])
_NRM = np.array([_profile(v)[2] for v in _VS])


def keep_out(p, margin=0.02):
    """Pushes a point that is inside (or too close to) the cap out to `margin` above it."""
    p = np.array(p, float)
    d = math.hypot(p[0], p[2])
    th = math.atan2(p[0], p[2]) if d > 1e-9 else 0.0
    q = np.array((d / _back(th), p[1]))
    k = int(np.argmin(((_OUT - q) ** 2).sum(1)))
    above = float(np.dot(q - _OUT[k], _NRM[k]))
    if above >= margin or (k == len(_VS) - 1 and q[1] < _OUT[-1][1]): return p
    q = q + _NRM[k] * (margin - above)
    dd = q[0] * _back(th)
    return np.array((dd * math.sin(th), q[1], dd * math.cos(th)))


def ray(center, direction, off=0.0):
    """Where the line from `center` along `direction` meets the cap (moved `off` out), and the
    cap's outward direction there."""
    c = np.array(center, float)
    d = np.array(direction, float)
    d /= np.linalg.norm(d) or 1
    dr, dy = math.hypot(d[0], d[2]), d[1]
    th = math.atan2(d[0], d[2]) if dr > 1e-9 else 0.0
    best = None
    for k in range(len(_VS) - 1):   # the outline's segments, in the plane of the ray
        a, b = _OUT[k], _OUT[k + 1]
        # c + t (dr, dy) = a + u (b - a), in (distance / back, height)
        bk = _back(th)
        m = np.array([[dr / bk, -(b[0] - a[0])], [dy, -(b[1] - a[1])]])
        if abs(np.linalg.det(m)) < 1e-12: continue
        t, u = np.linalg.solve(m, np.array((a[0] - 0.0, a[1] - c[1])))
        if t > 0 and -1e-9 <= u <= 1 + 1e-9 and (best is None or t > best[0]):
            best = (t, k, u)
    if best is None: return c + d * 0.4, d
    t, k, u = best
    n2 = _NRM[k] * (1 - u) + _NRM[k + 1] * u
    n2 /= np.linalg.norm(n2) or 1
    s, cc = math.sin(th), math.cos(th)
    n = np.array((n2[0] * s, n2[1], n2[0] * cc))
    return c + d * t + n * off, n
