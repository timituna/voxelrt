// Direct lighting: the sun and lamps, and the sky as a light from everywhere that is weaker where a place is closed in.
#ifndef VX_INTEGRATOR_GLSL
#define VX_INTEGRATOR_GLSL

layout(constant_id = 3) const bool REFLECTIONS = false;        // rays look for what surfaces reflect
layout(constant_id = 4) const bool BLURRY_REFLECTIONS = false; // rough surfaces send them in random directions
layout(constant_id = 5) const uint SURFACE_SHADOWS = 0u;       // of light on glass and water: 0 = none, 1 = of one light, 2 = of all

#include "lights.glsl"

const uint kNoShadows = 0u, kOneShadow = 1u, kAllShadows = 2u;

// Light on a surface. `weight` is the part of the result that the pixel gets.
vec3 sunAndLights(Hit hit, Surface surface, vec3 v, vec3 weight, uint shadows) {
    const float darkest = TRANSPARENCY ? frame.unseen / max(largest(weight) * frame.exposure, 1e-20) : 0.0;
    if (frame.shadows == kShadowsOff) shadows = kNoShadows;
    const float choice = shadows == kOneShadow ? nextSample2D().x : 0.0;
    vec3 radiance = vec3(0.0), chosen = vec3(0.0), direction = vec3(0.0);
    float total = 0.0, distanceToChosen = 0.0, u = choice;
    uint chosenLight = 0u;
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
                    chosenLight = i;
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
        if (frame.shadows == kShadowsSoft) softenShadow(shadows == kOneShadow ? chosenLight : i, hit.rayOrigin, l, distance);
        radiance += lightThrough(hit, l, distance, light, darkest, false);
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
    return (surface.diffuse * skyLight(hit.normal) +
            fresnel * (1.0 - surface.alpha) * (1.0 - share) * skyLight(reflect(-v, hit.normal))) * scene.ambient;
}

#endif
