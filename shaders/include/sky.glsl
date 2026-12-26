// The sky in any direction. Everything that sees it asks here (design v4 9.3). Before this file: common.glsl.
#ifndef VX_SKY_GLSL
#define VX_SKY_GLSL

#include "image_table.glsl"

// Written by sky.comp, as far as the kind of sky needs it.
#ifndef SKY_IS_WRITTEN
#define SKY_IS_WRITTEN readonly
#endif
layout(set = 0, binding = 20, scalar) SKY_IS_WRITTEN buffer SkyBlock {
    vec4 skySide[6];       // the mean light of the half of the sky that a surface facing +x, -x, +y, -y, +z, -z sees
    vec4 skyLost[kLostSize.x * kLostSize.y];        // see atmosphere.glsl
    vec4 skySpread[kSpreadSize.x * kSpreadSize.y];
    vec4 skyRow[kSkySize.x * kSkySize.y];           // the realistic sky, for a sun of strength 1: across, the angle to the sun
};                                                  // around the vertical axis; down, from above to below

const uint kSimpleSky = 0u, kImageSky = 1u, kRealisticSky = 2u;   // as SkyKind

// ---- stars --------------------------------------------------------------------------------------------------------------
uint hashOf(uvec3 v) {
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z;
    return v.x ^ (v.x >> 15u);
}
float partOf(uint hash, uint shift) { return float(hash >> shift & 255u) / 255.0; }

float cloudAt(vec3 p) {   // smooth random values between 0 and 1
    const vec3 cell = floor(p), f = fract(p), s = f * f * (3.0 - 2.0 * f);
    float sum = 0.0;
    for (uint i = 0u; i < 8u; ++i) {
        const vec3 corner = vec3(i & 1u, i >> 1 & 1u, i >> 2);
        const vec3 weight = mix(1.0 - s, s, corner);
        sum += weight.x * weight.y * weight.z * float(hashOf(uvec3(ivec3(cell + corner) + 4096)) & 0xFFFFu) / 65535.0;
    }
    return sum;
}

// Stars in the cells of a cube around the scene. The more cells, the more and the fainter the stars.
vec3 starsIn(vec3 dir, uint cells, float share, float bright, float width) {
    const vec3 a = abs(dir);
    const uint axis = a.x > a.y && a.x > a.z ? 0u : a.y > a.z ? 1u : 2u;
    const uint side = 2u * axis + (dir[axis] < 0.0 ? 1u : 0u), one = (axis + 1u) % 3u, two = (axis + 2u) % 3u;
    const vec2 at = (vec2(dir[one], dir[two]) / a[axis] * 0.5 + 0.5) * float(cells);
    const uvec2 cell = min(uvec2(at), uvec2(cells - 1u));
    const uint hash = hashOf(uvec3(cell, side + 8u * cells)), more = hashOf(uvec3(hash, cell));
    if (partOf(hash, 0u) >= share) return vec3(0.0);
    vec3 star;
    const vec2 place = ((vec2(cell) + 0.25 + 0.5 * vec2(partOf(hash, 8u), partOf(hash, 16u))) / float(cells) * 2.0 - 1.0);
    star[axis] = dir[axis] < 0.0 ? -1.0 : 1.0;
    star[one] = place.x;
    star[two] = place.y;
    const vec3 off = dir - normalize(star);
    const float power = partOf(more, 0u), heat = partOf(more, 8u);
    const vec3 color = mix(vec3(1.0, 0.78, 0.6), vec3(0.72, 0.83, 1.0), heat);
    return color * (bright * (0.15 + power * power * power * power) * exp(-dot(off, off) / (width * width)));
}

// The night sky that comes with the program. A blurred one has no single stars.
vec3 starrySky(vec3 dir, float blur) {
    const vec3 pole = vec3(0.48, 0.42, -0.77);   // of the Milky Way
    const float off = dot(dir, pole), band = exp(-off * off * 14.0);
    vec3 light = mix(vec3(0.0045, 0.0065, 0.012), vec3(0.010, 0.013, 0.021), exp(-4.0 * abs(dir.y)));   // some light of the air
    if (blur > 0.02) return light + band * vec3(0.012, 0.0115, 0.013);
    float cloud = 0.0, dark = 0.0;
    for (uint i = 0u; i < 5u; ++i) {
        cloud += cloudAt(dir * 5.0 * float(1u << i)) * exp2(-float(i + 1u));
        if (i < 4u) dark += cloudAt(dir * 7.0 * float(1u << i) + 40.0) * exp2(-float(i + 1u));
    }
    const float lane = 1.0 - 0.85 * smoothstep(0.42, 0.62, dark) * exp(-off * off * 60.0);
    light += band * lane * smoothstep(0.22, 0.8, cloud) * mix(vec3(0.026, 0.024, 0.030), vec3(0.052, 0.043, 0.036), exp(-off * off * 90.0));
    // Never smaller than a pixel, or they would flicker. The light of all of a star stays the same.
    const float least = 0.0007, width = max(least, 0.8 * frame.footprint), thin = least * least / (width * width);
    const float many = 0.25 + 0.75 * band * lane;
    return light + thin * (starsIn(dir, 28u, 0.22, 4.0, width) + starsIn(dir, 75u, 0.35 * many + 0.05, 1.1, width) + starsIn(dir, 190u, 0.8 * many, 0.32, width));
}

vec3 nightSky(vec3 dir, float blur) {
    const float s = sin(scene.skyTurn), c = cos(scene.skyTurn);
    dir = vec3(c * dir.x - s * dir.z, dir.y, c * dir.z + s * dir.x);
    if (scene.skyImage == 0u) return starrySky(dir, blur) * smoothstep(-0.12, 0.0, dir.y) * scene.skyBrightness;
    // The middle of the picture is in the north.
    const float around = abs(dir.x) + abs(dir.z) < 1e-6 ? 0.0 : atan(dir.x, -dir.z);
    const uint image = scene.skyImage - 1u;
    const vec2 size = vec2(textureSize(sampler2D(images[nonuniformEXT(image)], smoothSampler), 0));
    const float lod = log2(max(max(blur, frame.footprint) * size.y / PI, 1.0));
    const vec2 place = vec2(0.5 + around / (2.0 * PI), acos(clamp(dir.y, -1.0, 1.0)) / PI);
    const float edge = 0.5 * exp2(lod) / size.y;   // above and below, the picture ends
    return textureLod(sampler2D(images[nonuniformEXT(image)], smoothSampler), vec2(place.x, clamp(place.y, edge, max(1.0 - edge, edge))), lod).rgb * scene.skyBrightness;
}

// ---- the realistic sky ---------------------------------------------------------------------------------------------------
// More rows near the horizon, where the colours change quickly.
vec2 placeOnSky(vec3 dir) {
    const vec2 flat_ = vec2(length(dir.xz), length(scene.towardsSun.xz));
    const float cosine = flat_.x < 1e-5 || flat_.y < 1e-5 ? 1.0 : clamp(dot(dir.xz, scene.towardsSun.xz) / (flat_.x * flat_.y), -1.0, 1.0);
    const float height = asin(clamp(dir.y, -1.0, 1.0)) / (0.5 * PI);
    return vec2(acos(cosine) / PI, 0.5 - 0.5 * sign(height) * sqrt(abs(height)));
}
vec3 realisticSky(vec3 dir) {
    const vec2 at = placeOnSky(dir) * vec2(kSkySize - 1u);
    const uvec2 low = min(uvec2(at), kSkySize - 2u);
    const vec2 f = at - vec2(low);
    const uint i = low.y * kSkySize.x + low.x;
    return mix(mix(skyRow[i].rgb, skyRow[i + 1u].rgb, f.x), mix(skyRow[i + kSkySize.x].rgb, skyRow[i + kSkySize.x + 1u].rgb, f.x), f.y);
}

// ---- for everyone --------------------------------------------------------------------------------------------------------
vec3 simpleSky(vec3 dir) {
    return mix(scene.skyBottom, scene.skyTop, smoothstep(0.0, 1.0, dir.y * 0.5 + 0.5));
}

// Without the disc of the sun, which gives its light on its own. `blur`: the angle from which light is wanted together.
vec3 skyAt(vec3 dir, float blur) {
    if (scene.skyKind == kSimpleSky) return simpleSky(dir);
    // The night sky is a lot of code, and every place that names it becomes a copy of it.
    const bool isImage = scene.skyKind == kImageSky;
    const float night = isImage ? 1.0 : scene.night * smoothstep(-0.02, 0.12, dir.y);
    vec3 light = isImage ? vec3(0.0) : realisticSky(dir) * scene.skyLight;
    if (night > 0.0) light += nightSky(dir, blur) * night;
    return light;
}

// What a rough surface with this normal gets from the whole sky, or what one sees in it in this direction.
vec3 skyLight(vec3 normal) {
    if (scene.skyKind == kSimpleSky) return simpleSky(normal);
    const vec3 part = normal * normal;
    return part.x * skySide[normal.x < 0.0 ? 1 : 0].rgb + part.y * skySide[normal.y < 0.0 ? 3 : 2].rgb + part.z * skySide[normal.z < 0.0 ? 5 : 4].rgb;
}

// With the sun, unless something that mirrors it has its light already.
vec3 sky(vec3 dir, bool withSun) {
    vec3 radiance = skyAt(dir, 0.0);
    if (withSun && scene.sunIntensity > 0.0) {
        const float towardsSun = dot(dir, -scene.sunDirection);
        if (scene.skyKind == kRealisticSky) {
            const float edge = 0.5 * scene.sunSize * scene.sunSize, away = 1.0 - towardsSun;   // of small angles
            const float soft = max(0.15 * edge, 2.0 * frame.footprint * scene.sunSize);
            if (dir.y > -0.002) radiance += scene.sunColor * (scene.sunIntensity * 40.0 * smoothstep(edge + soft, edge - soft, away));
        } else {
            const float disc = smoothstep(0.99985, 0.99995, towardsSun);           // about 1 degree across
            const float glow = pow(max(towardsSun, 0.0), 256.0) * 0.15;
            radiance += scene.sunColor * scene.sunIntensity * (disc * 10.0 + glow);
        }
    }
    return radiance;
}

#endif
