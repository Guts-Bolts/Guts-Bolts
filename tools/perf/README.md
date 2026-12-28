# Performance report

Draws the same test world (a floor, 144 blocks, 6 lamps: the startup benchmark's world)
at every quality level, on the phone profile, with battery saver, and at High with one
costly effect taken away at a time. It writes how long a frame took, the most frames a
second that allows, how busy the graphics chip is at the frame limit (60, or 30 on
battery saver: less busy = less battery and heat), and the program's memory.

```sh
GB_PERF_REPORT=perf.txt ./GutsAndBoltsPlayer
# options: GB_PERF_SIZE=1920x1080  GB_PERF_FRAMES=30
```

On Linux without a screen: `xvfb-run -a env GB_PERF_REPORT=perf.txt ./GutsAndBoltsPlayer`.

Run it on the device you care about (a phone build, an old laptop) and compare lines:
the absolute numbers only mean something on the same machine. On a computer with no
real graphics chip (llvmpipe, SwiftShader) the processor does the drawing, so every
number is far bigger than on a phone, but which effects cost the most still shows.
"memory MB" is the whole program; with a software driver it includes the graphics memory.

It also has a "Medium, ... Low" line for each group: Medium is the level every computer
should manage (an Intel Celeron included), so those show what each part of Medium costs.

```sh
GB_PERF_ONLY=Medium GB_FRAME_PROFILE=1 GB_PERF_REPORT=perf.txt ./GutsAndBoltsPlayer
```

`GB_PERF_ONLY` keeps only the lines whose name has that text in it. With
`GB_FRAME_PROFILE=1` each line also lists where its frame went (shadows, solid parts,
see-through parts, bloom, the upscaler, tone mapping...), slowest first.

## Dynamic resolution and Auto (GraphicsSettings)

On a computer the Player measures how long the graphics chip itself takes to draw each
frame (an OpenGL timer query, `renderer/GpuTimer.h`). When that's over the frame's
budget, dynamic resolution draws fewer pixels (in 5% steps, never under half the
screen) and the upscaler fills them in; when there's time to spare it goes sharper
again. Auto only turns effects down once dynamic resolution is as low as it goes, and
never when the graphics chip is idle for most of the frame (then scripts or physics are
the slow part, and lower graphics wouldn't help). The first-start benchmark draws High,
then Medium, then Low for real instead of guessing them from High's time.
