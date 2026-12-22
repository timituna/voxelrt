#include "gpu/frame_ring.h"

#include <format>

namespace vx::gpu {

FrameRing::FrameRing(Context& context) : context_(context) {
    const VkDevice device = context.device();
    VkCommandPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = context.queueFamily();
    VkCommandPool pool = VK_NULL_HANDLE;
    check(vkCreateCommandPool(device, &poolInfo, nullptr, &pool), "create command pool");
    pool_ = UniqueCommandPool(device, pool);
    context.setName(VK_OBJECT_TYPE_COMMAND_POOL, pool, "frame commands");

    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        FrameSlot& slot = slots_[i];
        slot.index = i;

        VkCommandBufferAllocateInfo allocateInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocateInfo.commandPool = pool;
        allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocateInfo.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(device, &allocateInfo, &slot.cmd), "allocate command buffer");

        VkFenceCreateInfo fenceInfo{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VkFence fence = VK_NULL_HANDLE;
        check(vkCreateFence(device, &fenceInfo, nullptr, &fence), "create fence");
        slot.fence = UniqueFence(device, fence);

        const VkSemaphoreCreateInfo semaphoreInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkSemaphore semaphore = VK_NULL_HANDLE;
        check(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &semaphore), "create semaphore");
        slot.acquired = UniqueSemaphore(device, semaphore);

        context.setName(VK_OBJECT_TYPE_COMMAND_BUFFER, slot.cmd, std::format("frame {} commands", i));
        context.setName(VK_OBJECT_TYPE_FENCE, fence, std::format("frame {} fence", i));
        context.setName(VK_OBJECT_TYPE_SEMAPHORE, semaphore, std::format("frame {} acquired", i));
    }
}

FrameSlot& FrameRing::waitForSlot() {
    FrameSlot& slot = slots_[next_];
    const VkFence fence = slot.fence.get();
    check(vkWaitForFences(context_.device(), 1, &fence, VK_TRUE, UINT64_MAX), "wait for frame");
    return slot;
}

void FrameRing::begin(FrameSlot& slot) {
    const VkFence fence = slot.fence.get();
    check(vkResetFences(context_.device(), 1, &fence), "reset fence");
    check(vkResetCommandBuffer(slot.cmd, 0), "reset command buffer");
    VkCommandBufferBeginInfo beginInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(slot.cmd, &beginInfo), "begin command buffer");
}

void FrameRing::submit(FrameSlot& slot, VkSemaphore renderDone) {
    check(vkEndCommandBuffer(slot.cmd), "end command buffer");

    VkCommandBufferSubmitInfo cmdInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    cmdInfo.commandBuffer = slot.cmd;
    VkSemaphoreSubmitInfo waitInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    waitInfo.semaphore = slot.acquired.get();
    waitInfo.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSemaphoreSubmitInfo signalInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    signalInfo.semaphore = renderDone;
    signalInfo.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; // covers the transition to PRESENT_SRC

    VkSubmitInfo2 submitInfo{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submitInfo.commandBufferInfoCount = 1;
    submitInfo.pCommandBufferInfos = &cmdInfo;
    if (renderDone) {
        submitInfo.waitSemaphoreInfoCount = 1;
        submitInfo.pWaitSemaphoreInfos = &waitInfo;
        submitInfo.signalSemaphoreInfoCount = 1;
        submitInfo.pSignalSemaphoreInfos = &signalInfo;
    }
    check(vkQueueSubmit2(context_.queue(), 1, &submitInfo, slot.fence.get()), "submit frame");
    next_ = (next_ + 1) % kFramesInFlight;
}

} // namespace vx::gpu
