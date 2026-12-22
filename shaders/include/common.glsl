// Bindings (design 6.7) and the types every other include uses.
#ifndef VX_COMMON_GLSL
#define VX_COMMON_GLSL

#include "gpu_shared.h"

layout(set = 0, binding = 0, rgba8) uniform writeonly image2D sceneImage;
layout(set = 0, binding = 1, rgba32f) uniform image2D accumImage;
layout(set = 0, binding = 2) uniform usampler3D voxelCells[kMaxModels];       // one pair of images per
layout(set = 0, binding = 3) uniform usampler3D voxelOccupancy[kMaxModels];   // model (ADR-0028)
layout(set = 0, binding = 4, scalar) uniform SceneBlock { Scene scene; };
layout(set = 0, binding = 5, scalar) readonly buffer PointLightBlock { PointLight pointLights[kMaxPointLights]; };
layout(set = 0, binding = 6, scalar) readonly buffer ModelBlock { ModelInstance models[kMaxModels]; };
layout(set = 0, binding = 7, scalar) readonly buffer PaletteBlock { uint palettes[kMaxModels * kPaletteSize]; };
layout(set = 0, binding = 8, scalar) readonly buffer MaterialBlock { Material materials[kMaxMaterials]; };
layout(set = 0, binding = 9, scalar) writeonly buffer PickBlock { PickResult picks[2]; };   // one per frame in flight
layout(push_constant, scalar) uniform FrameBlock { Frame frame; };

// Must match the ids in renderer.cpp.
layout(constant_id = 0) const uint MAX_BOUNCES = 0u;      // 0 in v1/v2: direct lighting only
layout(constant_id = 1) const bool REFLECTIONS = false;   // --reflections: one glossy ray per pixel

const float PI = 3.14159265358979;
const float kFar = 1e30;

struct Ray {
    vec3 origin;
    vec3 dir;   // normalized
};

struct Hit {
    float t;          // distance along the ray, in voxels
    vec3 position;    // world
    vec3 normal;      // world, unit
    vec3 rayOrigin;   // position pushed off the surface: start secondary rays here
    uint model;       // index into models[]
    uint slot;        // palette slot, 1..255
    ivec3 cell;
};

Material materialOf(Hit hit) {
    return materials[palettes[models[hit.model].paletteOffset + hit.slot]];
}

#endif
