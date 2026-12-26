# Performance

GPU timestamps, release build, default camera of a built-in scene.

## Version 0.7.0: path tracing, haze and sky

**Not measured on a real GPU yet.** On lavapipe with 4 cores, 640 × 360, 24 frames, 2026-12-26, median in ms for a whole frame.
Default settings, all pixels:

| View | 0.6.0, *Fast* | 0.7.0, *Fast* | 0.7.0, *Path traced* |
|---|---|---|---|
| Default | 243 | 303 | 1353 |
| Out to sea | 281 | 271 | 1911 |
| Low over the sea | 367 | 340 | 2446 |
| Straight down | 345 | 338 | 1789 |
| Inside of the tower | 398 | 397 | 972 |
| Night | 209 | 258 | 1142 |
| `village` | 282 | 224 | 1058 |
| Landscape | 197 | 161 | 743 |

The example does more now than in 0.6.0: a calculated sky, haze, two beams, exposure and glow. The last two views have nothing new in
them and show what the faster search brings. *Path traced* takes 2.5 to 7 times as long as *Fast*, and the sea is the slowest. The first
frame takes much longer in all of them, because the driver prepares the shaders.

Where the time goes inside of the tower, *Path traced*: paths 442 ms, shadow filter 136, haze grid 84, filter 77, first surfaces
62, earlier frames 30, haze 27, reflections of glass 24, shadows 21, sky 14, upscaler 14, resolve 12, exposure, glow and finish 15.

**Empty distances** ([ADR-0057](adr/0057-empty-distances.md)). The same picture bit by bit, median in ms:

| Scene | Pass | Before | After |
|---|---|---|---|
| `default` | First surfaces | 131 | 95 |
| `village` | First surfaces | 238 | 180 |
| `village` | Whole frame, *Fast* | 552 | 479 |
| Example | Paths | 685 | 590 |
| Example | Whole frame, *Path traced* | 1680 | 1478 |
| Example | Whole frame, *Fast* | 610 | 520 |

**A better tree over the groups** ([ADR-0054](adr/0054-ray-tracing-hardware.md)). `village` with 500 groups, *Path traced*, 640 × 360:
first surfaces from about 140 to about 80 ms, paths from about 980 to between 610 and 770 ms. The picture is the same bit by bit.

## Version 0.6.0: the eight views

Since 0.6, every version is measured from eight places: how the example starts, out to sea, low over the sea, straight down,
inside of the tower, the example by night, the `village` and the landscape. Nothing is judged by these numbers. They show what
became slower. This renders all of them, 600 frames each, and prints the GPU time of a whole frame:

```bash
SIZE=1080p FRAMES=600 scripts/measure-views.sh views
```

**Not measured on a real GPU yet.** On lavapipe with 4 cores, 640 × 360, 24 frames, 2026-12-26, median in ms:

| View | 0.5.2 | 0.6.0, all pixels | 0.6.0, *Low* with scale 67 % |
|---|---|---|---|
| Default | 172 | 243 | 125 |
| Out to sea | | 281 | 135 |
| Low over the sea | | 367 | 160 |
| Straight down | | 345 | 158 |
| Inside of the tower | | 398 | 188 |
| Night | | 209 | 105 |
| `village` | 196 | 282 | 166 |
| Landscape | 140 | 197 | 118 |

0.5.2 could not look from another place, so its other views are missing. With all pixels, 0.6.0 takes about 1.4 times as long on
the CPU: the filter and the temporal upscaler are new work, and the images between the passes have to be written and read.
What they give for it is a picture without grain, which 0.5.2 only reached with several samples per pixel.

## Version 0.5: the lighthouse

The targets of [design v3](design-v3.md) 12.1 are for the RTX 4080 laptop with the example project at 1080p. All three are
met. This plays ten seconds of it, 600 frames, and prints the times:

```bash
./build/release/bin/voxel-app --project examples/lighthouse --headless lighthouse.png --size 1080p --samples 1 --play 600
```

| Target | Value | Measured |
|---|---|---|
| Frame rate at 1 sample per pixel | At least 30 per second, so a `trace` median of at most 33.3 ms | **6.5 ms** on the RTX 4080 laptop |
| CPU time per frame for scripts, simulation, water and particles | At most 8 ms | **1.8 ms** on the same laptop, 4.2 ms on one core of a 2.1 GHz Xeon |
| Delay after pressing Play | Under 0.5 s | **0.03 s** on the Xeon: 4 ms for the copy and the scripts, 25 ms for the first frame, in which the coastline is found |

The run on the laptop, version 0.5.0 on Fedora 45, 2026-12-23. The camera stands behind the character on the beach, so other
views can cost more, and the editor's own panels are not included:

| What | Median | Worst |
|---|---|---|
| GPU upload | 0.18 ms | 0.28 ms |
| GPU trace | 6.46 ms | 9.55 ms |
| CPU play | 1.80 ms | 15.05 ms |

On the Xeon, the worst CPU time is that of the first frame, 25 ms. All others stay below 7 ms.

Most of the CPU time is the sea with its 1024 × 1024 columns. This and the following were measured on the Xeon:

| Water, four waves | Heights | Heights and shore contacts |
|---|---|---|
| 256 × 256 | 0.12 ms | 0.18 ms |
| 1024 × 1024 | 1.6 ms | 2.7 ms |
| 2048 × 2048 | 6.8 ms | 11.3 ms |

15,000 particles take 0.35 ms if they pass through everything and 2.7 ms if they touch voxels, and 3.6 ms more for the tree
that the GPU needs. Many groups, all with the same script and one character among them:

| Groups | Nothing moves | All of them turn | One ray of a script |
|---|---|---|---|
| 1000 | 0.3 ms | 1.3 ms | 0.1 ms |
| 4000 | 1.2 ms | 5.2 ms | 0.4 ms |
| 8000 | 3.0 ms | 11.2 ms | 0.9 ms |

**Scenes without anything new** look the same as in 0.4.1, bit by bit, and take as long, except that the very small scene
`test` is about 5 % slower. Both versions in turns, three times each, 8 samples each time:

| Date | Device | Scene | Resolution | 0.4.1, trace median | 0.5.0, trace median |
|---|---|---|---|---|---|
| 2026-12-23 | lavapipe on 4 cores | `default`, 512 voxels wide | 720p | 528, 598 and 754 ms | 524, 531 and 609 ms |
| 2026-12-23 | the same | `village` | 720p | 977, 1180 and 1213 ms | 963, 1077 and 1078 ms |
| 2026-12-23 | the same | `glass` | 720p | 694, 742 and 744 ms | 657, 706 and 730 ms |
| 2026-12-23 | the same | `test` | 720p | 260, 265 and 270 ms | 276, 277 and 281 ms |

**Version 0.5.1** crosses the empty part of a brick at once ([ADR-0036](adr/0036-chunk-pool.md)). Both versions in turns,
three times each, 5 samples each time. The same scene varies by up to 40 % here, so this shows only that nothing became
slower. Not measured on the RTX 4080 yet:

| Date | Device | Scene | Resolution | 0.5.0, trace median | 0.5.1, trace median |
|---|---|---|---|---|---|
| 2026-12-23 | lavapipe on 4 cores | `test` | 720p | 223, 236 and 248 ms | 167, 203 and 234 ms |
| 2026-12-23 | the same | `models` | 720p | 214, 218 and 304 ms | 196, 203 and 243 ms |
| 2026-12-23 | the same | `village` | 720p | 719, 766 and 834 ms | 696, 718 and 727 ms |
| 2026-12-23 | the same | `glass` | 720p | 529, 555 and 657 ms | 489, 493 and 496 ms |

The program compiles only the variant of the shader that the scene needs. Until the first picture of the scene `glass`,
in a very small image and without a cache of the driver, it takes 1.3 s instead of 1.6 s there.

The time that the editor needs for one frame while many groups are selected that are not linked:

| Selected groups | 0.5.0 | 0.5.1 |
|---|---|---|
| 500 | 49 ms | 0.6 ms |
| 1000 | 253 ms | 1.3 ms |

## Version 0.5.2: views across the sea

The lighthouse at 1080p with one sample per pixel, 3 frames after pressing Play. Both versions in turns, twice each, on
lavapipe on 4 cores, 2026-12-24. The better of the two medians. They say nothing certain about a GPU:

| View | 0.5.1, trace | 0.5.2, trace | |
|---|---|---|---|
| Default, towards the lighthouse | 1294 ms | 1338 ms | the same within the noise |
| From the start, out to sea (yaw 180°, pitch -20°) | 3161 ms | 2539 ms | -20 % |
| From the start, along the shore (yaw 270°, pitch -20°) | 2543 ms | 2191 ms | -14 % |
| From the corner of the sea, (500, 12, 500), yaw 45° | 3107 ms | 1586 ms | -49 % |
| Low over the sea, (0, 9, 200), yaw 270° | 3319 ms | 2325 ms | -30 % |

At 320 × 180 over the first 60 frames, the four views of the sea take 22 to 44 % less. The scenes `default`, `test`, `models`,
`village` and `glass` take as long as before. Compiling the shader takes as long, too, but with GPU-assisted validation 71 s
instead of 62 s for the scene `glass`. Not measured on the RTX 4080 yet.

The views of the sea still take up to 1.9 times as long as the default one: each pixel of water needs light on the surface
and on the ground below it.

## Version 0.4: the village

The target of [design v2.5](design-v2.5.md) 7.4 is a `trace` median of at most **33.3 ms** at 1080p on the RTX 4080
laptop, with 500 copies of 20 groups on 1024 × 1024 voxels of terrain. The built-in scene `village` is just that. The
target is met with much to spare:

| Date | Version | Device | Scene | Resolution | trace, median | trace, worst | upload, worst |
|---|---|---|---|---|---|---|---|
| 2026-12-23 | 0.4.0 | RTX 4080 Laptop, Fedora 45 | `village`, 200 samples | 1080p | 3.75 ms | 6.25 ms | 0.01 ms |
| 2026-12-23 | 0.4.1 | the same | the same | 1080p | **3.82 ms** | 6.47 ms | 0.00 ms |

```bash
./build/release/bin/voxel-app --headless village.png --scene village --size 1080p --samples 200
```

Not measured on that GPU yet: these two show whether two bytes per voxel and a buffer instead of images
([ADR-0036](adr/0036-chunk-pool.md)) cost anything there. The first one took 3.3 to 3.5 ms in version 0.1 (below):

```bash
./build/release/bin/voxel-app --headless perf.png --size 1080p --samples 200
```

```bash
./build/release/bin/voxel-app --headless perf.png --scene models --size 1080p --samples 200
```

On the CPU renderer, version 0.4 is about 4 % slower than 0.3 in the landscape and 13 % slower with many small groups.
Both versions, run in turns on the same machine, 4 samples each time:

| Date | Device | Scene | Resolution | 0.3.0, trace median | 0.4.0, trace median |
|---|---|---|---|---|---|
| 2026-12-23 | lavapipe on 4 cores | `default`, 512 voxels wide | 1080p | 1033 and 1027 ms | 1076 and 1073 ms |
| 2026-12-23 | the same | `models` | 1080p | 589 and 584 ms | 666 and 658 ms |
| 2026-12-23 | the same | `glass` | 1080p | 1205 and 1257 ms | 1158 and 1454 ms |
| 2026-12-23 | the same | `village` | 1080p | does not exist | 2016 and 2036 ms |

Version 0.4.1 finds chunks through a table with two levels ([ADR-0036](adr/0036-chunk-pool.md)). The additional lookup
costs about 2 % on the CPU renderer. The village on the RTX 4080 (above) agrees with that, with one run of each version.
On the CPU renderer, both versions in turns, three times each, 5 samples each time:

| Date | Device | Scene | Resolution | 0.4.0, trace median | 0.4.1, trace median |
|---|---|---|---|---|---|
| 2026-12-23 | lavapipe on 4 cores | `default`, 512 voxels wide | 1080p | 1068, 1132 and 1242 ms | 1114, 1121 and 1476 ms |
| 2026-12-23 | the same | `models` | 1080p | 653, 654 and 655 ms | 668, 668 and 673 ms |
| 2026-12-23 | the same | `village` | 1080p | 2005, 2014 and 2036 ms | 2048, 2068 and 2265 ms |

In return, edits do not depend on the distance between voxels any more. The time to prepare the GPU's data after an edit
that starts a new chunk, average of 40 edits and the worst one:

| Loose voxels | 0.4.0 | 0.4.1 |
|---|---|---|
| Close together | 0.01 ms, 0.06 ms | 0.01 ms, 0.10 ms |
| Also two in opposite corners of the world | 5.60 ms, 9.45 ms | 0.03 ms, 0.07 ms |
| Ground over the whole world, 65,536 chunks | 4.89 ms, 5.87 ms | 5.40 ms, 6.88 ms |

**The editor** itself needs little time on the CPU. Measured without rendering in the village, on one core of the same
machine:

| What | Time |
|---|---|
| One frame, also while painting | 0.1 to 0.3 ms; 1.7 ms at most |
| One frame with all 47.5 million loose voxels selected | 1.2 ms |
| Selecting all of them | 80 ms |
| Making a group of them, and undoing that | 480 ms and 50 ms |

## Version 0.3: one pool of chunks

Since version 0.3, voxels are in one buffer of chunks and no longer in an image per model. On the CPU renderer that was
faster in every scene:

| Date | Device | Scene | Resolution | 0.2.0, trace median | 0.3.0, trace median |
|---|---|---|---|---|---|
| 2026-12-23 | lavapipe on 4 cores | `default`, 512 voxels wide | 1080p | 2913 and 3191 ms | 1646 and 1706 ms |
| 2026-12-23 | the same | `models` | 1080p | 915 ms | 828 ms |
| 2026-12-23 | the same | `glass` | 1080p | 1833 ms | 1625 ms |

## Version 0.2 on the RTX 4080

Read from the Stats panel while editing, with vertical sync at 144 Hz:

| Date | Device | Scene | Resolution | trace |
|---|---|---|---|---|
| 2026-12-22 | RTX 4080 Laptop, Fedora 45 | a project with the MagicaVoxel model `monu6` | 1080p | 1.30 to 1.70 ms |

## One large model

The landscape, measured with the first version (0.1.0). Reproduce a row with:

```bash
./build/release/bin/voxel-app --headless perf.png --size 1080p --samples 200
```

The target is a `trace` median of at most 33.3 ms at 1080p on the RTX 4080 laptop (F10, design 12).
**It is met with a wide margin:** 3.5 ms in the slower of two runs, about a tenth of the budget. The design
also budgets 16.7 ms at 720p, where the median is 1.6 ms.

| Date | Device | Driver | Resolution | trace, median | trace, worst |
|---|---|---|---|---|---|
| 2026-12-22 | RTX 4080 Laptop, Fedora 45, run 1 | NVIDIA 620.73.04 | 1080p | 3.537 ms | 5.744 ms |
| 2026-12-22 | the same, run 2 | NVIDIA 620.73.04 | 1080p | 3.284 ms | 5.745 ms |
| 2026-12-22 | the same, run 1 | NVIDIA 620.73.04 | 720p | 1.607 ms | 2.690 ms |
| 2026-12-22 | the same, run 2 | NVIDIA 620.73.04 | 720p | 1.529 ms | 2.710 ms |
| 2026-12-22 | lavapipe on 4 cores of a 2.1 GHz Xeon | Mesa 25.2.8 | 1080p | 1781 ms | 2079 ms |
| 2026-12-22 | lavapipe on 4 cores of a 2.1 GHz Xeon | Mesa 25.2.8 | 720p | 793 ms | 893 ms |
| 2026-12-22 | the same, with `--reflections` | Mesa 25.2.8 | 720p | 1854 ms | 1894 ms |

The RTX 4080 rows have 200 samples each. They are headless, so the GUI pass is not included, and they cover
one camera position: other views can cost more. Not measured on the GPU yet: `--reflections`.

The lavapipe rows have 5 samples each. They say nothing about a GPU and only serve to notice regressions.

## If it is too slow

If a later change misses the target, in this order:

1. Render at 720p, or with *Match viewport*.
2. Lower *Max steps* in the **Settings** panel. It is the longest walk of a ray through the grid.
3. Look at the time of each pass in the **Settings** or **Stats** panel, and switch off what is not worth it.

`upload` is at most 0.025 ms on the RTX 4080 while nothing changes. An edit of more than 8 MiB waits for the GPU once.
