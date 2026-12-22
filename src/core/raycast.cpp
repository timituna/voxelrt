#include "core/raycast.h"

#include "core/voxel_ops.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vx {

Ray cameraRay(const glm::mat4& worldFromCamera, float fovY, float aspect, glm::vec2 point) {
    const float tangent = std::tan(fovY * 0.5f);
    const glm::vec2 offset = glm::vec2((point.x * 2.0f - 1.0f) * aspect, 1.0f - point.y * 2.0f) * tangent;
    const glm::vec3 direction = glm::mat3(worldFromCamera) * glm::vec3(offset, -1.0f);
    return {glm::vec3(worldFromCamera[3]), glm::normalize(direction)};
}

std::optional<VoxelHit> raycast(const VoxelModel& model, const Ray& ray) {
    constexpr float kInfinity = std::numeric_limits<float>::infinity();
    const glm::vec3 size(model.dims);
    float enter = 0.0f, leave = kInfinity;
    int axis = -1; // of the last border that was crossed
    glm::vec3 inverse(0.0f);
    for (int i = 0; i < 3; ++i) {
        if (ray.direction[i] == 0.0f) {
            if (ray.origin[i] < 0.0f || ray.origin[i] >= size[i]) return std::nullopt;
            inverse[i] = kInfinity;
            continue;
        }
        inverse[i] = 1.0f / ray.direction[i];
        const float a = -ray.origin[i] * inverse[i], b = (size[i] - ray.origin[i]) * inverse[i];
        if (std::min(a, b) > enter) {
            enter = std::min(a, b);
            axis = i;
        }
        leave = std::min(leave, std::max(a, b));
    }
    if (enter >= leave) return std::nullopt;

    const glm::vec3 start = ray.origin + ray.direction * enter;
    glm::ivec3 cell = glm::clamp(glm::ivec3(glm::floor(start)), glm::ivec3(0), glm::ivec3(model.dims) - 1);
    const glm::ivec3 step(glm::sign(ray.direction));
    glm::vec3 next; // distance at which the ray leaves the current cell, per axis
    for (int i = 0; i < 3; ++i)
        next[i] = step[i] == 0 ? kInfinity : (float(cell[i] + (step[i] > 0 ? 1 : 0)) - ray.origin[i]) * inverse[i];

    float distance = enter;
    while (isInside(model, cell)) {
        if (cellAt(model, uint32_t(cell.x), uint32_t(cell.y), uint32_t(cell.z)) != 0) {
            VoxelHit hit{.cell = cell, .distance = distance};
            if (axis >= 0) hit.normal[axis] = -step[axis];
            return hit;
        }
        axis = next.x < next.y ? (next.x < next.z ? 0 : 2) : (next.y < next.z ? 1 : 2);
        distance = next[axis];
        cell[axis] += step[axis];
        next[axis] += std::abs(inverse[axis]);
    }
    return std::nullopt;
}

} // namespace vx
