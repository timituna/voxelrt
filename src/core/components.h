// The component set (design 5.1). Components are plain data: no behaviour, no pointers; references to
// other entities and assets are Uuids. Adding a component = struct here + visit() and componentName()
// in reflect.h + an entry in AnyComponent.
#pragma once

#include "core/script_value.h"
#include "core/uuid.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace vx {

using Entity = entt::entity; // runtime only; never saved, never in commands

// ---- identity (every entity has PersistentId + Name) ---------------------------------------------
struct PersistentId {
    Uuid value;
};
struct Name {
    std::string value;
    bool operator==(const Name&) const = default;
};
struct Derived { // part of a copy of a group (ADR-0034): made by expandGroups(), never saved or changed by commands
    Uuid definition, record; // what it shows
    Uuid copy;               // the group it is in
    uint64_t structure = 0;  // of the definition when this was brought up to date
};
struct TreeNode { // derived: where it is in SceneTree::nodes
    uint32_t index = 0;
};

// ---- spatial ------------------------------------------------------------------------------------
struct Transform { // relative to the group it is in; positions are in voxels (design v2 4.4)
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f}; // groups ignore it, and stand on whole voxels, except during play
    bool operator==(const Transform&) const = default;
};
struct WorldTransform { // derived in phase 6; never saved, never undone
    glm::mat4 worldFromLocal{1.0f};
};
struct Disabled { // tag: this entity and everything in it is not shown
    bool operator==(const Disabled&) const = default;
};
struct Hidden {}; // derived in phase 6: the entity or a group it is in is Disabled

// ---- content ------------------------------------------------------------------------------------
struct GroupRef { // makes the entity a group; linked copies share a definition
    Uuid definition;
    bool operator==(const GroupRef&) const = default;
};
struct Camera { // looks along -Z of its WorldTransform, +Y is up
    float fovY = 1.0472f;
    float maxDistance = 2000.0f;
    bool operator==(const Camera&) const = default;
};
struct ActiveCamera { // tag; at most one entity, enforced by World::apply
    bool operator==(const ActiveCamera&) const = default;
};
struct SunLight { // shines along -Z of its WorldTransform
    glm::vec3 color{1.0f};
    float intensity = 3.0f;
    float size = 0.00925f; // the angle that it covers in the sky: 0.53 degrees. The larger, the softer its shadows
    bool operator==(const SunLight&) const = default;
};
// How the light of a lamp gets weaker with the distance. ByRange: it ends at the range. Physical: with the square of the
// distance and without an end; at a fifth of the range, it is as strong as `intensity` says.
enum class Falloff : uint32_t { ByRange, Physical };
struct PointLight {
    glm::vec3 color{1.0f};
    float intensity = 1.0f;
    float range = 10.0f;
    bool important = false; // drawn before all others when there are more lights than the settings allow
    float size = 1.0f;      // its radius, in voxels. The larger, the softer its shadows
    Falloff falloff = Falloff::ByRange;
    bool operator==(const PointLight&) const = default;
};
enum class SkyKind : uint32_t { Simple, Image, Realistic };
inline constexpr const char* kSkyKindNames[]{"simple", "image", "realistic"};
struct Environment { // at most one entity ("Scene settings"), enforced by World::apply
    glm::vec3 skyTop{0.0f}, skyBottom{0.0f}; // of the simple sky
    float ambient = 0.2f;
    float visibility = 0.0f; // how far one can see through the haze, in voxels. 0: there is none
    glm::vec3 hazeColor{0.85f, 0.9f, 1.0f};
    float glare = 0.5f;      // how much more of the light goes on ahead than to the side: the haze is brighter towards a light
    float fogStrength = 0.0f; // near the ground, from 0 to 1
    float fogHeight = 10.0f; // up to there, in the world
    SkyKind sky = SkyKind::Simple;
    // All around the scene, or at night if the sky is realistic. Null: a sky with stars that comes with the program.
    Uuid skyImage;
    float skyBrightness = 1.0f;
    float skyRotation = 0.0f; // around the vertical axis
    // Of the realistic sky, see sky.h:
    float timeOfDay = 12.0f;  // in hours
    float sunHeight = 0.87f;  // above the horizon at noon
    float north = 0.0f;       // seen from above, clockwise from -Z
    float air = 0.2f;         // 0: clear. 1: full of dust
    bool operator==(const Environment&) const = default;
};

struct SpotLight { // shines along -Z of its WorldTransform
    glm::vec3 color{1.0f};
    float intensity = 1.0f;
    float range = 50.0f;
    float innerAngle = 0.349066f; // 20 degrees from the axis: up to here the light is even ...
    float outerAngle = 0.523599f; // ... and from 30 degrees on there is none
    bool important = false;
    float size = 1.0f;
    Falloff falloff = Falloff::ByRange;
    bool operator==(const SpotLight&) const = default;
};
struct Scripts { // run while the scene is played (design v3 4.2), in this order
    std::vector<ScriptUse> list;
    bool operator==(const Scripts&) const = default;
};
struct Collision { // of a group, for characters. Without it, a group is solid
    bool solid = true;
    bool operator==(const Collision&) const = default;
};
struct Character { // of a group: scripts make it walk and jump, and it bumps into things (design v3 7.2). In voxels
    float width = 6.0f, height = 18.0f; // of the upright box that it takes up, whatever its voxels look like
    float jumpHeight = 12.0f;
    float stepHeight = 1.0f; // it walks up steps that are not higher
    bool operator==(const Character&) const = default;
};
struct FollowCamera { // of a camera: during play it stays with an object, and the action "look" turns it (design v3 7.3)
    Uuid target;
    float distance = 40.0f; // in voxels. 0: through its eyes
    float height = 16.0f;   // of the point that it looks at, above the feet of the target
    float turnSpeed = 1.570796f;                          // per second at a normal movement of the mouse
    float lowestAngle = -1.396263f, highestAngle = 1.396263f; // of the view: 80 degrees down and up
    bool operator==(const FollowCamera&) const = default;
};

struct Wave { // of a Water
    float height = 0.0f;    // from its lowest to its highest point, in voxels. 0: there is none
    float length = 32.0f;   // from one to the next, in voxels
    float speed = 8.0f;     // in voxels per second
    float direction = 0.0f; // it goes there, seen from above: 0 is towards -z, 90 degrees towards +x
    bool operator==(const Wave&) const = default;
};
inline constexpr std::size_t kWaves = 4;
struct Water { // of an entity of the scene itself: a sea or a pool, blocky but not made of voxels (design v3 8)
    uint32_t width = 256, length = 256, depth = 32; // along x, along z, and down. Its position is the middle of its surface
    Uuid material; // null, or one that is gone: the Default material
    std::array<Wave, kWaves> waves{{{3.0f, 90.0f, 14.0f, 0.349066f}, {2.0f, 47.0f, 10.0f, 1.134464f}, {1.0f, 23.0f, 7.0f, 5.759587f}, {}}};
    // Smaller than a voxel: they only change how light is bent and mirrored.
    float rippleStrength = 0.0f; // 0: none, as in projects from before version 5
    float rippleSize = 16.0f;    // from one of the largest to the next, in voxels
    float rippleSpeed = 1.0f;
    bool operator==(const Water&) const = default;
};

enum class ParticleSource : uint32_t { Point, Box, Shore };
enum class ParticleContact : uint32_t { PassThrough, Stop, Disappear };
struct ParticleEmitter { // makes small coloured cubes during play: smoke, sparks, spray (design v3 9). In voxels and seconds
    ParticleSource source = ParticleSource::Point;
    glm::vec3 boxSize{20.0f}; // Box: they begin anywhere in it; the object is in the middle
    Uuid water;               // Shore: where waves meet the land. null: of all water
    bool emitting = true;
    float rate = 40.0f;     // per second. Shore: for each contact
    uint32_t burst = 0;     // that many at once when it begins
    float lifetime = 2.0f;
    float size = 1.0f;
    float speed = 40.0f;
    glm::vec3 direction{0.0f, 1.0f, 0.0f}; // as the object sees it
    float spread = 0.349066f; // up to this angle away from the direction
    float gravity = 1.0f;     // 1: they fall like everything else; 0: they do not; -1: they fall up
    glm::vec3 startColor{1.0f}, endColor{0.6f};
    ParticleContact contact = ParticleContact::PassThrough;
    bool operator==(const ParticleEmitter&) const = default;
};

struct CameraEffects { // on cameras: what an eye or a lens adds to the picture
    // The picture is this many times brighter. If it is automatic, after everything else.
    float exposure = 1.0f;
    bool automaticExposure = false;
    float exposureSpeed = 1.0f;
    float lowestExposure = 0.25f, highestExposure = 4.0f; // of the automatic one, so that a night stays dark
    float glow = 0.0f;      // how much light spreads around what is bright, 0 to 1
    float glowSize = 0.6f;  // how far, 0 to 1
    float blur = 0.0f;      // of what is nearer or farther than the focus, 0 to 1
    float focusDistance = 0.0f; // in voxels. 0: what is in the middle of the picture is sharp
    bool operator==(const CameraEffects&) const = default;
};
// What a new camera gets. Those of old projects have no such component, and look as they always did.
inline constexpr CameraEffects kNewCameraEffects{.automaticExposure = true, .glow = 0.25f};

// The component types that are saved, undoable and shown in the inspector.
using AnyComponent = std::variant<Name, Transform, Disabled, GroupRef, Camera, ActiveCamera, SunLight, PointLight, Environment,
                                  SpotLight, Scripts, Collision, Character, FollowCamera, Water, ParticleEmitter, CameraEffects>;

inline constexpr std::size_t kComponentTypeCount = std::variant_size_v<AnyComponent>;

// Index of T in AnyComponent, as used by the RemoveComponent command.
template <class T> constexpr std::size_t componentIndex() {
    return []<std::size_t... I>(std::index_sequence<I...>) {
        std::size_t index = kComponentTypeCount;
        ((std::is_same_v<T, std::variant_alternative_t<I, AnyComponent>> ? void(index = I) : void()), ...);
        return index;
    }(std::make_index_sequence<kComponentTypeCount>{});
}

// Calls f(std::type_identity<T>{}) for every component type, in AnyComponent order.
template <class F> constexpr void forEachComponentType(F&& f) {
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        (f(std::type_identity<std::variant_alternative_t<I, AnyComponent>>{}), ...);
    }(std::make_index_sequence<kComponentTypeCount>{});
}

// What a group is belongs to its contents, so linked copies and blueprints have it, too: a script on one of them runs
// on all (design v3 4.2). Only where the group stands, its name and whether it is shown are its own. The lights and
// cameras of older versions stay with the copy they were added to.
template <class T> constexpr bool kBelongsToContents = componentIndex<T>() >= componentIndex<SpotLight>();
constexpr bool belongsToContents(std::size_t type) {
    bool result = false;
    forEachComponentType([&]<class T>(std::type_identity<T>) { result |= componentIndex<T>() == type && kBelongsToContents<T>; });
    return result;
}

// Without voxels these mean nothing.
constexpr bool isOnlyForGroups(std::size_t type) { return type == componentIndex<Collision>() || type == componentIndex<Character>(); }
// Whether it makes sense to give this component to something that has, or does not have, the others.
constexpr bool isUseful(std::size_t type, bool isGroup, bool isCamera) {
    if (type == componentIndex<Water>()) return !isGroup && !isCamera;
    return (isGroup || !isOnlyForGroups(type)) && (isCamera || (type != componentIndex<FollowCamera>() && type != componentIndex<CameraEffects>()));
}

struct NotForCamera {}; // a tag of a play copy: rays from the camera pass through it, but it casts a shadow

struct ContentsOf { // derived: the group has the components of this definition
    Uuid definition;
    uint64_t structure = 0; // of the definition when they were brought up to date
};

} // namespace vx
