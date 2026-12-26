// Deterministic sampling (design v4 5.1). All pixels share one sequence of points, Sobol's, and each one shifts it by its
// place in a pattern of blue noise: in one frame the grain is fine and even, and over the frames every pixel converges.
// Every use has a shuffled sequence of its own (Burley 2020), so that two of them have nothing to do with each other.
// Everything is integer arithmetic, so it is identical on every device.
#ifndef VX_RNG_GLSL
#define VX_RNG_GLSL

uint pcgHash(uint v) {
    const uint state = v * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

uvec2 rngPixel = uvec2(0u);
uint rngUse = 0u;   // how many points were taken

void seedRng(uvec2 pixel, uint firstUse) {
    rngPixel = pixel;
    rngUse = firstUse;
}

float toUnitFloat(uint v) {
    return float(v >> 8u) * (1.0 / 16777216.0);   // [0, 1), exact
}

// Shuffles the order in blocks of every power of two, or scrambles a number bit by bit from the top.
uint owenScramble(uint v, uint seed) {
    v = bitfieldReverse(v);
    v ^= v * 0x3d20adeau;
    v += seed;
    v *= (seed >> 16) | 1u;
    v ^= v * 0x05526c56u;
    v ^= v * 0x53a22864u;
    return bitfieldReverse(v);
}

uvec2 sobol(uint index) {
    uint y = index;
    y ^= (y >> 16);
    y ^= (y & 0xFF00FF00u) >> 8;
    y ^= (y & 0xF0F0F0F0u) >> 4;
    y ^= (y & 0xCCCCCCCCu) >> 2;
    y ^= (y & 0xAAAAAAAAu) >> 1;
    return uvec2(bitfieldReverse(index), bitfieldReverse(y));
}

uint noiseAt(uvec2 pixel, uint shift) {
    const uvec2 place = (pixel + uvec2(shift, shift >> 8)) % kBlueNoiseSize;
    return blueNoise[place.x + kBlueNoiseSize * place.y] << 20;
}

// The point of a pixel for a certain use, in the unit square.
vec2 sampleFor(uvec2 pixel, uint use) {
    const uint seed = pcgHash(use);
    const uvec2 point = sobol(owenScramble(step_.sampleIndex, seed));
    const uint other = pcgHash(seed);
    return vec2(toUnitFloat(owenScramble(point.x, other) + noiseAt(pixel, other >> 16)),
                toUnitFloat(owenScramble(point.y, pcgHash(other)) + noiseAt(pixel, other)));
}
#ifdef NUMBERED_SAMPLES
// For passes that do not work on pixels: seedRng() has set the number of the point, and which sequence it belongs to.
vec2 nextSample2D() {
    const uint seed = pcgHash(rngPixel.y + pcgHash(rngUse++)), other = pcgHash(seed);
    const uvec2 point = sobol(owenScramble(rngPixel.x, seed));
    return vec2(toUnitFloat(owenScramble(point.x, other)), toUnitFloat(owenScramble(point.y, pcgHash(other))));
}
#else
// The next point of the pixel that seedRng() has set.
vec2 nextSample2D() {
    return sampleFor(rngPixel, rngUse++);
}
#endif

#endif
