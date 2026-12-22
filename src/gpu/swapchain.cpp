#include "gpu/swapchain.h"

#include <VkBootstrap.h>

#include <algorithm>
#include <format>

namespace vx::gpu {

Swapchain::~Swapchain() {
    context_.waitIdle();
    destroyImageObjects();
    if (handle_) vkDestroySwapchainKHR(context_.device(), handle_, nullptr);
}

void Swapchain::destroyImageObjects() {
    for (const VkImageView view : views_) vkDestroyImageView(context_.device(), view, nullptr);
    views_.clear();
    images_.clear();
    renderDone_.clear();
}

bool Swapchain::canDisableVsync() const {
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(context_.physicalDevice(), surface_, &count, nullptr);
    std::vector<VkPresentModeKHR> modes(count);
    vkGetPhysicalDeviceSurfacePresentModesKHR(context_.physicalDevice(), surface_, &count, modes.data());
    return std::any_of(modes.begin(), modes.end(), [](VkPresentModeKHR mode) {
        return mode == VK_PRESENT_MODE_MAILBOX_KHR || mode == VK_PRESENT_MODE_IMMEDIATE_KHR;
    });
}

void Swapchain::recreate(VkExtent2D extent, bool vsync) {
    context_.waitIdle();

    vkb::SwapchainBuilder builder(context_.physicalDevice(), context_.device(), surface_, context_.queueFamily(),
                                  context_.queueFamily());
    builder.set_desired_format({VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
        .add_fallback_format({VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
        .set_desired_extent(extent.width, extent.height)
        .set_image_usage_flags(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)
        .set_desired_present_mode(vsync ? VK_PRESENT_MODE_FIFO_KHR : VK_PRESENT_MODE_MAILBOX_KHR)
        .set_old_swapchain(handle_);
    if (!vsync) builder.add_fallback_present_mode(VK_PRESENT_MODE_IMMEDIATE_KHR);
    builder.add_fallback_present_mode(VK_PRESENT_MODE_FIFO_KHR);

    auto built = builder.build();
    destroyImageObjects();
    if (handle_) vkDestroySwapchainKHR(context_.device(), handle_, nullptr);
    handle_ = VK_NULL_HANDLE;
    if (!built) throw Error("cannot create the swapchain: " + built.error().message());

    handle_ = built->swapchain;
    format_ = built->image_format;
    extent_ = built->extent;
    presentMode_ = built->present_mode;
    minImageCount_ = std::max(2u, built->requested_min_image_count);
    if (format_ != VK_FORMAT_B8G8R8A8_UNORM && format_ != VK_FORMAT_R8G8B8A8_UNORM)
        throw Error("the window surface offers no 8-bit UNORM format");
    images_ = built->get_images().value();
    views_ = built->get_image_views().value();

    context_.setName(VK_OBJECT_TYPE_SWAPCHAIN_KHR, handle_, "swapchain");
    for (std::size_t i = 0; i < images_.size(); ++i) {
        const VkSemaphoreCreateInfo info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkSemaphore semaphore = VK_NULL_HANDLE;
        check(vkCreateSemaphore(context_.device(), &info, nullptr, &semaphore), "create semaphore");
        renderDone_.emplace_back(context_.device(), semaphore);
        context_.setName(VK_OBJECT_TYPE_SEMAPHORE, semaphore, std::format("render done {}", i));
        context_.setName(VK_OBJECT_TYPE_IMAGE, images_[i], std::format("swapchain image {}", i));
        context_.setName(VK_OBJECT_TYPE_IMAGE_VIEW, views_[i], std::format("swapchain view {}", i));
    }
}

} // namespace vx::gpu
