#pragma once
#include <cmath>
#include <cstdint>

// Math types usable from both host and CUDA device code. No std:: containers.
#if defined(__CUDACC__)
#  define VRT_HD __host__ __device__
#else
#  define VRT_HD
#endif

namespace vrt {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Ray {
    Vec3 origin{};
    Vec3 direction{};  // expected normalized
};

VRT_HD inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
VRT_HD inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
VRT_HD inline Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
VRT_HD inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
VRT_HD inline Vec3 operator*(float s, Vec3 a) { return a * s; }
VRT_HD inline Vec3 operator*(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
VRT_HD inline Vec3& operator+=(Vec3& a, Vec3 b) { a = a + b; return a; }
VRT_HD inline Vec3& operator-=(Vec3& a, Vec3 b) { a = a - b; return a; }

VRT_HD inline float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
VRT_HD inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
VRT_HD inline float length(Vec3 a) { return sqrtf(dot(a, a)); }
VRT_HD inline Vec3 normalize(Vec3 a) {
    const float len = length(a);
    return len > 0.0f ? a * (1.0f / len) : Vec3{0.0f, 0.0f, 0.0f};
}
VRT_HD inline Vec3 lerp(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }
VRT_HD inline float clampf(float v, float lo, float hi) { return fminf(fmaxf(v, lo), hi); }
VRT_HD inline Vec3 clamp01(Vec3 c) {
    return {clampf(c.x, 0.0f, 1.0f), clampf(c.y, 0.0f, 1.0f), clampf(c.z, 0.0f, 1.0f)};
}
VRT_HD inline float luminance(Vec3 c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }

}  // namespace vrt
