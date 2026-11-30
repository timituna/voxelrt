# Toolchain baseline

Single source of truth for the three dev machines. **Floors, not equalities**: newer
is always allowed on the right side of each row; CI pins the floor. Record each
machine's actuals in `docs/env/<name>.md`.

| Component | Team value | Policy | Enforced by |
|---|---|---|---|
| NVIDIA driver | **580.178.04** | floor (newer OK) | `--self-test` (`/proc/driver/nvidia/version`), `scripts/check_env.sh` |
| CUDA toolkit | **13.0.88** (13.0 Update 3) | build baseline; floor 13.0; newer locally OK; CI pins 13.0 | `CMakeLists` (`find_package(CUDAToolkit 13.0)`), CI image |
| CUDA archs | dev `86;89`, release `75-real;86-real;89-real;120-real`, `native` optional | never hardcode one arch | `CMakePresets.json` |
| Vulkan SDK | **1.4.363.1** (LunarG, per-user) | pinned; installed via the team `vulkan-setup` kit, activated with `vkdev` | `scripts/check_env.sh`, `--self-test` |
| Vulkan API target | **1.3** | declared at runtime in `VkApplicationInfo` | `VRT_VULKAN_TARGET_API`, `--self-test` |
| Vulkan headers | SDK 1.4.363 (floor 1.3.275) | compile against SDK; distro fallback allowed | `src/present/vk/vk_common.h` |
| Vulkan loader | floor 1.3.275 | distro or SDK, newer OK | `--self-test` (prints loader version) |
| Vulkan ICD | from the **NVIDIA driver** | must expose `VK_KHR_external_memory_fd`, `VK_KHR_external_semaphore_fd`, timeline semaphores | `--self-test` |
| SDL3 | **3.4.20** | vendored + static via FetchContent, tag `release-3.4.20` | `cmake/dependencies.cmake`, `--self-test` |
| CMake | >= 3.28 | floor | configure |
| C++ / CUDA C++ | 20 / 17 | fixed | `CMakeLists` |

## Why these pairings work

* **Driver 580 ↔ CUDA 13.0.** R580 is the CUDA 13.0 driver branch, so a 13.0.88
  build runs natively on the 580.178.04 floor. A 13.4-built binary also runs on
  580 under **minor version compatibility** (same major, driver >= 580), *provided*
  the binary contains real SASS for the GPU and no post-13.0 driver-only API is
  used. Our presets generate real SASS (`-real` in release/CI); dev builds use
  `86;89` so the laptop's sm_89 has SASS. Do not ship PTX-only binaries.
* **Ubuntu 24.04 distro Vulkan is 1.3.275.** That is why the API target is 1.3 and
  the header floor is 275. The pinned SDK (1.4.363.1) is newer than both and is
  what we actually build against; the distro fallback keeps the Ubuntu machines
  building even if the SDK shell is not activated.
* **CUDA 13.0 max host GCC is 15.** On Fedora 45 (GCC 16) installing toolkit
  13.0.88 requires a GCC <= 15 and `NVCC_CCBIN`, or installing 13.4+ locally
  (which supports GCC 16). CI uses a container where this is controlled.
  `cmake/cuda_config.cmake` warns on this combination.

## Per-machine actuals (record yours in docs/env/)

| Machine | Distro | Driver | Toolkit | Vulkan SDK | Notes |
|---|---|---|---|---|---|
| lead | Fedora 45 | 620.70.06 | 13.4.92 | 1.4.363.1 (`vkdev`) | driver/toolkit newer than baseline; allowed |
| teammate A | Ubuntu 24.04 | to record (>= 580.178.04) | 13.0.88 | 1.4.363.1 | install SDK via the vulkan-setup kit |
| teammate B | Ubuntu 24.04 | to record | 13.0.88 | 1.4.363.1 | same |

## Changing the baseline

Bump one component at a time, in one PR, and attach `--self-test` output from all
three machines. The components couple: bumping the SDK may raise the header floor;
bumping CUDA may raise the driver floor; never bump the driver below the CUDA floor.
