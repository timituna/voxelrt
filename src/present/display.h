// Swapchain presentation and the Dear ImGui backends (design 6.2, 6.3 step c). ImGui is the only thing
// that ever draws to the window: the scene image is a texture inside its "Viewport" panel.
#pragma once

#include "gpu/frame_ring.h"
#include "gpu/swapchain.h"
#include "present/window.h"

#include <imgui.h>

#include <optional>
#include <string>

namespace vx::present {

struct DisplayDesc {
    bool vsync = true;
    std::string layoutFile; // where to keep the panel layout; empty = nowhere
};

class Display {
public:
    Display(gpu::Context& context, Window& window, VkSurfaceKHR surface, const DisplayDesc& desc);
    ~Display();
    Display(const Display&) = delete;
    Display& operator=(const Display&) = delete;

    // Registers the image to show; it must stay in VK_IMAGE_LAYOUT_GENERAL. Call again whenever the view
    // changed, with the device idle and outside beginGui()/endGui().
    ImTextureID setSceneImage(VkImageView view); // null: there is none any more

    void beginGui(); // phase 2, before any panel
    void endGui();   // phase 2, after the last panel

    // The swapchain image to draw into, or nullopt if this frame has to be skipped (resized, minimized).
    std::optional<uint32_t> acquire(const gpu::FrameSlot& slot);
    void recordGui(VkCommandBuffer cmd, uint32_t image);
    VkSemaphore renderDone(uint32_t image) const { return swapchain_.renderDone(image); }
    void present(uint32_t image);

    void setVsync(bool vsync);
    bool vsync() const { return vsync_; }
    bool canDisableVsync() const { return swapchain_.canDisableVsync(); }
    VkExtent2D extent() const { return swapchain_.extent(); }

private:
    bool rebuildSwapchain(); // false while the window has no area

    gpu::Context& context_;
    Window& window_;
    gpu::Swapchain swapchain_;
    bool vsync_;
    bool swapchainStale_ = true;
    VkExtent2D builtFor_{0, 0}; // window size at the last swapchain rebuild
    std::string layoutFile_; // ImGui keeps a pointer to it
    VkDescriptorSet sceneTexture_ = VK_NULL_HANDLE;
};

} // namespace vx::present
