#include "core/voxel_model.h"

#include <stdexcept>

namespace vx {
namespace {

uint32_t roundUp(uint32_t v, uint32_t m) { return (v + m - 1) / m * m; }

uint32_t cellIndex(const VoxelModel& m, glm::uvec3 c) {
    return c.x + m.dims.x * (c.y + m.dims.y * c.z);
}

uint32_t brickIndex(const VoxelModel& m, glm::uvec3 c) {
    const glm::uvec3 b = c / gpu::kBrick;
    const glm::uvec3 bd = m.dims / gpu::kBrick;
    return b.x + bd.x * (b.y + bd.y * b.z);
}

void setBit(VoxelModel& m, uint32_t index, bool value) {
    const uint32_t mask = 1u << (index & 31u);
    if (value) {
        m.occupancy[index >> 5] |= mask;
    } else {
        m.occupancy[index >> 5] &= ~mask;
    }
}

void tableInsert(VoxelModel& m, glm::uvec3 cell, uint32_t cubeIndex) {
    const uint32_t key = packCell(cell);
    const uint32_t mask = static_cast<uint32_t>(m.tableKeys.size() - 1);
    uint32_t slot = hashCell(key) & mask;
    while (m.tableKeys[slot] != gpu::kEmptyKey && m.tableKeys[slot] != key) {
        slot = (slot + 1) & mask;
    }
    m.tableKeys[slot] = key;
    m.tableValues[slot] = cubeIndex;
}

uint32_t tableFind(const VoxelModel& m, glm::uvec3 cell) {
    if (m.tableKeys.empty()) return kNoCube;
    const uint32_t key = packCell(cell);
    const uint32_t mask = static_cast<uint32_t>(m.tableKeys.size() - 1);
    uint32_t slot = hashCell(key) & mask;
    for (uint32_t probe = 0; probe <= mask; ++probe) {
        const uint32_t stored = m.tableKeys[slot];
        if (stored == key) return slot;
        if (stored == gpu::kEmptyKey) return kNoCube;
        slot = (slot + 1) & mask;
    }
    return kNoCube;
}

// Load factor <= 0.5 keeps probe chains short on the GPU.
void rebuildTable(VoxelModel& m) {
    size_t capacity = 64;
    while (capacity < m.cubes.size() * 2 + 1) capacity *= 2;
    m.tableKeys.assign(capacity, gpu::kEmptyKey);
    m.tableValues.assign(capacity, kNoCube);
    for (size_t i = 0; i < m.cubes.size(); ++i) {
        tableInsert(m, glm::uvec3(m.cubes[i].position), static_cast<uint32_t>(i));
    }
}

void rebuildDerived(VoxelModel& m) {
    const uint64_t cells = static_cast<uint64_t>(m.dims.x) * m.dims.y * m.dims.z;
    m.occupancy.assign(static_cast<size_t>((cells + 31) / 32), 0u);
    const glm::uvec3 bd = m.dims / gpu::kBrick;
    m.brickCounts.assign(static_cast<size_t>(bd.x) * bd.y * bd.z, 0u);
    for (const Cube& c : m.cubes) {
        const glm::uvec3 p(c.position);
        setBit(m, cellIndex(m, p), true);
        ++m.brickCounts[brickIndex(m, p)];
    }
    rebuildTable(m);
}

void removeCube(VoxelModel& m, uint32_t slot) {
    const uint32_t index = m.tableValues[slot];
    const glm::uvec3 p(m.cubes[index].position);
    setBit(m, cellIndex(m, p), false);
    --m.brickCounts[brickIndex(m, p)];
    // Swap-remove keeps `cubes` dense; fix the moved cube's table entry.
    const uint32_t last = static_cast<uint32_t>(m.cubes.size() - 1);
    if (index != last) {
        m.cubes[index] = m.cubes[last];
        const uint32_t movedSlot = tableFind(m, glm::uvec3(m.cubes[index].position));
        m.tableValues[movedSlot] = index;
    }
    m.cubes.pop_back();
    // Linear probing has no cheap delete: re-insert the rest of the cluster.
    const uint32_t mask = static_cast<uint32_t>(m.tableKeys.size() - 1);
    m.tableKeys[slot] = gpu::kEmptyKey;
    m.tableValues[slot] = kNoCube;
    uint32_t next = (slot + 1) & mask;
    while (m.tableKeys[next] != gpu::kEmptyKey) {
        const uint32_t key = m.tableKeys[next];
        const uint32_t value = m.tableValues[next];
        m.tableKeys[next] = gpu::kEmptyKey;
        m.tableValues[next] = kNoCube;
        const glm::uvec3 cell(key & 1023u, (key >> 10) & 1023u, (key >> 20) & 1023u);
        tableInsert(m, cell, value);
        next = (next + 1) & mask;
    }
}

}  // namespace

VoxelModel makeVoxelModel(glm::uvec3 dims, float cellSize) {
    VoxelModel m;
    m.dims = glm::uvec3(roundUp(dims.x, gpu::kBrick), roundUp(dims.y, gpu::kBrick),
                        roundUp(dims.z, gpu::kBrick));
    if (m.dims.x == 0 || m.dims.y == 0 || m.dims.z == 0 || m.dims.x > gpu::kMaxModelAxis ||
        m.dims.y > gpu::kMaxModelAxis || m.dims.z > gpu::kMaxModelAxis) {
        throw std::invalid_argument("voxel model dims must be 1..1024 per axis");
    }
    m.cellSize = cellSize;
    rebuildDerived(m);
    return m;
}

bool inBounds(const VoxelModel& m, glm::uvec3 c) {
    return c.x < m.dims.x && c.y < m.dims.y && c.z < m.dims.z;
}

bool occupied(const VoxelModel& m, glm::uvec3 c) {
    if (!inBounds(m, c)) return false;
    const uint32_t i = cellIndex(m, c);
    return (m.occupancy[i >> 5] >> (i & 31u)) & 1u;
}

uint32_t cubeAt(const VoxelModel& m, glm::uvec3 c) {
    if (!occupied(m, c)) return kNoCube;
    const uint32_t slot = tableFind(m, c);
    return slot == kNoCube ? kNoCube : m.tableValues[slot];
}

MaterialId materialAt(const VoxelModel& m, glm::uvec3 c) {
    const uint32_t i = cubeAt(m, c);
    return i == kNoCube ? kAir : m.cubes[i].material;
}

std::string validateEdits(const VoxelModel& m, std::span<const VoxelEdit> edits) {
    for (const VoxelEdit& e : edits) {
        if (!inBounds(m, glm::uvec3(e.x, e.y, e.z))) {
            return "voxel (" + std::to_string(e.x) + ", " + std::to_string(e.y) + ", " +
                   std::to_string(e.z) + ") is outside the model";
        }
        if (e.material != kAir && e.material >= m.materials.size()) {
            return "material " + std::to_string(e.material) + " does not exist";
        }
    }
    return {};
}

std::vector<VoxelEdit> applySetVoxels(VoxelModel& m, std::span<const VoxelEdit> edits) {
    std::vector<VoxelEdit> inverse;
    inverse.reserve(edits.size());
    for (const VoxelEdit& e : edits) {
        const glm::uvec3 p(e.x, e.y, e.z);
        const MaterialId before = materialAt(m, p);
        inverse.push_back(VoxelEdit{e.x, e.y, e.z, before});
        if (before == e.material) continue;
        if (before != kAir) {
            const uint32_t slot = tableFind(m, p);
            if (e.material == kAir) {
                removeCube(m, slot);
            } else {
                m.cubes[m.tableValues[slot]].material = e.material;
            }
            continue;
        }
        // New cube.
        const uint32_t index = static_cast<uint32_t>(m.cubes.size());
        m.cubes.push_back(Cube{glm::u16vec3(p), e.material});
        setBit(m, cellIndex(m, p), true);
        ++m.brickCounts[brickIndex(m, p)];
        if (m.cubes.size() * 2 > m.tableKeys.size()) {
            rebuildTable(m);
        } else {
            tableInsert(m, p, index);
        }
    }
    // Undo must run newest-first so repeated edits of one cell restore the oldest value.
    std::vector<VoxelEdit> reversed(inverse.rbegin(), inverse.rend());
    if (!edits.empty()) ++m.revision;
    return reversed;
}

std::vector<VoxelEdit> resizeVoxelModel(VoxelModel& m, glm::uvec3 dims) {
    const glm::uvec3 rounded(roundUp(dims.x, gpu::kBrick), roundUp(dims.y, gpu::kBrick),
                             roundUp(dims.z, gpu::kBrick));
    if (rounded.x == 0 || rounded.y == 0 || rounded.z == 0 || rounded.x > gpu::kMaxModelAxis ||
        rounded.y > gpu::kMaxModelAxis || rounded.z > gpu::kMaxModelAxis) {
        throw std::invalid_argument("voxel model dims must be 1..1024 per axis");
    }
    std::vector<VoxelEdit> removed;
    std::vector<Cube> kept;
    kept.reserve(m.cubes.size());
    for (const Cube& c : m.cubes) {
        if (c.position.x < rounded.x && c.position.y < rounded.y && c.position.z < rounded.z) {
            kept.push_back(c);
        } else {
            removed.push_back(VoxelEdit{c.position.x, c.position.y, c.position.z, c.material});
        }
    }
    m.dims = rounded;
    m.cubes = std::move(kept);
    rebuildDerived(m);
    ++m.revision;
    return removed;
}

}  // namespace vx
