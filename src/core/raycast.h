// Rays on the CPU, for the editor's brushes. What the user clicks on comes from the renderer instead
// (design v2 6.3); a brush stroke then continues with these.
#pragma once

#include "core/voxel_volume.h"

#include <optional>

#include <glm/glm.hpp>

namespace vx {

struct Ray {
    glm::vec3 origin{0.0f};
    glm::vec3 direction{0.0f, 0.0f, -1.0f}; // normalized
};

// The ray through a point of the image, (0, 0) = top left, (1, 1) = bottom right. The same rule as in
// shaders/trace.comp.
Ray cameraRay(const glm::mat4& worldFromCamera, float fovY, float aspect, glm::vec2 point);

struct VoxelHit {
    glm::ivec3 cell{0};
    glm::ivec3 normal{0}; // zero if the ray starts inside a solid cell
    float distance = 0.0f;
};

// The first solid cell along a ray given in the volume's cell coordinates.
std::optional<VoxelHit> raycast(const VoxelVolume& volume, const Ray& ray);

} // namespace vx
