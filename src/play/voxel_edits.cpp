#include "play/voxel_edits.h"

#include <algorithm>

namespace vx::play {

MaterialNumber VoxelEdits::at(const World& world, Uuid owner, glm::ivec3 cell) const {
    if (const auto open = open_.empty() ? open_.end() : open_.find({owner, chunkOf(cell)}); open != open_.end()) return open->second.at(indexInChunk(cell));
    const VoxelVolume* const volume = owner.isNull() ? &world.looseVoxels() : world.volume(owner);
    return volume ? cellAt(*volume, cell) : kAir;
}

void VoxelEdits::set(const World& world, Uuid owner, const CellBox& cells, MaterialNumber material) {
    if (cells.isEmpty()) return;
    const VoxelVolume& volume = owner.isNull() ? world.looseVoxels() : *world.volume(owner);
    const ChunkCoord first = chunkOf(cells.lo), last = chunkOf(cells.hi - 1);
    constexpr int kEdge = int(gpu::kChunk);
    for (int cz = first.z; cz <= last.z; ++cz)
        for (int cy = first.y; cy <= last.y; ++cy)
            for (int cx = first.x; cx <= last.x; ++cx) {
                const ChunkCoord coord{cx, cy, cz};
                const glm::ivec3 corner = firstCell(coord);
                const glm::ivec3 lo = glm::max(cells.lo - corner, 0), hi = glm::min(cells.hi - corner, kEdge);
                if (lo == glm::ivec3(0) && hi == glm::ivec3(kEdge)) { // all of it: this takes no memory
                    Chunk whole;
                    whole.uniform = material;
                    Chunk& open = open_[Key{owner, coord}];
                    if (!open.cells.empty()) --mixed_;
                    open = std::move(whole);
                    continue;
                }
                const auto [entry, isNew] = open_.try_emplace(Key{owner, coord});
                Chunk& chunk = entry->second;
                if (isNew)
                    if (const Chunk* const now = chunkAt(volume, coord)) {
                        chunk = *now;
                        if (!chunk.cells.empty()) ++mixed_;
                    }
                if (chunk.cells.empty() && chunk.uniform == material) continue;
                if (chunk.cells.empty()) ++mixed_;
                MaterialNumber* const all = writableCells(chunk);
                for (int z = lo.z; z < hi.z; ++z)
                    for (int y = lo.y; y < hi.y; ++y) std::fill_n(all + indexInChunk({lo.x, y, z}), hi.x - lo.x, material);
            }
}

void VoxelEdits::finish(World& world) {
    for (auto& [key, chunk] : open_) {
        const auto& [owner, coord] = key;
        const VoxelVolume* const volume = owner.isNull() ? &world.looseVoxels() : world.volume(owner);
        if (!volume) continue; // the group is gone
        settle(chunk);
        const Chunk* const before = chunkAt(*volume, coord);
        if (before ? sameCells(*before, chunk) : chunk.filled == 0) continue;
        world.setChunk(owner, coord, std::move(chunk));
    }
    open_.clear();
    mixed_ = 0;
}

} // namespace vx::play
