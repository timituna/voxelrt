// Two frames in flight (design 6.3). A slot's resources are reused only after its fence signalled.
#pragma once

#include "gpu/context.h"

#include <array>

namespace vx::gpu {

inline constexpr uint32_t kFramesInFlight = 2;

struct FrameSlot {
    uint32_t index = 0;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    UniqueFence fence;
    UniqueSemaphore acquired; // signalled when the swapchain image is available
};

class FrameRing {
public:
    explicit FrameRing(Context& context);

    // Waits until the GPU is done with the next slot. Its staging memory and timestamps are free now.
    // Calling this again without submit() returns the same slot, so a frame may be abandoned here.
    FrameSlot& waitForSlot();
    void begin(FrameSlot& slot); // from here on the frame must be submitted
    // `renderDone` may be null (headless); otherwise the submit waits for `slot.acquired` too.
    void submit(FrameSlot& slot, VkSemaphore renderDone);

private:
    Context& context_;
    UniqueCommandPool pool_;
    std::array<FrameSlot, kFramesInFlight> slots_;
    uint32_t next_ = 0;
};

} // namespace vx::gpu
