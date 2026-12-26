# 0058: Settings for every pass, described once

**Decision.** Whatever costs time can be adjusted or switched off. Every setting is one entry in
`src/core/settings_info.cpp`, with its name, its group, a text, the pass that shows its cost, and whether changing it
compiles shaders. The Settings panel, the texts for scripts, `--set` and the tests all use this list. There are four
presets for each mode, and users can save their own and share them as files.

**Why.** How fast a scene is depends on the scene and on the GPU, and only the user knows what matters in it. Without one
common list, each new setting would have to be added in five places.

**Consequences**

- A setting that has no effect at the moment is greyed out and says why (`whyUnused`).
- The panel shows the time of a pass next to the setting that changes it.
- Resolution, display and the target for frames per second are not part of a preset, because they belong to the screen.
- `settings.json` has version 2, with settings for each mode. Version 1 is read as those of *Fast*. New defaults only count
  for what the file does not contain.
- Tests change each setting alone to both ends of its range, and random ones together.
