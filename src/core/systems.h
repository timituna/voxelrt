// Systems: free functions that process all entities with certain components (design 4.4).
#pragma once

#include "core/world.h"

#include <vector>

#include <glm/glm.hpp>

namespace vx {

glm::mat4 toMatrix(const Transform& transform);

// The Transform that produces `matrix`, which must be translation * rotation * uniform scale.
Transform toTransform(const glm::mat4& matrix);

// Phase 6: Hierarchy + Transform -> WorldTransform. An entity without a Transform passes its parent's
// transform through to its children.
void propagateTransforms(World& world);

// All entities, depth first, siblings by (order, id): the order of the scene tree.
std::vector<Entity> sceneOrder(const entt::registry& registry);

// Where the renderer supports only one of something, it takes the first enabled one in scene order.
// Shared by extract (to pick it) and the editor (to tell the user which one it is).
Entity renderedModel(const World& world); // entt::null if there is none
Entity renderedSun(const World& world);

} // namespace vx
