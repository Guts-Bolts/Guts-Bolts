# Big games in Studio

A whole game imported from another engine can have tens of thousands of parts. This page
says what Studio does every frame that grows with the size of the game, what was slow,
and how to check it stays fast.

## Measuring

- **Speed test:** `BigGameSpeedTests` (in CTest) builds a 20,000 part city, saves it as a
  place file, imports it, and times the things below. It fails if any is far over budget.
  `BigGameSpeedTests 50000 --report` tries a bigger city and only prints the numbers.
  `--keep city.rbxlx` also leaves the place file, to open in Studio.
- **Studio's own times:** start Studio with `GB_FRAME_PROFILE=1` and a test run that ends
  with a screenshot, and it prints the average time of each part of the frame when it
  closes, including `studio: undo check`, `studio: Explorer`, `studio: Properties`,
  `studio: 3D view` and `studio: whole frame`:

  ```sh
  xvfb-run -a env GB_FRAME_PROFILE=1 ./GutsAndBolts --open city.rbxlx --frames 120 --screenshot shot.ppm
  ```

  The same names show in the Live Profiler (View menu) while you work.

## What was slow, and what changed (December 2026)

Measured on the 20,000 part city, on a cloud computer with no graphics card (so drawing
numbers are much bigger than on a real one; the Studio-side ones are real):

| Every frame | Before | After |
| --- | --- | --- |
| Checking for changes for Undo | 125-200 ms | about 1 ms |
| Drawing the Explorer | 15-25 ms | about 1 ms |
| Sun shadows (base map plus 3 cascades) | 45 + 3 x 23 ms | 29 + 3 x 14 ms |
| The whole Studio frame | 610 ms | 240 ms |

- **Undo check** (`src/editor/ChangeWatch.h`). Studio spots changes by saving the whole
  game to text and comparing it with the last copy. That never misses anything, but it
  costs time for every object. Small games still do it every frame. On big ones (when the
  check takes over 3 ms) Studio takes a quick fingerprint of what's usually edited (the
  tree, names, positions, sizes, colours, materials, switches, meshes, scripts, pictures,
  attributes, tags, the game's settings and terrain, and everything about the selected
  objects) and only does the full check when the fingerprint changes. A safety net does
  it now and then while you aren't touching the mouse or keyboard, and Undo, Redo, Save
  and opening another game always catch up first.
- **Explorer** (`src/editor/panels/OutlinerPanel.cpp`). Only the rows in sight are
  drawn; rows out of sight just keep their space, so the scroll bar stays exactly the
  same. The search is worked out once a frame instead of again for every row.
- **Shadows** (`SceneRenderer::gatherShadowCasters`). What casts a shadow is worked out
  once a frame and shared by every shadow map and the lamp shadows. Copies of the same
  mesh are drawn in one go (the depth shader takes per-copy matrices), instead of one draw
  for every part in every map.
- **Where parts are** (`Transform::matrix`). Written out directly instead of three
  `glm::rotate` calls; about twice as fast, the same matrix (checked by the speed test).

## Still to look at

Playing a big game (Play in Studio, and the Player) has its own costs that grow with the
number of parts, even when they're all anchored: the water system's scan, the character's
checks against every part, and the part physics. They're next.
