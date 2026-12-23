#include "core/voxel_ops.h"

#include <algorithm>
#include <bit>
#include <cassert>
#include <utility>

namespace vx {
namespace {

using gpu::kBrick;
using gpu::kChunk;

void sortUnique(std::vector<ChunkCoord>& chunks) {
    std::sort(chunks.begin(), chunks.end());
    chunks.erase(std::unique(chunks.begin(), chunks.end()), chunks.end());
}

void count(VoxelVolume& v, const Chunk& chunk, bool add) {
    forEachStretch(chunk, [&](uint32_t, uint32_t length, MaterialNumber material) {
        if (material == kAir) return;
        if (add) {
            v.usage[material] += length;
            return;
        }
        const auto entry = v.usage.find(material);
        entry->second -= length;
        if (entry->second == 0) v.usage.erase(entry);
    });
}

void markDirty(VoxelVolume& v, ChunkCoord coord) {
    const auto at = std::lower_bound(v.dirtyChunks.begin(), v.dirtyChunks.end(), coord);
    if (at == v.dirtyChunks.end() || *at != coord) v.dirtyChunks.insert(at, coord);
}

} // namespace

std::optional<CellBox> solidBounds(const VoxelVolume& v) {
    std::optional<CellBox> all;
    for (const auto& [coord, chunk] : v.chunks) {
        const CellBox box{firstCell(coord) + glm::ivec3(chunk.lo), firstCell(coord) + glm::ivec3(chunk.hi)};
        all = all ? together(*all, box) : box;
    }
    return all;
}

// ---- chunks -------------------------------------------------------------------------------------

MaterialNumber* writableCells(Chunk& chunk) {
    if (chunk.cells.empty()) chunk.cells.assign(kChunkCells, chunk.uniform);
    return chunk.cells.data();
}

void settle(Chunk& chunk) {
    if (!chunk.cells.empty() && std::all_of(chunk.cells.begin(), chunk.cells.end(), [&](MaterialNumber m) { return m == chunk.cells[0]; })) {
        chunk.uniform = chunk.cells[0];
        chunk.cells = {};
    }
    if (chunk.cells.empty()) {
        const bool isSolid = chunk.uniform != kAir;
        chunk.occupancy = isSolid ? ~uint64_t(0) : 0;
        chunk.filled = isSolid ? kChunkCells : 0;
        chunk.lo = glm::u8vec3(0);
        chunk.hi = glm::u8vec3(isSolid ? kChunk : 0u);
        return;
    }
    chunk.uniform = kAir;
    chunk.occupancy = 0;
    chunk.filled = 0;
    glm::uvec3 lo(kChunk), hi(0);
    const MaterialNumber* row = chunk.cells.data();
    for (uint32_t z = 0; z < kChunk; ++z) {
        for (uint32_t y = 0; y < kChunk; ++y, row += kChunk) {
            uint32_t bits = 0; // one per cell
            for (uint32_t x = 0; x < kChunk; ++x) bits |= uint32_t(row[x] != kAir) << x;
            if (bits == 0) continue;
            chunk.filled += static_cast<uint32_t>(std::popcount(bits));
            lo = glm::min(lo, glm::uvec3(std::countr_zero(bits), y, z));
            hi = glm::max(hi, glm::uvec3(32 - std::countl_zero(bits), y + 1, z + 1));
            for (uint32_t bx = 0; bx < kBricksPerChunk; ++bx)
                if ((bits >> (bx * kBrick) & 0xFFu) != 0) chunk.occupancy |= uint64_t(1) << (bx + kBricksPerChunk * (y / kBrick + kBricksPerChunk * (z / kBrick)));
        }
    }
    chunk.lo = glm::u8vec3(lo);
    chunk.hi = glm::u8vec3(hi);
}

bool sameCells(const Chunk& a, const Chunk& b) { // both settled
    return a.uniform == b.uniform && a.cells == b.cells;
}

// ---- volumes ------------------------------------------------------------------------------------

void setChunk(VoxelVolume& v, ChunkCoord coord, Chunk chunk) {
    const auto old = v.chunks.find(coord);
    if (old != v.chunks.end()) count(v, old->second, false);
    count(v, chunk, true);
    if (chunk.filled > 0) {
        if (old != v.chunks.end()) old->second = std::move(chunk);
        else v.chunks.emplace(coord, std::move(chunk));
    } else if (old != v.chunks.end()) {
        v.chunks.erase(old);
    }
    markDirty(v, coord);
}

void applyRuns(VoxelVolume& v, std::span<const VoxelRun> runs) {
    std::map<ChunkCoord, Chunk> touched;
    ChunkCoord current{};
    MaterialNumber* cells = nullptr; // of the chunk at `current`
    for (const VoxelRun& run : runs) {
        assert(isInReach(run));
        for (int x = run.x, end = int(run.x) + int(run.length); x < end;) { // the part in each chunk
            const glm::ivec3 cell(x, run.y, run.z);
            const ChunkCoord coord = chunkOf(cell);
            const int partEnd = std::min(end, (coord.x + 1) * int(kChunk));
            if (!cells || coord != current) {
                const auto [entry, isNew] = touched.try_emplace(coord);
                if (const auto stored = v.chunks.find(coord); isNew && stored != v.chunks.end()) entry->second = stored->second;
                cells = writableCells(entry->second);
                current = coord;
            }
            std::fill_n(cells + indexInChunk(cell), partEnd - x, run.material);
            x = partEnd;
        }
    }
    for (auto& [coord, chunk] : touched) {
        settle(chunk);
        const auto stored = v.chunks.find(coord);
        if (stored == v.chunks.end() ? chunk.filled == 0 : sameCells(stored->second, chunk)) continue;
        setChunk(v, coord, std::move(chunk));
    }
}

void rebuildDerived(VoxelVolume& v) {
    v.usage.clear();
    for (auto it = v.chunks.begin(); it != v.chunks.end();) {
        settle(it->second);
        if (it->second.filled == 0) {
            it = v.chunks.erase(it);
            continue;
        }
        count(v, it->second, true);
        ++it;
    }
    sortUnique(v.dirtyChunks);
}

std::vector<VoxelRun> allRuns(const VoxelVolume& v) {
    std::vector<VoxelRun> runs;
    for (const auto& [coord, chunk] : v.chunks) {
        const glm::ivec3 base = firstCell(coord);
        forEachStretch(chunk, [&](uint32_t at, uint32_t length, MaterialNumber material) {
            if (material == kAir) return;
            for (const uint32_t end = at + length; at < end;) { // row by row
                const uint32_t part = std::min(end - at, kChunk - at % kChunk);
                runs.push_back(runAt(base + glm::ivec3(at % kChunk, at / kChunk % kChunk, at / (kChunk * kChunk)), material, int(part)));
                at += part;
            }
        });
    }
    return runs;
}

bool sameCells(const VoxelVolume& a, const VoxelVolume& b) {
    return std::equal(a.chunks.begin(), a.chunks.end(), b.chunks.begin(), b.chunks.end(),
                      [](const auto& x, const auto& y) { return x.first == y.first && sameCells(x.second, y.second); });
}

uint64_t countVoxels(const VoxelVolume& v) {
    uint64_t total = 0;
    for (const auto& [material, cells] : v.usage) total += cells;
    return total;
}

std::size_t countMixed(const VoxelVolume& v) {
    return std::size_t(std::count_if(v.chunks.begin(), v.chunks.end(), [](const auto& entry) { return !entry.second.cells.empty(); }));
}

} // namespace vx
