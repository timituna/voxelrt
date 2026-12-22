// Per-frame upload memory: one persistently mapped slice per frame in flight. The slice size is also
// the upload budget per frame; what does not fit waits for the next frame (design 9).
#pragma once

#include "gpu/frame_ring.h"
#include "gpu/resources.h"

#include <optional>

namespace vx::gpu {

class StagingRing {
public:
    struct Slice {
        VkDeviceSize offset; // within buffer()
        std::byte* data;
    };

    StagingRing(const Context& context, VkDeviceSize bytesPerFrame);

    void beginFrame(uint32_t slot); // after the slot's fence has signalled
    std::optional<Slice> allocate(VkDeviceSize size, VkDeviceSize alignment = 16); // nullopt = full
    void endFrame() const; // makes the CPU writes visible to the GPU

    VkBuffer buffer() const { return buffer_.handle(); }

private:
    Buffer buffer_;
    VkDeviceSize bytesPerFrame_;
    VkDeviceSize begin_ = 0;
    VkDeviceSize used_ = 0;
};

} // namespace vx::gpu
