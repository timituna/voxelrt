// The boxes of all visible groups as a tree, so that a ray looks only at those in its way (ADR-0036).
#pragma once

#include "render/scene_view.h"

#include <span>
#include <vector>

namespace vx::render {

// In depth-first order, as shaders/include/dda.glsl walks it. A leaf holds one instance.
// `boxes`: one per instance, in cells of the world.
std::vector<gpu::Node> buildTree(std::span<const Box> boxes);

} // namespace vx::render
