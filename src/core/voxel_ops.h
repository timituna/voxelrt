// Free functions over voxel models. World::apply calls the edit functions; nothing else that acts on
// user intent may (design 5.4). Model builders use them before an asset is registered.
#pragma once

#include "core/assets.h"
#include "core/commands.h"

#include <span>
#include <vector>

namespace vx {

// Allocates an empty model. The capacity is dims rounded up to a power of two per axis.
VoxelModel makeVoxelModel(glm::uvec3 dims, float cellSize = 1.0f);

glm::uvec3 capacityFor(glm::uvec3 dims);

inline std::size_t cellIndex(const VoxelModel& m, uint32_t x, uint32_t y, uint32_t z) {
    return x + std::size_t(m.capacity.x) * (y + std::size_t(m.capacity.y) * z);
}
inline std::size_t brickIndex(const VoxelModel& m, uint32_t bx, uint32_t by, uint32_t bz) {
    const glm::uvec3 bricks = m.capacity / gpu::kBrick;
    return bx + std::size_t(bricks.x) * (by + std::size_t(bricks.y) * bz);
}
inline uint8_t cellAt(const VoxelModel& m, uint32_t x, uint32_t y, uint32_t z) {
    return m.cells[cellIndex(m, x, y, z)];
}

// Recomputes the whole occupancy grid from the cells (after bulk generation or reallocation).
void rebuildOccupancy(VoxelModel& model);

// Updates cells, occupancy and dirty chunks in one place. Edits must be in bounds. Later edits of the
// same cell win; applying the returned edits restores the previous contents.
std::vector<VoxelEdit> applySetVoxels(VoxelModel& model, std::span<const VoxelEdit> edits);

// Sets the logical size. Cells cut off by a shrink are cleared and returned; `restored` is written back.
std::vector<VoxelRun> applyResize(VoxelModel& model, glm::uvec3 dims, std::span<const VoxelRun> restored);

// Same logical contents, ignoring capacity and dirty state.
bool sameContents(const VoxelModel& a, const VoxelModel& b);

std::size_t countSolidCells(const VoxelModel& model);

} // namespace vx
