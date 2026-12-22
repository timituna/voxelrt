#include "present/display.h"

#include "gpu/barrier.h"

#include <SDL3/SDL.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

#include <cstdint>

namespace vx::present {
namespace {

void checkImGui(VkResult result) {
    gpu::check(result, "ImGui Vulkan backend");
}

} // namespace

Display::Display(gpu::Context& context, Window& window, VkSurfaceKHR surface, const DisplayDesc& desc)
    : context_(context), window_(window), swapchain_(context, surface), vsync_(desc.vsync) {
    if (!rebuildSwapchain()) throw gpu::Error("the window has no drawable area");

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigWindowsMoveFromTitleBarOnly = true; // dragging in the viewport must not move the window
    if (char* directory = desc.persistLayout ? SDL_GetPrefPath("", "voxel-app") : nullptr) {
        layoutFile_ = std::string(directory) + "imgui.ini";
        SDL_free(directory);
    }
    io.IniFilename = layoutFile_.empty() ? nullptr : layoutFile_.c_str();

    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    const float scale = window.displayScale() / SDL_GetWindowPixelDensity(window.handle());
    style.Colors[ImGuiCol_PopupBg].w = 1.0f;
    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;

    ImGui_ImplSDL3_InitForVulkan(window.handle());

    const VkFormat format = swapchain_.format();
    ImGui_ImplVulkan_InitInfo info{};
    info.ApiVersion = VK_API_VERSION_1_3;
    info.Instance = context.instance();
    info.PhysicalDevice = context.physicalDevice();
    info.Device = context.device();
    info.QueueFamily = context.queueFamily();
    info.Queue = context.queue();
    info.DescriptorPoolSize = 64;
    info.MinImageCount = swapchain_.minImageCount();
    info.ImageCount = swapchain_.imageCount();
    info.UseDynamicRendering = true;
    info.PipelineInfoMain.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    info.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    info.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &format;
    info.CheckVkResultFn = checkImGui;
    if (!ImGui_ImplVulkan_Init(&info)) throw gpu::Error("cannot initialise the ImGui Vulkan backend");
}

Display::~Display() {
    vkDeviceWaitIdle(context_.device());
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
}

ImTextureID Display::setSceneImage(VkImageView view) {
    if (sceneTexture_) ImGui_ImplVulkan_RemoveTexture(sceneTexture_);
    sceneTexture_ = ImGui_ImplVulkan_AddTexture(view, VK_IMAGE_LAYOUT_GENERAL);
    return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(sceneTexture_));
}

void Display::beginGui() {
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
}

void Display::endGui() {
    ImGui::Render();
}

bool Display::rebuildSwapchain() {
    const VkExtent2D size = window_.pixelSize();
    if (size.width == 0 || size.height == 0) return false;
    swapchain_.recreate(size, vsync_);
    builtFor_ = size;
    swapchainStale_ = false;
    return true;
}

void Display::setVsync(bool vsync) {
    if (vsync == vsync_) return;
    vsync_ = vsync;
    swapchainStale_ = true;
}

std::optional<uint32_t> Display::acquire(const gpu::FrameSlot& slot) {
    // Wayland never reports OUT_OF_DATE, so the window size is compared every frame: with the size we
    // asked for, not with the one we got, which the window system may have adjusted.
    const VkExtent2D size = window_.pixelSize();
    const bool resized = size.width != builtFor_.width || size.height != builtFor_.height;
    if ((swapchainStale_ || resized) && !rebuildSwapchain()) return std::nullopt;

    // A hidden window may get no image at all. The timeout keeps the event loop running meanwhile.
    constexpr uint64_t kTimeoutNs = 200'000'000;
    uint32_t image = 0;
    const VkResult result = vkAcquireNextImageKHR(context_.device(), swapchain_.handle(), kTimeoutNs,
                                                  slot.acquired.get(), VK_NULL_HANDLE, &image);
    if (result == VK_TIMEOUT || result == VK_NOT_READY) return std::nullopt;
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        swapchainStale_ = true;
        return std::nullopt;
    }
    // SUBOPTIMAL still delivers a usable image (and signals the semaphore): draw it, then rebuild.
    if (result == VK_SUBOPTIMAL_KHR) swapchainStale_ = true;
    else gpu::check(result, "acquire swapchain image");
    return image;
}

void Display::recordGui(VkCommandBuffer cmd, uint32_t image) {
    constexpr gpu::Access kAttachmentWrite{VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                           VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    // The source stage matches the acquire semaphore's wait stage, which orders this after the acquire.
    gpu::imageBarrier(cmd, swapchain_.image(image),
                      {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE},
                      {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                       VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT},
                      VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

    VkRenderingAttachmentInfo attachment{.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    attachment.imageView = swapchain_.view(image);
    attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.clearValue.color = {{0.06f, 0.06f, 0.07f, 1.0f}};
    VkRenderingInfo rendering{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea = {{0, 0}, swapchain_.extent()};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &attachment;
    vkCmdBeginRendering(cmd, &rendering);
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);
    vkCmdEndRendering(cmd);

    // The destination stage is not NONE, so that the transition is chained to the semaphore signal.
    gpu::imageBarrier(cmd, swapchain_.image(image), kAttachmentWrite,
                      {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE},
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
}

void Display::present(uint32_t image) {
    const VkSemaphore wait = swapchain_.renderDone(image);
    const VkSwapchainKHR swapchain = swapchain_.handle();
    VkPresentInfoKHR info{.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &wait;
    info.swapchainCount = 1;
    info.pSwapchains = &swapchain;
    info.pImageIndices = &image;
    const VkResult result = vkQueuePresentKHR(context_.queue(), &info);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) swapchainStale_ = true;
    else gpu::check(result, "present");
}

} // namespace vx::present
