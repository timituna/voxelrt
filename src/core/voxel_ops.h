// Free functions over voxel volumes. Changes that the user makes go through EditVolume commands (design 5.4);
// the functions that change a volume directly are for building one before it belongs to the World.
#pragma once

#include "core/voxel_volume.h"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace vx {

// ---- cells and chunks ---------------------------------------------------------------------------
inline bool isInReach(glm::ivec3 cell) {
    return glm::all(glm::greaterThanEqual(cell, -kReach)) && glm::all(glm::lessThan(cell, kReach));
}
inline bool isInWorld(glm::ivec3 cell) {
    return glm::all(glm::greaterThanEqual(cell, kWorldLo)) && glm::all(glm::lessThan(cell, kWorldHi));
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
inline const Chunk* chunkAt(const VoxelVolume& v, ChunkCoord coord) { // nullptr where nothing is
    const auto chunk = v.chunks.find(coord);
    return chunk == v.chunks.end() ? nullptr : chunk->second.get();
}
inline MaterialNumber cellAt(const VoxelVolume& v, glm::ivec3 cell) { // kAir where nothing is
    const Chunk* chunk = chunkAt(v, chunkOf(cell));
    return chunk ? chunk->at(indexInChunk(cell)) : kAir;
}

struct CellBox { // the cells in [lo, hi)
    glm::ivec3 lo{0}, hi{0};
    glm::ivec3 size() const { return hi - lo; }
    bool isEmpty() const { return glm::any(glm::lessThanEqual(hi, lo)); }
    CellBox movedBy(glm::ivec3 offset) const { return {lo + offset, hi + offset}; }
    bool operator==(const CellBox&) const = default;
};
inline CellBox together(const CellBox& a, const CellBox& b) { return {glm::min(a.lo, b.lo), glm::max(a.hi, b.hi)}; }
inline glm::ivec3 bottomCentre(const CellBox& box) { // where a new group has its origin (design v2.5 5)
    const glm::ivec3 sum = box.lo + box.hi;
    return {sum.x >> 1, box.lo.y, sum.z >> 1};
}
inline bool contains(const CellBox& outer, const CellBox& inner) {
    return glm::all(glm::lessThanEqual(outer.lo, inner.lo)) && glm::all(glm::greaterThanEqual(outer.hi, inner.hi));
}
inline bool overlap(const CellBox& a, const CellBox& b) {
    return glm::all(glm::lessThan(a.lo, b.hi)) && glm::all(glm::lessThan(b.lo, a.hi));
}
std::optional<CellBox> solidBounds(const VoxelVolume& volume); // nullopt: it is empty

struct VoxelRun { // `length` cells starting at (x, y, z), along +x; one voxel by default
    int16_t x = 0, y = 0, z = 0;
    MaterialNumber material = kAir;
    uint16_t length = 1;

    glm::ivec3 cell() const { return {x, y, z}; }
    bool operator==(const VoxelRun&) const = default;
};
inline VoxelRun runAt(glm::ivec3 cell, uint32_t material, int length = 1) {
    return {int16_t(cell.x), int16_t(cell.y), int16_t(cell.z), MaterialNumber(material), uint16_t(length)};
}
inline bool isInReach(const VoxelRun& run) {
    return run.length > 0 && isInReach(run.cell()) && int(run.x) + int(run.length) <= kReach.x;
}

// ---- chunks -------------------------------------------------------------------------------------
// f(uint32_t first, uint32_t length, MaterialNumber) for each stretch of equal cells, until the chunk is full.
template <class F> void forEachStretch(const Chunk& chunk, F&& f) {
    if (chunk.cells.empty()) return f(0u, kChunkCells, chunk.uniform);
    const MaterialNumber* cells = chunk.cells.data();
    for (uint32_t i = 0; i < kChunkCells;) {
        const uint32_t start = i;
        const MaterialNumber value = cells[i];
        while (i < kChunkCells && cells[i] == value) ++i;
        f(start, i - start, value);
    }
}
MaterialNumber* writableCells(Chunk& chunk);  // gives a uniform chunk cells of its own; call settle() afterwards
void settle(Chunk& chunk);                    // derived data, and one number if all cells are equal
bool sameCells(const Chunk& a, const Chunk& b);

// ---- volumes ------------------------------------------------------------------------------------
// Puts a chunk (settled) in the place of what is there; an empty one removes it. Marks it as dirty.
void setChunk(VoxelVolume& volume, ChunkCoord coord, Chunk chunk);

// Runs must be in reach. Later ones win where they overlap.
void applyRuns(VoxelVolume& volume, std::span<const VoxelRun> runs);

// Computes everything that is derived, and drops the empty chunks.
VoxelVolume makeVolume(ChunkMap chunks);

std::vector<VoxelRun> allRuns(const VoxelVolume& volume); // everything that is solid, chunk by chunk
bool sameCells(const VoxelVolume& a, const VoxelVolume& b);
uint64_t countVoxels(const VoxelVolume& volume);
std::size_t countMixed(const VoxelVolume& volume); // the chunks that take memory: those of more than one material, or partly air

} // namespace vx
