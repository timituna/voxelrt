#pragma once
#include "core/world.h"

// Systems: free functions over the whole registry (design §4.4).
namespace vx {

// Phase 6: Hierarchy + Transform -> WorldTransform for every entity with a Transform.
void propagateTransforms(World& world);

// Matrix of a Transform (translate * rotate * uniform scale).
glm::mat4 localMatrix(const Transform& t);

}  // namespace vx
