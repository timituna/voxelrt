// What characters bump into, and what rays hit (design v3 7.2). Loose voxels and groups that are not turned are compared
// cell by cell; for turned ones, the box is turned into the coordinates of the group.
#pragma once

#include "core/raycast.h"
#include "play/play_world.h"

#include <optional>
#include <vector>

#include <glm/glm.hpp>

namespace vx::play {

struct Box { // upright, in the world
    glm::vec3 lo{0.0f}, hi{0.0f};

    glm::vec3 centre() const { return (lo + hi) * 0.5f; }
    Box movedBy(glm::vec3 offset) const { return {lo + offset, hi + offset}; }
    Box grownBy(float margin) const { return {lo - margin, hi + margin}; }
    bool overlaps(const Box& other) const { return glm::all(glm::lessThan(lo, other.hi)) && glm::all(glm::lessThan(other.lo, hi)); }
};

struct Solid { // the voxels of one visible group, or the loose ones
    Entity entity = entt::null; // the group; null: the loose voxels
    const VoxelVolume* volume = nullptr;
    glm::mat4 worldFromLocal{1.0f}, localFromWorld{1.0f};
    std::optional<glm::mat4> before; // where it was one frame ago
    bool isTurned = false;
    bool isSolid = true; // otherwise characters pass through it
    Box box;             // all of its voxels are in here
};

inline constexpr float kSkin = 0.01f;    // this much of a box may be inside of a voxel without touching it
inline constexpr float kLongestMove = 0.5f; // that is tested at once, so that nothing is jumped over

bool overlaps(const Solid& solid, const Box& box); // more than kSkin
// How far the box can move along an axis of the world before it touches a voxel: from 0 to `distance`, which may be
// negative and is at most kLongestMove long. Only what comes into the box counts, not what is in it already.
float freeWay(const Solid& solid, const Box& box, int axis, float distance);
// Of a turned group that the box overlaps: the direction, in the world, in which the voxel side looks that it is at.
glm::vec3 wallNormal(const Solid& solid, const Box& box);
// How a point of it has moved in the last frame.
glm::vec3 movementAt(const Solid& solid, glm::vec3 point);

// Everything that is visible and has voxels.
class Solids {
public:
    void collect(PlayWorld& play); // as things are now; remembers where they are for the next time
    void moved(const PlayWorld& play, Entity group); // the group and what is in it are somewhere else now
    const Solid* find(Entity group) const; // nullptr: it is hidden, removed or empty
    // Those that a box might touch, without a group and what is in it.
    std::vector<const Solid*> near(const PlayWorld& play, const Box& box, Entity without) const;

private:
    std::vector<Solid> all_; // the loose voxels first, then in the order of the Scene panel
};

// ---- rays ---------------------------------------------------------------------------------------------
struct RayHit {
    Entity entity = entt::null; // the group, or the entry of the loose voxels
    glm::ivec3 cell{0};         // in its own voxels
    glm::vec3 normal{0.0f};     // of the side that was hit, in the world; zero if the ray starts inside
    float distance = 0.0f;
};
// The first voxel of anything visible, except for a group and what is in it.
std::optional<RayHit> castRay(const PlayWorld& play, const Ray& ray, float maxDistance, Entity without = entt::null);

// The voxels of a group, or those of what is in it if it has none of its own: the middle of their lowest layer, in the
// coordinates of the group. This is where something stands.
glm::vec3 footOf(const PlayWorld& play, Entity group);

} // namespace vx::play
