#ifndef VX_GPU_SHARED_H
#define VX_GPU_SHARED_H

#ifdef __cplusplus
  #include <cstdint>
  #include <glm/glm.hpp>
  namespace vx::gpu {
  using vec2  = glm::vec2;
  using vec3  = glm::vec3;
  using vec4  = glm::vec4;
  using uvec3 = glm::uvec3;
  using mat4  = glm::mat4;
  using uint  = std::uint32_t;
  #define VX_CONST inline constexpr
#else
  #define VX_CONST const
#endif

VX_CONST uint kMaterialCount  = 16u;
VX_CONST uint kEditChunk      = 32u;
VX_CONST uint kBrick          = 8u;
VX_CONST uint kMaxPointLights = 4u;
VX_CONST uint kMaxModels      = 32u;
VX_CONST uint kLocalSize      = 8u;

struct Material {
    vec3  albedo;
    float roughness;
    float metallic;
    float emission;
}; // 24 B

struct PointLight {
    vec3  position;
    float intensity;
    vec3  color;
    float range;
}; // 32 B

struct Scene {
    vec3  sunDirection;
    float sunIntensity;
    vec3  sunColor;
    uint  pointLightCount;
    vec3  skyTop;
    float ambient;
    vec3  skyBottom;
    uint  maxSteps;
    uint  modelCount;
    uint  flags;
    uint  _r0;
    uint  _r1;
};

struct ModelInstance {
    mat4     localFromWorld;
    mat4     worldFromLocal;
    uvec3    dims;
    float    cellSize;
    uvec3    atlasOffset;
    uint     entityIndex;
    Material palette[kMaterialCount];
};

struct Frame {
    vec3  camPos;
    float tanHalfFovY;
    vec3  camRight;
    float aspect;
    vec3  camUp;
    uint  frameIndex;
    vec3  camForward;
    uint  sampleIndex;
    vec2  jitter;
    uint  resetAccum;
    float maxDistance;
}; // 80 B

#ifdef __cplusplus
  static_assert(sizeof(Material) == 24);
  static_assert(sizeof(PointLight) == 32);
  static_assert(sizeof(Frame) == 80);
  } // namespace vx::gpu
#endif

#endif // VX_GPU_SHARED_H