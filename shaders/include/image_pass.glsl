// For the passes that work on images only: they trace no rays.
#extension GL_EXT_scalar_block_layout : require

#include "common.glsl"

layout(local_size_x = kLocalSize, local_size_y = kLocalSize) in;
