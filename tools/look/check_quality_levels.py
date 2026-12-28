#!/usr/bin/env python3
"""Every graphics quality level must still show the map.

Takes a picture of a built-in game on each quality level (and on a couple of mixes,
like shadows switched off) and checks the ground really is drawn and lit, not black.
Very Low once showed only the glowing parts of every game: the rest of the map came out
as dark as the night sky (see worker/updates/back-from-the-dark.js).

    xvfb-run -a -s "-screen 0 1280x720x24" python3 tools/look/check_quality_levels.py build/GutsAndBoltsPlayer

Needs a screen (xvfb on Linux CI). The Player keeps its settings next to
itself (settings.json), so this swaps that file for each picture and puts yours back.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))

# Night Plaza is the hard case: at night the ground only shows where lamps and the moon
# light it, so a map that isn't lit properly disappears into the sky.
GAME = os.path.join(ROOT, "games", "Night Plaza.gbscene")

# (name, settings.json). Quality numbers are GraphicsSettings::Quality:
# Low 0, Medium 1, High 2, Epic 3, Custom 4, Auto 5, Very Low 6, Cinematic 7.
LEVELS = [
    ("Very Low", {"quality": 6}),
    ("Low", {"quality": 0}),
    ("Medium", {"quality": 1}),
    ("High", {"quality": 2}),
    ("Epic", {"quality": 3}),
    # Auto with a slow benchmark starts at its bottom step (Very Low).
    ("Auto (slow computer)", {"quality": 5, "benchGpu": "test", "benchMs": 99.0, "benchLevel": -1}),
    # A Custom mix with shadows off, like Auto's "Low (no shadows)" step.
    ("Custom, no shadows", {"quality": 4, "groups": [0, 0, 0, 0, 0, 0, 0, 0], "shadows": False}),
]

# Cinematic draws the same way as Epic but takes ~10 minutes a picture on a computer
# with no graphics card, so it's only checked with GB_QUALITY_ALL=1.
if os.environ.get("GB_QUALITY_ALL"):
    LEVELS.insert(5, ("Cinematic", {"quality": 7}))

# The ground in front of the player, left of the dance floor (in a 1280x720 picture).
BOX = (40, 430, 420, 660)
# Broken Very Low measured ~6 here; working levels measure 25-90.
MIN_BRIGHTNESS = 15.0


def read_ppm(path):
    """The Player's --screenshot writes a binary PPM (P6), whatever the file is called."""
    with open(path, "rb") as f:
        data = f.read()
    fields, pos = [], 0
    while len(fields) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b"#":
            pos = data.index(b"\n", pos) + 1
            continue
        end = pos
        while not data[end:end + 1].isspace():
            end += 1
        fields.append(data[pos:end])
        pos = end
    if fields[0] != b"P6":
        raise ValueError(f"{path} is not a P6 picture")
    w, h = int(fields[1]), int(fields[2])
    return w, h, data[pos + 1:]


def ground_brightness(path):
    w, h, px = read_ppm(path)
    x0, y0, x1, y1 = BOX
    total, n = 0.0, 0
    for y in range(y0 * h // 720, y1 * h // 720, 6):
        for x in range(x0 * w // 1280, x1 * w // 1280, 6):
            i = (y * w + x) * 3
            total += 0.299 * px[i] + 0.587 * px[i + 1] + 0.114 * px[i + 2]
            n += 1
    return total / max(n, 1)


def main():
    player = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "GutsAndBoltsPlayer"))
    out = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="gb-quality-")
    frames = os.environ.get("GB_QUALITY_FRAMES", "200")
    os.makedirs(out, exist_ok=True)
    settings = os.path.join(os.path.dirname(player), "settings.json")
    backup = settings + ".before-quality-check"
    had = os.path.exists(settings)
    if had:
        shutil.copyfile(settings, backup)
    failures = 0
    try:
        for name, cfg in LEVELS:
            with open(settings, "w") as f:
                json.dump(cfg, f)
            pic = os.path.join(out, "quality-" + name.lower().replace(" ", "-").replace(",", "").replace("(", "").replace(")", "") + ".ppm")
            try:
                subprocess.run([player, GAME, "--frames", frames, "--screenshot", pic],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
            except subprocess.TimeoutExpired:
                pass
            if not os.path.exists(pic):
                print(f"FAIL  {name}: no picture was taken")
                failures += 1
                continue
            b = ground_brightness(pic)
            ok = b >= MIN_BRIGHTNESS
            print(f"{'ok  ' if ok else 'FAIL'}  {name}: ground brightness {b:.1f} (needs {MIN_BRIGHTNESS:.0f}+)")
            failures += 0 if ok else 1
    finally:
        if had:
            shutil.move(backup, settings)
        elif os.path.exists(settings):
            os.remove(settings)
    print("pictures in", out)
    print("all passed" if not failures else f"FAILED: {failures}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
