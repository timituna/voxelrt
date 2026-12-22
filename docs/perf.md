# Performance

GPU timestamps, release build, default scene (512³), default camera. Reproduce a row with:

```bash
./build/release/bin/voxel-app --headless perf.png --size 1080p --samples 200
```

The target is a `trace` median of at most 33.3 ms at 1080p on the RTX 4080 laptop (F10, design 12).

| Date | Device | Driver | Resolution | trace, median | trace, worst |
|---|---|---|---|---|---|
| | RTX 4080 Max-Q | | 1080p | *to be measured* | |
| | RTX 4080 Max-Q | | 720p | *to be measured* | |
| 2026-12-22 | lavapipe on 4 cores of a 2.1 GHz Xeon | Mesa 25.2.8 | 1080p | 1781 ms | 2079 ms |
| 2026-12-22 | lavapipe on 4 cores of a 2.1 GHz Xeon | Mesa 25.2.8 | 720p | 793 ms | 893 ms |
| 2026-12-22 | the same, with `--reflections` | Mesa 25.2.8 | 720p | 1854 ms | 1894 ms |

The lavapipe rows have 5 samples each. They say nothing about a GPU and only serve to notice regressions.

If the target is missed, in this order:

1. Render at 720p, or with *Match viewport*.
2. Lower `maxSteps` in *Scene settings*. It is the longest walk of a ray through the grid.
3. Try other workgroup sizes in `trace.comp` (8 × 8 now).

`upload` stays below 0.5 ms while nothing changes. A large edit is spread over frames at 8 MiB per frame.
