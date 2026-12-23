// The component set (design 5.1). Components are plain data: no behaviour, no pointers; references to
// other entities and assets are Uuids. Adding a component = struct here + visit() and componentName()
// in reflect.h + an entry in AnyComponent.
#pragma once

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

// ---- identity and hierarchy (every entity has PersistentId + Name) ------------------------------
struct PersistentId {
    Uuid value;
};
struct Name {
    std::string value;
    bool operator==(const Name&) const = default;
};
struct Hierarchy {
    Uuid parent{}; // zero = root
    uint32_t order = 0;
    bool operator==(const Hierarchy&) const = default;
};

// ---- spatial ------------------------------------------------------------------------------------
struct Transform { // local, relative to the parent; positions are in voxels (design v2 4.4)
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f}; // voxels ignore it: they always lie on the world's grid
    bool operator==(const Transform&) const = default;
};
struct WorldTransform { // derived in phase 6; never saved, never undone
    glm::mat4 worldFromLocal{1.0f};
};
struct Disabled { // tag: this entity and everything below it is not shown
    bool operator==(const Disabled&) const = default;
};
struct Hidden {}; // derived in phase 6: the entity or one of its ancestors is Disabled

// ---- content ------------------------------------------------------------------------------------
struct VoxelModelRef { // makes the entity a group of voxels; linked copies share a model
    Uuid model; // asset by persistent id; resolved to a handle at extract
    bool operator==(const VoxelModelRef&) const = default;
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
    bool operator==(const SunLight&) const = default;
};
struct PointLight {
    glm::vec3 color{1.0f};
    float intensity = 1.0f;
    float range = 10.0f;
    bool operator==(const PointLight&) const = default;
};
struct Environment { // at most one entity ("Scene settings"), enforced by World::apply
    glm::vec3 skyTop{0.0f}, skyBottom{0.0f};
    float ambient = 0.2f;
    bool operator==(const Environment&) const = default;
};

// The component types that are saved, undoable and shown in the inspector.
using AnyComponent = std::variant<Name, Hierarchy, Transform, Disabled, VoxelModelRef, Camera, ActiveCamera,
                                  SunLight, PointLight, Environment>;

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

} // namespace vx
