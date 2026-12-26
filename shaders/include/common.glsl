// Bindings of set 0 (design 6.7, v4 12.1) and the types every other include uses. The images of a pass are in set 1.
#ifndef VX_COMMON_GLSL
#define VX_COMMON_GLSL

#include "gpu_shared.h"

layout(set = 0, binding = 0, scalar) uniform FrameBlock { Frame frame; };
layout(set = 0, binding = 1, scalar) uniform SceneBlock { Scene scene; };
layout(set = 0, binding = 2, scalar) readonly buffer CellBlock { uint chunkCells[]; };    // brick by brick, 2 cells per word
layout(set = 0, binding = 3, scalar) readonly buffer BrickBlock { ChunkBricks chunkBricks[]; };
layout(set = 0, binding = 4, scalar) readonly buffer NoiseBlock { uint blueNoise[]; };
layout(set = 0, binding = 5, scalar) readonly buffer LightBlock { Light lights[]; };
layout(set = 0, binding = 6, scalar) readonly buffer InstanceBlock { VolumeInstance instances[]; };
layout(set = 0, binding = 7, scalar) readonly buffer MaterialBlock { Material materials[]; };   // by number
layout(set = 0, binding = 8, scalar) writeonly buffer PickBlock { PickResult picks[2]; };   // one per frame in flight
layout(set = 0, binding = 9, scalar) readonly buffer TableBlock { uint chunkTable[]; };     // see kUniform
layout(set = 0, binding = 10, scalar) readonly buffer NodeBlock { Node nodes[]; };
layout(set = 0, binding = 16, scalar) readonly buffer GlowBlock { GlowBrick glowBricks[]; };
layout(set = 0, binding = 17, scalar) readonly buffer EntryBlock { LightEntry lightEntries[]; };
layout(push_constant, scalar) uniform StepBlock { Step step_; };

// What a pass does not need is left out of its pipeline. Must match SpecId in passes/compute_pass.h.
layout(constant_id = 0) const bool TRANSPARENCY = false;  // set while something transparent is in the scene
layout(constant_id = 1) const bool WATER = false;         // likewise for water
layout(constant_id = 2) const bool PARTICLES = false;     // likewise for something that makes particles

// What a ray travels through, besides the number of a transparent material:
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
    vec3 localNormal; // the same as the volume sees it: one of the six directions of its cells
    vec3 rayOrigin;   // position pushed off the surface: start secondary rays here
    uint instance;    // index into instances[]
    uint material;    // its number
    ivec3 cell;       // of the world; of the volume itself if that is turned
    uint medium;      // what is in front of the surface
};

Material materialOf(Hit hit) {
    if (!PARTICLES || hit.material != kParticle) return materials[hit.material];
    const vec3 color = vec3(hit.instance & 1023u, (hit.instance >> 10) & 1023u, hit.instance >> 20) / 1023.0;
    return Material(color * color, 0.9, 0.0, 0.0, 0.0, 1.0, uvec3(0u), 1.0, 0u, 1.0, 0.0, 0u, vec3(0.0), 0u, uvec3(0u), uvec3(0u), uvec3(0u), 0u, 0u, 0u);
}

// The share of the light that a surface lets through. Metals let nothing through.
float transmissionOf(Material m) {
    return m.transmission * (1.0 - m.metallic);
}

float largest(vec3 v) {
    return max(v.x, max(v.y, v.z));
}

float luminance(vec3 color) {
    return dot(color, vec3(0.2126, 0.7152, 0.0722));
}

#endif
