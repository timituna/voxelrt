#pragma once
#include "vrt/math.h"

namespace vrt {

// Right-handed, +Y up, yaw=0 looks toward -Z. Pitch is clamped by the controller.
struct Camera {
    Vec3 position{};
    float yaw = 0.0f;    // radians
    float pitch = 0.0f;  // radians
    float fovY = 1.04719755f;  // 60 degrees
};

VRT_HD inline Vec3 cameraForward(const Camera& c) {
    const float cp = cosf(c.pitch);
    return {sinf(c.yaw) * cp, sinf(c.pitch), -cosf(c.yaw) * cp};
}

VRT_HD inline Vec3 cameraRight(const Camera& c) {
    return normalize(cross(cameraForward(c), Vec3{0.0f, 1.0f, 0.0f}));
}

VRT_HD inline Vec3 cameraUp(const Camera& c) { return cross(cameraRight(c), cameraForward(c)); }

// Pixel center ray. px,py are pixel coordinates with (0,0) top-left.
VRT_HD inline Ray cameraRay(const Camera& c, float px, float py, uint32_t width, uint32_t height) {
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const float tanHalf = tanf(0.5f * c.fovY);
    const float ndcX = (2.0f * (px + 0.5f) / static_cast<float>(width) - 1.0f) * aspect * tanHalf;
    const float ndcY = (1.0f - 2.0f * (py + 0.5f) / static_cast<float>(height)) * tanHalf;
    Ray ray;
    ray.origin = c.position;
    ray.direction = normalize(cameraForward(c) + cameraRight(c) * ndcX + cameraUp(c) * ndcY);
    return ray;
}

inline void cameraLookAt(Camera& c, Vec3 eye, Vec3 target) {
    c.position = eye;
    const Vec3 dir = normalize(target - eye);
    c.pitch = asinf(clampf(dir.y, -1.0f, 1.0f));
    c.yaw = atan2f(dir.x, -dir.z);
}

}  // namespace vrt
