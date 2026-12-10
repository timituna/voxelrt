#pragma once
#include <cstdint>
#include <string>
#include <variant>

#include <entt/entity/entity.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "core/uuid.h"

// Entities and components (design §5.1). Components are plain data: no
// behaviour, no virtuals, references by Uuid, never by pointer.
namespace vx {

using Entity = entt::entity;  // runtime only; never saved, never in commands

// ---- identity and hierarchy (every entity has PersistentId + Name) -------------------
struct PersistentId {
    Uuid value;
    friend bool operator==(const PersistentId&, const PersistentId&) = default;
};
struct Name {
    std::string value;
    friend bool operator==(const Name&, const Name&) = default;
};
struct Hierarchy {
    Uuid parent{};  // zero = root
    uint32_t order = 0;
    friend bool operator==(const Hierarchy&, const Hierarchy&) = default;
};

// ---- spatial ---------------------------------------------------------------------------
struct Transform {  // local
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    float scale = 1.0f;
    friend bool operator==(const Transform&, const Transform&) = default;
};
struct WorldTransform {  // derived (phase 6); never saved
    glm::mat4 worldFromLocal{1.0f};
};
struct Disabled {  // tag: excluded from extract
    friend bool operator==(const Disabled&, const Disabled&) = default;
};

// ---- content ---------------------------------------------------------------------------
struct VoxelModelRef {  // asset by persistent id; resolved to a handle at extract
    Uuid model;
    friend bool operator==(const VoxelModelRef&, const VoxelModelRef&) = default;
};
struct Camera {  // looks along -Z of its WorldTransform, +Y up
    float fovY = 1.0472f;
    float maxDistance = 2000.0f;
    friend bool operator==(const Camera&, const Camera&) = default;
};
struct ActiveCamera {  // tag; exactly one entity
    friend bool operator==(const ActiveCamera&, const ActiveCamera&) = default;
};
struct SunLight {  // light travels along -Z of the WorldTransform
    glm::vec3 color{1.0f};
    float intensity = 3.0f;
    friend bool operator==(const SunLight&, const SunLight&) = default;
};
struct PointLight {
    glm::vec3 color{1.0f};
    float intensity = 1.0f;
    float range = 10.0f;
    friend bool operator==(const PointLight&, const PointLight&) = default;
};
struct Environment {  // one "Scene settings" entity
    glm::vec3 skyTop{0.0f};                    // zenith
    glm::vec3 skyBottom{0.40f, 0.65f, 1.00f};  // horizon
    float ambient = 0.2f;
    uint32_t maxSteps = 512;
    friend bool operator==(const Environment&, const Environment&) = default;
};

// The component types that are saved, undoable and shown in the inspector.
using AnyComponent = std::variant<Name, Hierarchy, Transform, Disabled, VoxelModelRef, Camera,
                                  ActiveCamera, SunLight, PointLight, Environment>;

}  // namespace vx
