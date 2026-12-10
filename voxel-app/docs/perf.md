# Performance log (design §12)

GPU time of the `trace.comp` dispatch per sample, from timestamp queries,
headless, house scene (128×32×128 model, 51 k cubes), default camera.

| Date | Device | Resolution | Configuration | ms / sample |
|---|---|---|---|---|
| 2026-12-11 | RTX 4050 Laptop (580.178.04) | 1280×720 | primary + sun shadow + 1 AO ray | 1.40 |
| 2026-12-11 | RTX 4050 Laptop | 1920×1080 | same | 3.08 |
| 2026-12-11 | RTX 4050 Laptop | 1920×1080 | + `--reflections` | 7.60 |
| 2026-12-11 | llvmpipe (LLVM 20.1.2) | 320×180 | primary + shadow + AO | 42.7 |

Target F10: ≥ 30 fps at 1080p (33 ms) — met with a large margin.
