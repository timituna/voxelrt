#pragma once
#include <cstdint>

#include "vrt/math.h"
#include "vxe/material.h"

namespace vxe {

// Integer world position. A cube at (x, y, z) fills [x, x+1] x [y, y+1] x [z, z+1].
struct IVec3 {
    int x = 0;
    int y = 0;
    int z = 0;
};

VRT_HD inline bool operator==(IVec3 a, IVec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
VRT_HD inline bool operator!=(IVec3 a, IVec3 b) { return !(a == b); }
VRT_HD inline IVec3 operator+(IVec3 a, IVec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

using CubeId = uint32_t;
inline constexpr CubeId kInvalidCube = 0xffffffffu;

// The unit cube: the only building block of the world. It owns its position
// and points at its material instance; the occupancy grid knows nothing about
// either, it only records that this cell is taken.
struct Cube {
    IVec3 position{};
    MaterialId material = kInvalidMaterial;
};

}  // namespace vxe
