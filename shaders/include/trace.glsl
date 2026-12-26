// Everything that a pass needs to trace rays and light what they hit.
#extension GL_EXT_scalar_block_layout : require
#extension GL_EXT_nonuniform_qualifier : require

#include "common.glsl"
#include "rng.glsl"
#include "dda.glsl"
#include "sky.glsl"
#include "brdf.glsl"
#include "images.glsl"
#include "transparency.glsl"
#include "integrator.glsl"
#include "camera.glsl"
#include "surface.glsl"

layout(local_size_x = kLocalSize, local_size_y = kLocalSize) in;
