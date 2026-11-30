#include "render/test_pattern_renderer.h"

#include <stdexcept>

namespace render {

void TestPatternRenderer::resize(uint32_t width, uint32_t height) {
    width_ = width;
    height_ = height;
}

void TestPatternRenderer::render(const vrt::FrameParams& params, vrt::RenderTarget& target) {
    if (target.space != vrt::MemorySpace::Host || target.data == nullptr) {
        throw std::runtime_error("test pattern renderer requires a host render target");
    }
    auto* pixels = static_cast<uint8_t*>(target.data);
    const uint32_t phase = params.frameIndex * 7u;
    for (uint32_t y = 0; y < target.height; ++y) {
        uint8_t* row = pixels + static_cast<size_t>(y) * target.pitch;
        for (uint32_t x = 0; x < target.width; ++x) {
            const bool checker = (((x / 32) + (y / 32) + phase / 7) & 1u) != 0;
            const uint8_t base = checker ? 200 : 60;
            row[x * 4 + 0] = static_cast<uint8_t>(x * 255 / (target.width > 1 ? target.width - 1 : 1));
            row[x * 4 + 1] = static_cast<uint8_t>(y * 255 / (target.height > 1 ? target.height - 1 : 1));
            row[x * 4 + 2] = base;
            row[x * 4 + 3] = 255;
        }
    }
}

}  // namespace render
