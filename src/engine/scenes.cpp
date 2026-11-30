#include "engine/scenes.h"

#include <cmath>
#include <cstdint>

namespace vxe {

bool materialPreset(const std::string& name, Material& out) {
    if (name == "matte") {
        out = Material::matte({0.75f, 0.74f, 0.70f});
    } else if (name == "plastic") {
        out = Material::plastic({0.80f, 0.18f, 0.12f});
    } else if (name == "metal") {
        out = Material::metal({0.91f, 0.92f, 0.92f}, 0.25f);
    } else if (name == "gold") {
        out = Material::metal({1.00f, 0.77f, 0.34f}, 0.18f);
    } else if (name == "copper") {
        out = Material::metal({0.95f, 0.64f, 0.54f}, 0.35f);
    } else if (name == "mirror") {
        out = Material::metal({0.97f, 0.97f, 0.97f}, 0.0f);
    } else if (name == "water") {
        out = Material::transparent({0.10f, 0.42f, 0.80f}, 0.35f, 0.04f);
        out.specular = 0.25f;
    } else if (name == "glass") {
        out = Material::transparent({0.92f, 0.96f, 1.00f}, 0.12f, 0.02f);
    } else if (name == "emissive") {
        out = Material::emissive({1.0f, 0.4f, 0.1f}, 1.2f);
    } else {
        return false;
    }
    return true;
}

World makeFirstCubeWorld(const Material& material) {
    World world;
    const MaterialId id = world.addMaterial(material);
    world.addCube(IVec3{0, 0, 0}, id);
    return world;
}

namespace {

// Stable pseudo-random value in [0, 1) for a cell, so the scene is identical
// on every machine and every run.
float cellNoise(int x, int z) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xffffu) / 65536.0f;
}

bool inRange(int v, int lo, int hi) { return v >= lo && v <= hi; }

}  // namespace

World makeHouseWorld() {
    World world;

    Environment env;
    env.skyHorizon = {0.40f, 0.65f, 1.00f};  // sky blue at the horizon ...
    env.skyZenith = {0.0f, 0.0f, 0.0f};      // ... fading to black overhead
    env.skyExponent = 0.8f;
    env.ground = {0.16f, 0.24f, 0.32f};  // distant haze past the edge of the ground
    env.groundGrid = false;
    env.sunDirection = {-0.45f, -0.70f, -0.55f};
    env.sunColor = {3.2f, 3.0f, 2.7f};
    world.setEnvironment(env);

    // ---- materials -------------------------------------------------------------
    const Material greens[] = {
        Material::matte({0.16f, 0.42f, 0.10f}), Material::matte({0.22f, 0.52f, 0.12f}),
        Material::matte({0.30f, 0.58f, 0.16f}), Material::matte({0.12f, 0.34f, 0.09f}),
        Material::matte({0.38f, 0.62f, 0.20f}),
    };
    MaterialId grass[5];
    for (int i = 0; i < 5; ++i) grass[i] = world.addMaterial(greens[i]);
    const MaterialId dirt = world.addMaterial(Material::matte({0.36f, 0.24f, 0.14f}));
    const MaterialId wall = world.addMaterial(Material::matte({0.90f, 0.86f, 0.76f}));
    const MaterialId roof = world.addMaterial(Material::plastic({0.62f, 0.14f, 0.10f}, 0.6f));
    const MaterialId chrome = world.addMaterial(Material::metal({0.66f, 0.68f, 0.72f}, 0.45f));
    Material waterMaterial;
    materialPreset("water", waterMaterial);  // semi-transparent blue, F0 = 0.02 like real water
    const MaterialId water = world.addMaterial(waterMaterial);

    // ---- layout (x right, z toward the camera, y up) -----------------------------
    // The ground fills the whole world so its edge stays far away.
    const int kGroundMin = world.bounds().min.x;
    const int kGroundMax = world.bounds().min.x + world.bounds().size.x - 1;
    // House footprint and pool, along x: house | pool | sphere.
    constexpr int kHouseX0 = -16, kHouseX1 = -8, kHouseZ0 = -6, kHouseZ1 = 2;
    constexpr int kPoolX0 = -4, kPoolX1 = 5, kPoolZ0 = -7, kPoolZ1 = 3;
    constexpr float kSphereX = 13.5f, kSphereZ = -1.5f, kSphereR = 4.6f;

    // Ground: three layers, grass on top, dirt below. The pool is dug two
    // layers deep and filled with water, so its floor is dirt.
    for (int z = kGroundMin; z <= kGroundMax; ++z) {
        for (int x = kGroundMin; x <= kGroundMax; ++x) {
            const bool pool = inRange(x, kPoolX0, kPoolX1) && inRange(z, kPoolZ0, kPoolZ1);
            world.addCube({x, -2, z}, dirt);
            world.addCube({x, -1, z}, pool ? water : dirt);
            const int shade = static_cast<int>(cellNoise(x, z) * 5.0f);
            world.addCube({x, 0, z}, pool ? water : grass[shade]);
        }
    }

    // House: hollow walls 5 high with a door and two windows on the front.
    constexpr int kWallTop = 5;
    for (int y = 1; y <= kWallTop; ++y) {
        for (int z = kHouseZ0; z <= kHouseZ1; ++z) {
            for (int x = kHouseX0; x <= kHouseX1; ++x) {
                const bool edge = x == kHouseX0 || x == kHouseX1 || z == kHouseZ0 || z == kHouseZ1;
                if (!edge) continue;
                const int midX = (kHouseX0 + kHouseX1) / 2;
                const bool door = z == kHouseZ1 && x == midX && y <= 2;
                const bool window = z == kHouseZ1 && (x == kHouseX0 + 2 || x == kHouseX1 - 2) &&
                                    y == 3;
                const bool sideWindow = x == kHouseX1 && (z == kHouseZ0 + 2 || z == kHouseZ1 - 2) &&
                                        y == 3;
                if (door || window || sideWindow) continue;
                world.addCube({x, y, z}, wall);
            }
        }
    }
    // Stepped gable roof running along z, one cube of overhang on every side.
    for (int k = 0;; ++k) {
        const int x0 = kHouseX0 - 1 + k;
        const int x1 = kHouseX1 + 1 - k;
        if (x0 > x1) break;
        for (int z = kHouseZ0 - 1; z <= kHouseZ1 + 1; ++z) {
            for (int x = x0; x <= x1; ++x) world.addCube({x, kWallTop + 1 + k, z}, roof);
        }
    }

    // Metallic "sphere": every cell whose center lies inside the radius,
    // resting on the grass (lowest cubes at y = 1).
    const float cy = 1.0f + kSphereR;
    const int r = static_cast<int>(std::ceil(kSphereR));
    for (int y = 1; y <= static_cast<int>(cy) + r; ++y) {
        for (int z = static_cast<int>(kSphereZ) - r - 1; z <= static_cast<int>(kSphereZ) + r + 1;
             ++z) {
            for (int x = static_cast<int>(kSphereX) - r - 1;
                 x <= static_cast<int>(kSphereX) + r + 1; ++x) {
                const float dx = static_cast<float>(x) + 0.5f - kSphereX;
                const float dy = static_cast<float>(y) + 0.5f - cy;
                const float dz = static_cast<float>(z) + 0.5f - kSphereZ;
                if (dx * dx + dy * dy + dz * dz <= kSphereR * kSphereR) {
                    world.addCube({x, y, z}, chrome);
                }
            }
        }
    }
    return world;
}

}  // namespace vxe
