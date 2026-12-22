// What the renderer sees of the world: plain data, rebuilt every frame by extract (design 4.1).
#pragma once

#include "core/assets.h"
#include "core/gpu_shared.h"

#include <array>
#include <cstdint>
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

struct ModelView { // one voxel model of the project; spans are valid until the World changes
    Uuid asset;
    glm::uvec3 capacity{0}, dims{0};
    std::span<const uint8_t> cells, occupancy;
    std::vector<ChunkCoord> dirtyChunks; // taken from the model: now the renderer's responsibility
    std::array<uint32_t, gpu::kPaletteSize> materials{}; // slot -> index into SceneView::materials
};

struct InstanceView { // one visible entity with a model
    Uuid entity;
    uint32_t model = 0;      // index into SceneView::models
    glm::vec3 origin{0.0f};  // world position of the corner of cell (0, 0, 0)
    bool operator==(const InstanceView&) const = default;
};

struct SceneView {
    bool hasCamera = false; // false: `camera` is a default and the UI should say so
    CameraView camera;
    gpu::Scene scene{};
    std::array<gpu::PointLight, gpu::kMaxPointLights> pointLights{};
    std::vector<ModelView> models;        // all of them, so that hidden ones stay up to date on the GPU
    std::vector<InstanceView> instances;  // at most gpu::kMaxModels, sorted by entity
    uint32_t instancesLeftOut = 0;        // beyond that limit
    std::vector<gpu::Material> materials;
    bool hasTransparency = false;         // some visible model uses a transparent material
};

} // namespace vx::render
