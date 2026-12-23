// The boxes of all visible groups as a tree, so that a ray looks only at those in its way (ADR-0036).
#pragma once

#include "render/scene_view.h"

#include <span>
#include <vector>

namespace vx::render {

// In depth-first order, as shaders/include/dda.glsl walks it. A leaf holds one instance.
// `boxes`: one per instance, in cells of the world.
std::vector<gpu::Node> buildTree(std::span<const Box> boxes);

// f(instance) for each whose box has a part of this one in it.
template <class F> void forEachOverlap(std::span<const gpu::Node> tree, const Box& box, F&& f) {
    for (uint32_t n = 0; n < tree.size();) {
        const gpu::Node& node = tree[n];
        if (glm::any(glm::greaterThanEqual(node.lo, box.hi)) || glm::any(glm::lessThanEqual(node.hi, box.lo))) {
            n = node.next;
            continue;
        }
        ++n;
        if (node.instance != gpu::kNone) f(node.instance);
    }
}

} // namespace vx::render
