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

// Of the sample that is being traced. After every change of the picture it starts again at 0, so what stands still looks the
// same in every frame (design v3 6.3).
uint sampleIndex = 0u;

float toUnitFloat(uint v) {
    return float(v >> 8u) * (1.0 / 16777216.0);   // [0, 1), exact
}

// The next 2D sample point of this pixel. Advances to a new, independent offset.
vec2 nextSample2D(inout uint rng) {
    rng = pcgHash(rng);
    const uint x = rng;
    rng = pcgHash(rng);
    const uint y = rng;
    return vec2(toUnitFloat(x + sampleIndex * 3242174889u),
                toUnitFloat(y + sampleIndex * 2447445414u));
}

// Sub-pixel offset of this sample. The first one goes through the centre of the pixel.
vec2 pixelJitter() {
    return vec2(toUnitFloat(sampleIndex * 3242174889u + (1u << 31)), toUnitFloat(sampleIndex * 2447445414u + (1u << 31))) - 0.5;
}

#endif
