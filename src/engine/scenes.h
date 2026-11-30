#pragma once
#include <string>

#include "vxe/material.h"
#include "vxe/world.h"

namespace vxe {

// Named starting points for the single material model:
// matte, plastic, metal, gold, copper, mirror, water, glass, emissive.
// Returns false for an unknown name.
bool materialPreset(const std::string& name, Material& out);

// The first scene: one unit cube at the origin, filling [0,1]^3, in empty space.
World makeFirstCubeWorld(const Material& material);

// A small scene built only from unit cubes: a ground of mixed greens over
// dirt, a house with one wall and one roof color, a metallic sphere, and a
// pool of semi-transparent blue water between them. Sky: blue to black.
// The ground's top surface is at y = 1.
World makeHouseWorld();

// Where the default camera for makeHouseWorld looks from / at.
inline constexpr float kHouseEye[3] = {20.0f, 13.0f, 26.0f};
inline constexpr float kHouseTarget[3] = {-1.0f, 3.0f, -1.0f};

}  // namespace vxe
