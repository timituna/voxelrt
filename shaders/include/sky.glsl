// Analytic sky: vertical gradient plus a sun disc for rays that see the sky directly.
#ifndef VX_SKY_GLSL
#define VX_SKY_GLSL

vec3 skyGradient(vec3 dir) {
    return mix(scene.skyBottom, scene.skyTop, smoothstep(0.0, 1.0, dir.y * 0.5 + 0.5));
}

vec3 sky(vec3 dir) {
    vec3 radiance = skyGradient(dir);
    if (scene.sunIntensity > 0.0) {
        const float towardsSun = dot(dir, -scene.sunDirection);
        const float disc = smoothstep(0.99985, 0.99995, towardsSun);           // about 1 degree across
        const float glow = pow(max(towardsSun, 0.0), 256.0) * 0.15;
        radiance += scene.sunColor * scene.sunIntensity * (disc * 10.0 + glow);
    }
    return radiance;
}

#endif
