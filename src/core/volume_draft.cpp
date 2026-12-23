#include "core/volume_draft.h"

#include <algorithm>
#include <bit>

namespace vx {

Chunk& VolumeDraft::chunkAt(ChunkCoord coord) {
    if (lastChunk_ && last_ == coord) return *lastChunk_;
    const auto [entry, isNew] = touched_.try_emplace(coord);
    if (isNew && base_)
        if (const auto stored = base_->chunks.find(coord); stored != base_->chunks.end()) entry->second = stored->second;
    last_ = coord;
    lastChunk_ = &entry->second; // stays where it is: nodes of a map do not move
    return *lastChunk_;
}

void VolumeDraft::set(const VoxelRun& run) {
    for (int x = run.x, end = int(run.x) + int(run.length); x < end;) { // the part in each chunk
        const glm::ivec3 cell(x, run.y, run.z);
        const int partEnd = std::min(end, (chunkOf(cell).x + 1) * int(gpu::kChunk));
        Chunk& chunk = chunkAt(chunkOf(cell));
        if (!chunk.cells.empty() || chunk.uniform != run.material) std::fill_n(writableCells(chunk) + indexInChunk(cell), partEnd - x, run.material);
        x = partEnd;
    }
}

void VolumeDraft::set(const CellSet& cells, MaterialNumber material) {
    for (const auto& [coord, bits] : cells.chunks()) {
        Chunk& chunk = chunkAt(coord);
        if (std::all_of(bits.begin(), bits.end(), [](uint32_t row) { return row == ~0u; })) {
            chunk.cells = {};
            chunk.uniform = material;
            continue;
        }
        MaterialNumber* row = writableCells(chunk);
        for (const uint32_t mask : bits) {
            for (uint32_t left = mask; left != 0; left &= left - 1) row[std::countr_zero(left)] = material;
            row += gpu::kChunk;
        }
    }
}

MaterialNumber VolumeDraft::at(glm::ivec3 cell) const {
    const auto chunk = touched_.find(chunkOf(cell));
    if (chunk != touched_.end()) return chunk->second.at(indexInChunk(cell));
    return base_ ? cellAt(*base_, cell) : kAir;
}

std::vector<ChunkChange> VolumeDraft::changes() {
    std::vector<ChunkChange> changes;
    for (auto& [coord, chunk] : touched_) {
        settle(chunk);
        const Chunk* old = nullptr;
        if (base_)
            if (const auto stored = base_->chunks.find(coord); stored != base_->chunks.end()) old = &stored->second;
        if (old ? sameCells(*old, chunk) : chunk.filled == 0) continue;
        changes.push_back({coord, encodeChunk(chunk)});
    }
    return changes;
}

} // namespace vx
