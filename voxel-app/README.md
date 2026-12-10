# voxel-app — Vulkan voxel ray-tracing engine

Built to `docs/design.md` (v0.8): **Vulkan does all GPU work** (ray tracing in a
compute shader, display through ImGui), **SDL3** owns the window and input, and
the CPU owns an **EnTT entity–component World** that every other module reads.
No CUDA.

State: **M0.1–M2** (dependencies, core ECS + commands, headless GPU, window,
ray-traced pixels in the Viewport). Deviations from the design are recorded in
`docs/adr/0025`–`0027`.

## Build and run

```bash
source ~/vulkan-sdk/current/setup-env.sh   # Vulkan SDK (headers, glslc, validation layers)
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
./build/dev/bin/voxel-app                  # window: house scene
```

```bash
./build/dev/bin/voxel-app --scene cube                       # one unit cube
./build/dev/bin/voxel-app --reflections                      # glossy reflections (converge while still)
./build/dev/bin/voxel-app --headless out.png --samples 64    # no window, PNG
./build/dev/bin/voxel-app --list-devices                     # NVIDIA / iGPU / lavapipe
./build/dev/bin/voxel-app --device llvmpipe --headless lvp.png   # software Vulkan
./build/dev/bin/voxel-app --validation                       # validation + sync validation
```

Viewport controls: hold the right mouse button to look, WASD to move, Q/E down/up,
Shift to go faster, ESC quits. The Stats panel switches the render resolution
(720p / 1080p / match viewport) and shows GPU time per frame. The image keeps
refining (progressive accumulation) while nothing moves.

## Layout (design §4.2)

| Target | Directory | Contents | May use |
|---|---|---|---|
| `vx_core` | `src/core/` | components, Uuid, VoxelModel + AssetRegistry, Commands with inverses, World, `visit()`, `gpu_shared.h`, transform propagation | std, glm, EnTT |
| `vx_gpu` | `src/gpu/` | Vulkan context, device selection, VMA buffers/images, swapchain, shader loading | Vulkan, VMA, vk-bootstrap (private) |
| `vx_shaders` | `shaders/` | `trace.comp` + `include/` (common, rng, sky, dda, brdf, integrator, tonemap) | GLSL, `gpu_shared.h` |
| `vx_render` | `src/render/` | `extract` (only ECS reader) and the renderer (pipeline, descriptors, accumulation, readback) | gpu, core |
| `vx_present` | `src/present/` | SDL3 window, swapchain frames in flight, ImGui backends, submit/present | gpu, SDL3, ImGui |
| `vx_editor` | `src/editor/` | Viewport / Scene / Stats panels, fly camera — reads `const World&`, emits Commands | ImGui, core |
| `vx_io` | `src/io/` | PNG write / image read | stb (private) |
| `vx_app` | `src/app/` | flags, built-in scenes, headless mode, the phase loop | everything |

The frame runs as ordered phases (`src/app/windowed.cpp`): platform → ui (panels
emit Commands) → commands (`World::apply`, the only intent-driven write path) →
derived (transforms) → extract → render.

## Voxels and materials (ADR-0025, ADR-0026)

A model is a set of unit cubes. Each cube owns its position and a material id
into the model's material table; the grid only records occupancy (1 bit per
cell, plus a cube count per 8³ brick for empty-space skipping). One material
model for everything: `albedo`, `roughness`, `metallic`, `emission`, `opacity` —
matte, metal, glowing and water are just values.

## Tests

`ctest --preset dev`: command apply → inverse round trips for every command
type, voxel-model bookkeeping against brute force, `visit()` coverage, headless
renders on the default GPU and on lavapipe with validation (exit 3 if any
validation message), and an image comparison between the two.

## Pinned dependencies

glm 1.0.1 · EnTT v3.14.0 · vk-bootstrap v1.4.363 · VMA v3.2.1 · Dear ImGui
v1.91.9b-docking · SDL3 release-3.4.20 · stb (commit 6b5799b) · Vulkan SDK 1.4.363.1.
