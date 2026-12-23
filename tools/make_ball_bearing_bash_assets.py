#!/usr/bin/env python3
"""Makes Ball Bearing Bash's pictures and sounds (run from the repository root):
    python3 tools/make_ball_bearing_bash_assets.py

Everything here is drawn and synthesised by this script (maths, no AI, nothing
downloaded), so Guts and Bolts owns all of it. Output goes to games/Ball Bearing Bash/:

  marble_<name>.png   swirly glass-marble pictures for the balls (laid round a sphere:
                      left to right is round the middle, top to bottom is pole to pole)
  floor.png, hill.png, ramp.png, lobby.png   tile pictures for the arena
  roll.wav            a seamless rolling rumble (a script loops it, faster = higher)
  land.wav, jump.wav, gem.wav, bumper.wav, pad.wav, fall.wav, vote.wav

The same seed always gives the same files.
"""
import math
import wave
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "games" / "Ball Bearing Bash"
RATE = 44100
rng = np.random.default_rng(20261222)


# ---------------------------------------------------------------- noise helpers
def smooth_noise(h, w, cells, seed, wrap_x=True):
    """Value noise that tiles left-right (so it wraps round a sphere with no seam)."""
    r = np.random.default_rng(seed)
    gy, gx = cells
    grid = r.random((gy + 1, gx + (0 if wrap_x else 1)))
    ys = np.linspace(0, gy, h, endpoint=False)
    xs = np.linspace(0, gx, w, endpoint=False)
    y0 = np.floor(ys).astype(int)
    x0 = np.floor(xs).astype(int)
    fy = ys - y0
    fx = xs - x0
    fy = fy * fy * (3 - 2 * fy)
    fx = fx * fx * (3 - 2 * fx)
    x1 = (x0 + 1) % grid.shape[1]
    y1 = np.minimum(y0 + 1, gy)
    a = grid[y0][:, x0 % grid.shape[1]]
    b = grid[y0][:, x1]
    c = grid[y1][:, x0 % grid.shape[1]]
    d = grid[y1][:, x1]
    top = a + (b - a) * fx[None, :]
    bot = c + (d - c) * fx[None, :]
    return top + (bot - top) * fy[:, None]


def fbm(h, w, seed, octaves=4, base=(3, 6)):
    out = np.zeros((h, w))
    amp, total = 1.0, 0.0
    for o in range(octaves):
        cells = (base[0] * 2 ** o, base[1] * 2 ** o)
        out += amp * smooth_noise(h, w, cells, seed + o * 17)
        total += amp
        amp *= 0.5
    return out / total


def save_png(img, name):
    arr = np.clip(img * 255, 0, 255).astype(np.uint8)
    Image.fromarray(arr, "RGB").save(OUT / name, optimize=True)
    print("wrote", (OUT / name).relative_to(ROOT))


# ---------------------------------------------------------------- marbles
W, H = 512, 256


def marble(name, base, ribbons, seed, ribbon_count=3, sparkle=0.0, spots=None):
    """A glass marble: a tinted body with twisting coloured ribbons inside."""
    v = np.linspace(0, 1, H)[:, None]           # 0 top pole .. 1 bottom pole
    u = np.linspace(0, 1, W, endpoint=False)[None, :]
    lat = (v - 0.5) * math.pi
    warp = fbm(H, W, seed, octaves=4, base=(2, 4)) - 0.5
    img = np.ones((H, W, 3)) * np.array(base)
    # soft depth: darker towards the poles, like looking into glass
    img *= (0.78 + 0.22 * np.cos(lat))[..., None]
    for k in range(ribbon_count):
        col = np.array(ribbons[k % len(ribbons)])
        # a ribbon is a band that twists round the marble as it goes pole to pole
        phase = k / ribbon_count + 0.9 * np.sin(lat * 1.3 + k) + 1.1 * warp
        band = np.abs(((u * 2 + phase) % 1.0) - 0.5)
        width = 0.06 + 0.05 * (k % 2)
        a = np.clip(1 - band / width, 0, 1) ** 1.5
        img = img * (1 - a[..., None]) + col * a[..., None]
        # thin bright edge on each ribbon
        edge = np.clip(1 - np.abs(band - width) / 0.012, 0, 1) * 0.35
        img = img + edge[..., None]
    if spots is not None:
        s = fbm(H, W, seed + 99, octaves=3, base=(4, 8))
        mask = np.clip((s - 0.6) * 8, 0, 1)
        img = img * (1 - mask[..., None]) + np.array(spots) * mask[..., None]
    if sparkle:
        dots = rng.random((H, W)) > 1 - sparkle
        img[dots] = np.minimum(1, img[dots] + 0.6)
    img = np.clip(img, 0, 1) ** 1.45    # deep, rich colours: the shine stands out on them
    save_png(img, f"marble_{name}.png")
    icon(name, img)


def icon(name, tex, size=64):
    """A little round picture of the marble for the scoreboard: the texture wrapped on a
    lit sphere, with see-through corners."""
    ss = size * 3                                   # drawn big, then shrunk (smooth edges)
    y, x = np.mgrid[0:ss, 0:ss]
    nx, ny = (x + 0.5) / ss * 2 - 1, 1 - (y + 0.5) / ss * 2
    r2 = nx * nx + ny * ny
    inside = r2 <= 1
    nz = np.sqrt(np.clip(1 - r2, 0, 1))
    # turn it a bit so you see the swirls side-on
    tilt = 0.35
    ny2 = ny * math.cos(tilt) + nz * math.sin(tilt)
    nz2 = -ny * math.sin(tilt) + nz * math.cos(tilt)
    lon = (np.arctan2(nx, nz2) / (2 * math.pi)) % 1.0
    lat = np.arcsin(np.clip(ny2, -1, 1))
    tu = (lon * (W - 1)).astype(int)
    tv = ((0.5 - lat / math.pi) * (H - 1)).astype(int)
    col = tex[tv, tu]
    light = np.array([-0.45, 0.6, 0.65])
    light /= np.linalg.norm(light)
    diff = np.clip(nx * light[0] + ny * light[1] + nz * light[2], 0, 1)
    col = col * (0.45 + 0.6 * diff)[..., None]
    # a glassy highlight and a darker rim
    spec = np.clip(1 - np.hypot(nx + 0.35, ny - 0.4) / 0.28, 0, 1) ** 2
    col = col + spec[..., None] * 0.85
    col = col * (0.7 + 0.3 * nz)[..., None]
    rgba = np.zeros((ss, ss, 4))
    rgba[..., :3] = np.clip(col, 0, 1)
    rgba[..., 3] = inside
    big = Image.fromarray((rgba * 255).astype(np.uint8), "RGBA")
    big.resize((size, size), Image.LANCZOS).save(OUT / f"icon_{name}.png", optimize=True)
    print("wrote", (OUT / f"icon_{name}.png").relative_to(ROOT))


def shine():
    """How the marbles catch the light (an OrmMap: red = how open to the sky, green = roughness,
    blue = metalness). Nearly mirror smooth, and part metal so the reflections are strong."""
    save_png(np.ones((8, 8, 3)) * np.array([1.0, 0.05, 0.5]), "marble_shine.png")


def power_icons(size=96):
    """The round scoreboard-style pictures of the four power-ups."""
    big = size * 4

    def start(col):
        im = Image.new("RGBA", (big, big), (0, 0, 0, 0))
        d = ImageDraw.Draw(im)
        d.ellipse((6, 6, big - 6, big - 6), fill=tuple(int(c * 0.35) for c in col) + (255,), outline=col + (255,), width=16)
        return im, d

    def done(im, name):
        im.resize((size, size), Image.LANCZOS).save(OUT / f"power_{name}.png", optimize=True)
        print("wrote", (OUT / f"power_{name}.png").relative_to(ROOT))

    def p(*xy):
        return [(x * big, y * big) for x, y in xy]
    white = (245, 247, 252, 255)
    w = int(big * 0.06)
    im, d = start((255, 160, 40))
    d.line(p((.34, .76), (.66, .69), (.34, .60), (.66, .51), (.34, .43)), fill=white, width=w, joint="curve")
    d.polygon(p((.5, .14), (.70, .36), (.30, .36)), fill=(255, 190, 80, 255))
    done(im, "spring")
    im, d = start((255, 70, 60))
    for i, col in enumerate(((255, 110, 60, 255), (255, 170, 60, 255), (255, 230, 120, 255))):
        x = 0.24 + i * 0.17
        d.line(p((x, .28), (x + .18, .5), (x, .72)), fill=col, width=int(big * 0.08), joint="curve")
    done(im, "turbo")
    im, d = start((90, 170, 255))
    d.ellipse(p((.20, .20), (.80, .80)), fill=(196, 206, 222, 255))
    d.ellipse(p((.30, .28), (.48, .44)), fill=white)
    d.ellipse(p((.68, .66), (.86, .84)), fill=(90, 170, 255, 255))
    done(im, "big")
    im, d = start((90, 230, 130))
    d.ellipse(p((.13, .30), (.49, .42)), fill=white)
    d.ellipse(p((.51, .30), (.87, .42)), fill=white)
    d.rectangle(p((.475, .33), (.525, .56)), fill=white)
    d.ellipse(p((.33, .50), (.67, .84)), fill=(90, 230, 130, 255))
    done(im, "propeller")


def marbles():
    marble("ruby", (0.75, 0.08, 0.12), [(1, 0.85, 0.85), (1, 0.55, 0.2)], 11)
    marble("ocean", (0.08, 0.32, 0.8), [(0.85, 0.95, 1), (0.2, 0.85, 0.9)], 12)
    marble("sunburst", (0.95, 0.6, 0.08), [(1, 1, 0.7), (0.85, 0.2, 0.1)], 13)
    marble("amethyst", (0.45, 0.15, 0.75), [(0.95, 0.8, 1), (0.25, 0.9, 0.85)], 14, ribbon_count=4)
    marble("mint", (0.15, 0.72, 0.55), [(0.95, 1, 0.95), (0.1, 0.3, 0.6)], 15)
    marble("bubblegum", (0.95, 0.45, 0.7), [(1, 1, 1), (0.6, 0.2, 0.8)], 16, ribbon_count=4)
    marble("galaxy", (0.06, 0.05, 0.18), [(0.5, 0.3, 1), (0.2, 0.8, 1)], 17, sparkle=0.004)
    marble("lemon", (0.95, 0.88, 0.2), [(0.2, 0.55, 0.15), (1, 1, 1)], 18)
    marble("zombie", (0.2, 0.62, 0.12), [(0.55, 1, 0.3), (0.1, 0.25, 0.05)], 19, spots=(0.35, 0.18, 0.08))
    marble("hot", (0.95, 0.12, 0.05), [(1, 0.85, 0.15), (1, 0.45, 0.05)], 20, ribbon_count=5)


# ---------------------------------------------------------------- tiles
def tiles(name, size, count, a, b, line=(0.05, 0.05, 0.08), bevel=0.18, rings=False):
    """A grid of bevelled tiles in two colours (checked), seen straight down."""
    n = size
    y, x = np.mgrid[0:n, 0:n] / n
    cx, cy = (x * count) % 1.0, (y * count) % 1.0
    ix, iy = np.floor(x * count).astype(int), np.floor(y * count).astype(int)
    check = ((ix + iy) % 2)[..., None]
    img = np.array(a) * (1 - check) + np.array(b) * check
    # bevel: lighter on the top-left edge of each tile, darker bottom-right
    d = np.minimum.reduce([cx, cy, 1 - cx, 1 - cy])
    bev = np.clip(1 - d / (bevel * 0.5), 0, 1)
    light = np.where((cx < cy) & (cx + cy < 1) | (cy < cx) & (cx + cy < 1), 1, -1)
    img = img * (1 + (0.18 * bev * light)[..., None])
    groove = np.clip(1 - d / 0.03, 0, 1)[..., None]
    img = img * (1 - groove) + np.array(line) * groove
    if rings:
        r = np.hypot(x - 0.5, y - 0.5)
        band = (np.abs(((r * 10) % 1) - 0.5) < 0.04) & (r < 0.5)
        img[band] = img[band] * 0.7 + np.array([1, 0.85, 0.3]) * 0.3
    grain = (fbm(n, n, len(name), octaves=3, base=(8, 8)) - 0.5)[..., None] * 0.06
    save_png(img + grain, name)


def arena_tiles():
    tiles("floor.png", 1024, 24, (0.86, 0.88, 0.94), (0.34, 0.52, 0.86))
    tiles("hill.png", 512, 8, (1.0, 0.82, 0.3), (0.95, 0.55, 0.15), rings=True)
    tiles("ramp.png", 512, 6, (0.92, 0.92, 0.96), (0.78, 0.8, 0.86))
    tiles("lobby.png", 1024, 12, (0.95, 0.95, 0.97), (0.85, 0.2, 0.2))


# ---------------------------------------------------------------- sounds
def save_wav(samples, name):
    s = np.clip(samples, -1, 1)
    data = (s * 32000).astype(np.int16).tobytes()
    with wave.open(str(OUT / name), "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(RATE)
        f.writeframes(data)
    print("wrote", (OUT / name).relative_to(ROOT))


def t(seconds):
    return np.arange(int(seconds * RATE)) / RATE


def lowpass(x, cutoff):
    a = math.exp(-2 * math.pi * cutoff / RATE)
    y = np.empty_like(x)
    acc = 0.0
    for i, v in enumerate(x):
        acc = (1 - a) * v + a * acc
        y[i] = acc
    return y


def env(n, attack, decay):
    tt = np.arange(n) / RATE
    return np.minimum(1, tt / max(attack, 1e-4)) * np.exp(-tt / decay)


def sounds():
    # Rolling: low rumble + gritty texture, made to loop with no click.
    n = int(2.0 * RATE)
    noise = rng.standard_normal(n)
    rumble = lowpass(lowpass(noise, 220), 220) * 6
    grit = lowpass(noise, 1800) - lowpass(noise, 600)
    wob = 0.8 + 0.2 * np.sin(2 * math.pi * 3 * t(2.0))
    roll = (rumble * 0.8 + grit * 0.6) * wob
    fade = int(0.25 * RATE)   # crossfade the ends so it loops smoothly
    roll[:fade] = roll[:fade] * np.linspace(0, 1, fade) + roll[-fade:] * np.linspace(1, 0, fade)
    roll = roll[:-fade]
    save_wav(roll / np.max(np.abs(roll)) * 0.7, "roll.wav")

    # Landing: a short low thump with a glassy tick on top.
    n = int(0.35 * RATE)
    thump = np.sin(2 * math.pi * 70 * t(0.35) * (1 - 0.5 * t(0.35))) * env(n, 0.002, 0.08)
    tick = rng.standard_normal(n) * env(n, 0.0005, 0.01) * 0.5
    save_wav((thump + tick) * 0.9, "land.wav")

    # Jump: a quick rising "fwip".
    n = int(0.25 * RATE)
    tt = t(0.25)
    f = 300 + 900 * tt / 0.25
    jump = np.sin(2 * math.pi * np.cumsum(f) / RATE) * env(n, 0.005, 0.08) * 0.5
    jump += lowpass(rng.standard_normal(n), 3000) * env(n, 0.002, 0.05) * 0.4
    save_wav(jump, "jump.wav")

    # Gem: two bright bell notes.
    def bell(freq, length):
        n = int(length * RATE)
        tt = t(length)
        s = (np.sin(2 * math.pi * freq * tt) + 0.5 * np.sin(2 * math.pi * freq * 2.76 * tt) * np.exp(-tt * 8)
             + 0.25 * np.sin(2 * math.pi * freq * 5.4 * tt) * np.exp(-tt * 14))
        return s * env(n, 0.002, length / 3)
    g = np.zeros(int(0.6 * RATE))
    a = bell(1320, 0.5)
    b = bell(1760, 0.5)
    g[:len(a)] += a
    g[int(0.08 * RATE):int(0.08 * RATE) + len(b)] += b
    save_wav(g * 0.35, "gem.wav")

    # Bumper: a springy "boyoyoing".
    n = int(0.5 * RATE)
    tt = t(0.5)
    f = 180 + 60 * np.sin(2 * math.pi * 14 * tt) * np.exp(-tt * 5)
    bump = np.sin(2 * math.pi * np.cumsum(f) / RATE) * env(n, 0.002, 0.18)
    save_wav(bump * 0.8, "bumper.wav")

    # Jump pad: a big rising whoosh with a pop.
    n = int(0.6 * RATE)
    tt = t(0.6)
    f = 150 + 1400 * (tt / 0.6) ** 1.5
    pad = np.sin(2 * math.pi * np.cumsum(f) / RATE) * env(n, 0.01, 0.25) * 0.4
    pad += lowpass(rng.standard_normal(n), 2500) * env(n, 0.05, 0.2) * 0.5
    save_wav(pad, "pad.wav")

    # Falling off: a long falling whistle.
    n = int(1.0 * RATE)
    tt = t(1.0)
    f = 1400 * np.exp(-tt * 1.6) + 200
    fall = np.sin(2 * math.pi * np.cumsum(f) / RATE) * np.minimum(1, tt / 0.05) * np.exp(-tt * 1.5) * 0.4
    save_wav(fall, "fall.wav")

    # Vote / round start: a soft two-note chime.
    v = np.zeros(int(0.5 * RATE))
    a = bell(880, 0.4)
    b = bell(1175, 0.4)
    v[:len(a)] += a
    v[int(0.1 * RATE):int(0.1 * RATE) + len(b)] += b
    save_wav(v * 0.3, "vote.wav")

    # Picking up a power-up: three quick rising notes.
    v = np.zeros(int(0.55 * RATE))
    for i, freq in enumerate((660, 880, 1320)):
        a = bell(freq, 0.35)
        at = int(0.07 * i * RATE)
        v[at:at + len(a)] += a
    save_wav(v * 0.3, "power.wav")

    # Turbo: a burst of air over a rising buzz.
    n = int(0.9 * RATE)
    tt = t(0.9)
    f = 90 + 260 * (1 - np.exp(-tt * 5))
    v = lowpass(rng.standard_normal(n), 2600) * env(n, 0.01, 0.3) * 0.8
    v += np.tanh(3 * np.sin(2 * math.pi * np.cumsum(f) / RATE)) * env(n, 0.01, 0.25) * 0.25
    save_wav(v, "turbo.wav")

    # Big Bearing: a deep swelling wobble.
    n = int(0.7 * RATE)
    tt = t(0.7)
    f = 260 - 170 * tt / 0.7 + 25 * np.sin(2 * math.pi * 9 * tt)
    save_wav(np.sin(2 * math.pi * np.cumsum(f) / RATE) * env(n, 0.03, 0.3) * 0.8, "grow.wav")

    # Propeller: chopping blades that slow down.
    n = int(1.4 * RATE)
    tt = t(1.4)
    chop = (0.5 + 0.5 * np.sin(2 * math.pi * np.cumsum(26 - 8 * tt) / RATE)) ** 3
    save_wav(lowpass(rng.standard_normal(n), 900) * chop * np.minimum(1, tt / 0.05) * np.exp(-tt * 1.6) * 1.6, "propeller.wav")


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    marbles()
    shine()
    power_icons()
    arena_tiles()
    sounds()
