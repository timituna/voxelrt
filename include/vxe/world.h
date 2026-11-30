#pragma once
#include <cstdint>
#include <vector>

#include "vxe/cube.h"
#include "vxe/material.h"
#include "vxe/world_view.h"

namespace vxe {

// Host-side owner of everything in the scene:
//   * materials: a table of Material instances, addressed by MaterialId
//   * cubes:     the unit cubes, each with its own position and material
//   * grid:      an occupancy bitfield used only to make rays fast
//   * table:     position -> cube lookup, used after a ray hits a cell
// The grid and table are derived from the cube list and kept in sync here.
class World {
public:
    struct Bounds {
        IVec3 min{-64, -64, -64};
        IVec3 size{128, 128, 128};
    };

    World();
    explicit World(Bounds bounds);

    // ---- materials ----
    MaterialId addMaterial(const Material& material);
    const Material& material(MaterialId id) const;
    // Returns a mutable reference; call markChanged() (or use setMaterial) so
    // renderers know to re-upload.
    Material& editMaterial(MaterialId id);
    void setMaterial(MaterialId id, const Material& material);
    uint32_t materialCount() const { return static_cast<uint32_t>(materials_.size()); }

    // ---- cubes ----
    // Returns kInvalidCube when the position is outside the bounds or taken.
    CubeId addCube(IVec3 position, MaterialId material);
    bool removeCube(IVec3 position);  // cube ids above the removed one may change
    CubeId cubeAt(IVec3 position) const;
    const Cube& cube(CubeId id) const { return cubes_[id]; }
    uint32_t cubeCount() const { return static_cast<uint32_t>(cubes_.size()); }
    bool contains(IVec3 position) const;

    // ---- environment ----
    const Environment& environment() const { return environment_; }
    void setEnvironment(const Environment& environment);

    // ---- renderer interface ----
    const Bounds& bounds() const { return bounds_; }
    // Bumped on every change; renderers re-upload when it differs from theirs.
    uint64_t version() const { return version_; }
    void markChanged() { ++version_; }
    // Host-pointer view (valid until the next change).
    WorldView view() const;

    // Raw storage for uploaders.
    const std::vector<uint32_t>& gridBits() const { return gridBits_; }
    const std::vector<uint64_t>& tableKeys() const { return tableKeys_; }
    const std::vector<uint32_t>& tableValues() const { return tableValues_; }
    const std::vector<Cube>& cubes() const { return cubes_; }
    const std::vector<Material>& materials() const { return materials_; }

private:
    bool cellIndex(IVec3 position, uint32_t& index) const;
    void setBit(uint32_t index, bool value);
    void rebuildTable();
    void tableInsert(IVec3 position, CubeId id);

    Bounds bounds_;
    std::vector<Material> materials_;
    std::vector<Cube> cubes_;
    std::vector<uint32_t> gridBits_;
    std::vector<uint64_t> tableKeys_;
    std::vector<uint32_t> tableValues_;
    Environment environment_;
    uint64_t version_ = 1;
};

}  // namespace vxe
