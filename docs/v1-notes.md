# v1 notes

How v1 fills the gaps in [the design document](design.md) (v0.8), where it differs from it, and what it
does not do. If you disagree with a choice here, change it and move it into the design.

## Differences from the design

| Topic | What v1 does | Why |
|---|---|---|
| Location | The repository root is the project; there is no `voxel-app/` folder | The old tree is gone, so there is nothing to keep apart |
| `ResizeModel` (5.4) | Has an extra field, `restored` | The design says that its inverse brings back the cells a shrink removed, but the struct had nowhere to keep them |
| `glslc` flags (11.1) | Compiles to a temporary file, checks it with `spirv-val`, then renames it into `bin/shaders` | A running app can never load a half-written or invalid shader |
| Swapchain class (6.1) | `gpu::Swapchain` wraps vk-bootstrap's builder; `present::Display` uses it | Keeps vk-bootstrap inside `vx_gpu`, as 4.2 demands |
| GPU-assisted validation in CI (11.1) | One job only: dev build on Ubuntu | It fails on lavapipe elsewhere, see below |

**GPU-assisted validation** makes the validation layer rewrite our shader. On lavapipe, the rewritten shader

- works in a dev build on Ubuntu 24.04 (layer 1.3.275),
- never ends in a release build on Ubuntu 24.04,
- crashes in any build on Fedora 45 (layer 1.4.363, Mesa 26.3.2), inside the code the driver generated.

The original shader passes `spirv-val`, and all other tests pass with it in each of these cases, so the
cause is most likely the layer or the driver. That is not proven. `--validation gpu` on a real GPU is
untested. To add the test to CTest, configure with `-DVX_TEST_GPU_ASSISTED=ON`.

## Rules the design left open

**Entities**

- An entity with children cannot be destroyed. The editor deletes a subtree children first, so that the
  inverses, applied in reverse order, restore it.
- Setting `ActiveCamera` takes it away from the previous camera; the inverse gives it back. The editor does
  not delete the active camera.
- At most one entity has an `Environment`. `Name` cannot be removed. Values outside the range declared in
  `visit()`, such as a negative light range, are rejected.
- `Disabled` affects only the entity itself, not its children.
- An entity without a `Transform` passes its parent's transform on to its children.

**What is rendered**

- One voxel model and one sun: the first enabled one in scene-tree order. The Inspector says so on the
  others.
- The four enabled point lights nearest to the camera. Their falloff is scaled to `range`, so `intensity`
  means the same for a small lamp and a large one, and the light ends exactly at the range.
- Antialiasing and ambient occlusion vary with the sample number, which restarts at 0 on every visible
  change. A moving image is therefore stable rather than noisy, and a still image converges.

**Editing**

- The palette, pivot and cell size of a model cannot be edited: v1 has no command for them, and commands
  are the only way to change the world.
- Shrinking a model, or growing it beyond its allocation, asks for confirmation. If GPU memory runs out,
  the viewport shows a message and the app keeps running.
- While you look around with the right mouse button, the window captures the mouse, so the screen edge does
  not stop the movement. The editor still reads everything from ImGui.

## Requirements

"Automatic" means that a test in CTest covers it. Everything except F10 was checked on Mesa's lavapipe, a
CPU implementation of Vulkan. `--self-test` also passes on the RTX 4080 laptop (Fedora 45, NVIDIA 620.73.04).

| ID | Requirement | How it was checked |
|---|---|---|
| F1 | Entities and components | Automatic: `core` |
| F2 | Entity tree and inspector | By hand in the GUI; the commands behind it: `core` |
| F3 | 512³ model, resizable | Automatic: `app`, `core`, `render` |
| F4 | Voxel editing by fields | By hand in the GUI; automatic: `core`, `gui.session` |
| F5 | Fly camera | By hand in the GUI; the speed: `editor` |
| F6 | Ray-traced view | Automatic: `golden`, `render.is_deterministic` |
| F7, F8, F9 | Display, resolution, window resize | Automatic: `gui.session`, `render.resolution_changes` |
| F10 | 30 fps at 1080p on the RTX 4080 laptop | Measured on that laptop: 3.5 ms per frame, see [perf.md](perf.md) |
| F11 | Headless mode | Automatic: `golden`, `cli.self_test` |
| F12 | lavapipe | Everything above |
| F13 | All edits are invertible commands | Automatic: `core`; the editor only gets a `const World&` |

M1 and M3 ask that NVIDIA and lavapipe agree within the tolerance. They do for the test scene: `--self-test`
on the RTX 4080 compares its image with one from lavapipe. The other two golden images, the default scene
and `--reflections`, have not been compared on NVIDIA. `ctest --preset dev` on the laptop does that.

Still open: M5 asks for a demonstration of F1 to F13 on the dev laptop.

## Not in v1

Saving and loading, undo and redo in the GUI, mouse picking and brushes, several models, `.vox` import and
Windows. The design plans them for later stages.
