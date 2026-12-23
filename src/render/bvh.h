// The boxes of all visible groups as a tree, so that a ray looks only at those in its way (ADR-0034).
#pragma once

#include "core/gpu_shared.h"

#include <span>
#include <vector>

namespace vx::render {

// In depth-first order, as shaders/include/dda.glsl walks it. A leaf holds one instance.
std::vector<gpu::Node> buildTree(std::span<const gpu::Instance> instances);

} // namespace vx::render
