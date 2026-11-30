#pragma once
#include <cstdint>
#include <memory>

#include "vrt/camera.h"

namespace vrt {

enum class MemorySpace { Host, Device };

// A frame buffer handed to a renderer. Host = CPU pointer; Device = CUDA device
// pointer (used by the M2 CUDA->Vulkan interop ring). 8-bit RGBA, row-major.
struct RenderTarget {
    void* data = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t pitch = 0;  // bytes per row
    MemorySpace space = MemorySpace::Host;
};

struct FrameParams {
    Camera camera{};
    uint32_t frameIndex = 0;
    bool resetAccum = true;
    float timeSeconds = 0.0f;
};

// Renderer seam. No Vulkan/SDL/CUDA types cross this interface.
class IRenderer {
public:
    virtual ~IRenderer() = default;
    virtual const char* name() const = 0;
    virtual void resize(uint32_t width, uint32_t height) = 0;
    virtual void render(const FrameParams& params, RenderTarget& target) = 0;
};

}  // namespace vrt
