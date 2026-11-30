#pragma once
#include <cstdint>

#include "vrt/math.h"
#include "vrt/scene_view.h"

// Voxel DDA traversal + shading, shared by the CPU and CUDA backends.
// Compiles as plain C++ and as CUDA device code; keep it free of std:: and
// host allocations.
namespace vrt {

struct VoxelHit {
    bool hit = false;
    int x = 0;
    int y = 0;
    int z = 0;
    uint8_t material = 0;
    float t = 0.0f;
    Vec3 point{};
    Vec3 normal{0.0f, 1.0f, 0.0f};
};

VRT_HD inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

VRT_HD inline int voxelIndex(int x, int y, int z, int dimX, int dimY) {
    return x + dimX * (y + dimY * z);
}

VRT_HD inline Vec3 axisNormal(int axis, float sign) {
    Vec3 n{0.0f, 0.0f, 0.0f};
    if (axis == 0) n.x = sign;
    if (axis == 1) n.y = sign;
    if (axis == 2) n.z = sign;
    return n;
}

// Ray vs grid box [0,dim]^3. entryAxis = axis whose slab determined the entry
// t (-1 when the origin is inside the box).
VRT_HD inline bool intersectGrid(const SceneView& s, const Ray& r, float& tEnter, float& tExit,
                                 int& entryAxis) {
    const float lo[3] = {0.0f, 0.0f, 0.0f};
    const float hi[3] = {static_cast<float>(s.dimX), static_cast<float>(s.dimY),
                         static_cast<float>(s.dimZ)};
    const float o[3] = {r.origin.x, r.origin.y, r.origin.z};
    const float d[3] = {r.direction.x, r.direction.y, r.direction.z};
    float tmin = 0.0f;
    float tmax = 1e30f;
    int axis = -1;
    for (int i = 0; i < 3; ++i) {
        if (fabsf(d[i]) < 1e-8f) {
            if (o[i] < lo[i] || o[i] > hi[i]) return false;
            continue;
        }
        float t1 = (lo[i] - o[i]) / d[i];
        float t2 = (hi[i] - o[i]) / d[i];
        if (t1 > t2) {
            const float tmp = t1;
            t1 = t2;
            t2 = tmp;
        }
        if (t1 > tmin) {
            tmin = t1;
            axis = i;
        }
        tmax = fminf(tmax, t2);
        if (tmin > tmax) return false;
    }
    tEnter = tmin;
    tExit = tmax;
    entryAxis = axis;
    return tmax > 0.0f;
}

VRT_HD inline VoxelHit traceVoxels(const SceneView& s, const Ray& r, float maxDistance) {
    VoxelHit hit;
    float tEnter = 0.0f;
    float tExit = 0.0f;
    int entryAxis = -1;
    if (!intersectGrid(s, r, tEnter, tExit, entryAxis)) return hit;
    if (tEnter > maxDistance || tExit <= 0.0f) return hit;

    const Vec3 p = r.origin + r.direction * tEnter;
    const float pos[3] = {p.x, p.y, p.z};
    const float dir[3] = {r.direction.x, r.direction.y, r.direction.z};
    const int dims[3] = {s.dimX, s.dimY, s.dimZ};
    int cell[3] = {clampi(static_cast<int>(floorf(p.x)), 0, s.dimX - 1),
                   clampi(static_cast<int>(floorf(p.y)), 0, s.dimY - 1),
                   clampi(static_cast<int>(floorf(p.z)), 0, s.dimZ - 1)};
    int step[3] = {0, 0, 0};
    float tDelta[3] = {1e30f, 1e30f, 1e30f};
    float tNext[3] = {1e30f, 1e30f, 1e30f};
    for (int i = 0; i < 3; ++i) {
        if (fabsf(dir[i]) < 1e-8f) continue;
        step[i] = dir[i] > 0.0f ? 1 : -1;
        tDelta[i] = fabsf(1.0f / dir[i]);
        const float boundary = static_cast<float>(cell[i] + (step[i] > 0 ? 1 : 0));
        // tNext is an absolute distance from the ray origin, not from the grid
        // entry point: every later `t = tNext[axis]` feeds hit.t / hit.point,
        // which must be a world-space distance. (Omitting tEnter here made
        // hit.point drift along the view ray and shadows swing with the camera.)
        const float tFromEntry = (boundary - pos[i]) / dir[i];
        tNext[i] = tEnter + (tFromEntry > 0.0f ? tFromEntry : 0.0f);
    }

    float t = tEnter;
    int lastAxis = -1;
    for (uint32_t i = 0; i < s.maxSteps; ++i) {
        const uint8_t material = s.cells[voxelIndex(cell[0], cell[1], cell[2], s.dimX, s.dimY)];
        if (material != 0) {
            hit.hit = true;
            hit.x = cell[0];
            hit.y = cell[1];
            hit.z = cell[2];
            hit.material = material;
            hit.t = t;
            hit.point = r.origin + r.direction * t;
            const int axis = lastAxis >= 0 ? lastAxis : entryAxis;
            hit.normal = axis >= 0 ? axisNormal(axis, -static_cast<float>(step[axis]))
                                   : normalize(-r.direction);
            return hit;
        }
        int axis = 0;
        if (tNext[1] < tNext[axis]) axis = 1;
        if (tNext[2] < tNext[axis]) axis = 2;
        if (step[axis] == 0) return hit;
        cell[axis] += step[axis];
        if (cell[axis] < 0 || cell[axis] >= dims[axis]) return hit;
        t = tNext[axis];
        tNext[axis] += tDelta[axis];
        if (t > maxDistance) return hit;
        lastAxis = axis;
    }
    return hit;
}

VRT_HD inline Vec3 skyColor(const SceneView& s, Vec3 direction) {
    const float t = clampf(direction.y * 0.5f + 0.5f, 0.0f, 1.0f);
    Vec3 color = lerp(s.skyBottom, s.skyTop, t);
    const Vec3 toSun = normalize(-s.sunDirection);
    const float glow = fmaxf(dot(direction, toSun), 0.0f);
    color += s.sunColor * (powf(glow, 64.0f) * 0.5f);
    return color;
}

// Stable per-voxel tint: breaks up flat faces without any texture memory.
VRT_HD inline float voxelTint(int x, int y, int z) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u +
                 static_cast<uint32_t>(z) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return 0.82f + 0.36f * static_cast<float>(h & 0xffffu) / 65535.0f;
}

VRT_HD inline Vec3 shadeSurface(const SceneView& s, const VoxelHit& hit, const Ray& ray) {
    const float tint = voxelTint(hit.x, hit.y, hit.z);
    const Vec3 albedo = s.palette[hit.material & 7u] * tint;
    const Vec3 n = hit.normal;
    const Vec3 toSun = normalize(-s.sunDirection);

    Ray shadowRay;
    shadowRay.origin = hit.point + n * 0.05f;
    shadowRay.direction = toSun;
    const float shadowFactor = traceVoxels(s, shadowRay, 2048.0f).hit ? 0.0f : 1.0f;

    const float ndl = fmaxf(dot(n, toSun), 0.0f);
    const float hemi = 0.5f + 0.5f * n.y;
    const Vec3 ambient = lerp(s.skyBottom, s.skyTop, hemi) * s.ambient;

    const Vec3 toEye = -ray.direction;
    const Vec3 halfVector = normalize(toSun + toEye);
    const float specular = powf(fmaxf(dot(n, halfVector), 0.0f), 48.0f) * 0.3f * shadowFactor;

    return albedo * (s.sunColor * (ndl * shadowFactor) + ambient) + s.sunColor * specular;
}

VRT_HD inline float acesChannel(float x) {
    const float a = x * (2.51f * x + 0.03f);
    const float b = x * (2.43f * x + 0.59f) + 0.14f;
    return clampf(a / b, 0.0f, 1.0f);
}

// Linear HDR -> display-encoded 8-bit.
VRT_HD inline uint8_t toSrgb8(float linear) {
    constexpr float kExposure = 0.85f;
    const float c = acesChannel(linear * kExposure);
    return static_cast<uint8_t>(clampf(powf(c, 1.0f / 2.2f), 0.0f, 1.0f) * 255.0f + 0.5f);
}

}  // namespace vrt
