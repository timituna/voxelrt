#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include <vulkan/vulkan.h>

#include <imgui.h>

#include "gpu/context.h"

// Swapchain, frames in flight, ImGui backends and the GUI pass (design §6.3).
// The scene image reaches the screen as an ImGui texture shown in the Viewport.
namespace vx::present {

class Window;

class Display {
public:
    static constexpr uint32_t kFramesInFlight = 2;

    Display(gpu::Context& context, Window& window, VkSurfaceKHR surface, bool vsync);
    ~Display();
    Display(const Display&) = delete;
    Display& operator=(const Display&) = delete;

    // Step 1-2 of §6.3: wait for this slot's fence, acquire a swapchain image,
    // begin the command buffer. Returns false if the frame must be skipped
    // (swapchain recreated, window minimized).
    bool beginFrame();
    // Phase 2: start an ImGui frame (after beginFrame).
    void newGuiFrame();
    VkCommandBuffer commandBuffer() const { return frames_[slot_].cmd; }
    uint32_t frameSlot() const { return slot_; }
    // Step 3c-5: render ImGui into the swapchain image, submit, present.
    void endFrame();

    // Registers the renderer's output with ImGui (re-registers when `generation`
    // changes). Call between beginFrame and newGuiFrame, with the device idle
    // or the old image no longer in use.
    void setSceneImage(VkImageView view, uint64_t generation);
    ImTextureID sceneTexture() const { return sceneTexture_; }
    const char* presentModeName() const { return vsync_ ? "FIFO (vsync)" : "MAILBOX/IMMEDIATE"; }
    VkExtent2D swapchainExtent() const;

private:
    struct FrameSlot {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        VkSemaphore acquired = VK_NULL_HANDLE;
    };
    void createRenderDoneSemaphores();
    void destroyRenderDoneSemaphores();
    void recreateSwapchain();

    gpu::Context& ctx_;
    Window& window_;
    VkSurfaceKHR surface_;
    bool vsync_;
    std::unique_ptr<gpu::Swapchain> swapchain_;
    std::array<FrameSlot, kFramesInFlight> frames_{};
    std::vector<VkSemaphore> renderDone_;  // one per swapchain image
    VkDescriptorPool imguiPool_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    ImTextureID sceneTexture_ = 0;
    uint64_t sceneGeneration_ = ~0ull;
    uint32_t slot_ = 0;
    uint32_t imageIndex_ = 0;
    bool needsRecreate_ = false;
};

}  // namespace vx::present
