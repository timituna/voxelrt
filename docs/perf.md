# Performance

GPU timestamps, release build, default scene (512³), default camera. Reproduce a row with:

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

If a later change misses the target, in this order:

1. Render at 720p, or with *Match viewport*.
2. Lower `maxSteps` in *Scene settings*. It is the longest walk of a ray through the grid.
3. Try other workgroup sizes in `trace.comp` (8 × 8 now).

`upload` is at most 0.025 ms on the RTX 4080 while nothing changes. A large edit is spread over frames at 8 MiB per frame.
