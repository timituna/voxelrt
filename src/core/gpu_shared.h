// CPU <-> GPU shared layouts (design 5.6). Included by both C++ and GLSL; every block that uses these
// structs is layout(scalar), so vec3 packs like glm::vec3. Changes need two approvals (design 11.3).
#ifndef VX_GPU_SHARED_H
#define VX_GPU_SHARED_H

#ifdef __cplusplus
  #include <cstdint>
  #include <glm/glm.hpp>
  namespace vx::gpu {
  using vec2 = glm::vec2; using vec3 = glm::vec3; using vec4 = glm::vec4;
  using uvec2 = glm::uvec2; using uvec3 = glm::uvec3; using mat4 = glm::mat4; using uint = std::uint32_t;
  #define VX_CONST inline constexpr
#else
  #define VX_CONST const
#endif

VX_CONST uint kPaletteSize    = 256u;  // slots per model; slot 0 is air
VX_CONST uint kMaxMaterials   = 1024u; // per project
VX_CONST uint kEditChunk      = 32u;   // edge of a dirty-tracking / upload / allocation chunk, in cells
VX_CONST uint kBrick          = 8u;    // edge of a coarse occupancy brick, in cells
VX_CONST uint kMaxPointLights = 4u;
VX_CONST uint kMaxModels      = 32u;   // visible instances, and models on the GPU
VX_CONST uint kLocalSize      = 8u;
VX_CONST uint kNoPick         = 0xFFFFFFFFu;

// All lengths are in voxels (design v2 4.4).
struct Material {                      // 32 B, the same fields as MaterialAsset
    vec3  albedo;       float roughness;
    float metallic;     float emission;
    float transmission; float tintDistance;
};
struct PointLight { vec3 position; float intensity; vec3 color; float range; };        // 32 B

struct Scene {                         // uniform buffer
    vec3 sunDirection; float sunIntensity;      // direction the light travels in (-Z of the entity)
    vec3 sunColor;     uint  pointLightCount;
    vec3 skyTop;       float ambient;
    vec3 skyBottom;    uint  maxSteps;
    uint modelCount;   uint  maxTransparentSurfaces; uint _r0; uint _r1;
};

struct ModelInstance {                 // storage buffer, one per visible entity with a model; 160 B
    mat4  localFromWorld;              // ray -> cells; the origin is the corner of cell (0,0,0)
    mat4  worldFromLocal;              // translation only, so far
    uvec3 dims;        uint imageIndex;         // into voxelCells[] and voxelOccupancy[]
    uint  paletteOffset; uint _r0; uint _r1; uint _r2;
};

struct PickResult {                    // what the ray through the cursor pixel hit first
    uvec3 voxel; uint face;            // face = 2 * axis + (1 if the normal points up the axis)
    uint  instance; uint hit;
};

struct Frame {                         // push constants, 96 B
    vec3 camPos;     float tanHalfFovY;
    vec3 camRight;   float aspect;
    vec3 camUp;      uint  frameIndex;
    vec3 camForward; uint  sampleIndex;
    vec2 jitter;     uint  resetAccum;  float maxDistance;
    uvec2 cursor;    uint  pickSlot;    uint _r0;       // cursor.x = kNoPick: nobody asks
};

#ifdef __cplusplus
  static_assert(sizeof(Material) == 32 && sizeof(PointLight) == 32);
  static_assert(sizeof(Scene) == 80);
  static_assert(sizeof(ModelInstance) == 160 && sizeof(PickResult) == 24);
  static_assert(sizeof(Frame) == 96);
  static_assert(kEditChunk % kBrick == 0);
  }  // namespace vx::gpu
#endif
#endif
