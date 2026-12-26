// All images of the project: those of materials, and that of the sky.
#ifndef VX_IMAGE_TABLE_GLSL
#define VX_IMAGE_TABLE_GLSL

layout(set = 0, binding = 11) uniform texture2D images[];
layout(set = 0, binding = 12) uniform sampler pixelatedSampler;
layout(set = 0, binding = 13) uniform sampler smoothSampler;

#endif
