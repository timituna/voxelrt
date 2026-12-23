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

std::optional<VoxelHit> raycast(const VoxelVolume& volume, const Ray& ray) {
    constexpr float kInfinity = std::numeric_limits<float>::infinity();
    const std::optional<CellBox> box = solidBounds(volume);
    if (!box) return std::nullopt;
    float enter = 0.0f, leave = kInfinity;
    int axis = -1; // of the last border that was crossed
    glm::vec3 inverse(0.0f);
    for (int i = 0; i < 3; ++i) {
        const auto lo = float(box->lo[i]), hi = float(box->hi[i]);
        if (ray.direction[i] == 0.0f) {
            if (ray.origin[i] < lo || ray.origin[i] >= hi) return std::nullopt;
            inverse[i] = kInfinity;
            continue;
        }
        inverse[i] = 1.0f / ray.direction[i];
        const float a = (lo - ray.origin[i]) * inverse[i], b = (hi - ray.origin[i]) * inverse[i];
        if (std::min(a, b) > enter) {
            enter = std::min(a, b);
            axis = i;
        }
        leave = std::min(leave, std::max(a, b));
    }
    if (enter >= leave) return std::nullopt;

    const glm::ivec3 step(glm::sign(ray.direction));
    float distance = enter;
    glm::ivec3 cell = glm::clamp(glm::ivec3(glm::floor(ray.origin + ray.direction * enter)), box->lo, box->hi - 1);
    ChunkCoord coord{kReach.x, 0, 0}; // none
    const Chunk* chunk = nullptr;
    while (glm::all(glm::greaterThanEqual(cell, box->lo)) && glm::all(glm::lessThan(cell, box->hi))) {
        if (const ChunkCoord here = chunkOf(cell); here != coord) {
            coord = here;
            const auto found = volume.chunks.find(coord);
            chunk = found == volume.chunks.end() ? nullptr : &found->second;
        }
        int size = int(gpu::kChunk); // of the empty block around the cell
        if (chunk) {
            const glm::ivec3 brick = (cell - firstCell(coord)) / int(gpu::kBrick);
            const bool isEmpty = (chunk->occupancy >> (brick.x + int(kBricksPerChunk) * (brick.y + int(kBricksPerChunk) * brick.z)) & 1u) == 0;
            size = isEmpty ? int(gpu::kBrick) : 1;
            if (!isEmpty && chunk->at(indexInChunk(cell)) != kAir) {
                VoxelHit hit{.cell = cell, .distance = distance};
                if (axis >= 0) hit.normal[axis] = -step[axis];
                return hit;
            }
        }
        // Leave the block through the nearest of its far faces.
        const glm::ivec3 lo = cell & glm::ivec3(-size); // sizes are powers of two
        glm::vec3 next;
        for (int i = 0; i < 3; ++i)
            next[i] = step[i] == 0 ? kInfinity : (float(lo[i] + (step[i] > 0 ? size : 0)) - ray.origin[i]) * inverse[i];
        axis = next.x < next.y ? (next.x < next.z ? 0 : 2) : (next.y < next.z ? 1 : 2);
        distance = next[axis];
        if (size > 1) cell = glm::clamp(glm::ivec3(glm::floor(ray.origin + ray.direction * distance)), lo, lo + size - 1);
        cell[axis] = step[axis] > 0 ? lo[axis] + size : lo[axis] - 1;
    }
    return std::nullopt;
}

} // namespace vx
