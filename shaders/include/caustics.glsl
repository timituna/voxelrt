// The patterns that rippled water throws on what is below it (design v4 6.4, ADR-0055). The ripples repeat, so one map for each
// water, kind of light and depth is enough: how much more or less light arrives there than through calm water. The mean is 1.
#ifndef VX_CAUSTICS_GLSL
#define VX_CAUSTICS_GLSL

layout(set = 0, binding = 19, scalar) buffer CausticsBlock { uint caustics[]; };   // see caustics.comp

const float kCausticsOne = 1024.0;   // stands for a brightness of 1

float depthOfMap(uint i) {
    return 4.0 * float(1u << i);   // 4, 8, ... 128 voxels
}
// `kind`: 0 = the sun, 1 = lamps, as if they were straight above.
uint causticsPlace(uint slot, uint kind, uint map, ivec2 texel) {
    const uint size = frame.causticSize;
    const uvec2 at = uvec2(texel) & (size - 1u);   // it repeats
    return ((slot * 2u + kind) * kCausticMaps + map) * size * size + at.y * size + at.x;
}

float causticAt(uint slot, uint kind, uint map, vec2 place) {
    const vec2 at = fract(place / float(kRippleTile)) * float(frame.causticSize) - 0.5, corner = floor(at), f = at - corner;
    const ivec2 texel = ivec2(corner);
    const vec4 values = vec4(caustics[causticsPlace(slot, kind, map, texel)], caustics[causticsPlace(slot, kind, map, texel + ivec2(1, 0))],
                             caustics[causticsPlace(slot, kind, map, texel + ivec2(0, 1))], caustics[causticsPlace(slot, kind, map, texel + ivec2(1, 1))]);
    const vec2 rows = mix(values.xz, values.yw, f.x);
    return mix(rows.x, rows.y, f.y) / kCausticsOne;
}

// By how much the light of light `i` is brighter or darker at a place in this medium, because of the surface above it.
float focusOf(uint i, uint medium, vec3 place, vec3 l) {
    if (!WATER || frame.causticSize == 0u || medium >= kIgnoreTransparent || medium == 0u || l.y <= 0.05) return 1.0;
    for (uint w = scene.firstWater; w < scene.firstWater + scene.waterCount; ++w) {
        if (instances[w].regionDims.z != medium || any(lessThan(place, vec3(instances[w].boxLo) - 0.01)) || any(greaterThan(place, vec3(instances[w].boxHi) + 0.01))) continue;
        const vec4 water = instances[w].previous[1];   // x: height of its calm surface; y: which map, or -1
        const float depth = water.x - place.y;
        if (water.y < 0.0 || depth <= 0.0) return 1.0;
        const uint slot = uint(water.y), kind = i == 0u ? 0u : 1u;
        const vec2 crossing = place.xz + l.xz * (depth / l.y);
        const float map = log2(depth / 4.0);
        if (map <= 0.0) return mix(1.0, causticAt(slot, kind, 0u, crossing), depth / 4.0);
        const uint lower = min(uint(map), kCausticMaps - 1u), upper = min(lower + 1u, kCausticMaps - 1u);
        return mix(causticAt(slot, kind, lower, crossing), causticAt(slot, kind, upper, crossing), clamp(map - float(lower), 0.0, 1.0));
    }
    return 1.0;
}

#endif
