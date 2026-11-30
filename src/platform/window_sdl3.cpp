// Platform implementation. SDL is confined to this translation unit plus the
// presenter; no SDL types appear in include/vrt/*.
#include "platform/window_sdl3.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <cstdio>

namespace platform {
namespace {

class SdlPlatform final : public vrt::IPlatform {
public:
    bool init(const vrt::PlatformConfig& config) override {
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
            return false;
        }
        SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
        if (config.resizable) flags |= SDL_WINDOW_RESIZABLE;
        if (config.enableVulkan) flags |= SDL_WINDOW_VULKAN;
        window_ = SDL_CreateWindow(config.title, static_cast<int>(config.width),
                                   static_cast<int>(config.height), flags);
        if (window_ == nullptr) {
            std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
            SDL_Quit();
            return false;
        }
        const char* driver = SDL_GetCurrentVideoDriver();
        std::fprintf(stderr, "[info] SDL %d.%d.%d, video driver: %s\n", SDL_MAJOR_VERSION,
                     SDL_MINOR_VERSION, SDL_MICRO_VERSION, driver != nullptr ? driver : "unknown");
        return true;
    }

    void shutdown() override {
        if (window_ != nullptr) SDL_DestroyWindow(window_);
        window_ = nullptr;
        SDL_Quit();
    }

    void pollEvents() override {
        input_.mouseDelta = {};
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_EVENT_QUIT:
                    input_.quit = true;
                    break;
                case SDL_EVENT_KEY_DOWN:
                    if (event.key.scancode == SDL_SCANCODE_ESCAPE) input_.quit = true;
                    if (event.key.scancode == SDL_SCANCODE_F11 && window_ != nullptr) {
                        const bool fullscreen =
                            (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
                        SDL_SetWindowFullscreen(window_, !fullscreen);
                    }
                    break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                    if (event.button.button == SDL_BUTTON_RIGHT && window_ != nullptr) {
                        SDL_SetWindowRelativeMouseMode(window_, true);
                    }
                    break;
                case SDL_EVENT_MOUSE_BUTTON_UP:
                    if (event.button.button == SDL_BUTTON_RIGHT && window_ != nullptr) {
                        SDL_SetWindowRelativeMouseMode(window_, false);
                    }
                    break;
                default:
                    break;
            }
        }

        if (window_ != nullptr && SDL_GetWindowRelativeMouseMode(window_)) {
            float dx = 0.0f;
            float dy = 0.0f;
            SDL_GetRelativeMouseState(&dx, &dy);
            input_.mouseDelta = {dx, dy};
            input_.lookActive = true;
        } else {
            input_.lookActive = false;
        }

        const bool* keys = SDL_GetKeyboardState(nullptr);
        if (keys != nullptr) {
            input_.forward = keys[SDL_SCANCODE_W];
            input_.back = keys[SDL_SCANCODE_S];
            input_.left = keys[SDL_SCANCODE_A];
            input_.right = keys[SDL_SCANCODE_D];
            input_.up = keys[SDL_SCANCODE_E];
            input_.down = keys[SDL_SCANCODE_Q];
            input_.boost = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT];
        }
    }

    const vrt::InputState& input() const override { return input_; }
    bool shouldClose() const override { return input_.quit; }

    void windowSizeInPixels(uint32_t& width, uint32_t& height) const override {
        int w = 0;
        int h = 0;
        if (window_ != nullptr) {
            SDL_GetWindowSizeInPixels(window_, &w, &h);
        }
        width = static_cast<uint32_t>(w);
        height = static_cast<uint32_t>(h);
    }

    void* nativeWindowHandle() const override { return window_; }

    void setTitle(const char* title) override {
        if (window_ != nullptr) SDL_SetWindowTitle(window_, title);
    }

    const char* const* vulkanInstanceExtensions(uint32_t& count) const override {
        Uint32 n = 0;
        const char* const* exts = SDL_Vulkan_GetInstanceExtensions(&n);
        count = n;
        return exts;
    }

    bool createVulkanSurface(void* instance, void* surfaceOut) override {
        if (window_ == nullptr || instance == nullptr || surfaceOut == nullptr) return false;
        return SDL_Vulkan_CreateSurface(window_, static_cast<VkInstance>(instance), nullptr,
                                        static_cast<VkSurfaceKHR*>(surfaceOut));
    }

private:
    SDL_Window* window_ = nullptr;
    vrt::InputState input_{};
};

}  // namespace

SdlInfo querySdlInfo() {
    SdlInfo info;
    const int linkedVersion = SDL_GetVersion();
    info.major = SDL_VERSIONNUM_MAJOR(linkedVersion);
    info.minor = SDL_VERSIONNUM_MINOR(linkedVersion);
    info.patch = SDL_VERSIONNUM_MICRO(linkedVersion);
    const int count = SDL_GetNumVideoDrivers();
    for (int i = 0; i < count; ++i) {
        const char* name = SDL_GetVideoDriver(i);
        if (name != nullptr) info.videoDrivers.emplace_back(name);
    }
    return info;
}

std::unique_ptr<vrt::IPlatform> makeSdlPlatform() {
    return std::make_unique<SdlPlatform>();
}

}  // namespace platform
