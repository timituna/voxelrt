#pragma once
#include <cstdint>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <variant>
#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace vx {

using Entity = entt::entity;

struct Uuid {
    uint64_t hi = 0;
    uint64_t lo = 0;

    bool isZero() const noexcept { return hi == 0 && lo == 0; }
    bool operator==(const Uuid&) const noexcept = default;

    static Uuid generate() {
        static thread_local std::mt19937_64 rng{std::random_device{}()};
        Uuid id{rng(), rng()};
        if (id.isZero()) id.lo = 1;
        return id;
    }

    std::string toHex() const {
        char buf[33]{};
        std::snprintf(buf, sizeof(buf), "%016llx%016llx",
                      static_cast<unsigned long long>(hi),
                      static_cast<unsigned long long>(lo));
        return std::string(buf, 32);
    }
};

struct UuidHash {
    std::size_t operator()(const Uuid& u) const noexcept {
        return std::hash<uint64_t>{}(u.hi) ^ (std::hash<uint64_t>{}(u.lo) << 1);
    }
};

// Identity & hierarchy
struct PersistentId   { Uuid value; };
struct Name           { std::string value; };
struct Hierarchy      { Uuid parent{}; uint32_t order = 0; };

// Spatial
struct Transform {
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    float     scale = 1.0f;
};
struct WorldTransform { glm::mat4 worldFromLocal{1.0f}; }; // Derived in Phase 6; never saved
struct Disabled       {};                                    // Tag

// Content
struct VoxelModelRef  { Uuid model; };
struct Camera         { float fovY = 1.0472f; float maxDistance = 2000.0f; };
struct ActiveCamera   {};                                    // Tag: exactly one active camera
struct SunLight       { glm::vec3 color{1.0f}; float intensity = 3.0f; };
struct PointLight     { glm::vec3 color{1.0f}; float intensity = 1.0f; float range = 10.0f; };
struct Environment {
    glm::vec3 skyTop{0.25f, 0.45f, 0.85f};
    glm::vec3 skyBottom{0.75f, 0.82f, 0.92f};
    float     ambient  = 0.2f;
    uint32_t  maxSteps = 512;
};

using AnyComponent = std::variant<
    Name, Hierarchy, Transform, Disabled, VoxelModelRef,
    Camera, ActiveCamera, SunLight, PointLight, Environment
>;

} // namespace vx