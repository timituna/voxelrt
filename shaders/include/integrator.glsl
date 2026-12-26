// Direct lighting: the sun and lamps, and the sky as a light from everywhere that is weaker where a place is closed in.
#ifndef VX_INTEGRATOR_GLSL
#define VX_INTEGRATOR_GLSL

layout(constant_id = 3) const bool REFLECTIONS = false;        // rays look for what surfaces reflect
layout(constant_id = 4) const bool BLURRY_REFLECTIONS = false; // rough surfaces send them in random directions
layout(constant_id = 5) const uint SURFACE_SHADOWS = 0u;       // of light on glass and water: 0 = none, 1 = of one light, 2 = of all

const uint kNoShadows = 0u, kOneShadow = 1u, kAllShadows = 2u;

// Inverse-square-like falloff that is normalized to the light's range, so `intensity` means the same
// for a small lamp and a large one, and that reaches exactly zero at the range.
float attenuation(float distance, float range) {
    const float x = distance / range;
    const float window = clamp(1.0 - x * x * x * x, 0.0, 1.0);
    return window * window / (1.0 + 25.0 * x * x);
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
    if (distance >= lamp.range) return vec3(0.0);
    l = offset / max(distance, 1e-6);
    const float cone = clamp(dot(-l, lamp.direction) * lamp.coneScale + lamp.coneOffset, 0.0, 1.0);
    return lamp.color * max(lamp.intensity * attenuation(distance, lamp.range) * cone * cone, 0.0); // 0 beside the beam of a spotlight
}

// Light on a surface. `weight` is the part of the result that the pixel gets.
vec3 sunAndLights(Hit hit, Surface surface, vec3 v, vec3 weight, uint shadows) {
    const float darkest = TRANSPARENCY ? frame.unseen / max(largest(weight), 1e-20) : 0.0;
    if (frame.shadows == kShadowsOff) shadows = kNoShadows;
    const float choice = shadows == kOneShadow ? nextSample2D().x : 0.0;
    vec3 radiance = vec3(0.0), chosen = vec3(0.0), direction = vec3(0.0);
    float total = 0.0, distanceToChosen = 0.0, u = choice;
    // One loop with one place that traces a ray, because the compiler makes a copy of all that a ray needs for each of them.
    for (uint i = 0u; i <= lightCount + 1u; ++i) {
        vec3 l = vec3(0.0), light = vec3(0.0);
        float distance = 0.0;
        if (i <= lightCount) {
            light = lightFrom(i, hit.rayOrigin, l, distance);
            if (largest(light) <= 0.0 || dot(hit.normal, l) <= 0.0) continue;
            light *= evaluateBrdf(surface, hit.normal, v, l);
            if (largest(light) <= darkest) continue;
            if (shadows == kNoShadows) {
                radiance += light;
                continue;
            }
            if (shadows == kOneShadow) {   // the stronger, the more often. The others wait for the last turn
                const float strength = largest(light);
                total += strength;
                if (u * total < strength) {
                    u = u * total / strength;
                    chosen = light / strength;
                    direction = l;
                    distanceToChosen = distance;
                } else {
                    u = (u * total - strength) / (total - strength);
                }
                continue;
            }
        } else {
            if (shadows != kOneShadow || total == 0.0) break;
            light = chosen * total;
            l = direction;
            distance = distanceToChosen;
        }
        radiance += lightThrough(hit, l, distance, light, darkest);
    }
    return radiance;
}

// The share of its reflection that a surface gets from a ray. The rest is the colour of the sky.
float reflectedShare(Surface surface) {
    if (!REFLECTIONS) return 0.0;
    const float roughness = sqrt(surface.alpha);
    if (BLURRY_REFLECTIONS) return roughness <= frame.reflectionRoughness ? 1.0 : 0.0;
    return clamp(1.0 - roughness / max(frame.reflectionRoughness, 1e-3), 0.0, 1.0);
}

// The light of the sky on a surface that nothing is near to. `hasRay`: another pass looks for its reflection.
vec3 ambientLight(Hit hit, Surface surface, vec3 v, bool hasRay) {
    const vec3 fresnel = fresnelSchlick(surface.f0, max(dot(hit.normal, v), 0.0));
    const float share = hasRay ? reflectedShare(surface) : 0.0;
    return (surface.diffuse * skyGradient(hit.normal) +
            fresnel * (1.0 - surface.alpha) * (1.0 - share) * skyGradient(reflect(-v, hit.normal))) * scene.ambient;
}

#endif
