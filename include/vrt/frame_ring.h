#pragma once
#include <cstdint>

// ---------------------------------------------------------------------------
// M2 CONTRACT (docs/contracts.md) -- implementation lands with P2.
//
// `kSlots` exported VkBuffers (VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD) are
// imported into CUDA once. One exported timeline semaphore synchronises them.
// Values are monotonic and never reset; slot s of frame k is 4 bytes/pixel RGBA8.
//
//   CUDA   : wait(value)         -> render into slot s -> signal(value+1)
//   Vulkan : wait(value+1)       -> copy buffer->image -> present -> signal(value+2)
//
// This header intentionally has no Vulkan/CUDA includes: handles are opaque.
// ---------------------------------------------------------------------------
namespace vrt {

inline constexpr uint32_t kFrameRingSlots = 3;

struct FrameRingConfig {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t slotCount = kFrameRingSlots;
};

}  // namespace vrt
