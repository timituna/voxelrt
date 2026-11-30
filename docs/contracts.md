# Module contracts

The whole point of the layout: **three seams, four modules, one composition root.**
The app is the only place that knows all modules.

```
platform (SDL3)      render (CUDA/CPU)      present (Vulkan/SDL)
      |                     |                        |
      +--------+------------+-----------+------------+
               include/vrt/* + app/ (composition root)
```

## Include rules (checked in review; CI greps later)

| Module | May include | Must NOT include |
|---|---|---|
| `include/vrt/*` | math/std only (frame_ring is opaque by design) | SDL3, Vulkan, CUDA |
| `src/platform/` | SDL3 | Vulkan headers → surface is created through `void*` |
| `src/render/` | CUDA runtime, our headers | SDL3, Vulkan |
| `src/present/vk/` | Vulkan | SDL3 (except the SDL presenter split), CUDA |
| `src/present/sdl/` | SDL3 | Vulkan, CUDA |
| `src/interop/` | **CUDA + Vulkan** (the only crossing point) | SDL3 |
| `src/app/` | all module factory headers | SDL3/Vulkan/CUDA *types* |

## Data contracts

* **Render target**: 8-bit RGBA, row-major, `pitch = width * 4` in our targets;
  `MemorySpace::Host` today, `Device` from M2 (CUDA device pointer).
* **Camera**: right-handed, +Y up, yaw=0 looks toward -Z, pixel (0,0) is top-left.
* **Voxels**: `uint8_t` material id per cell, 0 = empty, layout
  `x + dimX*(y + dimY*z)`; palette is 8 entries; world span is `[0, dim]^3` with
  unit cells. Scene generation is deterministic (no RNG, no wall clock).
* **Output encoding**: linear HDR -> ACES-ish tonemap -> gamma 2.2 -> 8-bit.

## Frame-ring protocol (M2, implemented by P2)

`kFrameRingSlots = 3` exportable `VkBuffer`s (`VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD`)
imported once by CUDA, plus one exported timeline semaphore. Values are monotonic,
never reset:

```
CUDA   : wait(value)    -> render slot s -> signal(value + 1)
Vulkan : wait(value + 1) -> vkCmdCopyBufferToImage -> present -> signal(value + 2)
```

Invariants: never write a slot that has not been released; never destroy imported
buffers/semaphores on swapchain recreation; one CUDA stream; validation layers on
for the interop self-test.

## Interface change rule

Headers in `include/vrt/` and `docs/contracts.md` are shared property. Changes need
approval from all three owners in the PR (and an ADR if the data format changes).
Everything else is owned by the module's directory owner.
