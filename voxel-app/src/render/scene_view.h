#pragma once
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "core/assets.h"
#include "core/gpu_shared.h"
#include "core/uuid.h"

// What the renderer needs from the World for one frame, as plain data
// (design §4.1 phase 7). Built by extract(), the only renderer function that
// sees the ECS.
namespace vx::render {

struct ModelView {
    Uuid asset;
    AssetHandle<VoxelModel> handle;  // resolve through the AssetRegistry for this frame only
    glm::mat4 worldFromModel{1.0f};
    uint32_t entityIndex = 0;
};

struct CameraView {
    bool valid = false;
    glm::vec3 position{0.0f};
    glm::vec3 right{1, 0, 0};
    glm::vec3 up{0, 1, 0};
    glm::vec3 forward{0, 0, -1};
    float fovY = 1.0472f;
    float maxDistance = 2000.0f;
};

struct SceneView {
    CameraView camera;
    gpu::Scene scene{};  // sun, sky, counts (modelCount is filled by the renderer)
    std::vector<gpu::PointLight> pointLights;  // nearest kMaxPointLights to the camera
    std::vector<ModelView> models;             // visible models, at most kMaxModels
};

}  // namespace vx::render
