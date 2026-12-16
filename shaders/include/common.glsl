// shaders/include/common.glsl
#extension GL_EXT_scalar_block_layout : require
#include "gpu_shared.h"

layout(set = 0, binding = 0, rgba8)   uniform writeonly image2D uSceneImage;
layout(set = 0, binding = 1, rgba32f) uniform image2D           uAccumImage;
layout(set = 0, binding = 2)          uniform usampler3D        uVoxelCells;
layout(set = 0, binding = 3)          uniform usampler3D        uOccupancy;

layout(set = 0, binding = 4, scalar) uniform SceneBlock { Scene uScene; };
layout(set = 0, binding = 5, scalar) readonly buffer LightBlock { PointLight uLights[]; };
layout(set = 0, binding = 6, scalar) readonly buffer ModelBlock { ModelInstance uModels[]; };

layout(push_constant, scalar) uniform PushBlock { Frame uFrame; };

struct Hit {
    bool  valid;
    float t;
    vec3  normal;
    uint  materialId;
    uint  modelIdx;
};