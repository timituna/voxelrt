#pragma once
#include <cstdint>

#include "vrt/math.h"

namespace vrt {

struct InputState {
    Vec2 mouseDelta{};
    bool forward = false;
    bool back = false;
    bool left = false;
    bool right = false;
    bool up = false;
    bool down = false;
    bool boost = false;
    bool lookActive = false;
    bool quit = false;
};

struct PlatformConfig {
    const char* title = "voxelrt";
    uint32_t width = 1280;
    uint32_t height = 720;
    bool resizable = true;
    // Create the window with SDL_WINDOW_VULKAN so M2 can create a surface from it.
    bool enableVulkan = false;
};

// Platform seam. SDL types never cross this interface; Vulkan handles are void*
// because window-system integration is the platform's job.
class IPlatform {
public:
    virtual ~IPlatform() = default;
    virtual bool init(const PlatformConfig& config) = 0;
    virtual void shutdown() = 0;
    virtual void pollEvents() = 0;
    virtual const InputState& input() const = 0;
    virtual bool shouldClose() const = 0;
    virtual void windowSizeInPixels(uint32_t& width, uint32_t& height) const = 0;
    virtual void* nativeWindowHandle() const = 0;
    virtual void setTitle(const char* title) = 0;

    // Vulkan/Wayland/X11 glue, kept opaque here (M2 presenter uses it).
    virtual const char* const* vulkanInstanceExtensions(uint32_t& count) const = 0;
    virtual bool createVulkanSurface(void* instance, void* surfaceOut) = 0;
};

}  // namespace vrt
