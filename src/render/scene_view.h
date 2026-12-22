// What the renderer sees of the world: plain data, rebuilt every frame by extract (design 4.1).
#pragma once

#include "core/assets.h"
#include "core/gpu_shared.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace vx::render {

struct CameraView {
    glm::vec3 position{0.0f};
    glm::vec3 right{1.0f, 0.0f, 0.0f}, up{0.0f, 1.0f, 0.0f}, forward{0.0f, 0.0f, -1.0f};
    float fovY = 1.0472f;
    float maxDistance = 2000.0f;

    bool operator==(const CameraView&) const = default;
};

struct VolumeView { // the voxel data to keep on the GPU; spans are valid until the World changes
    Uuid asset;
    glm::uvec3 capacity{0}, dims{0};
    std::span<const uint8_t> cells, occupancy;
    std::vector<ChunkCoord> dirtyChunks; // taken from the model: now the renderer's responsibility
};

struct SceneView {
    bool hasCamera = false; // false: `camera` is a default and the UI should say so
    CameraView camera;
    gpu::Scene scene{};
    std::array<gpu::PointLight, gpu::kMaxPointLights> pointLights{};
    std::vector<gpu::ModelInstance> instances; // v1: at most one
    std::optional<VolumeView> volume;
};

} // namespace vx::render
