#include "present/display.h"

#include <stdexcept>

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

#include "present/window.h"

namespace vx::present {
namespace {

void imageBarrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to,
                  VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                  VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = srcStage;
    b.srcAccessMask = srcAccess;
    b.dstStageMask = dstStage;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &dep);
}

void checkImGuiVk(VkResult r) {
    if (r < 0) throw std::runtime_error("ImGui Vulkan backend error " + std::to_string(r));
}

}  // namespace

Display::Display(gpu::Context& context, Window& window, VkSurfaceKHR surface, bool vsync)
    : ctx_(context), window_(window), surface_(surface), vsync_(vsync) {
    VkDevice device = ctx_.device();
    swapchain_ = std::make_unique<gpu::Swapchain>(ctx_, surface_, window_.pixelSize(), vsync_);
    createRenderDoneSemaphores();

    for (FrameSlot& f : frames_) {
        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = ctx_.queueFamily();
        gpu::check(vkCreateCommandPool(device, &poolInfo, nullptr, &f.pool), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        alloc.commandPool = f.pool;
        alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc.commandBufferCount = 1;
        gpu::check(vkAllocateCommandBuffers(device, &alloc, &f.cmd), "vkAllocateCommandBuffers");
        VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        gpu::check(vkCreateFence(device, &fenceInfo, nullptr, &f.fence), "vkCreateFence");
        VkSemaphoreCreateInfo semInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        gpu::check(vkCreateSemaphore(device, &semInfo, nullptr, &f.acquired), "vkCreateSemaphore");
    }

    // ImGui: docking, SDL3 input, Vulkan backend with dynamic rendering.
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;  // the editor builds its default layout every start
    ImGui::StyleColorsDark();
    ImGui_ImplSDL3_InitForVulkan(window_.handle());
    window_.setForwardToImGui(true);

    std::array<VkDescriptorPoolSize, 1> sizes{{{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64}}};
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets = 64;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = sizes.data();
    gpu::check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &imguiPool_),
               "vkCreateDescriptorPool");

    const VkFormat colorFormat = swapchain_->format();
    ImGui_ImplVulkan_InitInfo init{};
    init.ApiVersion = VK_API_VERSION_1_3;
    init.Instance = ctx_.instance();
    init.PhysicalDevice = ctx_.physicalDevice();
    init.Device = device;
    init.QueueFamily = ctx_.queueFamily();
    init.Queue = ctx_.queue();
    init.DescriptorPool = imguiPool_;
    init.MinImageCount = std::max(2u, swapchain_->minImageCount());
    init.ImageCount = std::max(init.MinImageCount, swapchain_->imageCount());
    init.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    init.UseDynamicRendering = true;
    init.PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    init.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    init.PipelineRenderingCreateInfo.pColorAttachmentFormats = &colorFormat;
    init.CheckVkResultFn = checkImGuiVk;
    if (!ImGui_ImplVulkan_Init(&init)) throw std::runtime_error("ImGui_ImplVulkan_Init failed");

    // The scene image is rendered at a fixed resolution and scaled to the panel.
    VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    gpu::check(vkCreateSampler(device, &samplerInfo, nullptr, &sampler_), "vkCreateSampler");
}

Display::~Display() {
    VkDevice device = ctx_.device();
    vkDeviceWaitIdle(device);
    if (sceneTexture_ != 0) {
        ImGui_ImplVulkan_RemoveTexture(reinterpret_cast<VkDescriptorSet>(sceneTexture_));
    }
    ImGui_ImplVulkan_Shutdown();
    window_.setForwardToImGui(false);
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    vkDestroySampler(device, sampler_, nullptr);
    vkDestroyDescriptorPool(device, imguiPool_, nullptr);
    for (FrameSlot& f : frames_) {
        vkDestroySemaphore(device, f.acquired, nullptr);
        vkDestroyFence(device, f.fence, nullptr);
        vkDestroyCommandPool(device, f.pool, nullptr);
    }
    destroyRenderDoneSemaphores();
    swapchain_.reset();
}

void Display::createRenderDoneSemaphores() {
    renderDone_.resize(swapchain_->imageCount());
    for (VkSemaphore& s : renderDone_) {
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        gpu::check(vkCreateSemaphore(ctx_.device(), &info, nullptr, &s), "vkCreateSemaphore");
    }
}

void Display::destroyRenderDoneSemaphores() {
    for (VkSemaphore s : renderDone_) vkDestroySemaphore(ctx_.device(), s, nullptr);
    renderDone_.clear();
}

void Display::recreateSwapchain() {
    const VkExtent2D size = window_.pixelSize();
    if (size.width == 0 || size.height == 0) return;  // minimized: try again later
    vkDeviceWaitIdle(ctx_.device());
    destroyRenderDoneSemaphores();
    swapchain_->recreate(size);
    createRenderDoneSemaphores();
    ImGui_ImplVulkan_SetMinImageCount(std::max(2u, swapchain_->minImageCount()));
    needsRecreate_ = false;
}

VkExtent2D Display::swapchainExtent() const { return swapchain_->extent(); }

bool Display::beginFrame() {
    if (window_.minimized()) return false;
    if (window_.takeResized()) needsRecreate_ = true;
    if (needsRecreate_) {
        recreateSwapchain();
        if (needsRecreate_) return false;
    }
    FrameSlot& f = frames_[slot_];
    gpu::check(vkWaitForFences(ctx_.device(), 1, &f.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");

    const VkResult acquire = vkAcquireNextImageKHR(ctx_.device(), swapchain_->handle(), UINT64_MAX,
                                                   f.acquired, VK_NULL_HANDLE, &imageIndex_);
    if (acquire == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapchain();
        return false;
    }
    if (acquire == VK_SUBOPTIMAL_KHR) {
        needsRecreate_ = true;  // the semaphore is signalled: use this image, rebuild next frame
    } else {
        gpu::check(acquire, "vkAcquireNextImageKHR");
    }
    gpu::check(vkResetFences(ctx_.device(), 1, &f.fence), "vkResetFences");
    gpu::check(vkResetCommandBuffer(f.cmd, 0), "vkResetCommandBuffer");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    gpu::check(vkBeginCommandBuffer(f.cmd, &begin), "vkBeginCommandBuffer");
    return true;
}

void Display::newGuiFrame() {
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
}

void Display::setSceneImage(VkImageView view, uint64_t generation) {
    if (generation == sceneGeneration_ && sceneTexture_ != 0) return;
    vkDeviceWaitIdle(ctx_.device());
    if (sceneTexture_ != 0) {
        ImGui_ImplVulkan_RemoveTexture(reinterpret_cast<VkDescriptorSet>(sceneTexture_));
    }
    sceneTexture_ = reinterpret_cast<ImTextureID>(
        ImGui_ImplVulkan_AddTexture(sampler_, view, VK_IMAGE_LAYOUT_GENERAL));
    sceneGeneration_ = generation;
}

void Display::endFrame() {
    FrameSlot& f = frames_[slot_];
    ImGui::Render();
    ImDrawData* drawData = ImGui::GetDrawData();

    VkImage image = swapchain_->image(imageIndex_);
    imageBarrier(f.cmd, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = swapchain_->view(imageIndex_);
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.clearValue.color = {{0.05f, 0.05f, 0.06f, 1.0f}};
    VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea = {{0, 0}, swapchain_->extent()};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;
    vkCmdBeginRendering(f.cmd, &rendering);
    ImGui_ImplVulkan_RenderDrawData(drawData, f.cmd);
    vkCmdEndRendering(f.cmd);
    imageBarrier(f.cmd, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE,
                 VK_ACCESS_2_NONE);
    gpu::check(vkEndCommandBuffer(f.cmd), "vkEndCommandBuffer");

    VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    wait.semaphore = f.acquired;
    wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    signal.semaphore = renderDone_[imageIndex_];
    signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkCommandBufferSubmitInfo cmdInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    cmdInfo.commandBuffer = f.cmd;
    VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.waitSemaphoreInfoCount = 1;
    submit.pWaitSemaphoreInfos = &wait;
    submit.commandBufferInfoCount = 1;
    submit.pCommandBufferInfos = &cmdInfo;
    submit.signalSemaphoreInfoCount = 1;
    submit.pSignalSemaphoreInfos = &signal;
    gpu::check(vkQueueSubmit2(ctx_.queue(), 1, &submit, f.fence), "vkQueueSubmit2");

    VkSwapchainKHR swapchain = swapchain_->handle();
    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &renderDone_[imageIndex_];
    present.swapchainCount = 1;
    present.pSwapchains = &swapchain;
    present.pImageIndices = &imageIndex_;
    const VkResult r = vkQueuePresentKHR(ctx_.queue(), &present);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) {
        needsRecreate_ = true;
    } else {
        gpu::check(r, "vkQueuePresentKHR");
    }
    slot_ = (slot_ + 1) % kFramesInFlight;
}

}  // namespace vx::present
