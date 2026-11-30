#pragma once
#include <cstdint>
#include <vector>

#include "vrt/scene_view.h"

namespace vrt {

// Host-side voxel scene. P1 owns scene generation and the on-disc scene format;
// this is the initial procedural demo scene.
struct Scene {
    int dimX = 0;
    int dimY = 0;
    int dimZ = 0;
    std::vector<uint8_t> cells;  // x + dimX*(y + dimY*z)
    Vec3 palette[8]{};
    Vec3 sunDirection{};
    Vec3 sunColor{};
    Vec3 skyTop{};
    Vec3 skyBottom{};
    float ambient = 0.2f;
    uint32_t maxSteps = 512;

    uint8_t at(int x, int y, int z) const {
        return cells[static_cast<size_t>(x) + static_cast<size_t>(dimX) *
                          (static_cast<size_t>(y) + static_cast<size_t>(dimY) * static_cast<size_t>(z))];
    }
    void set(int x, int y, int z, uint8_t material) {
        cells[static_cast<size_t>(x) + static_cast<size_t>(dimX) *
                          (static_cast<size_t>(y) + static_cast<size_t>(dimY) * static_cast<size_t>(z))] = material;
    }

    SceneView view() const {
        SceneView v;
        v.cells = cells.data();
        v.dimX = dimX;
        v.dimY = dimY;
        v.dimZ = dimZ;
        for (int i = 0; i < 8; ++i) v.palette[i] = palette[i];
        v.sunDirection = sunDirection;
        v.sunColor = sunColor;
        v.skyTop = skyTop;
        v.skyBottom = skyBottom;
        v.ambient = ambient;
        v.maxSteps = maxSteps;
        return v;
    }
};

// Deterministic demo scene: ground slab, sphere, pillar. Same on every machine.
Scene makeDemoScene();

}  // namespace vrt
