# Notes on light and atmosphere

How [design v4](design-v4.md) is built: where the program differs from it, what was chosen where it leaves room, and what was
checked. The decisions are in the records [0047 to 0058](adr/README.md). Each step of the design is a version of its own.

## 0.6.0: a steady and clean picture (step 0)

**What is new**

- The renderer is a list of [passes](adr/0048-pass-list.md) instead of one shader.
- A filter takes the grain out of ambient occlusion while something moves. It looks only at places on the same kind of
  face, and gets out of the way while the picture stands still.
- Every frame has new random numbers. Before, they began again with each change, so that a scene with waves showed the same
  grain all the time.
- [Automatic scale and two upscalers](adr/0052-resolution-and-upscaler.md).
- [Cheaper water](adr/0056-water.md).
- [Settings for every pass](adr/0058-settings-for-every-pass.md), presets, and presets of the user.
- `--preset`, `--set` and `--camera`, and `scripts/measure-views.sh`, which renders the eight views of the design.

**Differences from the design**

| Topic | What is built | Why |
|---|---|---|
| Upscaler (§7.5, §7.6) | Neither Arm ASR nor FSR 3.1, but our own | Both failed the test on Linux: [ADR-0052](adr/0052-resolution-and-upscaler.md) |
| Coarser levels of water (§6.2) | Built, but they are no measurable gain on the CPU renderer | The sea of the example is only 1024 columns wide |

**Choices**

- Resolution, scale, target and vertical sync are not part of a preset, apart from the limits of the scale.
- `--headless` always renders all pixels, unless `--set automatic_scale=on` or `render_scale` says something else. So its result does
  not depend on how fast the computer is.
- One ray for ambient occlusion serves both a transparent surface and what is seen through it. With many samples, the
  picture differs from 0.5.2 there by up to 7 of 255 in small areas.
- The night of the eight views is the example with the sun switched off, until it has a night of its own.

**Checked**

- With 64 samples and all new features off, the mean difference to 0.5.2 is below 0.1 of 255 in the scenes `test`,
  `default`, `glass` and `village`.
- Grain: `quality.the_filter_takes_the_grain_away` compares one sample with and without the filter with 256 samples. The seven
  views by day were looked at after 20 played frames at 640 × 360 on the CPU renderer. No grain was visible.
- Nothing leaves a trail: 15 frames after a lamp goes out, what is left is less than a tenth of the difference plus 0.7 of 255
  (`quality.nothing_leaves_a_trail`).
- Every setting alone at both ends of its range, and random combinations that change from frame to frame, without a
  message of the validation layer.
