// Swapchain wrapper used by vx_present. Always UNORM: the shader writes sRGB-encoded values and an
// _SRGB swapchain would encode them a second time (design 6.2).
#pragma once

#include "gpu/context.h"

#include <cstdint>
#include <vector>

namespace vx::gpu {

class Swapchain {
public:
    Swapchain(Context& context, VkSurfaceKHR surface) : context_(context), surface_(surface) {}
    ~Swapchain();
    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;

    // Waits for the device, then (re)builds everything that depends on the size or present mode.
    void recreate(VkExtent2D extent, bool vsync);
    bool canDisableVsync() const; // the surface offers a present mode that does not wait

    VkSwapchainKHR handle() const { return handle_; }
    VkFormat format() const { return format_; }
    VkExtent2D extent() const { return extent_; }
    VkPresentModeKHR presentMode() const { return presentMode_; }
    uint32_t minImageCount() const { return minImageCount_; }
    uint32_t imageCount() const { return static_cast<uint32_t>(images_.size()); }
    VkImage image(uint32_t index) const { return images_[index]; }
    VkImageView view(uint32_t index) const { return views_[index]; }
    VkSemaphore renderDone(uint32_t index) const { return renderDone_[index].get(); }

private:
    void destroyImageObjects();

    Context& context_;
    VkSurfaceKHR surface_;
    VkSwapchainKHR handle_ = VK_NULL_HANDLE;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    VkExtent2D extent_{0, 0};
    VkPresentModeKHR presentMode_ = VK_PRESENT_MODE_FIFO_KHR;
    uint32_t minImageCount_ = 2;
    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;
    std::vector<UniqueSemaphore> renderDone_; // one per image: present may hold it past our frame fence
};

} // namespace vx::gpu
