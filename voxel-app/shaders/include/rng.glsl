// Small, stateless-seeded random numbers (PCG hash). Seeded per pixel and per
// accumulated sample, so a frame is deterministic and samples decorrelate.
#ifndef VX_RNG_GLSL
#define VX_RNG_GLSL

uint pcgHash(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float nextFloat(inout uint rng) {
    rng = pcgHash(rng);
    return float(rng >> 8) * (1.0 / 16777216.0);
}

vec2 nextFloat2(inout uint rng) { return vec2(nextFloat(rng), nextFloat(rng)); }

// Cosine-weighted direction in the hemisphere around n.
vec3 cosineHemisphere(vec3 n, vec2 u) {
    float r = sqrt(u.x);
    float phi = 2.0 * kPi * u.y;
    vec3 helper = abs(n.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 t = normalize(cross(helper, n));
    vec3 b = cross(n, t);
    return normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + n * sqrt(max(0.0, 1.0 - u.x)));
}

#endif
