#include "core/voxel_ops.h"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstring>

namespace vx {
namespace {

using gpu::kBrick;
using gpu::kChunk;

void sortUnique(std::vector<ChunkCoord>& chunks) {
    std::sort(chunks.begin(), chunks.end());
    chunks.erase(std::unique(chunks.begin(), chunks.end()), chunks.end());
}

} // namespace

std::optional<CellBox> solidBounds(const VoxelModel& m) {
    std::optional<CellBox> all;
    for (const auto& [coord, chunk] : m.chunks) {
        const CellBox box{firstCell(coord) + glm::ivec3(chunk.lo), firstCell(coord) + glm::ivec3(chunk.hi)};
        all = all ? CellBox{glm::min(all->lo, box.lo), glm::max(all->hi, box.hi)} : box;
    }
    return all;
}

void refreshDerived(Chunk& chunk) {
    static_assert(kBrick == sizeof(uint64_t) && std::endian::native == std::endian::little); // one row of a brick = one word
    std::array<uint64_t, kBricksPerChunk> columns{}; // all rows on top of each other
    chunk.bricks = 0;
    chunk.solid = 0;
    glm::uvec2 lo(kChunk), hi(0); // y, z
    const uint8_t* at = chunk.cells.data();
    for (uint32_t z = 0; z < kChunk; ++z) {
        for (uint32_t y = 0; y < kChunk; ++y) {
            uint64_t any = 0;
            for (uint32_t bx = 0; bx < kBricksPerChunk; ++bx, at += kBrick) {
                uint64_t row = 0;
                std::memcpy(&row, at, sizeof(row));
                if (row == 0) continue;
                any |= row;
                columns[bx] |= row;
                chunk.bricks |= uint64_t(1) << (bx + kBricksPerChunk * (y / kBrick + kBricksPerChunk * (z / kBrick)));
                // The top bit of every byte that is not zero.
                constexpr uint64_t kLow7 = 0x7F7F7F7F7F7F7F7Full;
                chunk.solid += static_cast<uint32_t>(std::popcount((((row & kLow7) + kLow7) | row) & ~kLow7));
            }
            if (any == 0) continue;
            lo = glm::min(lo, glm::uvec2(y, z));
            hi = glm::max(hi, glm::uvec2(y, z) + 1u);
        }
    }
    if (chunk.solid == 0) {
        chunk.lo = chunk.hi = glm::u8vec3(0);
        return;
    }
    std::array<uint8_t, kChunk> column{};
    std::memcpy(column.data(), columns.data(), sizeof(columns));
    uint32_t first = 0, last = kChunk;
    while (column[first] == 0) ++first;
    while (column[last - 1] == 0) --last;
    chunk.lo = glm::u8vec3(first, lo.x, lo.y);
    chunk.hi = glm::u8vec3(last, hi.x, hi.y);
}

void rebuildDerived(VoxelModel& m) {
    m.usage.fill(0);
    for (auto it = m.chunks.begin(); it != m.chunks.end();) {
        refreshDerived(it->second);
        if (it->second.solid == 0) {
            it = m.chunks.erase(it);
            continue;
        }
        for (const uint8_t cell : it->second.cells) ++m.usage[cell];
        ++it;
    }
    m.usage[0] = 0;
}

std::vector<VoxelRun> applySetVoxels(VoxelModel& m, std::span<const VoxelRun> runs) {
    std::vector<VoxelRun> previous;
    previous.reserve(runs.size());
    std::vector<ChunkCoord> touched;
    ChunkCoord current{};
    Chunk* chunk = nullptr; // the one at `current`, if it exists
    bool known = false;
    for (const VoxelRun& run : runs) {
        assert(isInReach(run));
        const std::size_t first = previous.size();
        for (int x = run.x, end = int(run.x) + int(run.length); x < end;) { // the part in each chunk
            const glm::ivec3 cell(x, run.y, run.z);
            const ChunkCoord coord = chunkOf(cell);
            const int partEnd = std::min(end, (coord.x + 1) * int(kChunk));
            const int partBegin = std::exchange(x, partEnd);
            if (!known || coord != current) {
                const auto found = m.chunks.find(coord);
                chunk = found == m.chunks.end() ? nullptr : &found->second;
                current = coord;
                known = true;
            }
            if (!chunk) {
                if (run.material == 0) continue; // nothing to erase
                chunk = &m.chunks[coord];
            }
            uint8_t* row = &chunk->cells[indexInChunk(cell)];
            bool changed = false;
            for (int i = 0; i < partEnd - partBegin;) { // pieces with the same old contents
                const uint8_t old = row[i];
                const int start = i;
                while (i < partEnd - partBegin && row[i] == old) ++i;
                if (old == run.material) continue;
                const int count = i - start;
                std::memset(row + start, run.material, std::size_t(count));
                const int at = partBegin + start;
                if (previous.size() > first && previous.back().material == old && previous.back().x + previous.back().length == at)
                    previous.back().length = uint16_t(previous.back().length + count); // goes on from the chunk before
                else previous.push_back(runAt({at, run.y, run.z}, old, count));
                m.usage[old] -= uint32_t(count);
                m.usage[run.material] += uint32_t(count);
                changed = true;
            }
            if (changed && (touched.empty() || touched.back() != coord)) touched.push_back(coord);
        }
    }
    m.usage[0] = 0;
    sortUnique(touched);
    for (const ChunkCoord coord : touched) {
        const auto it = m.chunks.find(coord);
        refreshDerived(it->second);
        if (it->second.solid == 0) m.chunks.erase(it);
    }
    m.dirtyChunks.insert(m.dirtyChunks.end(), touched.begin(), touched.end());
    sortUnique(m.dirtyChunks);
    std::reverse(previous.begin(), previous.end()); // so that repeated edits of one cell unwind correctly
    return previous;
}

std::vector<VoxelRun> allRuns(const VoxelModel& m) {
    std::vector<VoxelRun> runs;
    for (const auto& [coord, chunk] : m.chunks) {
        const glm::ivec3 base = firstCell(coord);
        for (uint32_t i = 0; i < kChunkCells;) {
            const uint8_t slot = chunk.cells[i];
            const uint32_t start = i++;
            if (slot == 0) continue;
            while (i % kChunk != 0 && chunk.cells[i] == slot) ++i;
            runs.push_back(runAt(base + glm::ivec3(start % kChunk, start / kChunk % kChunk, start / (kChunk * kChunk)), slot, int(i - start)));
        }
    }
    return runs;
}

uint32_t freeSlot(const VoxelModel& m) {
    for (const bool mayReplace : {false, true})
        for (uint32_t slot = 1; slot < gpu::kPaletteSize; ++slot)
            if (m.usage[slot] == 0 && (mayReplace || m.palette[slot].isNull())) return slot;
    return 0;
}

uint32_t slotOf(const VoxelModel& m, Uuid material) {
    for (uint32_t slot = 1; slot < gpu::kPaletteSize; ++slot)
        if (m.palette[slot] == material) return slot;
    return 0;
}

bool sameContents(const VoxelModel& a, const VoxelModel& b) {
    return a.palette == b.palette && std::equal(a.chunks.begin(), a.chunks.end(), b.chunks.begin(), b.chunks.end(),
                                                [](const auto& x, const auto& y) { return x.first == y.first && x.second.cells == y.second.cells; });
}

std::size_t countSolidCells(const VoxelModel& m) {
    std::size_t count = 0;
    for (const uint32_t cells : m.usage) count += cells;
    return count;
}

} // namespace vx
