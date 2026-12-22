// Deterministic sampling. Each pixel gets a fixed pseudo-random offset; successive samples follow an
// R2 low-discrepancy sequence from there. Everything is integer arithmetic, so it is identical on
// every device, stable from frame to frame, and converges as samples accumulate (design 6.5).
#ifndef VX_RNG_GLSL
#define VX_RNG_GLSL

uint pcgHash(uint v) {
    const uint state = v * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

uint seedRng(uvec2 pixel) {
    return pcgHash(pixel.x + pcgHash(pixel.y));
}

float toUnitFloat(uint v) {
    return float(v >> 8u) * (1.0 / 16777216.0);   // [0, 1), exact
}

// The next 2D sample point of this pixel. Advances to a new, independent offset.
vec2 nextSample2D(inout uint rng) {
    rng = pcgHash(rng);
    const uint x = rng;
    rng = pcgHash(rng);
    const uint y = rng;
    return vec2(toUnitFloat(x + frame.sampleIndex * 3242174889u),
                toUnitFloat(y + frame.sampleIndex * 2447445414u));
}

#endif
