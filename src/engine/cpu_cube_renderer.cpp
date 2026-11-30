// CPU reference renderer for the cube engine. Same shading code as the CUDA
// renderer (engine/cube_trace.h); used for tests, CI and machines without a GPU.
#include <algorithm>
#include <stdexcept>
#include <thread>
#include <vector>

#include "engine/cube_renderer.h"
#include "engine/cube_trace.h"
#include "vrt/camera.h"

namespace vxe {
namespace {

class CpuCubeRenderer final : public vrt::IRenderer {
public:
    explicit CpuCubeRenderer(const World& world) : world_(world) {}

    const char* name() const override { return "cube-cpu"; }

    void resize(uint32_t, uint32_t) override {}

    void render(const vrt::FrameParams& params, vrt::RenderTarget& target) override {
        if (target.space != vrt::MemorySpace::Host || target.data == nullptr) {
            throw std::runtime_error("cube-cpu renderer requires a host render target");
        }
        if (target.width == 0 || target.height == 0 || target.pitch < target.width * 4) {
            throw std::runtime_error("invalid render target geometry");
        }
        const WorldView view = world_.view();
        const ShadeSettings settings{};
        auto* pixels = static_cast<uint8_t*>(target.data);
        const auto renderRows = [&](uint32_t yBegin, uint32_t yEnd) {
            for (uint32_t y = yBegin; y < yEnd; ++y) {
                uint8_t* row = pixels + static_cast<size_t>(y) * target.pitch;
                for (uint32_t x = 0; x < target.width; ++x) {
                    const vrt::Ray ray =
                        vrt::cameraRay(params.camera, static_cast<float>(x),
                                       static_cast<float>(y), target.width, target.height);
                    writePixel(row + x * 4, radiance(view, ray, settings, y * target.width + x),
                               view.environment.exposure);
                }
            }
        };

        const unsigned hw = std::thread::hardware_concurrency();
        const uint32_t threadCount =
            std::max(1u, std::min<uint32_t>(hw > 0 ? hw : 1, target.height));
        if (threadCount == 1) {
            renderRows(0, target.height);
            return;
        }
        std::vector<std::thread> workers;
        workers.reserve(threadCount);
        const uint32_t band = (target.height + threadCount - 1) / threadCount;
        for (uint32_t t = 0; t < threadCount; ++t) {
            const uint32_t yBegin = t * band;
            const uint32_t yEnd = std::min(yBegin + band, target.height);
            if (yBegin >= yEnd) break;
            workers.emplace_back(renderRows, yBegin, yEnd);
        }
        for (auto& worker : workers) worker.join();
    }

private:
    const World& world_;
};

}  // namespace

std::unique_ptr<vrt::IRenderer> makeCpuCubeRenderer(const World& world) {
    return std::make_unique<CpuCubeRenderer>(world);
}

}  // namespace vxe
