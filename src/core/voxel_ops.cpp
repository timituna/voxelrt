#include "core/voxel_ops.h"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstring>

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

template <class T> void sortUnique(std::vector<T>& items) {
    std::sort(items.begin(), items.end());
    items.erase(std::unique(items.begin(), items.end()), items.end());
}

// Collects the bricks and chunks touched by a batch, then refreshes the derived data once per item.
class TouchedCells {
public:
    void add(uint32_t x, uint32_t y, uint32_t z) {
        const ChunkCoord brick{x / kBrick, y / kBrick, z / kBrick};
        if (bricks_.empty() || bricks_.back() != brick) bricks_.push_back(brick);
    }

    void refresh(VoxelModel& m) {
        sortUnique(bricks_);
        constexpr uint32_t kBricksPerChunk = kEditChunk / kBrick;
        for (const ChunkCoord& b : bricks_) {
            m.occupancy[brickIndex(m, b.x, b.y, b.z)] = isBrickOccupied(m, {b.x, b.y, b.z}) ? 1 : 0;
            m.dirtyChunks.push_back({b.x / kBricksPerChunk, b.y / kBricksPerChunk, b.z / kBricksPerChunk});
        }
        sortUnique(m.dirtyChunks);
    }

private:
    std::vector<ChunkCoord> bricks_; // in units of kBrick here
};

void reallocate(VoxelModel& m, glm::uvec3 capacity) {
    VoxelModel grown;
    grown.capacity = capacity;
    grown.cells.assign(std::size_t(capacity.x) * capacity.y * capacity.z, 0);
    for (uint32_t z = 0; z < m.dims.z; ++z) {
        for (uint32_t y = 0; y < m.dims.y; ++y) {
            std::memcpy(&grown.cells[cellIndex(grown, 0, y, z)], &m.cells[cellIndex(m, 0, y, z)], m.dims.x);
        }
    }
    m.capacity = capacity;
    m.cells = std::move(grown.cells);
    rebuildOccupancy(m);
}

// Clears [x0, x1) of one row and records its solid cells as runs.
void cutRow(VoxelModel& m, uint32_t x0, uint32_t x1, uint32_t y, uint32_t z, std::vector<VoxelRun>& runs,
            TouchedCells& touched) {
    for (uint32_t x = x0; x < x1;) {
        if (x % kBrick == 0 && m.occupancy[brickIndex(m, x / kBrick, y / kBrick, z / kBrick)] == 0) {
            x += kBrick;
            continue;
        }
        const uint8_t material = cellAt(m, x, y, z);
        if (material == 0) {
            ++x;
            continue;
        }
        const uint32_t start = x;
        while (x < x1 && cellAt(m, x, y, z) == material) {
            m.cells[cellIndex(m, x, y, z)] = 0;
            touched.add(x, y, z);
            ++x;
        }
        runs.push_back({uint16_t(start), uint16_t(y), uint16_t(z), uint16_t(x - start), material});
    }
}

} // namespace

glm::uvec3 capacityFor(glm::uvec3 dims) {
    return {std::max(kEditChunk, std::bit_ceil(dims.x)), std::max(kEditChunk, std::bit_ceil(dims.y)),
            std::max(kEditChunk, std::bit_ceil(dims.z))};
}

VoxelModel makeVoxelModel(glm::uvec3 dims, float cellSize) {
    assert(dims.x > 0 && dims.y > 0 && dims.z > 0);
    VoxelModel m;
    m.dims = dims;
    m.capacity = capacityFor(dims);
    m.cellSize = cellSize;
    const glm::uvec3 bricks = m.capacity / kBrick;
    m.cells.assign(std::size_t(m.capacity.x) * m.capacity.y * m.capacity.z, 0);
    m.occupancy.assign(std::size_t(bricks.x) * bricks.y * bricks.z, 0);
    return m;
}

void rebuildOccupancy(VoxelModel& m) {
    const glm::uvec3 bricks = m.capacity / kBrick;
    m.occupancy.resize(std::size_t(bricks.x) * bricks.y * bricks.z);
    for (uint32_t z = 0; z < bricks.z; ++z) {
        for (uint32_t y = 0; y < bricks.y; ++y) {
            for (uint32_t x = 0; x < bricks.x; ++x) {
                m.occupancy[brickIndex(m, x, y, z)] = isBrickOccupied(m, {x, y, z}) ? 1 : 0;
            }
        }
    }
}

std::vector<VoxelEdit> applySetVoxels(VoxelModel& m, std::span<const VoxelEdit> edits) {
    std::vector<VoxelEdit> previous;
    previous.reserve(edits.size());
    TouchedCells touched;
    for (const VoxelEdit& e : edits) {
        assert(e.x < m.dims.x && e.y < m.dims.y && e.z < m.dims.z && e.material < gpu::kMaterialCount);
        uint8_t& cell = m.cells[cellIndex(m, e.x, e.y, e.z)];
        if (cell == e.material) continue;
        previous.push_back({e.x, e.y, e.z, cell});
        cell = e.material;
        touched.add(e.x, e.y, e.z);
    }
    touched.refresh(m);
    std::reverse(previous.begin(), previous.end()); // so that repeated edits of one cell unwind correctly
    return previous;
}

std::vector<VoxelRun> applyResize(VoxelModel& m, glm::uvec3 dims, std::span<const VoxelRun> restored) {
    std::vector<VoxelRun> cut;
    TouchedCells touched;
    for (uint32_t z = 0; z < m.dims.z; ++z) {
        for (uint32_t y = 0; y < m.dims.y; ++y) {
            const uint32_t keep = (z < dims.z && y < dims.y) ? std::min(dims.x, m.dims.x) : 0;
            if (keep < m.dims.x) cutRow(m, keep, m.dims.x, y, z, cut, touched);
        }
    }

    const glm::uvec3 needed = glm::max(m.capacity, capacityFor(dims));
    if (needed != m.capacity) {
        m.dims = glm::min(m.dims, dims);
        reallocate(m, needed);
    }
    m.dims = dims;

    for (const VoxelRun& run : restored) {
        for (uint32_t i = 0; i < run.length; ++i) {
            m.cells[cellIndex(m, run.x + i, run.y, run.z)] = run.material;
            touched.add(run.x + i, run.y, run.z);
        }
    }
    touched.refresh(m);
    return cut;
}

bool sameContents(const VoxelModel& a, const VoxelModel& b) {
    if (a.dims != b.dims || a.cellSize != b.cellSize || a.pivot != b.pivot) return false;
    if (std::memcmp(a.palette.data(), b.palette.data(), sizeof(a.palette)) != 0) return false;
    for (uint32_t z = 0; z < a.dims.z; ++z) {
        for (uint32_t y = 0; y < a.dims.y; ++y) {
            if (std::memcmp(&a.cells[cellIndex(a, 0, y, z)], &b.cells[cellIndex(b, 0, y, z)], a.dims.x) != 0)
                return false;
        }
    }
    return true;
}

std::size_t countSolidCells(const VoxelModel& m) {
    return m.cells.size() - static_cast<std::size_t>(std::count(m.cells.begin(), m.cells.end(), uint8_t{0}));
}

} // namespace vx
