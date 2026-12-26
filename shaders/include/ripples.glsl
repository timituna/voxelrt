// Small waves on water (design v4 6.4): they turn the direction of its surface, which stays blocky. Each of them fits a whole
// number of times into kRippleTile voxels and kRipplePeriod seconds, so the pattern repeats, and one map of its caustics is
// enough for the whole sea.
#ifndef VX_RIPPLES_GLSL
#define VX_RIPPLES_GLSL

const uint kRippleWaves = 12u;
// Direction, and how many of them there are where the largest one is there once.
const vec3 kRipples[kRippleWaves] = vec3[](
    vec3(0.92, 0.39, 1.0), vec3(-0.33, 0.94, 1.15), vec3(0.62, -0.78, 1.31), vec3(-0.97, -0.24, 1.49), vec3(0.17, -0.98, 1.67), vec3(0.77, 0.64, 1.87),
    vec3(-0.71, 0.70, 2.09), vec3(0.99, -0.13, 2.33), vec3(-0.51, -0.86, 2.57), vec3(0.28, 0.96, 2.83), vec3(-0.88, 0.47, 3.11), vec3(0.45, -0.89, 3.41));

// x, y: how steep the surface is along x and z. z: the mean square of what is too small to be seen, where `pixel` is the size of
// a pixel there, in voxels. `water`: x strength, y size of the largest, z time, see ripplesAt().
vec3 rippleSlope(vec3 water, vec2 place, float pixel) {
    vec3 slope = vec3(0.0);
    if (water.x <= 0.0) return slope;
    const float steepness = 0.4 * water.x * sqrt(2.0 / float(kRippleWaves));   // of each, so that water.x = 1 has a mean of 0.4
    for (uint i = 0u; i < kRippleWaves; ++i) {
        const vec2 count = round(kRipples[i].xy * (kRipples[i].z * float(kRippleTile) / water.y));
        const float k = length(count) * (2.0 * PI / float(kRippleTile));
        if (k <= 0.0) continue;
        const float turns = round(sqrt(40.0 * k) * kRipplePeriod / (2.0 * PI));   // short ones are quicker
        const float phase = 2.0 * PI * (dot(count, fract(place / float(kRippleTile))) - turns * fract(water.z / kRipplePeriod));
        const float seen = 1.0 - smoothstep(0.7, 2.5, k * pixel);
        slope.xy -= normalize(count) * (steepness * seen * cos(phase));
        slope.z += 0.5 * steepness * steepness * (1.0 - seen * seen);
    }
    return slope;
}

// Of the water that has this place on its surface: x strength, y size, z time. All 0: there is none.
vec3 ripplesAt(uint material, vec3 place) {
    for (uint i = scene.firstWater; i < scene.firstWater + scene.waterCount; ++i) {
        if (instances[i].regionDims.z == material && all(greaterThan(place, vec3(instances[i].boxLo) - 0.01)) && all(lessThan(place, vec3(instances[i].boxHi) + 0.01)))
            return instances[i].previous[0].xyz;
    }
    return vec3(0.0);
}

// Which way the surface faces for light. `normal` is that of its voxels. `unseen`: see rippleSlope().z.
vec3 rippledNormal(uint material, vec3 place, vec3 normal, vec3 dir, float distance, out float unseen) {
    unseen = 0.0;
    if (!WATER || (frame.options & kShowRipples) == 0u || abs(normal.y) < 0.5) return normal;
    const float cosine = max(abs(dir.y), 0.05);
    const vec3 ripples = ripplesAt(material, place);
    if (ripples.x <= 0.0) return normal;
    const vec3 slope = rippleSlope(ripples, place.xz, distance * frame.footprint / cosine);
    unseen = slope.z;
    vec3 turned = normalize(vec3(-slope.x, 1.0, -slope.y) * sign(normal.y));
    // From here, only what faces the ray can be seen.
    const float towards = dot(turned, dir);
    if (towards > -0.02) turned = normalize(turned - (towards + 0.02) * dir);
    return turned;
}

#endif
