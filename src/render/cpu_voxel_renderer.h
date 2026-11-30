#pragma once
#include <cstdint>

#include "vrt/renderer.h"
#include "vrt/scene.h"

namespace render {

class CpuVoxelRenderer final : public vrt::IRenderer {
public:
    explicit CpuVoxelRenderer(vrt::Scene scene);

    const char* name() const override { return "cpu-dda"; }
    void resize(uint32_t width, uint32_t height) override;
    void render(const vrt::FrameParams& params, vrt::RenderTarget& target) override;

private:
    vrt::Scene scene_;
    vrt::SceneView view_;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
};

}  // namespace render
