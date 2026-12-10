#include "app/scenes.h"

#include <cmath>
#include <stdexcept>

#include <glm/gtc/quaternion.hpp>

namespace vx::app {
namespace {

gpu::Material material(glm::vec3 albedo, float roughness, float metallic = 0.0f,
                       float opacity = 1.0f, float emission = 0.0f) {
    return gpu::Material{albedo, roughness, metallic, emission, opacity};
}

// Stable pseudo-random value in [0, 1) per cell.
float cellNoise(int x, int z) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xffffu) / 65536.0f;
}

glm::quat lookRotation(glm::vec3 forward) {
    // Entities look along -Z with +Y up.
    return glm::quatLookAtRH(glm::normalize(forward), glm::vec3(0.0f, 1.0f, 0.0f));
}

void apply(World& world, const Command& command) {
    const ApplyResult r = world.apply(command);
    if (!r.ok) throw std::runtime_error("scene setup: " + r.error);
}

void addCommonEntities(World& world, const std::string& prefix, glm::vec3 eye, glm::vec3 target,
                       glm::vec3 sunTravel, Environment env) {
    apply(world, CreateEntity{uuidFromName(prefix + "/settings"), {Name{"Scene settings"}, env}});
    apply(world, CreateEntity{uuidFromName(prefix + "/sun"),
                              {Name{"Sun"}, Transform{glm::vec3(0.0f), lookRotation(sunTravel), 1.0f},
                               SunLight{{1.0f, 0.95f, 0.85f}, 3.2f}}});
    apply(world, CreateEntity{uuidFromName(prefix + "/camera"),
                              {Name{"Camera"}, Transform{eye, lookRotation(target - eye), 1.0f},
                               Camera{0.9f, 2000.0f}, ActiveCamera{}}});
}

}  // namespace

void buildHouseScene(World& world) {
    // ---- the model: 128 x 32 x 128 cells; ground top surface at model y = 3 ----
    VoxelModel model = makeVoxelModel({128, 32, 128});
    model.materials = {
        material({0.16f, 0.42f, 0.10f}, 0.9f), material({0.22f, 0.52f, 0.12f}, 0.9f),
        material({0.30f, 0.58f, 0.16f}, 0.9f), material({0.12f, 0.34f, 0.09f}, 0.9f),
        material({0.38f, 0.62f, 0.20f}, 0.9f),
    };
    const MaterialId dirt = 5, wall = 6, roof = 7, metal = 8, water = 9;
    model.materials.push_back(material({0.36f, 0.24f, 0.14f}, 0.95f));        // dirt
    model.materials.push_back(material({0.90f, 0.86f, 0.76f}, 0.8f));         // wall
    model.materials.push_back(material({0.62f, 0.14f, 0.10f}, 0.6f));         // roof
    model.materials.push_back(material({0.80f, 0.82f, 0.86f}, 0.3f, 1.0f));   // brushed metal
    model.materials.push_back(material({0.10f, 0.42f, 0.80f}, 0.05f, 0.0f, 0.35f));  // water

    std::vector<VoxelEdit> edits;
    auto put = [&](int x, int y, int z, MaterialId m) {
        edits.push_back(VoxelEdit{static_cast<uint16_t>(x), static_cast<uint16_t>(y),
                                  static_cast<uint16_t>(z), m});
    };
    // Layout in model cells (x right, z toward the camera, y up). The world
    // origin sits at cell (64, 3, 64).
    constexpr int kHouseX0 = 48, kHouseX1 = 56, kHouseZ0 = 58, kHouseZ1 = 66;
    constexpr int kPoolX0 = 60, kPoolX1 = 69, kPoolZ0 = 57, kPoolZ1 = 67;
    constexpr float kSphereX = 77.5f, kSphereZ = 62.5f, kSphereR = 4.6f;
    constexpr int kGroundTop = 2;

    for (int z = 0; z < 128; ++z) {
        for (int x = 0; x < 128; ++x) {
            const bool pool = x >= kPoolX0 && x <= kPoolX1 && z >= kPoolZ0 && z <= kPoolZ1;
            put(x, 0, z, dirt);
            put(x, 1, z, pool ? water : dirt);
            put(x, kGroundTop, z, pool ? water : static_cast<MaterialId>(cellNoise(x, z) * 5.0f));
        }
    }
    // House: hollow walls 5 high, a door and windows.
    constexpr int kWallBase = kGroundTop + 1, kWallTop = kGroundTop + 5;
    for (int y = kWallBase; y <= kWallTop; ++y) {
        for (int z = kHouseZ0; z <= kHouseZ1; ++z) {
            for (int x = kHouseX0; x <= kHouseX1; ++x) {
                if (x != kHouseX0 && x != kHouseX1 && z != kHouseZ0 && z != kHouseZ1) continue;
                const int midX = (kHouseX0 + kHouseX1) / 2;
                const bool door = z == kHouseZ1 && x == midX && y <= kWallBase + 1;
                const bool window = y == kWallBase + 2 &&
                                    ((z == kHouseZ1 && (x == kHouseX0 + 2 || x == kHouseX1 - 2)) ||
                                     (x == kHouseX1 && (z == kHouseZ0 + 2 || z == kHouseZ1 - 2)));
                if (!door && !window) put(x, y, z, wall);
            }
        }
    }
    // Stepped gable roof along z, one cell of overhang.
    for (int k = 0;; ++k) {
        const int x0 = kHouseX0 - 1 + k, x1 = kHouseX1 + 1 - k;
        if (x0 > x1) break;
        for (int z = kHouseZ0 - 1; z <= kHouseZ1 + 1; ++z) {
            for (int x = x0; x <= x1; ++x) put(x, kWallTop + 1 + k, z, roof);
        }
    }
    // Metal "sphere" of unit cubes resting on the grass.
    const float cy = static_cast<float>(kGroundTop + 1) + kSphereR;
    const int r = static_cast<int>(std::ceil(kSphereR)) + 1;
    for (int y = kGroundTop + 1; y <= static_cast<int>(cy) + r; ++y) {
        for (int z = static_cast<int>(kSphereZ) - r; z <= static_cast<int>(kSphereZ) + r; ++z) {
            for (int x = static_cast<int>(kSphereX) - r; x <= static_cast<int>(kSphereX) + r; ++x) {
                const glm::vec3 d = glm::vec3(x, y, z) + 0.5f - glm::vec3(kSphereX, cy, kSphereZ);
                if (glm::dot(d, d) <= kSphereR * kSphereR) put(x, y, z, metal);
            }
        }
    }
    if (auto error = validateEdits(model, edits); !error.empty()) {
        throw std::runtime_error("house scene: " + error);
    }
    applySetVoxels(model, edits);

    const Uuid modelId = uuidFromName("house/model");
    world.assets().create(std::move(model), AssetInfo{modelId, "Island", {}, false});

    Environment env;
    env.skyTop = {0.0f, 0.0f, 0.0f};
    env.skyBottom = {0.40f, 0.65f, 1.00f};
    env.ambient = 1.0f;
    addCommonEntities(world, "house", {20.0f, 13.0f, 26.0f}, {-1.0f, 3.0f, -1.0f},
                      {-0.45f, -0.70f, -0.55f}, env);
    apply(world, CreateEntity{uuidFromName("house/island"),
                              {Name{"Island"}, Transform{{-64.0f, -3.0f, -64.0f}}, VoxelModelRef{modelId}}});
}

void buildCubeScene(World& world) {
    VoxelModel model = makeVoxelModel({8, 8, 8});
    model.materials = {material({0.80f, 0.18f, 0.12f}, 0.35f)};
    applySetVoxels(model, std::vector<VoxelEdit>{{0, 0, 0, 0}});
    const Uuid modelId = uuidFromName("cube/model");
    world.assets().create(std::move(model), AssetInfo{modelId, "Cube", {}, false});

    Environment env;
    env.skyTop = {0.0f, 0.0f, 0.0f};
    env.skyBottom = {0.40f, 0.65f, 1.00f};
    env.ambient = 1.0f;
    addCommonEntities(world, "cube", {2.2f, 1.4f, 2.8f}, {0.5f, 0.5f, 0.5f},
                      {-0.45f, -0.70f, -0.55f}, env);
    apply(world, CreateEntity{uuidFromName("cube/cube"),
                              {Name{"Cube"}, Transform{}, VoxelModelRef{modelId}}});
}

bool buildScene(const std::string& name, World& world) {
    if (name == "house") {
        buildHouseScene(world);
    } else if (name == "cube") {
        buildCubeScene(world);
    } else {
        return false;
    }
    return true;
}

}  // namespace vx::app
