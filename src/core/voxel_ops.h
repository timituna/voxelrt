// Free functions over voxel models. World::apply calls the edit functions; nothing else that acts on
// user intent may (design 5.4). Model builders use them before an asset is registered.
#pragma once

#include "core/assets.h"
#include "core/commands.h"

#include <span>
#include <vector>

namespace vx {

VoxelModel makeVoxelModel(glm::uvec3 dims); // empty; the pivot is the corner of cell (0, 0, 0)

glm::uvec3 capacityFor(glm::uvec3 dims); // rounded up to whole chunks
inline std::size_t cellCount(glm::uvec3 size) { return std::size_t(size.x) * size.y * size.z; }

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
inline bool isInside(const VoxelModel& m, glm::ivec3 cell) {
    return glm::all(glm::greaterThanEqual(cell, glm::ivec3(0))) && glm::all(glm::lessThan(cell, glm::ivec3(m.dims)));
}

// Recompute derived data from the cells, after bulk generation.
void rebuildOccupancy(VoxelModel& model);
void rebuildDerived(VoxelModel& model); // occupancy and usage

// Updates cells and all derived data in one place. Runs must be in bounds. Later runs win where they
// overlap; applying the returned runs restores the previous contents.
std::vector<VoxelRun> applySetVoxels(VoxelModel& model, std::span<const VoxelRun> runs);

// Sets the size. Old cell c becomes c + offset, and the pivot moves along, so that everything stays where
// it is in the world. Returns the cells that no longer fit; `restored` is written into the new grid.
std::vector<VoxelRun> applyResize(VoxelModel& model, glm::uvec3 dims, glm::ivec3 offset, std::span<const VoxelRun> restored);

// A palette slot that no voxel uses and that names no material; 0 = none left.
uint32_t freeSlot(const VoxelModel& model);
uint32_t slotOf(const VoxelModel& model, Uuid material); // the first slot with this material; 0 = none

// Same size, pivot, palette and cells.
bool sameContents(const VoxelModel& a, const VoxelModel& b);

std::size_t countSolidCells(const VoxelModel& model);

} // namespace vx
