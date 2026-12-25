// Whitted-style direct lighting: sun and point lights with hard shadows, ambient sky with one AO ray.
#ifndef VX_INTEGRATOR_GLSL
#define VX_INTEGRATOR_GLSL

const float kAoRadius = 48.0;   // voxels

// Inverse-square-like falloff that is normalized to the light's range, so `intensity` means the same
// for a small lamp and a large one, and that reaches exactly zero at the range.
float attenuation(float distance, float range) {
    const float x = distance / range;
    const float window = clamp(1.0 - x * x * x * x, 0.0, 1.0);
    return window * window / (1.0 + 25.0 * x * x);
}

// `weight` is the part of the result that the pixel gets.
vec3 sunAndLights(Hit hit, Surface surface, vec3 v, vec3 weight) {
    const float darkest = TRANSPARENCY ? kUnseen / max(largest(weight), 1e-20) : 0.0;
    vec3 radiance = vec3(0.0);
    // The sun, then the lights. One loop, because the compiler makes a copy of all that a shadow ray needs for every
    // place that has one.
    for (uint i = 0u; i <= scene.lightCount; ++i) {
        vec3 l = -scene.sunDirection, color = scene.sunColor;
        float distance = kFar, intensity = scene.sunIntensity;
        if (i > 0u) {
            const Light lamp = lights[i - 1u];
            const vec3 offset = lamp.position - hit.rayOrigin;
            distance = length(offset);
            if (distance >= lamp.range) continue;
            l = offset / max(distance, 1e-6);
            const float cone = clamp(dot(-l, lamp.direction) * lamp.coneScale + lamp.coneOffset, 0.0, 1.0);
            color = lamp.color;
            intensity = lamp.intensity * attenuation(distance, lamp.range) * cone * cone; // 0 beside the beam of a spotlight
        }
        if (intensity <= 0.0 || dot(hit.normal, l) <= 0.0) continue;
        const vec3 light = evaluateBrdf(surface, hit.normal, v, l) * color * intensity;
        if (largest(light) > darkest) radiance += lightThrough(hit, l, distance, light, darkest);
    }
    return radiance;
}

// 1 = open sky, 0 = something right in front of the surface. Transparent voxels do not darken anything.
float ambientOcclusion(Hit hit, vec3 dir) {
    Hit blocker;
    if (!traceScene(Ray(hit.rayOrigin, dir), kAoRadius, TRANSPARENCY ? kIgnoreTransparent : kAir, blocker)) return 1.0;
    return blocker.t / kAoRadius;
}

vec3 directLighting(Hit hit, Surface surface, vec3 v, vec3 weight, inout uint rng) {
    const vec3 radiance = sunAndLights(hit, surface, v, weight);

    vec3 ambient = surface.diffuse * skyGradient(hit.normal);
    if (!REFLECTIONS) {   // without reflection rays, the sky stands in for the environment
        const vec3 fresnel = fresnelSchlick(surface.f0, max(dot(hit.normal, v), 0.0));
        ambient += fresnel * (1.0 - surface.alpha) * skyGradient(reflect(-v, hit.normal));
    }
    ambient *= scene.ambient;
    const vec3 dir = sampleCosineHemisphere(hit.normal, nextSample2D(rng));
    if (TRANSPARENCY && largest(ambient * weight) <= kUnseen) return radiance;
    return radiance + ambient * ambientOcclusion(hit, dir);
}

// --reflections: one glossy ray. What it hits is lit without further secondary effects, and glass is opaque
// to it. `distance` is how far the ray has travelled up to here, and
// `throughput` is the part of the result that the pixel gets.
vec3 reflection(Hit hit, Surface surface, vec3 v, float distance, vec3 throughput, inout uint rng) {
    const vec3 h = sampleVisibleNormal(hit.normal, v, surface.alpha, nextSample2D(rng));
    const vec3 dir = reflect(-v, h);
    const float cosine = dot(dir, hit.normal);
    if (cosine <= 0.0) return vec3(0.0);
    const vec3 weight = fresnelSchlick(surface.f0, dot(v, h)) * smithG1(cosine, surface.alpha);

    Hit other;
    if (!traceScene(Ray(hit.rayOrigin, dir), frame.maxDistance, hit.medium, other)) return weight * skyGradient(dir);
    const Surface otherSurface = surfaceOf(seenMaterial(other, dir, distance + other.t));
    return weight * (otherSurface.emission + sunAndLights(other, otherSurface, -dir, throughput * weight) +
                     otherSurface.diffuse * skyGradient(other.normal) * scene.ambient);
}

// Loop-shaped on purpose (GLSL has no recursion): path tracing later raises MAX_BOUNCES and fills in
// the bounce at the end of the loop. `first` tells what the ray itself saw, for picking.
vec3 sampleRadiance(Ray ray, inout uint rng, out bool found, out Hit first) {
    vec3 radiance = vec3(0.0);
    vec3 throughput = vec3(1.0);
    found = false;
    Path path = Path(ray, WATER && TRANSPARENCY ? scene.cameraMedium : kAir, frame.maxDistance); // it may be under water
    const uint surfaces = TRANSPARENCY ? scene.maxTransparentSurfaces : 0u;
    for (uint i = 0u; i <= MAX_BOUNCES + surfaces; ++i) {
        Hit hit;
        isFromCamera = scene.hides != 0u;
        seesParticles = true;
        const bool isHit = TRANSPARENCY ? nextSurface(path, throughput, 0.0, hit) : traceScene(path.ray, path.distance, kAir, hit);
        isFromCamera = false;
        seesParticles = false;
        if (i == 0u) {
            found = isHit;
            first = hit;
        }
        if (!isHit) {
            radiance += throughput * sky(path.ray.dir);
            break;
        }
        const vec3 v = -path.ray.dir;
        // The last one that is allowed is drawn as opaque, so that every ray ends (design v2 7.1).
        const float transmission = TRANSPARENCY && i < surfaces ? transmissionOf(materialOf(hit)) : 0.0;
        const float distance = frame.maxDistance - path.distance + hit.t;
        Surface surface = surfaceOf(seenMaterial(hit, path.ray.dir, distance));
        surface.diffuse *= 1.0 - transmission; // what passes through a transparent surface does not light it
        radiance += throughput * (surface.emission + directLighting(hit, surface, v, throughput, rng));
        if (REFLECTIONS) radiance += throughput * reflection(hit, surface, v, distance, throughput, rng);
        if (transmission == 0.0) break;   // later: throughput *= brdfSample(hit, rng, ray);
        throughput *= transmission * (1.0 - fresnelSchlick(surface.f0, max(dot(hit.normal, v), 0.0)));
        enter(path, hit);
    }
    return radiance;
}

#endif
