#include "render/cpu_voxel_renderer.h"

#include <algorithm>
#include <stdexcept>
#include <thread>
#include <vector>

#include "render/voxel_trace.h"

namespace render {

CpuVoxelRenderer::CpuVoxelRenderer(vrt::Scene scene) : scene_(std::move(scene)) {
    view_ = scene_.view();
}

void CpuVoxelRenderer::resize(uint32_t width, uint32_t height) {
    width_ = width;
    height_ = height;
}

void CpuVoxelRenderer::render(const vrt::FrameParams& params, vrt::RenderTarget& target) {
    if (target.space != vrt::MemorySpace::Host || target.data == nullptr) {
        throw std::runtime_error("cpu renderer requires a host render target");
    }
    if (target.width == 0 || target.height == 0 || target.pitch < target.width * 4) {
        throw std::runtime_error("invalid render target geometry");
    }
    width_ = target.width;
    height_ = target.height;
    auto* pixels = static_cast<uint8_t*>(target.data);
    const auto renderRows = [&](uint32_t yBegin, uint32_t yEnd) {
        for (uint32_t y = yBegin; y < yEnd; ++y) {
            uint8_t* row = pixels + static_cast<size_t>(y) * target.pitch;
            for (uint32_t x = 0; x < target.width; ++x) {
                const vrt::Ray ray =
                    vrt::cameraRay(params.camera, static_cast<float>(x), static_cast<float>(y),
                                   target.width, target.height);
                const vrt::VoxelHit hit = vrt::traceVoxels(view_, ray, 4096.0f);
                const vrt::Vec3 color = hit.hit ? vrt::shadeSurface(view_, hit, ray)
                                                : vrt::skyColor(view_, ray.direction);
                row[x * 4 + 0] = vrt::toSrgb8(color.x);
                row[x * 4 + 1] = vrt::toSrgb8(color.y);
                row[x * 4 + 2] = vrt::toSrgb8(color.z);
                row[x * 4 + 3] = 255;
            }
        }
    };

    const unsigned hw = std::thread::hardware_concurrency();
    const uint32_t maxThreads = static_cast<uint32_t>(hw > 0 ? hw : 1);
    const uint32_t threadCount = std::max(1u, std::min<uint32_t>(maxThreads, target.height));
    if (threadCount <= 1) {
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

}  // namespace render
