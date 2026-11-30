// Deterministic golden-image test for the shared voxel traversal/shading core.
// Runs without a GPU: it is the CI floor for renderer correctness.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "render/cpu_voxel_renderer.h"
#include "util/ppm.h"
#include "vrt/camera.h"
#include "vrt/scene.h"

namespace {

constexpr uint32_t kWidth = 96;
constexpr uint32_t kHeight = 54;

std::vector<uint8_t> renderOneFrame() {
    const vrt::Scene scene = vrt::makeDemoScene();
    render::CpuVoxelRenderer renderer(scene);
    renderer.resize(kWidth, kHeight);
    vrt::FrameParams params;
    vrt::cameraLookAt(params.camera, vrt::Vec3{88.0f, 36.0f, 100.0f},
                      vrt::Vec3{30.0f, 16.0f, 30.0f});
    std::vector<uint8_t> pixels(static_cast<size_t>(kWidth) * kHeight * 4, 0);
    vrt::RenderTarget target;
    target.data = pixels.data();
    target.width = kWidth;
    target.height = kHeight;
    target.pitch = kWidth * 4;
    target.space = vrt::MemorySpace::Host;
    renderer.render(params, target);
    return pixels;
}

int fail(const char* message) {
    std::fprintf(stderr, "FAIL: %s\n", message);
    return 1;
}

}  // namespace

int main() {
    const std::vector<uint8_t> first = renderOneFrame();
    const std::vector<uint8_t> second = renderOneFrame();
    if (std::memcmp(first.data(), second.data(), first.size()) != 0) {
        return fail("cpu renderer is not deterministic");
    }
    std::printf("determinism: ok (%zu bytes)\n", first.size());

    std::vector<uint8_t> golden;
    uint32_t goldenWidth = 0;
    uint32_t goldenHeight = 0;
    if (!util::readPpm(VRT_GOLDEN_PPM, golden, goldenWidth, goldenHeight)) {
        std::printf("golden image not found (%s); skipping comparison\n", VRT_GOLDEN_PPM);
        return 0;
    }
    if (goldenWidth != kWidth || goldenHeight != kHeight) {
        return fail("golden image has unexpected dimensions");
    }

    double meanAbsDiff = 0.0;
    uint32_t outlierPixels = 0;
    const uint32_t pixelCount = kWidth * kHeight;
    for (uint32_t i = 0; i < pixelCount; ++i) {
        double diff = 0.0;
        for (uint32_t c = 0; c < 3; ++c) {
            diff += std::fabs(static_cast<double>(first[i * 4 + c]) -
                              static_cast<double>(golden[i * 3 + c]));
        }
        diff /= 3.0;
        meanAbsDiff += diff;
        if (diff > 24.0) ++outlierPixels;
    }
    meanAbsDiff /= static_cast<double>(pixelCount);
    const double outlierFraction = static_cast<double>(outlierPixels) / pixelCount;
    std::printf("golden compare: mean abs diff %.2f, outliers %.2f%%\n", meanAbsDiff,
                outlierFraction * 100.0);
    if (meanAbsDiff > 6.0) return fail("mean absolute difference vs golden image too large");
    if (outlierFraction > 0.02) return fail("too many outlier pixels vs golden image");
    std::printf("golden compare: ok\n");
    return 0;
}
