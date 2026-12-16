// src/present/display.cpp
#include "present/display.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <VkBootstrap.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

namespace vx::present {

bool Display::initWindowAndSurface(gpu::Context& ctx, const char* title, uint32_t w, uint32_t h, bool vsync) {
    ctx_   = &ctx;
    vsync_ = vsync;
    if (!SDL_Init(SDL_INIT_VIDEO)) return false;

    window_ = SDL_CreateWindow(title, int(w), int(h), SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (!window_) return false;
    return true;
}

std::vector<const char*> Display::requiredVulkanExtensions() const {
    Uint32 count = 0;
    const char* const* exts = SDL_Vulkan_GetInstanceExtensions(&count);
    return std::vector<const char*>(exts, exts + count);
}

bool Display::initSwapchainAndImGui(gpu::Context& ctx) {
    ctx_ = &ctx;
    if (!SDL_Vulkan_CreateSurface(window_, ctx_->instance(), nullptr, &surface_)) return false;

    buildSwapchain();

    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        VkCommandPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = ctx_->queueFamily();
        vkCreateCommandPool(ctx_->device(), &poolInfo, nullptr, &frames_[i].pool);

        VkCommandBufferAllocateInfo allocInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocInfo.commandPool        = frames_[i].pool;
        allocInfo.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;
        vkAllocateCommandBuffers(ctx_->device(), &allocInfo, &frames_[i].cmd);

        VkFenceCreateInfo fInfo{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
        vkCreateFence(ctx_->device(), &fInfo, nullptr, &frames_[i].inFlight);

        VkSemaphoreCreateInfo sInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        vkCreateSemaphore(ctx_->device(), &sInfo, nullptr, &frames_[i].acquired);
    }

    VkDescriptorPoolSize poolSizes[] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16},
        {VK_DESCRIPTOR_TYPE_SAMPLER, 16},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 16},
    };
    VkDescriptorPoolCreateInfo dpInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpInfo.flags         = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    dpInfo.maxSets       = 32;
    dpInfo.poolSizeCount = 3;
    dpInfo.pPoolSizes    = poolSizes;
    vkCreateDescriptorPool(ctx_->device(), &dpInfo, nullptr, &imguiPool_);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    ImGui::StyleColorsDark();

    ImGui_ImplSDL3_InitForVulkan(window_);

    ImGui_ImplVulkan_InitInfo initInfo{};
    initInfo.Instance            = ctx_->instance();
    initInfo.PhysicalDevice      = ctx_->physicalDevice();
    initInfo.Device              = ctx_->device();
    initInfo.QueueFamily         = ctx_->queueFamily();
    initInfo.Queue               = ctx_->queue();
    initInfo.DescriptorPool      = imguiPool_;
    initInfo.MinImageCount       = 2;
    initInfo.ImageCount          = static_cast<uint32_t>(swapImages_.size());
    initInfo.UseDynamicRendering = true;

    VkPipelineRenderingCreateInfo dynInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    dynInfo.colorAttachmentCount    = 1;
    dynInfo.pColorAttachmentFormats = &swapFormat_;
    initInfo.PipelineInfoMain.PipelineRenderingCreateInfo = dynInfo;

    ImGui_ImplVulkan_Init(&initInfo);
    return true;
}

void Display::buildSwapchain() {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);

    vkb::SwapchainBuilder builder{ctx_->physicalDevice(), ctx_->device(), surface_};
    builder.set_desired_format({VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
           .add_fallback_format({VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
           .set_desired_present_mode(vsync_ ? VK_PRESENT_MODE_FIFO_KHR : VK_PRESENT_MODE_MAILBOX_KHR)
           .add_fallback_present_mode(VK_PRESENT_MODE_FIFO_KHR)
           .set_desired_extent(uint32_t(w), uint32_t(h));

    auto ret = builder.build().value();
    swapchain_  = ret.swapchain;
    swapFormat_ = ret.image_format;
    swapExtent_ = ret.extent;
    swapImages_ = ret.get_images().value();
    swapViews_  = ret.get_image_views().value();

    renderDoneSems_.resize(swapImages_.size());
    VkSemaphoreCreateInfo sInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (auto& sem : renderDoneSems_) {
        vkCreateSemaphore(ctx_->device(), &sInfo, nullptr, &sem);
    }
}

void Display::destroySwapchain() {
    for (auto sem : renderDoneSems_) vkDestroySemaphore(ctx_->device(), sem, nullptr);
    renderDoneSems_.clear();
    for (auto view : swapViews_) vkDestroyImageView(ctx_->device(), view, nullptr);
    swapViews_.clear();
    if (swapchain_ != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(ctx_->device(), swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
}

void Display::recreateSwapchain() {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    if (w == 0 || h == 0) return;
    vkDeviceWaitIdle(ctx_->device());
    destroySwapchain();
    buildSwapchain();
}

void Display::setSceneImage(VkImageView view, VkSampler sampler) {
    if (sceneDescriptor_ != VK_NULL_HANDLE) {
        ImGui_ImplVulkan_RemoveTexture(sceneDescriptor_);
        sceneDescriptor_ = VK_NULL_HANDLE;
    }
    if (view != VK_NULL_HANDLE) {
        sceneDescriptor_ = ImGui_ImplVulkan_AddTexture(sampler, view, VK_IMAGE_LAYOUT_GENERAL);
    }
}

void Display::pollEvents(bool& shouldQuit, bool& windowResized) {
    windowResized = false;
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        ImGui_ImplSDL3_ProcessEvent(&ev);
        if (ev.type == SDL_EVENT_QUIT) shouldQuit = true;
        if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE) shouldQuit = true;
        if (ev.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) windowResized = true;
    }
}

void Display::beginUiFrame() {
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
}

std::optional<FrameContext> Display::beginFrame() {
    auto& f = frames_[currentSlot_];
    vkWaitForFences(ctx_->device(), 1, &f.inFlight, VK_TRUE, UINT64_MAX);

    uint32_t imgIdx = 0;
    VkResult res = vkAcquireNextImageKHR(ctx_->device(), swapchain_, UINT64_MAX, f.acquired, VK_NULL_HANDLE, &imgIdx);
    if (res == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapchain();
        return std::nullopt;
    }

    vkResetFences(ctx_->device(), 1, &f.inFlight);
    vkResetCommandPool(ctx_->device(), f.pool, 0);

    VkCommandBufferBeginInfo bInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.cmd, &bInfo);

    return FrameContext{f.cmd, currentSlot_, imgIdx, swapViews_[imgIdx]};
}

void Display::recordUiAndTransition(VkCommandBuffer cmd, VkImageView swapchainView) {
    ImGui::Render();

    uint32_t imgIdx = 0;
    for (uint32_t i = 0; i < swapViews_.size(); ++i) {
        if (swapViews_[i] == swapchainView) { imgIdx = i; break; }
    }

    VkImageMemoryBarrier2 toColor{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    toColor.srcStageMask     = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    toColor.dstStageMask     = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    toColor.dstAccessMask    = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    toColor.oldLayout        = VK_IMAGE_LAYOUT_UNDEFINED;
    toColor.newLayout        = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    toColor.image            = swapImages_[imgIdx];
    toColor.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

    VkDependencyInfo dep0{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep0.imageMemoryBarrierCount = 1;
    dep0.pImageMemoryBarriers    = &toColor;
    vkCmdPipelineBarrier2(cmd, &dep0);

    VkRenderingAttachmentInfo colorAtt{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    colorAtt.imageView   = swapchainView;
    colorAtt.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colorAtt.loadOp      = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAtt.storeOp     = VK_ATTACHMENT_STORE_OP_STORE;
    colorAtt.clearValue  = {{{0.08f, 0.09f, 0.11f, 1.0f}}};

    VkRenderingInfo renderInfo{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    renderInfo.renderArea           = {{0, 0}, swapExtent_};
    renderInfo.layerCount           = 1;
    renderInfo.colorAttachmentCount = 1;
    renderInfo.pColorAttachments    = &colorAtt;

    vkCmdBeginRendering(cmd, &renderInfo);
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);
    vkCmdEndRendering(cmd);

    VkImageMemoryBarrier2 toPresent{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    toPresent.srcStageMask     = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    toPresent.srcAccessMask    = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    toPresent.dstStageMask     = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
    toPresent.oldLayout        = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    toPresent.newLayout        = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    toPresent.image            = swapImages_[imgIdx];
    toPresent.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

    VkDependencyInfo dep1{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep1.imageMemoryBarrierCount = 1;
    dep1.pImageMemoryBarriers    = &toPresent;
    vkCmdPipelineBarrier2(cmd, &dep1);
}

void Display::submitAndPresent(const FrameContext& frame) {
    vkEndCommandBuffer(frame.cmd);
    auto& f = frames_[frame.slot];
    VkSemaphore renderDone = renderDoneSems_[frame.swapchainImageIdx];

    VkSemaphoreSubmitInfo waitSem{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    waitSem.semaphore = f.acquired;
    waitSem.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

    VkSemaphoreSubmitInfo sigSem{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
    sigSem.semaphore = renderDone;
    sigSem.stageMask = VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT;

    VkCommandBufferSubmitInfo cmdInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    cmdInfo.commandBuffer = frame.cmd;

    VkSubmitInfo2 submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    submit.waitSemaphoreInfoCount   = 1;
    submit.pWaitSemaphoreInfos      = &waitSem;
    submit.commandBufferInfoCount   = 1;
    submit.pCommandBufferInfos      = &cmdInfo;
    submit.signalSemaphoreInfoCount = 1;
    submit.pSignalSemaphoreInfos    = &sigSem;

    vkQueueSubmit2(ctx_->queue(), 1, &submit, f.inFlight);

    VkPresentInfoKHR presentInfo{.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores    = &renderDone;
    presentInfo.swapchainCount     = 1;
    presentInfo.pSwapchains        = &swapchain_;
    presentInfo.pImageIndices      = &frame.swapchainImageIdx;
    vkQueuePresentKHR(ctx_->queue(), &presentInfo);

    currentSlot_ = (currentSlot_ + 1) % kFramesInFlight;
}

void Display::shutdown() {
    if (!ctx_ || ctx_->device() == VK_NULL_HANDLE) return;
    vkDeviceWaitIdle(ctx_->device());
    if (sceneDescriptor_) ImGui_ImplVulkan_RemoveTexture(sceneDescriptor_);
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    if (imguiPool_) vkDestroyDescriptorPool(ctx_->device(), imguiPool_, nullptr);
    for (auto& f : frames_) {
        if (f.acquired) vkDestroySemaphore(ctx_->device(), f.acquired, nullptr);
        if (f.inFlight) vkDestroyFence(ctx_->device(), f.inFlight, nullptr);
        if (f.pool)     vkDestroyCommandPool(ctx_->device(), f.pool, nullptr);
    }
    destroySwapchain();
    if (surface_) vkDestroySurfaceKHR(ctx_->instance(), surface_, nullptr);
    if (window_)  SDL_DestroyWindow(window_);
    SDL_Quit();
    ctx_ = nullptr;
}

} // namespace vx::present