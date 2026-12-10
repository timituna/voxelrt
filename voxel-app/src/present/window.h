#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include <vulkan/vulkan.h>

struct SDL_Window;

// SDL3 window and event pump (design §6.1, phase 1). Events are forwarded to
// ImGui once Display has created the ImGui context.
namespace vx::present {

class Window {
public:
    Window(uint32_t width, uint32_t height, const char* title);
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    std::vector<std::string> vulkanInstanceExtensions() const;
    VkSurfaceKHR createSurface(VkInstance instance) const;

    void pollEvents();  // phase 1
    bool shouldClose() const { return quit_; }
    bool minimized() const;
    VkExtent2D pixelSize() const;
    // True once after the size changed (the creation-time event is ignored).
    bool takeResized();
    void setForwardToImGui(bool on) { forwardToImGui_ = on; }
    SDL_Window* handle() const { return window_; }

private:
    SDL_Window* window_ = nullptr;
    bool quit_ = false;
    bool resized_ = false;
    bool forwardToImGui_ = false;
};

}  // namespace vx::present
