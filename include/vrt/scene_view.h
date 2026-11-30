#pragma once
#include <cstdint>

#include "vrt/math.h"

// Trivially copyable scene description, safe to pass to a CUDA kernel by value.
// Host-side Scene (include/vrt/scene.h) owns storage; renders only see SceneView.
namespace vrt {

struct SceneView {
    const uint8_t* cells = nullptr;  // x + dimX*(y + dimY*z), 0 = empty, 1..7 = material
    int dimX = 0;
    int dimY = 0;
    int dimZ = 0;
    Vec3 palette[8]{};
    Vec3 sunDirection{0.0f, -1.0f, 0.0f};  // direction light travels; shade uses -sunDirection
    Vec3 sunColor{1.0f, 1.0f, 1.0f};
    Vec3 skyTop{0.2f, 0.35f, 0.7f};
    Vec3 skyBottom{0.7f, 0.8f, 0.95f};
    float ambient = 0.2f;
    uint32_t maxSteps = 512;
};

}  // namespace vrt
