// Systems: free functions that process all entities with certain components (design 4.4).
#pragma once

#include "core/voxel_ops.h"
#include "core/world.h"

#include <optional>
#include <vector>

#include <glm/glm.hpp>

namespace vx {

glm::mat4 toMatrix(const Transform& transform);

// The Transform that produces `matrix`, which must be translation * rotation.
Transform toTransform(const glm::mat4& matrix);

// Rotations for people: degrees around X (up and down), Y (around the vertical) and Z (tilt), applied in the order Z,
// X, Y. So a turn around the vertical alone is one number, however far it goes.
glm::vec3 eulerDegrees(const glm::quat& rotation);
glm::quat fromEulerDegrees(glm::vec3 degrees);

// ---- phase 6, in this order ---------------------------------------------------------------------
// Makes entities for what is in each copy of a group, and World::tree(). They keep their ids for as long as
// the copy and its definition contain them. Does nothing if World::structure() is still the same.
void expandGroups(World& world);
// Transform -> WorldTransform, and Disabled -> Hidden. Groups stand on whole voxels and do not turn what is in
// them, except in a play copy.
void propagateTransforms(World& world);
void updateDerived(World& world); // both, and updateWater()

// ---- where things are ---------------------------------------------------------------------------
// The position of a group (or of the loose voxels) as a cell of the world: there is cell (0, 0, 0) of its voxels.
glm::ivec3 gridOrigin(const entt::registry& registry, Entity group);
// What an entity's own Transform is relative to: the origin of the group it is in.
glm::ivec3 parentOrigin(const World& world, Entity entity);
// The group it is in; entt::null at the top level.
Entity parentOf(const World& world, Entity entity);
bool isInside(const World& world, Entity entity, Entity group); // at any depth, or the group itself

// One visible group with voxels, or the loose ones.
struct PlacedVolume {
    Uuid entity; // the group, or kLooseVoxels
    Uuid owner;  // its definition; null = the scene
    const VoxelVolume* volume = nullptr; // valid until the World changes
    glm::ivec3 origin{0};
    uint32_t priority = 0; // the highest is seen where several have a voxel in the same cell (design v2.5 3.3)
    glm::mat4 worldFromLocal{1.0f};
    bool isOnGrid = true; // only during play it may be false; then `origin` is about where it is
    glm::ivec3 imageOffset{0}; // of its definition
};
bool isOnGrid(const glm::mat4& pose); // not turned, and on whole voxels
// Lowest priority first: the loose voxels, then the groups in the order of the Scene panel, a group before
// what is inside it. `openGroup` and everything in it come last.
std::vector<PlacedVolume> placedVolumes(const World& world, Uuid openGroup = {});

// The renderer supports one sun: the first enabled one in scene order. Shared by extract (to pick it) and
// the editor (to tell the user which one it is).
Entity renderedSun(const World& world); // entt::null if there is none

// What the voxels of the project need on the GPU if everything is shown, in chunks.
std::size_t mixedChunksInUse(const World& world);

} // namespace vx
