// What the files of the renderer share.
#pragma once

#include "gpu/barrier.h"
#include "render/renderer.h"
#include "render/scene_view.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <utility>

namespace vx::render {

inline constexpr gpu::Access kFragmentRead{VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
inline constexpr gpu::Access kComputeWrite{VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
inline constexpr gpu::Access kHostRead{VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT};
inline constexpr gpu::Access kClear{VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};

inline constexpr VkFormat kHalf = VK_FORMAT_R16G16B16A16_SFLOAT, kFloat = VK_FORMAT_R32G32B32A32_SFLOAT, kUint = VK_FORMAT_R32G32B32A32_UINT;

// Light that would add less than this to a pixel is not looked for. The tone mapping shows everything below 1.8e-4 as black.
inline constexpr float kLightCutoffs[] = {2e-5f, 1e-3f, 4e-3f};
// Light that has bounced is cut off there. White paper in the sun is about 1.
inline constexpr float kBrightestDot = 16.0f;
inline constexpr uint32_t kPhotonFrames = 16, kPhotonFramesMoving = 3; // that are one mean
constexpr uint32_t photonCellsFor(uint32_t photons) { return std::bit_ceil(std::min(photons * 4, 1u << 21)); }
// What the bounces that are not traced add is taken to be this part of the light of the last one, times its colour, and so on.
inline constexpr float kRestOfBounces = 0.6f;

// Where inside its pixel the sample number n is, from -0.5 to 0.5: Roberts' R2 sequence, which fills the square evenly at
// every length. The first one is in the middle.
inline glm::vec2 jitterOf(uint32_t n) {
    const glm::dvec2 step(0.75487766624669276, 0.56984029099805327);
    return glm::vec2(glm::fract(glm::dvec2(0.5) + step * double(n % (1u << 20))) - 0.5);
}

inline gpu::View viewOf(const CameraView& camera, VkExtent2D extent) {
    gpu::View view{};
    view.position = camera.position;
    view.right = camera.right;
    view.up = camera.up;
    view.forward = camera.forward;
    view.tanHalfFovY = std::tan(camera.fovY * 0.5f);
    view.aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    view.maxDistance = camera.maxDistance;
    return view;
}

inline glm::uvec3 hazeGridSize(HazeGrid grid) {
    constexpr std::array<glm::uvec3, 3> kSizes{{{80, 45, 32}, {160, 90, 64}, {240, 135, 96}}};
    return kSizes[std::size_t(grid)];
}

// Shadows need no more than that, because each light has its own ray in every pixel.
inline constexpr uint32_t kShadowPasses = 3;

inline constexpr uint32_t kLargestTile = 512, kSmallestTile = 32, kStep = 8;
inline constexpr double kPieceMs = 50.0; // long enough to be worth it, and short enough for the window and the driver
inline constexpr uint32_t kMostPerPass = 16;
inline constexpr uint32_t kRowsAtOnce = 256;
inline constexpr uint32_t kCleanPasses = 5;

struct Renderer::Capture {
    CaptureDesc desc;
    Plan plan;
    bool isReady = false;
    VkExtent2D tile;       // of the images
    Images images;
    Glow glow;
    bool hasGlow = false; // there is something in it
    RenderImage sum;
    // For taking the grain out at the end, only if that is wanted: see capture_traits.comp and capture_clean.comp.
    RenderImage colourSeen, placeSeen, squares, distances;
    std::array<RenderImage, 2> clean;
    bool isClean = false; // the first of them is the picture as it is now
    CameraView camera;
    bool hasCamera = false;

    uint32_t done = 0;     // samples that every pixel has
    uint32_t perPass = 1;  // that are added on the way through the picture now
    glm::uvec2 at{0};      // where the next piece begins
    uint32_t rowHeight = 64;
    double speed = 128.0 * 128.0 / kPieceMs; // samples per millisecond: at first a guess that is slow enough for every GPU
    std::array<double, gpu::kFramesInFlight> pieces{}; // how many samples the last frames had
    uint32_t next = 0;     // of `pieces`

    bool isDone() const { return desc.samples > 0 && done >= desc.samples; }
    uint32_t wantedPerPass() const {
        uint32_t count = 1;
        while (count < kMostPerPass && speed * kPieceMs > 2.0 * count * tile.width * tile.height) count *= 2;
        return desc.samples > 0 ? std::clamp(desc.samples - std::min(done, desc.samples), 1u, count) : count;
    }
    static uint32_t rounded(double size, uint32_t most) { return std::clamp(uint32_t(size) / kStep * kStep, kSmallestTile, most); }
    void restart() {
        done = 0;
        at = {0, 0};
        perPass = 1;
        hasGlow = isClean = false;
    }
    // The next piece. It is on its way when this returns.
    std::pair<glm::uvec2, glm::uvec2> nextPiece() {
        const double pixels = speed * kPieceMs / perPass;
        if (at.x == 0) rowHeight = std::min(rounded(std::sqrt(pixels), tile.height), desc.size.y - at.y);
        const glm::uvec2 from = at, size = glm::min(glm::uvec2(rounded(pixels / rowHeight, tile.width), rowHeight), desc.size - at);
        at.x += size.x;
        if (at.x >= desc.size.x) at = {0, at.y + size.y};
        return {from, size};
    }
};

} // namespace vx::render
