// Analytic sky: skyBottom at the horizon blending to skyTop at the zenith, a
// darker haze below the horizon, and a sun disc for primary rays.
#ifndef VX_SKY_GLSL
#define VX_SKY_GLSL

vec3 skyRadiance(vec3 dir) {
    float y = dir.y;
    vec3 sky = mix(scene.skyBottom, scene.skyTop, pow(saturate(y), 0.8));
    vec3 below = mix(scene.skyBottom * 0.55, scene.skyBottom * 0.2, smoothstep(0.0, 0.3, -y));
    return mix(below, sky, smoothstep(-0.02, 0.02, y));
}

// Cosine-weighted average of skyRadiance around a normal (cheap analytic fit).
vec3 skyIrradiance(vec3 n) {
    vec3 up = mix(scene.skyBottom, scene.skyTop, 0.55);
    vec3 side = scene.skyBottom * 0.75;
    vec3 down = scene.skyBottom * 0.25;
    return n.y >= 0.0 ? mix(side, up, n.y) : mix(side, down, -n.y);
}

// What a camera ray sees when it misses everything: sky plus the sun disc.
vec3 background(vec3 dir) {
    float c = dot(dir, scene.sunDirection);
    float disc = smoothstep(0.9995, 0.9998, c) * 20.0;
    float glow = pow(max(c, 0.0), 300.0) * 0.4;
    return skyRadiance(dir) + scene.sunColor * scene.sunIntensity * (disc + glow);
}

#endif
