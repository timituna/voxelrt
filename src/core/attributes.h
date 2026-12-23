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
struct AssetRef {};  // Uuid of a group definition
struct ObjectRef {}; // Uuid of an object of the scene, or null
struct ImageRef {};  // Uuid of an image of the project, or null
struct MaterialRef {}; // Uuid of a material, or null
struct OneOf {       // a number, but only certain ones
    std::span<const unsigned> values;
};
struct Choices {     // an enum whose values are the indices of these names
    std::span<const char* const> names;
};

} // namespace vx
