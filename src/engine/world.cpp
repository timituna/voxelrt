#include "vxe/world.h"

#include <stdexcept>

namespace vxe {

World::World() : World(Bounds{}) {}

World::World(Bounds bounds) : bounds_(bounds) {
    if (bounds_.size.x <= 0 || bounds_.size.y <= 0 || bounds_.size.z <= 0) {
        throw std::invalid_argument("world bounds must be positive");
    }
    const uint64_t cells = static_cast<uint64_t>(bounds_.size.x) * bounds_.size.y * bounds_.size.z;
    if (cells > (1ull << 31)) throw std::invalid_argument("world bounds too large");
    gridBits_.assign(static_cast<size_t>((cells + 31) / 32), 0u);
    setEnvironment(environment_);
    rebuildTable();
}

// ---- materials ----------------------------------------------------------------

MaterialId World::addMaterial(const Material& material) {
    materials_.push_back(material);
    markChanged();
    return static_cast<MaterialId>(materials_.size() - 1);
}

const Material& World::material(MaterialId id) const {
    if (id >= materials_.size()) throw std::out_of_range("unknown material id");
    return materials_[id];
}

Material& World::editMaterial(MaterialId id) {
    if (id >= materials_.size()) throw std::out_of_range("unknown material id");
    markChanged();
    return materials_[id];
}

void World::setMaterial(MaterialId id, const Material& material) { editMaterial(id) = material; }

// ---- cubes ----------------------------------------------------------------------

bool World::cellIndex(IVec3 p, uint32_t& index) const {
    const int x = p.x - bounds_.min.x;
    const int y = p.y - bounds_.min.y;
    const int z = p.z - bounds_.min.z;
    if (x < 0 || y < 0 || z < 0 || x >= bounds_.size.x || y >= bounds_.size.y ||
        z >= bounds_.size.z) {
        return false;
    }
    index = static_cast<uint32_t>(x) +
            static_cast<uint32_t>(bounds_.size.x) *
                (static_cast<uint32_t>(y) + static_cast<uint32_t>(bounds_.size.y) *
                                                static_cast<uint32_t>(z));
    return true;
}

void World::setBit(uint32_t index, bool value) {
    const uint32_t mask = 1u << (index & 31u);
    if (value) {
        gridBits_[index >> 5] |= mask;
    } else {
        gridBits_[index >> 5] &= ~mask;
    }
}

bool World::contains(IVec3 position) const {
    uint32_t index = 0;
    if (!cellIndex(position, index)) return false;
    return (gridBits_[index >> 5] >> (index & 31u)) & 1u;
}

CubeId World::addCube(IVec3 position, MaterialId material) {
    if (material >= materials_.size()) throw std::out_of_range("addCube: unknown material id");
    uint32_t index = 0;
    if (!cellIndex(position, index) || contains(position)) return kInvalidCube;
    const CubeId id = static_cast<CubeId>(cubes_.size());
    cubes_.push_back(Cube{position, material});
    setBit(index, true);
    // Keep the load factor <= 0.5 so probes stay short.
    if (static_cast<size_t>(cubes_.size()) * 2 > tableKeys_.size()) {
        rebuildTable();
    } else {
        tableInsert(position, id);
    }
    markChanged();
    return id;
}

bool World::removeCube(IVec3 position) {
    uint32_t index = 0;
    if (!cellIndex(position, index) || !contains(position)) return false;
    const CubeId id = cubeAt(position);
    if (id == kInvalidCube) return false;
    cubes_[id] = cubes_.back();
    cubes_.pop_back();
    setBit(index, false);
    rebuildTable();  // linear probing has no cheap delete; cube counts here are small
    markChanged();
    return true;
}

CubeId World::cubeAt(IVec3 position) const {
    CubeTableView table;
    table.keys = tableKeys_.data();
    table.values = tableValues_.data();
    table.mask = static_cast<uint32_t>(tableKeys_.size() - 1);
    return findCube(table, position);
}

void World::tableInsert(IVec3 position, CubeId id) {
    const uint64_t key = packPosition(position);
    const uint32_t mask = static_cast<uint32_t>(tableKeys_.size() - 1);
    uint32_t slot = hashKey(key) & mask;
    while (tableKeys_[slot] != kEmptyKey && tableKeys_[slot] != key) slot = (slot + 1) & mask;
    tableKeys_[slot] = key;
    tableValues_[slot] = id;
}

void World::rebuildTable() {
    size_t capacity = 16;
    while (capacity < cubes_.size() * 2 + 1) capacity *= 2;
    tableKeys_.assign(capacity, kEmptyKey);
    tableValues_.assign(capacity, kInvalidCube);
    for (size_t i = 0; i < cubes_.size(); ++i) {
        tableInsert(cubes_[i].position, static_cast<CubeId>(i));
    }
}

// ---- environment / view -------------------------------------------------------

void World::setEnvironment(const Environment& environment) {
    environment_ = environment;
    environment_.sunDirection = vrt::normalize(environment_.sunDirection);
    markChanged();
}

WorldView World::view() const {
    WorldView v;
    v.grid.bits = gridBits_.data();
    v.grid.origin = bounds_.min;
    v.grid.dimX = bounds_.size.x;
    v.grid.dimY = bounds_.size.y;
    v.grid.dimZ = bounds_.size.z;
    v.table.keys = tableKeys_.data();
    v.table.values = tableValues_.data();
    v.table.mask = static_cast<uint32_t>(tableKeys_.size() - 1);
    v.cubes = cubes_.data();
    v.cubeCount = static_cast<uint32_t>(cubes_.size());
    v.materials = materials_.data();
    v.materialCount = static_cast<uint32_t>(materials_.size());
    v.environment = environment_;
    return v;
}

}  // namespace vxe
