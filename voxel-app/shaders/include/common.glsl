// Shared constants and small helpers for trace.comp. Resource bindings are
// declared in trace.comp before this file is included.
#ifndef VX_COMMON_GLSL
#define VX_COMMON_GLSL

const float kPi = 3.14159265358979;
const float kEpsilon = 1e-3;  // surface offset for secondary rays, in world units

struct Ray {
    vec3 origin;
    vec3 dir;  // normalized in world space
};

float luminance(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
float saturate(float x) { return clamp(x, 0.0, 1.0); }

#endif
