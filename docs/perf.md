# Performance

GPU timestamps, release build, default camera of a built-in scene.

## Version 0.3: one pool of chunks

Voxels are in one buffer of chunks now and no longer in an image per model ([ADR-0034](adr/0034-chunk-pool.md)).
On the CPU renderer that is faster in every scene. Both versions, run alternately on the same machine:

| Date | Device | Scene | Resolution | 0.2.0, trace median | 0.3.0, trace median |
|---|---|---|---|---|---|
| 2026-12-23 | lavapipe on 4 cores | `default`, 512 voxels wide | 1080p | 2913 and 3191 ms | 1646 and 1706 ms |
| 2026-12-23 | the same | `models` | 1080p | 915 ms | 828 ms |
| 2026-12-23 | the same | `glass` | 1080p | 1833 ms | 1625 ms |
| 2026-12-23 | the same | 3000 groups that share 1 model | 1080p | not possible | 2420 ms |

4 or 5 samples each, 3 for the last row. **On the RTX 4080 this version has not been measured yet.** A GPU caches
images and buffers differently, so the gain there can be smaller, or none:

```bash
./build/release/bin/voxel-app --headless perf.png --size 1080p --samples 200
```

```bash
./build/release/bin/voxel-app --headless perf.png --scene models --size 1080p --samples 200
```

The target is a `trace` median of at most 33.3 ms for both (F10, and design v2 2 with 20 entities and no glass).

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
3. Try other workgroup sizes in `trace.comp` (8 × 8 now).

`upload` is at most 0.025 ms on the RTX 4080 while nothing changes. An edit of more than 8 MiB waits for the GPU once.
