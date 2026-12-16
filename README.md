# Voxel Ray-Tracing Engine (`voxel-app`)

A modular, data-oriented voxel rendering and modelling engine written in C++20 and Vulkan 1.3. All GPU work runs in Vulkan compute shaders (software DDA ray tracing with coarse brick occupancy, direct lighting, hard sun shadows, 1-ray AO, progressive accumulation, and AgX tone mapping), SDL3 manages windowing and input, Dear ImGui renders the dockable editor UI, and EnTT manages the CPU-authoritative entity–component world.

---

## Table of Contents

1. [Architecture Overview](#1-architecture-overview)
2. [Module & Dependency Graph](#2-module--dependency-graph)
3. [Frame Execution Phases](#3-frame-execution-phases)
4. [Prerequisites & System Setup](#4-prerequisites--system-setup)
5. [Building the Project](#5-building-the-project)
6. [Running & CLI Flags](#6-running--cli-flags)
7. [Controls & Editor Workflow](#7-controls--editor-workflow)
8. [Core Coding & Contribution Rules](#8-core-coding--contribution-rules)
9. [Roadmap](#9-roadmap)

---

## 1. Architecture Overview

- **Vulkan-Only GPU Pipeline:** Uses a single graphics+compute queue and two frames in flight. Compute shaders write tone-mapped, sRGB-encoded output directly into a `VK_FORMAT_R8G8B8A8_UNORM` storage image (`VK_IMAGE_LAYOUT_GENERAL`), which Dear ImGui composites into the viewport on a `UNORM` swapchain.
- **CPU-Authoritative ECS (`EnTT`):** Entities are lightweight IDs composed of plain-data components (`Name`, `Transform`, `Hierarchy`, `VoxelModelRef`, `Camera`, `ActiveCamera`, `SunLight`, `PointLight`, `Environment`, `Disabled`).
- **Asset / Entity Split:** Voxel volumes (`VoxelModel`, default `512³` capacity with `8³` brick occupancy and `32³` dirty chunk tracking) live in `AssetRegistry` behind generational `AssetHandle<T>` handles and are referenced by `Uuid`.
- **Command-Only Writes:** All intent-driven mutations (GUI edits, voxel placement, future scripts) travel as invertible `Command` objects applied in a single frame phase.
- **Single-Source Field Reflection:** Each component implements one `visit()` function that drives both the ImGui Inspector and scene serialization without macros or RTTI.

---

## 2. Module & Dependency Graph

The build enforces a strict directed acyclic graph (DAG) of CMake static libraries so rendering, UI, I/O, and future physics remain decoupled:

```text
            ┌───────────────────────── vx_app ─────────────────────────┐
            │     (CLI flags, 8-phase frame loop, module wiring)       │
            └──┬──────────┬───────────┬───────────┬──────────┬─────────┘
               │          │           │           │          │
           vx_editor  vx_render   vx_present    vx_io    [vx_sim]
               │          │           │           │       (later)
               │          └─────┬─────┘           │          │
               │              vx_gpu              │          │
               └────────────────┴───────┬─────────┴──────────┘
                                        ▼
                                     vx_core           ◄── std + glm + EnTT only
```

| Target | Directory | Allowed Dependencies | Quarantine Rules |
| :--- | :--- | :--- | :--- |
| **`vx_core`** | `src/core/` | C++20 std, `glm`, `EnTT` | Zero Vulkan, SDL3, ImGui, VMA, Jolt, or file I/O headers |
| **`vx_gpu`** | `src/gpu/` | Vulkan 1.3, `vk-bootstrap` (private), `VMA` (private), `vx_core` | No SDL3, Dear ImGui, or ECS headers |
| **`vx_render`** | `src/render/` | `vx_gpu`, `vx_core` | No SDL3/ImGui; EnTT restricted strictly to `extract.cpp` |
| **`vx_present`** | `src/present/` | `vx_gpu`, `SDL3`, `Dear ImGui`, `vx_core` | Does not link `vx_render`; never mutates `World` |
| **`vx_editor`** | `src/editor/` | `Dear ImGui`, `vx_core` | Receives `const World&` only; emits `Command`s |
| **`vx_io`** | `src/io/` | `stb`, `nlohmann/json`, `ogt_vox` (all private), `vx_core` | No GPU or windowing dependencies |
| **`vx_sim`** *(later)* | `src/sim/` | `Jolt Physics` (private), `vx_core` | Writes simulated poses to `Transform` in Phase 5 |
| **`vx_app`** | `src/app/` | All module targets | Sole owner of `main.cpp` and the frame loop |

---

## 3. Frame Execution Phases

Every frame executes in a fixed, deterministic sequence without a global publish/subscribe event bus:

1. **Platform (`vx_present`):** Poll SDL3 events into ImGui IO and handle swapchain resize requests.
2. **UI (`vx_editor`):** Read `const World&`, render dockable ImGui panels, and queue `Command`s.
3. **Commands (`vx_core`):** Validate and apply queued `Command`s via `World::apply()`, compute inverses, and drain phase queues (`EntityDestroyedEvent`).
4. **Scripts *(post-v2)*:** Read `const World&` and emit `Command`s for the next frame.
5. **Simulation *(post-v2)*:** Fixed `1/120 s` Jolt Physics step writing simulated poses directly into `Transform`.
6. **Derived (`vx_core`):** Propagate `Hierarchy` + `Transform` into `WorldTransform`.
7. **Extract (`vx_render`):** Read ECS views once into a plain `SceneView` struct and drain `32³` dirty voxel chunks.
8. **Render & Present (`vx_render` + `vx_present`):** Upload dirty chunks, dispatch `trace.comp` (`8×8` workgroups), render ImGui via dynamic rendering, and present.

---

## 4. Prerequisites & System Setup

### Required Tools & Drivers
- **C++20 Compiler:** GCC 13+ or Clang 17+
- **CMake:** `>= 3.28` with Ninja or Make
- **Vulkan:** Vulkan 1.3 capable GPU driver (or Mesa `lavapipe` for software rendering / CI), `glslc` SPIR-V compiler, and Khronos validation layers

### Install System Packages

**Ubuntu 24.04:**
```bash
sudo apt update && sudo apt install -y \
  build-essential cmake ninja-build pkg-config git \
  libvulkan-dev vulkan-tools vulkan-validationlayers glslc mesa-vulkan-drivers \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev \
  libwayland-dev libxkbcommon-dev libdrm-dev libgbm-dev \
  libasound2-dev libpulse-dev libdbus-1-dev libudev-dev
```

**Fedora:**
```bash
sudo dnf install -y \
  cmake ninja-build gcc-c++ git \
  vulkan-loader-devel vulkan-tools vulkan-validation-layers glslc mesa-vulkan-drivers \
  wayland-devel libxkbcommon-devel libX11-devel libXext-devel libXrandr-devel \
  libXcursor-devel libXi-devel libXfixes-devel pipewire-devel pulseaudio-libs-devel \
  dbus-devel systemd-devel
```

*(Optional)* If using a standalone LunarG Vulkan SDK tarball instead of system packages, source its environment before configuring:
```bash
source ~/vulkan-sdk/1.4.363.1/setup-env.sh
```

Verify your environment:
```bash
glslc --version && vulkaninfo --summary
```

---

## 5. Building the Project

Third-party libraries (`glm`, `EnTT`, `Vulkan-Headers`, `vk-bootstrap`, `VMA`, `SDL3`, `Dear ImGui` docking branch, and `stb`) are fetched and pinned automatically by CMake via `FetchContent`. GLSL shaders in `shaders/` are compiled automatically to `build/<preset>/shaders/*.spv`.

### Debug Build (Validation Layers + Debug SPIR-V)
```bash
cmake --preset dev
cmake --build --preset dev -j
```

### Release Build (`-O3` + Optimized SPIR-V)
```bash
cmake --preset release
cmake --build --preset release -j
```

---

## 6. Running & CLI Flags

### Interactive Editor Mode
```bash
./build/dev/vx_app
```

### Headless Rendering Mode (No Window Required)
Renders a single frame via Vulkan compute and writes an RGBA PNG:
```bash
./build/dev/vx_app --headless out.png
```

### Run with Vulkan Synchronization Validation
```bash
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT \
./build/dev/vx_app
```

### Run on Software Vulkan (`lavapipe`)
Useful for GPU-less CI environments and deterministic golden-image checks:
```bash
VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.x86_64.json \
./build/dev/vx_app --headless out.png
```

### Supported CLI Arguments
| Flag | Description |
| :--- | :--- |
| `--headless <path.png>` | Initialize Vulkan without a window, render one frame, write PNG, and exit |
| `--vsync <on\|off>` | Toggle `FIFO` vs `MAILBOX` swapchain present mode (default: `on`) |

---

## 7. Controls & Editor Workflow

Camera navigation is gated on the **Viewport** panel being hovered or focused (and `WantTextInput == false`):

- **Right Mouse Button + Drag:** Look around (yaw / pitch)
- **W / A / S / D:** Move forward, left, backward, right
- **Q / E:** Move down / up
- **ESC:** Quit application

### Dockable Panels
- **Viewport:** Displays the live compute ray-traced image upscaled to the panel size.
- **Scene:** Create, select, and delete entities in the ECS world.
- **Inspector:** Auto-generated UI over the selected entity's components via `visit()`.
- **Voxel Editor:** Place or erase voxels (`material = 0` for air, `1..15` for palette materials) at `(X, Y, Z)` coordinates via `SetVoxels` commands.
- **Stats:** Displays frame time / FPS and switches internal render resolution (`1280×720` or `1920×1080`) independently of window size.

---

## 8. Core Coding & Contribution Rules

1. **Services are classes; things are data:** Singletons and resource owners (`gpu::Context`, `render::Renderer`, `present::Display`, `AssetRegistry`) are RAII classes; ECS components, commands, and GPU structs are plain data structs.
2. **Never bypass `World::apply(Command)`:** The editor receives `const World&`. Every user edit must go through a `Command` that computes its exact inverse on application.
3. **Reference by `Uuid` or `AssetHandle<T>`:** Never store raw pointers to entities or assets across frames.
4. **CPU ↔ GPU Layout Parity:** All shared structs live in `src/core/gpu_shared.h` under `layout(scalar)` (`VK_EXT_scalar_block_layout`) and are verified with C++ `static_assert`s.
5. **Validation-Clean:** Any Khronos validation or synchronization hazard message is treated as a bug.

---

## 9. Roadmap

- **Stage v1 (Renderer):** Vulkan compute DDA ray tracer, coarse `8³` brick occupancy, Lambert + GGX direct lighting, hard sun shadows, 1-ray AO, progressive accumulation, AgX tone mapping, EnTT world, and `visit()`-driven field editor.
- **Stage v2 (Voxel Modelling App):** JSON scene + chunked RLE `.vxm` persistence, transaction-based Undo/Redo stack, GPU pick buffer (`rg32ui`), interactive voxel brushes, multi-model voxel atlas (`<= 32` instances), and MagicaVoxel `.vox` import.
- **Later (Game Engine Ambition):** Jolt CPU rigid-body simulation (`vx_sim`) in Phase 5, Lua scripting (`vx_script`) in Phase 4, and multi-bounce path tracing.