// synchronization2 barriers. Everything runs on one queue, so there are no ownership transfers.
#pragma once

#include "gpu/vk.h"

namespace vx::gpu {

struct Access {
    VkPipelineStageFlags2 stage;
    VkAccessFlags2 access;
};

void memoryBarrier(VkCommandBuffer cmd, Access before, Access after);

void imageBarrier(VkCommandBuffer cmd, VkImage image, Access before, Access after,
                  VkImageLayout oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                  VkImageLayout newLayout = VK_IMAGE_LAYOUT_GENERAL);

} // namespace vx::gpu
