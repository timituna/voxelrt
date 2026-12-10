#include "present/window.h"

#include <stdexcept>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <imgui_impl_sdl3.h>

namespace vx::present {

Window::Window(uint32_t width, uint32_t height, const char* title) {
    if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(std::string("SDL_Init: ") + SDL_GetError());
    window_ = SDL_CreateWindow(title, static_cast<int>(width), static_cast<int>(height),
                               SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE |
                                   SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (window_ == nullptr) {
        throw std::runtime_error(std::string("SDL_CreateWindow: ") + SDL_GetError());
    }
}

Window::~Window() {
    if (window_ != nullptr) SDL_DestroyWindow(window_);
    SDL_Quit();
}

std::vector<std::string> Window::vulkanInstanceExtensions() const {
    Uint32 count = 0;
    const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
    if (names == nullptr) throw std::runtime_error(std::string("SDL_Vulkan: ") + SDL_GetError());
    return std::vector<std::string>(names, names + count);
}

VkSurfaceKHR Window::createSurface(VkInstance instance) const {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (!SDL_Vulkan_CreateSurface(window_, instance, nullptr, &surface)) {
        throw std::runtime_error(std::string("SDL_Vulkan_CreateSurface: ") + SDL_GetError());
    }
    return surface;
}

void Window::pollEvents() {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (forwardToImGui_) ImGui_ImplSDL3_ProcessEvent(&event);
        switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                quit_ = true;
                break;
            case SDL_EVENT_KEY_DOWN:
                if (event.key.key == SDLK_ESCAPE) quit_ = true;
                break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                resized_ = true;
                break;
            default:
                break;
        }
    }
}

bool Window::minimized() const { return (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) != 0; }

VkExtent2D Window::pixelSize() const {
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window_, &w, &h);
    return {static_cast<uint32_t>(w > 0 ? w : 0), static_cast<uint32_t>(h > 0 ? h : 0)};
}

bool Window::takeResized() {
    const bool r = resized_;
    resized_ = false;
    return r;
}

}  // namespace vx::present
