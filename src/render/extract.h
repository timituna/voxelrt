// src/render/extract.h
#pragma once
#include "core/assets.h"
#include "core/gpu_shared.h"
#include <array>
#include <vector>

namespace vx { class World; }

namespace vx::render {

struct DirtyChunkUpload {
    ChunkCoord           coord;
    glm::uvec3           extent;
    std::vector<uint8_t> cellBytes;
    glm::uvec3           brickOffset;
    glm::uvec3           brickExtent;
    std::vector<uint8_t> occupancyBytes;
};

struct SceneView {
    gpu::Scene                                         scene{};
    std::array<gpu::PointLight, gpu::kMaxPointLights>  pointLights{};
    std::vector<gpu::ModelInstance>                    models;
    glm::uvec3                                         volumeCapacity{512, 512, 512};
    std::vector<DirtyChunkUpload>                      dirtyUploads;

    // Camera basis
    glm::vec3 camPos{0.0f, 15.0f, 35.0f};
    glm::vec3 camForward{0.0f, 0.0f, -1.0f};
    glm::vec3 camRight{1.0f, 0.0f, 0.0f};
    glm::vec3 camUp{0.0f, 1.0f, 0.0f};
    float     fovY        = 1.0472f;
    float     maxDistance = 2000.0f;
};

SceneView extract(World& world);

} // namespace vx::render