# Big games in Studio and in Play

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

## Pressing Play (December 2026)

`BigGameSpeedTests` also starts the game in the city and times 60 steps of it, every part
anchored as in most imported maps. It reports the middle step and the slowest one (a
check that runs now and then shows up there as a stutter). With `GB_FRAME_PROFILE=1` it
also prints each part of the step (`game: character`, `game: part physics`,
`game: water`, `game: sounds`...). `--play-frames N` times more steps.

| One step of Play | Before | After |
| --- | --- | --- |
| The middle step | 44-48 ms | 17-20 ms |
| The slowest step | 150-175 ms | 25-29 ms |
| The room echo check (twice a second) | 59 ms | 5 ms |

- **Where parts are, worked out on the way down.** `SceneNode::worldMatrix()` goes up
  through every parent each time. Physics (`Physics::gather`), rays (`raycastIf`) and the
  moving-part step (`stepParts`) walk the game from the top anyway, so they now pass each
  object's matrix down to its children (`worldMatrixUnder`). Same maths, same result.
  `Physics::boundsAt` / `obbAt` take a matrix that's already known.
- **Nothing moving, nothing to build.** `stepParts` first finds the unanchored parts; if
  there are none it stops before building any bodies.
- **The water** (`Liquid::scan`) still looks for taps and emitters every frame, but only
  works out the shape of every part while there is liquid about (pouring, drops in the
  air, or some in the last second). A game that never pours anything skips it from the
  start.
- **The character** (`Physics::moveCharacter`) picks out the parts near the move (where
  it starts and ends, plus room to step up and drop down) once, in the same order, and
  only checks those while the body stays in that space. If it gets pushed out of it,
  every part from there on is checked again, so the result is exactly the same as
  checking them all.
- **Rays.** A part that isn't anywhere near the line of a ray (a box around it, grown a
  little) is skipped before the costly inverse matrix. `raycastManyIf` casts several
  rays from one place in a single walk; the room echo check (`Acoustics::Listener`) sends
  its 18 rays that way. The speed test checks rays hit exactly the parts a plain check of
  every part finds, cast alone or together.

## Still to look at

`Physics::gather` still works out a box for every part every frame, even anchored ones
that never move; a cache of those would take most of what's left of `game: part physics`.
The character's checks for ladders and seats still look at every part.
