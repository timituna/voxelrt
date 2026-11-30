#include "vrt/scene.h"

#include <cmath>

namespace vrt {
namespace {

float sphereDistance(Vec3 p, Vec3 center, float radius) { return length(p - center) - radius; }

}  // namespace

// Deterministic demo scene, identical on every machine. No randomness, no I/O.
Scene makeDemoScene() {
    Scene s;
    s.dimX = 64;
    s.dimY = 64;
    s.dimZ = 64;
    s.cells.assign(static_cast<size_t>(s.dimX) * s.dimY * s.dimZ, 0);

    s.palette[1] = {0.30f, 0.38f, 0.20f};  // ground
    s.palette[2] = {0.86f, 0.34f, 0.14f};  // sphere
    s.palette[3] = {0.18f, 0.36f, 0.80f};  // pillar
    s.palette[4] = {0.82f, 0.78f, 0.48f};  // accent block

    s.sunDirection = normalize(Vec3{0.55f, -0.62f, -0.45f});
    s.sunColor = {1.95f, 1.86f, 1.64f};
    s.skyTop = {0.08f, 0.18f, 0.52f};
    s.skyBottom = {0.48f, 0.60f, 0.78f};
    s.ambient = 0.19f;
    s.maxSteps = 512;

    for (int z = 0; z < s.dimZ; ++z) {
        for (int x = 0; x < s.dimX; ++x) {
            for (int y = 0; y < 6; ++y) s.set(x, y, z, 1);
        }
    }

    const Vec3 center{32.0f, 22.0f, 32.0f};
    constexpr float kRadius = 15.5f;
    for (int z = 0; z < s.dimZ; ++z) {
        for (int y = 0; y < s.dimY; ++y) {
            for (int x = 0; x < s.dimX; ++x) {
                const Vec3 p{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f,
                             static_cast<float>(z) + 0.5f};
                if (sphereDistance(p, center, kRadius) <= 0.0f) s.set(x, y, z, 2);
            }
        }
    }

    for (int z = 20; z < 28; ++z) {
        for (int y = 6; y < 34; ++y) {
            for (int x = 44; x < 52; ++x) s.set(x, y, z, 3);
        }
    }
    for (int z = 42; z < 48; ++z) {
        for (int y = 6; y < 14; ++y) {
            for (int x = 14; x < 20; ++x) s.set(x, y, z, 4);
        }
    }
    return s;
}

}  // namespace vrt
