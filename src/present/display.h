// src/present/display.h
#pragma once
#include "gpu/context.h"
#include <array>
#include <optional>
#include <vector>

struct SDL_Window;

namespace vx::present {

struct FrameContext {
    VkCommandBuffer cmd                = VK_NULL_HANDLE;
    uint32_t        slot               = 0;
    uint32_t        swapchainImageIdx  = 0;
    VkImageView     swapchainImageView = VK_NULL_HANDLE;
};

class Display {
public:
    static constexpr uint32_t kFramesInFlight = 2;

    bool initWindowAndSurface(gpu::Context& ctx, const char* title, uint32_t w, uint32_t h, bool vsync);
    bool initSwapchainAndImGui(gpu::Context& ctx);
    void shutdown();

    std::vector<const char*> requiredVulkanExtensions() const;
    VkSurfaceKHR             surface() const noexcept { return surface_; }

    void pollEvents(bool& shouldQuit, bool& windowResized);
    void recreateSwapchain();
    void setSceneImage(VkImageView view, VkSampler sampler);
    void* sceneTextureId() const noexcept { return reinterpret_cast<void*>(sceneDescriptor_); }

    void                        beginUiFrame();
    std::optional<FrameContext> beginFrame();
    void                        recordUiAndTransition(VkCommandBuffer cmd, VkImageView swapchainView);
    void                        submitAndPresent(const FrameContext& frame);

private:
    void buildSwapchain();
    void destroySwapchain();

    gpu::Context*              ctx_            = nullptr;
    SDL_Window*                window_         = nullptr;
    VkSurfaceKHR               surface_        = VK_NULL_HANDLE;
    VkSwapchainKHR             swapchain_      = VK_NULL_HANDLE;
    VkFormat                   swapFormat_     = VK_FORMAT_B8G8R8A8_UNORM;
    VkExtent2D                 swapExtent_     = {1280, 720};
    bool                       vsync_          = true;

    std::vector<VkImage>       swapImages_;
    std::vector<VkImageView>   swapViews_;
    std::vector<VkSemaphore>   renderDoneSems_;

    struct FrameSync {
        VkCommandPool   pool      = VK_NULL_HANDLE;
        VkCommandBuffer cmd       = VK_NULL_HANDLE;
        VkFence         inFlight  = VK_NULL_HANDLE;
        VkSemaphore     acquired  = VK_NULL_HANDLE;
    };
    std::array<FrameSync, kFramesInFlight> frames_{};
    uint32_t                               currentSlot_     = 0;
    VkDescriptorPool                       imguiPool_       = VK_NULL_HANDLE;
    VkDescriptorSet                        sceneDescriptor_ = VK_NULL_HANDLE;
};

} // namespace vx::present