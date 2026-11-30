# voxelrt — voxel ray tracing framework (walking skeleton)

Real-time voxel grid path: **SDL3** (window/input) + **CUDA** (ray tracing) +
**Vulkan** (future zero-copy present). This repository is the modular skeleton the
three-person team builds on top of; today it already renders and presents a voxel
scene on the CPU, with the CUDA and Vulkan backends behind the same contracts.

![demo](docs/images/demo-480x270.png)

_Rendered by `voxelrt --headless --size 480x270` (CPU DDA, shadows, per-voxel tint)._

## Status

| Piece | State | Owner |
|---|---|---|
| Contracts (`include/vrt/`), module layout, build, presets | done | P3 |
| Environment self-test (`--self-test`), `scripts/check_env.sh`, distro install scripts | done, runs on Fedora 45 | P3 |
| CPU voxel DDA renderer (multi-threaded, shadows, tonemap) | done | P1 |
| SDL3 platform + software presenter (interactive, vsync, fly camera) | done | P3 |
| Headless renderer -> PPM (deterministic golden tests) | done | P1 |
| CUDA DDA renderer sharing `render/voxel_trace.h` with the CPU path | compiles; needs GPU-machine run | P1 |
| Vulkan probe: loader/API clamp, device enumeration, external-memory caps, UUID match with CUDA | compiles; needs GPU-machine run | P2 |
| CUDA <-> Vulkan interop frame ring (M2) | stub + documented contract | P2 |
| Vulkan presenter (M2) | stub (falls back to SDL presenter) | P2 |
| Accumulation/progressive sampling, HUD, screenshots (M3) | not started | P1/P3 |

## Quickstart (each machine)

```bash
./scripts/install-deps-fedora.sh     # or install-deps-ubuntu.sh / -arch.sh
source ~/vulkan-sdk/current/setup-env.sh   # the team 'vkdev' shell: pinned SDK 1.4.363.1
cmake --preset dev
cmake --build --preset dev -j
ctest --preset dev
./build/dev/bin/voxelrt --self-test          # environment/interop proof
./build/dev/bin/voxelrt                      # interactive window
```

If the SDK is not installed yet, distro Vulkan packages also satisfy the build
(API target 1.3, header floor 1.3.275).

## Commands

```bash
# interactive (SDL3 window; WASD + QE, hold right mouse to look, Shift boosts, ESC quits, F11 fullscreen)
./build/dev/bin/voxelrt [--render-size 960x540] [--renderer auto|cpu|cuda] [--presenter sdl|vulkan]

# headless deterministic render (PPM), used by CI and golden tests
./build/dev/bin/voxelrt --headless --frames 1 --size 480x270 --out out/frame.ppm

# environment / interop self-test (exit != 0 on hard failure)
./build/dev/bin/voxelrt --self-test [--require-gpu] [--skip-gpu]

# per-machine report for docs/env/
./scripts/check_env.sh
```

Interactive rendering happens at `--render-size` (default: window width capped at
960) and is upscaled by the presenter, so the CPU path stays usable. CUDA/Vulkan
take the same frame through the same contracts from M2 on.

## Cube engine (`--world cube`)

The engine module (`include/vxe/`, `src/engine/`) builds everything from unit
cubes. A cube owns its position and a material; the grid only records which
cells are occupied. All materials share one parameter set, so matte, metal or
glowing are just different values. Design: `docs/adr/0002-cube-engine.md`.

Two scenes so far: `--world cube` (one unit cube in empty space, to inspect a
material) and `--world house` (green ground, a house, a brushed-metal sphere and a
pool of semi-transparent water; sky fades from blue to black overhead).

```bash
./build/dev/bin/voxelrt --world house                        # the house scene
./build/dev/bin/voxelrt --world cube                         # one unit cube, CUDA if available
./build/dev/bin/voxelrt --world cube --material gold         # presets: matte plastic metal gold copper mirror water glass emissive
./build/dev/bin/voxelrt --world cube --color 0.2,0.5,0.9 --metallic 0 --roughness 0.05
./build/dev/bin/voxelrt --world cube --material plastic --opacity 0.3   # any material can be see-through
./build/dev/bin/voxelrt --world cube --headless --size 640x360 --out out/cube.ppm
```

## Architecture

Four modules, three seams, one composition root:

```
include/vrt/            shared contracts: math, camera, scene_view, renderer, platform, presenter, frame_ring
src/platform/           SDL3 only        — window, input, Vulkan surface glue (opaque void*)
src/render/             CPU + CUDA       — voxel DDA traversal/shading shared in render/voxel_trace.h
src/interop/            CUDA + Vulkan    — device UUID matching; frame ring lands in M2
src/present/            Vulkan + SDL     — vk_probe / M2 presenter; software presenter now
src/app/                composition root — CLI, loop, headless, self-test
```

Rules that keep it additive: contracts carry no third-party types, `render/` never
includes Vulkan/SDL, `present/vk/` never includes CUDA, and only `interop/` sees
both graphics APIs. See `docs/contracts.md`.

## Toolchain

Floors, not equalities — full policy in `docs/baseline.md`, per-machine evidence in
`docs/env/`:

* driver >= **580.178.04** (R580 = CUDA 13.0 branch)
* CUDA toolkit baseline **13.0.88**, floor 13.0 (newer locally is fine; CI pins 13.0)
* Vulkan SDK **1.4.363.1** (pinned, per-user), API target **1.3**
* SDL3 **3.4.20** vendored static via FetchContent (Ubuntu 24.04 has no SDL3 package)
* CMake >= 3.28, C++20, CUDA C++17

`--self-test` prints all of this plus Vulkan loader/ICD capabilities and the
CUDA↔Vulkan UUID match, so "my environment is ready" is a command, not a claim.

## Tests

`ctest --preset dev` runs:
* `render.cpu_golden` — determinism + golden-image tolerance vs `tests/golden/cpu_96x54.ppm`
* `cli.self_test` — environment checks with `--skip-gpu` (CI-safe)
* `cli.headless` — end-to-end headless render

CI (`.github/workflows/ci.yml`) builds in Ubuntu 24.04 with the CUDA 13.0 floor and
runs the same tests; a self-hosted GPU job runs `--self-test` without skips. The
workflow has not been exercised on a hosted runner from this machine yet.

## Next steps

1. **P1**: run the CUDA renderer on the GPU machines (`--renderer cuda --headless`), then
   port accumulation/progressive sampling (M3).
2. **P2**: implement `interop::FrameRing` (M2 contract in `docs/contracts.md`), then the
   Vulkan presenter (buffer -> swapchain image), using `--self-test` for the round-trip.
3. **P3**: land CI, add the `IPlatform` Vulkan surface path (window flag `enableVulkan`),
   and extend `--self-test` with the 32-frame interop round-trip.

## Ownership / collaboration

`docs/contracts.md` defines the seams; each directory has one owner. Branches live
<= 2 days, PRs include `--self-test` output, contract changes need all three
owners. Decisions go to `docs/adr/`. New machine: copy `docs/env/TEMPLATE.md`.

## License

Not chosen yet — add a LICENSE before publishing (SDL3 is zlib, Vulkan headers
Apache-2.0, CUDA toolkit under NVIDIA's terms).
