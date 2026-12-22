// Attributes for visit() field lists: how a field may be edited and which values are valid (design 5.5).
#pragma once

#include <span>

namespace vx {

struct Range { // inclusive
    float min, max;
};
struct Color {};     // linear RGB, components >= 0
struct Angle {       // stored in radians, shown in degrees
    float min, max;
};
struct EntityRef {}; // Uuid of an entity; zero = none
struct AssetRef {};  // Uuid of a voxel model asset; zero = none
struct Choices {     // an enum whose values are the indices of these names
    std::span<const char* const> names;
};

} // namespace vx
