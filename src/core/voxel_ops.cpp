#include "core/voxel_ops.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <utility>

namespace vx {
namespace {

using gpu::kBrick;
using gpu::kEditChunk;

bool isBrickOccupied(const VoxelModel& m, glm::uvec3 brick) {
    const glm::uvec3 base = brick * kBrick;
    for (uint32_t z = 0; z < kBrick; ++z) {
        for (uint32_t y = 0; y < kBrick; ++y) {
            static_assert(kBrick == sizeof(uint64_t)); // one row of a brick is one 64-bit word
            uint64_t row = 0;
            std::memcpy(&row, &m.cells[cellIndex(m, base.x, base.y + y, base.z + z)], sizeof(row));
            if (row != 0) return true;
        }
    }
    return false;
}

// Collects the bricks touched by a batch, then refreshes the derived data once per brick and chunk.
class TouchedCells {
public:
    explicit TouchedCells(const VoxelModel& m) : seen_(m.occupancy.size(), 0) {}

    void addRow(const VoxelModel& m, uint32_t x, uint32_t length, uint32_t y, uint32_t z) {
        for (uint32_t bx = x / kBrick; bx <= (x + length - 1) / kBrick; ++bx) {
            uint8_t& seen = seen_[brickIndex(m, bx, y / kBrick, z / kBrick)];
            if (seen) continue;
            seen = 1;
            bricks_.push_back({bx, y / kBrick, z / kBrick});
        }
    }

    void refresh(VoxelModel& m) const {
        constexpr uint32_t kBricksPerChunk = kEditChunk / kBrick;
        for (const glm::uvec3 b : bricks_) {
            m.occupancy[brickIndex(m, b.x, b.y, b.z)] = isBrickOccupied(m, b) ? 1 : 0;
            m.dirtyChunks.push_back({b.x / kBricksPerChunk, b.y / kBricksPerChunk, b.z / kBricksPerChunk});
        }
        std::sort(m.dirtyChunks.begin(), m.dirtyChunks.end());
        m.dirtyChunks.erase(std::unique(m.dirtyChunks.begin(), m.dirtyChunks.end()), m.dirtyChunks.end());
    }

private:
    std::vector<uint8_t> seen_; // per brick
    std::vector<glm::uvec3> bricks_;
};

// Appends the solid cells of [x0, x1) in one row.
void collectRow(const VoxelModel& m, uint32_t x0, uint32_t x1, uint32_t y, uint32_t z, std::vector<VoxelRun>& runs) {
    for (uint32_t x = x0; x < x1;) {
        if (x % kBrick == 0 && m.occupancy[brickIndex(m, x / kBrick, y / kBrick, z / kBrick)] == 0) {
            x += kBrick;
            continue;
        }
        const uint8_t material = cellAt(m, x, y, z);
        const uint32_t start = x++;
        if (material == 0) continue;
        while (x < x1 && cellAt(m, x, y, z) == material) ++x;
        runs.push_back({uint16_t(start), uint16_t(y), uint16_t(z), material, uint16_t(x - start)});
    }
}

} // namespace

glm::uvec3 capacityFor(glm::uvec3 dims) {
    return (dims + kEditChunk - 1u) / kEditChunk * kEditChunk;
}

VoxelModel makeVoxelModel(glm::uvec3 dims) {
    assert(dims.x > 0 && dims.y > 0 && dims.z > 0);
    VoxelModel m;
    m.dims = dims;
    m.capacity = capacityFor(dims);
    m.cells.assign(cellCount(m.capacity), 0);
    m.occupancy.assign(cellCount(m.capacity / kBrick), 0);
    return m;
}

void rebuildOccupancy(VoxelModel& m) {
    const glm::uvec3 bricks = m.capacity / kBrick;
    m.occupancy.resize(cellCount(bricks));
    for (uint32_t z = 0; z < bricks.z; ++z) {
        for (uint32_t y = 0; y < bricks.y; ++y) {
            for (uint32_t x = 0; x < bricks.x; ++x) {
                m.occupancy[brickIndex(m, x, y, z)] = isBrickOccupied(m, {x, y, z}) ? 1 : 0;
            }
        }
    }
}

void rebuildDerived(VoxelModel& m) {
    rebuildOccupancy(m);
    m.usage.fill(0);
    for (const uint8_t cell : m.cells) ++m.usage[cell];
    m.usage[0] = 0;
}

std::vector<VoxelRun> applySetVoxels(VoxelModel& m, std::span<const VoxelRun> runs) {
    std::vector<VoxelRun> previous;
    previous.reserve(runs.size());
    TouchedCells touched(m);
    for (const VoxelRun& run : runs) {
        assert(run.length > 0 && uint32_t(run.x) + run.length <= m.dims.x && run.y < m.dims.y && run.z < m.dims.z);
        uint8_t* row = &m.cells[cellIndex(m, run.x, run.y, run.z)];
        for (uint32_t i = 0; i < run.length;) { // pieces with the same old contents
            const uint8_t old = row[i];
            const uint32_t start = i;
            while (i < run.length && row[i] == old) ++i;
            if (old == run.material) continue;
            const uint32_t count = i - start;
            std::memset(row + start, run.material, count);
            previous.push_back({uint16_t(run.x + start), run.y, run.z, old, uint16_t(count)});
            m.usage[old] -= count;
            m.usage[run.material] += count;
            touched.addRow(m, run.x + start, count, run.y, run.z);
        }
    }
    m.usage[0] = 0;
    touched.refresh(m);
    std::reverse(previous.begin(), previous.end()); // so that repeated edits of one cell unwind correctly
    return previous;
}

std::vector<VoxelRun> applyResize(VoxelModel& m, glm::uvec3 dims, glm::ivec3 offset, std::span<const VoxelRun> restored) {
    VoxelModel next = makeVoxelModel(dims);
    next.pivot = m.pivot + offset;
    next.palette = m.palette;

    std::vector<VoxelRun> cut;
    const glm::ivec3 size(m.dims), room(dims);
    const int keepBegin = glm::clamp(-offset.x, 0, size.x);
    const int keepEnd = glm::clamp(room.x - offset.x, keepBegin, size.x);
    for (int z = 0; z < size.z; ++z) {
        for (int y = 0; y < size.y; ++y) {
            const glm::ivec3 to = glm::ivec3(keepBegin, y, z) + offset;
            const bool rowFits = to.y >= 0 && to.y < room.y && to.z >= 0 && to.z < room.z && keepEnd > keepBegin;
            const auto cy = uint32_t(y), cz = uint32_t(z);
            if (!rowFits) {
                collectRow(m, 0, m.dims.x, cy, cz, cut);
                continue;
            }
            collectRow(m, 0, uint32_t(keepBegin), cy, cz, cut);
            std::memcpy(&next.cells[cellIndex(next, uint32_t(to.x), uint32_t(to.y), uint32_t(to.z))],
                        &m.cells[cellIndex(m, uint32_t(keepBegin), cy, cz)], std::size_t(keepEnd - keepBegin));
            collectRow(m, uint32_t(keepEnd), m.dims.x, cy, cz, cut);
        }
    }
    for (const VoxelRun& run : restored)
        std::memset(&next.cells[cellIndex(next, run.x, run.y, run.z)], run.material, run.length);
    rebuildDerived(next);

    const glm::uvec3 chunks = next.capacity / kEditChunk; // everything may have moved
    for (uint32_t x = 0; x < chunks.x; ++x)
        for (uint32_t y = 0; y < chunks.y; ++y)
            for (uint32_t z = 0; z < chunks.z; ++z) next.dirtyChunks.push_back({x, y, z});
    m = std::move(next);
    return cut;
}

uint32_t freeSlot(const VoxelModel& m) {
    for (uint32_t slot = 1; slot < gpu::kPaletteSize; ++slot)
        if (m.palette[slot].isNull() && m.usage[slot] == 0) return slot;
    return 0;
}

uint32_t slotOf(const VoxelModel& m, Uuid material) {
    for (uint32_t slot = 1; slot < gpu::kPaletteSize; ++slot)
        if (m.palette[slot] == material) return slot;
    return 0;
}

bool sameContents(const VoxelModel& a, const VoxelModel& b) {
    return a.dims == b.dims && a.pivot == b.pivot && a.palette == b.palette && a.cells == b.cells;
}

std::size_t countSolidCells(const VoxelModel& m) {
    std::size_t count = 0;
    for (const uint32_t cells : m.usage) count += cells;
    return count;
}

} // namespace vx
