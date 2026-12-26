// The sun, lamps and voxels that glow, as sources of light (design v4 5.2, 5.3).
#ifndef VX_LIGHTS_GLSL
#define VX_LIGHTS_GLSL

// Inverse-square-like falloff that is normalized to the light's range, so `intensity` means the same
// for a small lamp and a large one, and that reaches exactly zero at the range.
float attenuation(float distance, float range) {
    const float x = distance / range;
    const float window = clamp(1.0 - x * x * x * x, 0.0, 1.0);
    return window * window / (1.0 + 25.0 * x * x);
}

// Of a lamp in this direction. Physical: at a fifth of the range it is 1, and nearer than the lamp is large, it does not grow.
float falloffOf(Light lamp, float distance) {
    if (lamp.isPhysical == 0u) return attenuation(distance, lamp.range);
    const float d = max(distance, max(lamp.size, 0.5)) / (0.2 * lamp.range);
    return 1.0 / (d * d);
}

// Read here, because Mesa 25 crashes on the CPU when it is read in the loop below after a ray has been traced.
uint lightCount = min(scene.lightCount, frame.maxLights);

// The light that would arrive from light `i` if nothing were in the way. 0 is the sun, then come the lamps.
vec3 lightFrom(uint i, vec3 origin, out vec3 l, out float distance) {
    l = -scene.sunDirection;
    distance = kFar;
    if (i == 0u) return scene.sunColor * max(scene.sunIntensity, 0.0);
    const Light lamp = lights[i - 1u];
    const vec3 offset = lamp.position - origin;
    distance = length(offset);
    if (distance >= lamp.range && lamp.isPhysical == 0u) return vec3(0.0);
    l = offset / max(distance, 1e-6);
    const float cone = clamp(dot(-l, lamp.direction) * lamp.coneScale + lamp.coneOffset, 0.0, 1.0);
    return lamp.color * max(lamp.intensity * falloffOf(lamp, distance) * cone * cone, 0.0); // 0 beside the beam of a spotlight
}

// Turns a ray to the middle of a light into one to somewhere on it. Its brightness is still that of the middle, so that only
// the shadow has grain.
void softenShadow(uint i, vec3 origin, inout vec3 l, inout float distance) {
    const vec2 random = nextSample2D();
    if (i == 0u) {
        const float z = 1.0 - random.x * (1.0 - cos(scene.sunSize)), r = sqrt(max(1.0 - z * z, 0.0)), phi = 2.0 * PI * random.y;
        l = normalize(basisAround(l) * vec3(r * cos(phi), r * sin(phi), z));
        return;
    }
    const float size = min(lights[i - 1u].size, 0.9 * distance);   // a disc that faces the surface
    const float r = size * sqrt(random.x), phi = 2.0 * PI * random.y;
    const vec3 to = l * distance + basisAround(l) * vec3(r * cos(phi), r * sin(phi), 0.0);
    distance = length(to);
    l = to / distance;
}

#endif
