// Everything that a pass needs to trace rays and light what they hit.
#extension GL_EXT_scalar_block_layout : require
#extension GL_EXT_nonuniform_qualifier : require

#include "common.glsl"
#include "rng.glsl"
#include "dda.glsl"
#include "sky.glsl"
#include "haze.glsl"
#include "brdf.glsl"
#include "images.glsl"
#include "transparency.glsl"
#include "caustics.glsl"
#include "integrator.glsl"
#include "choose_light.glsl"
#include "camera.glsl"
#include "surface.glsl"

// The material of a seen surface, with images, and how it reflects light.
Surface surfaceSeen(inout Hit hit, uvec4 seen) {
    Surface surface = surfaceOf(seenMaterial(hit, unpackDirection(seen.w), hit.t));
    if ((seen.x & kOnlyScatters) != 0u) surface.f0 = vec3(0.0);
    return surface;
}

layout(local_size_x = kLocalSize, local_size_y = kLocalSize) in;
