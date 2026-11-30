#pragma once
#include <cstdint>

#include "vrt/renderer.h"

namespace render {

// CUDA-free deterministic pattern used to validate the presentation path before
// the kernel work lands.
class TestPatternRenderer final : public vrt::IRenderer {
public:
    const char* name() const override { return "test-pattern"; }
    void resize(uint32_t width, uint32_t height) override;
    void render(const vrt::FrameParams& params, vrt::RenderTarget& target) override;

private:
    uint32_t width_ = 0;
    uint32_t height_ = 0;
};

}  // namespace render
