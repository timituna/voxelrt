// What the renderer sees of the world: plain data, rebuilt every frame by extract (design 4.1).
#pragma once

#include "core/assets.h"
#include "core/cell_set.h"
#include "core/gpu_shared.h"

#include <array>
#include <cstdint>
#include <vector>

namespace vx::render {

struct CameraView {
    glm::vec3 position{0.0f};
    glm::vec3 right{1.0f, 0.0f, 0.0f}, up{0.0f, 1.0f, 0.0f}, forward{0.0f, 0.0f, -1.0f};
    float fovY = 1.0472f;
    float maxDistance = 2000.0f;

    bool operator==(const CameraView&) const = default;
};

struct ModelView { // one voxel model of the project
    Uuid asset;
    AssetHandle<VoxelModel> handle;      // another one = a model that was deleted and came back
    uint64_t revision = 0;               // AssetInfo::revision
    const VoxelModel* model = nullptr;   // valid until the World changes
    std::vector<ChunkCoord> dirtyChunks; // taken from the model: now the renderer's responsibility
};

struct InstanceView { // one visible entity with voxels
    Uuid entity;
    Uuid model;
    glm::ivec3 origin{0}; // the cell of the world where its cell (0, 0, 0) is
    bool operator==(const InstanceView&) const = default;
};

// What the editor adds to the picture.
struct SelectionView {
    Uuid entity;                    // whose cells these are; null = nothing is highlighted
    const CellSet* cells = nullptr;
    uint64_t revision = 0;          // changes with the cells
};
struct ViewOptions {
    Uuid front; // this entity wins where several have a voxel in the same cell
    SelectionView selection;
};

struct SceneView {
    bool hasCamera = false; // false: `camera` is a default and the UI should say so
    CameraView camera;
    gpu::Scene scene{};
    std::array<gpu::PointLight, gpu::kMaxPointLights> pointLights{};
    std::vector<ModelView> models;        // all of them, so that hidden ones stay up to date on the GPU
    std::vector<InstanceView> instances;  // at most gpu::kMaxInstances; the first one wins where they overlap
    uint32_t instancesLeftOut = 0;        // beyond that limit
    std::vector<gpu::Material> materials;
    const Assets* assets = nullptr;       // to look up the materials of the palettes
    SelectionView selection;
};

} // namespace vx::render
