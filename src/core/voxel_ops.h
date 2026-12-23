// Free functions over voxel models. World::apply calls the edit functions; nothing else that acts on
// user intent may (design 5.4). Model builders use them before an asset is registered.
#pragma once

#include "core/assets.h"
#include "core/commands.h"

#include <optional>
#include <span>
#include <vector>

namespace vx {

// ---- cells and chunks ---------------------------------------------------------------------------
inline bool isInReach(glm::ivec3 cell) {
    return glm::all(glm::greaterThanEqual(cell, glm::ivec3(-kReach))) && glm::all(glm::lessThan(cell, glm::ivec3(kReach)));
}
inline ChunkCoord chunkOf(glm::ivec3 cell) { // shifts round down, also below zero
    static_assert(gpu::kChunk == 32);
    return {cell.x >> 5, cell.y >> 5, cell.z >> 5};
}
inline glm::ivec3 firstCell(ChunkCoord c) {
    return glm::ivec3(c.x, c.y, c.z) * int(gpu::kChunk);
}
inline uint32_t indexInChunk(glm::ivec3 cell) {
    const glm::uvec3 p = glm::uvec3(cell) & (gpu::kChunk - 1u);
    return p.x + gpu::kChunk * (p.y + gpu::kChunk * p.z);
}
inline uint8_t cellAt(const VoxelModel& m, glm::ivec3 cell) { // 0 where nothing is
    const auto chunk = m.chunks.find(chunkOf(cell));
    return chunk == m.chunks.end() ? uint8_t(0) : chunk->second.cells[indexInChunk(cell)];
}
inline VoxelRun runAt(glm::ivec3 cell, uint32_t slot, int length = 1) {
    return {int16_t(cell.x), int16_t(cell.y), int16_t(cell.z), uint8_t(slot), uint16_t(length)};
}
inline bool isInReach(const VoxelRun& run) {
    return run.length > 0 && isInReach(glm::ivec3(run.x, run.y, run.z)) && int(run.x) + int(run.length) <= kReach;
}

struct CellBox { // the cells in [lo, hi)
    glm::ivec3 lo{0}, hi{0};
    glm::ivec3 size() const { return hi - lo; }
    bool operator==(const CellBox&) const = default;
};
std::optional<CellBox> solidBounds(const VoxelModel& model); // nullopt: it is empty

// ---- editing ------------------------------------------------------------------------------------
// Updates cells and all derived data in one place. Runs must be in reach. Later runs win where they
// overlap; applying the returned runs restores the previous contents.
std::vector<VoxelRun> applySetVoxels(VoxelModel& model, std::span<const VoxelRun> runs);

// Everything that is solid, chunk by chunk.
std::vector<VoxelRun> allRuns(const VoxelModel& model);

void refreshDerived(Chunk& chunk); // after changing its cells by hand
// Recomputes everything that is derived, after filling chunks by hand, and drops the empty ones.
void rebuildDerived(VoxelModel& model);

// ---- palette ------------------------------------------------------------------------------------
// A palette slot that can be given to a material: an unassigned one, or else one that no voxel uses; 0 = none.
uint32_t freeSlot(const VoxelModel& model);
uint32_t slotOf(const VoxelModel& model, Uuid material); // the first slot with this material; 0 = none

bool sameContents(const VoxelModel& a, const VoxelModel& b); // palette and cells
std::size_t countSolidCells(const VoxelModel& model);

} // namespace vx
