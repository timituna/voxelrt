// Systems: free functions that process all entities with certain components (design 4.4).
#pragma once

#include "core/world.h"

#include <optional>
#include <vector>

#include <glm/glm.hpp>

namespace vx {

glm::mat4 toMatrix(const Transform& transform);

// The Transform that produces `matrix`, which must be translation * rotation.
Transform toTransform(const glm::mat4& matrix);

// Phase 6: Hierarchy + Transform -> WorldTransform, and Disabled -> Hidden. An entity without a Transform
// passes its parent's transform through to its children.
void propagateTransforms(World& world);

// All entities, depth first, siblings by (order, id): the order of the scene tree.
std::vector<Entity> sceneOrder(const entt::registry& registry);

// The cell of the world in which cell (0, 0, 0) of an entity's voxels lies: its position, rounded. Voxels
// never rotate. nullopt: it has no place in the world, so its voxels are not shown.
std::optional<glm::ivec3> gridOrigin(const entt::registry& registry, Entity entity);

// The matrix that turns the entity's own Transform into world space: that of the nearest ancestor with a
// WorldTransform.
glm::mat4 parentMatrix(const entt::registry& registry, Entity entity);

// The renderer supports one sun: the first enabled one in scene order. Shared by extract (to pick it) and
// the editor (to tell the user which one it is).
Entity renderedSun(const World& world); // entt::null if there is none

} // namespace vx
