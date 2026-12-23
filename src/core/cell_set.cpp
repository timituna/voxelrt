#include "core/cell_set.h"

#include <algorithm>
#include <bit>
#include <set>

namespace vx {
namespace {

constexpr int kSide = int(gpu::kChunk);

bool isEmpty(const CellSet::Bits& bits) {
    return std::all_of(bits.begin(), bits.end(), [](uint32_t row) { return row == 0; });
}

uint32_t rowMask(int begin, int end) { // bits begin .. end - 1
    const uint32_t upTo = end == 32 ? ~0u : (1u << end) - 1u;
    return upTo & ~((1u << begin) - 1u);
}

// One bit per cell for which f(palette slot) holds.
template <class F> CellSet::Bits bitsWhere(const Chunk& chunk, F&& f) {
    CellSet::Bits bits{};
    const uint8_t* at = chunk.cells.data();
    for (uint32_t& row : bits)
        for (int x = 0; x < kSide; ++x, ++at) row |= uint32_t(f(*at)) << x;
    return bits;
}

// Everything in `allowed` that is connected to `seeds` along the row.
uint32_t fillRow(uint32_t seeds, uint32_t allowed) {
    uint32_t filled = seeds & allowed;
    for (uint32_t before = 0; before != filled;) {
        before = filled;
        filled |= ((filled << 1) | (filled >> 1)) & allowed;
    }
    return filled;
}

// Spreads `filled` through `allowed` within one chunk.
void fillChunk(CellSet::Bits& filled, const CellSet::Bits& allowed) {
    const auto spread = [&](int y, int z) {
        const auto row = std::size_t(y + kSide * z);
        uint32_t seeds = filled[row];
        if (y > 0) seeds |= filled[row - 1];
        if (y + 1 < kSide) seeds |= filled[row + 1];
        if (z > 0) seeds |= filled[row - std::size_t(kSide)];
        if (z + 1 < kSide) seeds |= filled[row + std::size_t(kSide)];
        const uint32_t now = fillRow(seeds, allowed[row]);
        const bool changed = now != filled[row];
        filled[row] = now;
        return changed;
    };
    for (bool changed = true; changed;) { // up and down again until nothing moves
        changed = false;
        for (int z = 0; z < kSide; ++z)
            for (int y = 0; y < kSide; ++y) changed |= spread(y, z);
        for (int z = kSide; z-- > 0;)
            for (int y = kSide; y-- > 0;) changed |= spread(y, z);
    }
}

} // namespace

bool CellSet::contains(glm::ivec3 cell) const {
    const auto chunk = chunks_.find(chunkOf(cell));
    if (chunk == chunks_.end()) return false;
    const glm::uvec3 p = glm::uvec3(cell) & (gpu::kChunk - 1u);
    return (chunk->second[p.y + gpu::kChunk * p.z] >> p.x & 1u) != 0;
}

void CellSet::add(glm::ivec3 cell, int length) {
    const glm::uvec3 p = glm::uvec3(cell) & (gpu::kChunk - 1u);
    for (const int end = cell.x + length; cell.x < end;) {
        const ChunkCoord coord = chunkOf(cell);
        const int partEnd = std::min(end, (coord.x + 1) * kSide);
        const int first = coord.x * kSide;
        chunks_[coord][p.y + gpu::kChunk * p.z] |= rowMask(cell.x - first, partEnd - first);
        cell.x = partEnd;
    }
}

void CellSet::add(const CellSet& other) {
    for (const auto& [coord, bits] : other.chunks_) {
        const auto [mine, isNew] = chunks_.try_emplace(coord, bits);
        if (isNew) continue;
        for (std::size_t i = 0; i < bits.size(); ++i) mine->second[i] |= bits[i];
    }
}

void CellSet::remove(const CellSet& other) {
    for (const auto& [coord, bits] : other.chunks_) {
        const auto mine = chunks_.find(coord);
        if (mine == chunks_.end()) continue;
        for (std::size_t i = 0; i < bits.size(); ++i) mine->second[i] &= ~bits[i];
        if (isEmpty(mine->second)) chunks_.erase(mine);
    }
}

std::size_t CellSet::count() const {
    std::size_t count = 0;
    for (const auto& [coord, bits] : chunks_)
        for (const uint32_t row : bits) count += std::size_t(std::popcount(row));
    return count;
}

std::optional<CellBox> CellSet::bounds() const {
    std::optional<CellBox> all;
    forEachRun([&](glm::ivec3 cell, int length) {
        const CellBox run{cell, cell + glm::ivec3(length, 1, 1)};
        all = all ? CellBox{glm::min(all->lo, run.lo), glm::max(all->hi, run.hi)} : run;
    });
    return all;
}

CellSet CellSet::movedBy(glm::ivec3 offset) const {
    CellSet moved;
    forEachRun([&](glm::ivec3 cell, int length) { moved.add(cell + offset, length); });
    return moved;
}

CellSet solidCells(const VoxelModel& model, CellBox box) {
    CellSet cells;
    if (glm::any(glm::lessThanEqual(box.hi, box.lo))) return cells;
    for (const auto& [coord, chunk] : model.chunks) {
        const glm::ivec3 base = firstCell(coord);
        const glm::ivec3 lo = glm::max(box.lo - base, glm::ivec3(chunk.lo)), hi = glm::min(box.hi - base, glm::ivec3(chunk.hi));
        for (int z = lo.z; z < hi.z && lo.x < hi.x; ++z)
            for (int y = lo.y; y < hi.y; ++y)
                for (int x = lo.x; x < hi.x;) {
                    const uint8_t* row = &chunk.cells[std::size_t(kSide) * std::size_t(y + kSide * z)];
                    const int start = x;
                    while (x < hi.x && row[x] != 0) ++x;
                    if (x > start) cells.add(base + glm::ivec3(start, y, z), x - start);
                    else ++x;
                }
    }
    return cells;
}

CellSet connectedCells(const VoxelModel& model, glm::ivec3 start, bool sameSlot) {
    CellSet result;
    const uint8_t slot = cellAt(model, start);
    if (slot == 0) return result;
    result.add(start);

    std::map<ChunkCoord, CellSet::Bits> allowed; // of the chunks that were reached
    std::set<ChunkCoord> waiting{chunkOf(start)};
    const auto allowedIn = [&](ChunkCoord coord) -> const CellSet::Bits* {
        const auto known = allowed.find(coord);
        if (known != allowed.end()) return &known->second;
        const auto chunk = model.chunks.find(coord);
        if (chunk == model.chunks.end()) return nullptr;
        return &allowed.emplace(coord, bitsWhere(chunk->second, [&](uint8_t s) { return sameSlot ? s == slot : s != 0; })).first->second;
    };
    while (!waiting.empty()) {
        const ChunkCoord coord = *waiting.begin();
        waiting.erase(waiting.begin());
        CellSet::Bits& filled = result.chunks_.at(coord);
        fillChunk(filled, *allowedIn(coord));

        // Hand over what touches the six neighbours.
        for (int axis = 0; axis < 3; ++axis) {
            for (const bool up : {false, true}) {
                ChunkCoord next = coord;
                (axis == 0 ? next.x : axis == 1 ? next.y : next.z) += up ? 1 : -1;
                const CellSet::Bits* room = allowedIn(next);
                if (!room) continue;
                const int from = up ? kSide - 1 : 0, to = up ? 0 : kSide - 1;
                CellSet::Bits seeds{};
                bool any = false;
                const auto existing = result.chunks_.find(next);
                const auto seed = [&](int row, uint32_t bits) {
                    bits &= (*room)[std::size_t(row)];
                    if (existing != result.chunks_.end()) bits &= ~existing->second[std::size_t(row)];
                    seeds[std::size_t(row)] = bits;
                    any |= bits != 0;
                };
                for (int i = 0; i < kSide; ++i) {
                    if (axis == 1) seed(to + kSide * i, filled[std::size_t(from + kSide * i)]);
                    else if (axis == 2) seed(i + kSide * to, filled[std::size_t(i + kSide * from)]);
                    else
                        for (int j = 0; j < kSide; ++j) seed(i + kSide * j, (filled[std::size_t(i + kSide * j)] >> from & 1u) << to);
                }
                if (!any) continue;
                CellSet::Bits& target = result.chunks_[next];
                for (std::size_t i = 0; i < seeds.size(); ++i) target[i] |= seeds[i];
                waiting.insert(next);
            }
        }
    }
    return result;
}

CellSet cellsWithSlot(const VoxelModel& model, uint8_t slot) {
    CellSet cells;
    for (const VoxelRun& run : allRuns(model))
        if (run.material == slot) cells.add({run.x, run.y, run.z}, run.length);
    return cells;
}

std::vector<VoxelRun> runsIn(const VoxelModel& model, const CellSet& cells) {
    std::vector<VoxelRun> runs;
    cells.forEachRun([&](glm::ivec3 first, int length) {
        const auto chunk = model.chunks.find(chunkOf(first)); // a run stays within one chunk
        if (chunk == model.chunks.end()) return;
        const uint8_t* row = &chunk->second.cells[indexInChunk(first)];
        for (int i = 0; i < length;) {
            const uint8_t slot = row[i];
            const int start = i++;
            if (slot == 0) continue;
            while (i < length && row[i] == slot) ++i;
            runs.push_back(runAt(first + glm::ivec3(start, 0, 0), slot, i - start));
        }
    });
    return runs;
}

} // namespace vx
