#include "gpu/staging_ring.h"

namespace vx::gpu {

StagingRing::StagingRing(const Context& context, VkDeviceSize bytesPerFrame)
    : buffer_(context, {.size = bytesPerFrame * kFramesInFlight,
                        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                        .memory = Memory::Upload,
                        .name = "staging ring"}),
      bytesPerFrame_(bytesPerFrame) {}

void StagingRing::beginFrame(uint32_t slot) {
    begin_ = bytesPerFrame_ * slot;
    used_ = 0;
}

std::optional<StagingRing::Slice> StagingRing::allocate(VkDeviceSize size, VkDeviceSize alignment) {
    const VkDeviceSize start = (used_ + alignment - 1) / alignment * alignment;
    if (start + size > bytesPerFrame_) return std::nullopt;
    used_ = start + size;
    return Slice{begin_ + start, buffer_.mapped() + begin_ + start};
}

void StagingRing::endFrame() const {
    if (used_ > 0) buffer_.flush(begin_, used_);
}

} // namespace vx::gpu
