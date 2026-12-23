// Bindings (design 6.7) and the types every other include uses.
#ifndef VX_COMMON_GLSL
#define VX_COMMON_GLSL

#include "gpu_shared.h"

layout(set = 0, binding = 0, rgba8) uniform writeonly image2D sceneImage;
layout(set = 0, binding = 1, rgba32f) uniform image2D accumImage;
layout(set = 0, binding = 2, scalar) readonly buffer CellBlock { uint chunkCells[]; };    // brick by brick, 4 cells per word
layout(set = 0, binding = 3, scalar) readonly buffer BrickBlock { uvec2 chunkBricks[]; }; // Chunk::bricks
layout(set = 0, binding = 4, scalar) uniform SceneBlock { Scene scene; };
layout(set = 0, binding = 5, scalar) readonly buffer PointLightBlock { PointLight pointLights[kMaxPointLights]; };
layout(set = 0, binding = 6, scalar) readonly buffer InstanceBlock { Instance instances[]; };
layout(set = 0, binding = 7, scalar) readonly buffer PaletteBlock { uint palettes[]; };
layout(set = 0, binding = 8, scalar) readonly buffer MaterialBlock { Material materials[kMaxMaterials]; };
layout(set = 0, binding = 9, scalar) writeonly buffer PickBlock { PickResult picks[2]; };   // one per frame in flight
layout(set = 0, binding = 10, scalar) readonly buffer TableBlock { uint chunkTable[]; };    // chunk + 1, or 0 = nothing there
layout(set = 0, binding = 11, scalar) readonly buffer NodeBlock { Node nodes[]; };
layout(set = 0, binding = 12, scalar) readonly buffer SelectionBlock { int selection[]; };  // see isSelected()
layout(push_constant, scalar) uniform FrameBlock { Frame frame; };

// Must match the ids in renderer.cpp.
layout(constant_id = 0) const uint MAX_BOUNCES = 0u;      // 0: direct lighting only
layout(constant_id = 1) const bool REFLECTIONS = false;   // --reflections: one glossy ray per pixel

layout(constant_id = 2) const bool TRANSPARENCY = false;  // set while something transparent is in the scene

// What a ray travels through, besides the index of a transparent material:
const uint kAir = 0xFFFFFFFFu;
const uint kIgnoreTransparent = 0xFFFFFFFEu;   // as if transparent voxels were not there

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
    uint instance;    // index into instances[]
    uint slot;        // palette slot, 1..255
    ivec3 cell;       // of the group
    uint medium;      // what is in front of the surface
};

uint materialIndexOf(Hit hit) {
    return palettes[instances[hit.instance].palette + hit.slot];
}
Material materialOf(Hit hit) {
    return materials[materialIndexOf(hit)];
}

// The share of the light that a surface lets through. Metals let nothing through.
float transmissionOf(Material m) {
    return m.transmission * (1.0 - m.metallic);
}

#endif
