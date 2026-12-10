// CPU <-> GPU shared layouts (design §5.6). Included by C++ and by GLSL; every
// buffer and push-constant block is layout(scalar), so vec3 packs like glm and
// the static_asserts below turn layout mismatches into compile errors.
//
// Deviations from the design (ADR-0025, ADR-0026): voxels are stored as an
// occupancy bitfield plus a position -> material table instead of one palette
// index per cell, so ModelInstance carries buffer offsets instead of a palette;
// Material gains `opacity`.
#ifndef VX_GPU_SHARED_H
#define VX_GPU_SHARED_H

#ifdef __cplusplus
#include <cstdint>
#include <glm/glm.hpp>
namespace vx::gpu {
using vec2 = glm::vec2;
using vec3 = glm::vec3;
using vec4 = glm::vec4;
using uvec3 = glm::uvec3;
using mat4 = glm::mat4;
using uint = std::uint32_t;
#define VX_CONST inline constexpr
#else
#define VX_CONST const
#endif

VX_CONST uint kBrick = 8u;           // coarse occupancy: one counter per 8^3 cells
VX_CONST uint kMaxPointLights = 4u;
VX_CONST uint kMaxModels = 32u;      // v2 G6
VX_CONST uint kLocalSize = 8u;       // trace.comp is 8x8
VX_CONST uint kMaxModelAxis = 1024u; // positions pack into 10 bits per axis
VX_CONST uint kNoMaterial = 0xffffffffu;
VX_CONST uint kEmptyKey = 0xffffffffu;

// One material model for every cube; looks are parameter values.
struct Material {
    vec3 albedo;      // linear RGB, 0..1
    float roughness;  // 0 = mirror, 1 = matte
    float metallic;   // 0 = dielectric, 1 = metal
    float emission;   // emitted radiance = albedo * emission
    float opacity;    // 1 = solid, 0 = clear; light through it is tinted by albedo
};  // 28 B

struct PointLight {
    vec3 position;
    float intensity;
    vec3 color;
    float range;
};  // 32 B

struct Scene {  // uniform buffer
    vec3 sunDirection;  // unit vector from a surface toward the sun
    float sunIntensity;
    vec3 sunColor;
    uint pointLightCount;
    vec3 skyTop;  // zenith
    float ambient;
    vec3 skyBottom;  // horizon
    uint maxSteps;
    uint modelCount;
    uint flags;  // reserved
    float aoRadius;
    uint _r1;
};  // 80 B

struct ModelInstance {  // storage buffer, one per visible model (v1: exactly 1)
    mat4 localFromWorld;  // world -> cell coordinates (includes 1 / cellSize)
    mat4 worldFromLocal;  // cell coordinates -> world
    uvec3 dims;           // cells per axis, multiple of kBrick
    float cellSize;
    uvec3 brickDims;  // dims / kBrick
    uint entityIndex;
    uint occupancyOffset;  // first uint of this model in the occupancy buffer
    uint brickOffset;      // first counter of this model in the brick buffer
    uint tableOffset;      // first slot of this model in the key/material tables
    uint tableMask;        // table capacity - 1 (power of two)
    uint materialOffset;   // first entry of this model in the material buffer
    uint materialCount;
    uint _r0;
    uint _r1;
};  // 192 B

struct Frame {  // push constants, 80 B
    vec3 camPos;
    float tanHalfFovY;
    vec3 camRight;
    float aspect;
    vec3 camUp;
    uint frameIndex;
    vec3 camForward;
    uint sampleIndex;
    vec2 jitter;
    uint resetAccum;
    float maxDistance;
};

#ifdef __cplusplus
static_assert(sizeof(Material) == 28);
static_assert(sizeof(PointLight) == 32);
static_assert(sizeof(Scene) == 80);
static_assert(sizeof(ModelInstance) == 192);
static_assert(sizeof(Frame) == 80);
}  // namespace vx::gpu
#undef VX_CONST
#endif
#endif
