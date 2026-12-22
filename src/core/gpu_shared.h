// CPU <-> GPU shared layouts (design 5.6). Included by both C++ and GLSL; every block that uses these
// structs is layout(scalar), so vec3 packs like glm::vec3. Changes need two approvals (design 11.3).
#ifndef VX_GPU_SHARED_H
#define VX_GPU_SHARED_H

#ifdef __cplusplus
  #include <cstdint>
  #include <glm/glm.hpp>
  namespace vx::gpu {
  using vec2 = glm::vec2; using vec3 = glm::vec3; using vec4 = glm::vec4;
  using uvec3 = glm::uvec3; using mat4 = glm::mat4; using uint = std::uint32_t;
  #define VX_CONST inline constexpr
#else
  #define VX_CONST const
#endif

VX_CONST uint kMaterialCount  = 16u;
VX_CONST uint kEditChunk      = 32u;   // edge of a dirty-tracking / upload chunk, in cells
VX_CONST uint kBrick          = 8u;    // edge of a coarse occupancy brick, in cells
VX_CONST uint kMaxPointLights = 4u;
VX_CONST uint kMaxModels      = 32u;   // buffer capacity; v1 fills one element (v2 G6)
VX_CONST uint kLocalSize      = 8u;

struct Material   { vec3 albedo; float roughness; float metallic; float emission; };   // 24 B
struct PointLight { vec3 position; float intensity; vec3 color; float range; };        // 32 B

struct Scene {                         // uniform buffer
    vec3 sunDirection; float sunIntensity;      // direction the light travels in (-Z of the entity)
    vec3 sunColor;     uint  pointLightCount;
    vec3 skyTop;       float ambient;
    vec3 skyBottom;    uint  maxSteps;
    uint modelCount;   uint  flags;  uint _r0; uint _r1;
};

struct ModelInstance {                 // storage buffer, one per visible model (v1: exactly 1)
    mat4  localFromWorld;              // ray -> model space, origin at the corner of cell (0,0,0)
    mat4  worldFromLocal;              // hit normal/position -> world
    uvec3 dims;        float cellSize;
    uvec3 atlasOffset; uint  entityIndex;       // v2: placement in the voxel atlas; pick id
    Material palette[kMaterialCount];
};

struct Frame {                         // push constants, 80 B
    vec3 camPos;     float tanHalfFovY;
    vec3 camRight;   float aspect;
    vec3 camUp;      uint  frameIndex;
    vec3 camForward; uint  sampleIndex;
    vec2 jitter;     uint  resetAccum;  float maxDistance;
};

#ifdef __cplusplus
  static_assert(sizeof(Material) == 24 && sizeof(PointLight) == 32);
  static_assert(sizeof(Scene) == 80);
  static_assert(sizeof(ModelInstance) == 2 * 64 + 2 * 16 + kMaterialCount * sizeof(Material));
  static_assert(sizeof(Frame) == 80);
  static_assert(kEditChunk % kBrick == 0);
  }  // namespace vx::gpu
#endif
#endif
