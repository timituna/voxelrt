// Whitted-style integrator (design §6.5): direct sun + point lights with
// ray-traced shadows, one AO ray for sky light, PBR shading, and (behind the
// REFLECTIONS specialization constant) one glossy reflection ray per sample.
// Transparent materials continue the path straight through; neighbouring
// cubes with the same material are skipped, so a volume has no inner faces.
// Loop-shaped, because GLSL has no recursion: path tracing later fills in the
// bounce instead of restructuring.
#ifndef VX_INTEGRATOR_GLSL
#define VX_INTEGRATOR_GLSL

const uint kMaxEvents = 6u;  // surface interactions per sample (primary + transmissions/reflections)

// Sunlight reaching `ray.origin`: 0 behind a solid cube, tinted and dimmed by
// every transparent volume on the way.
vec3 lightVisibility(Ray ray, float tMax) {
    vec3 visibility = vec3(1.0);
    uint skip = kNoMaterial;
    for (uint i = 0u; i < 4u; ++i) {
        Hit hit;
        if (!traceScene(ray, tMax, skip, hit)) return visibility;
        Material m = materials[hit.material];
        if (m.opacity >= 0.999) return vec3(0.0);
        visibility *= transmittance(m);
        if (luminance(visibility) < 0.002) return vec3(0.0);
        ray.origin += ray.dir * (hit.t + 1e-4);
        tMax -= hit.t;
        skip = hit.material;
    }
    return visibility;
}

// 1 = open sky, 0 = fully occluded within aoRadius. Transparent cubes don't occlude.
float ambientOcclusion(vec3 origin, vec3 n, inout uint rng) {
    if (scene.aoRadius <= 0.0) return 1.0;
    Ray aoRay = Ray(origin, cosineHemisphere(n, nextFloat2(rng)));
    Hit hit;
    if (!traceScene(aoRay, scene.aoRadius, kNoMaterial, hit)) return 1.0;
    return materials[hit.material].opacity < 0.999 ? 1.0 : 0.0;
}

vec3 sampleRadiance(Ray ray, inout uint rng) {
    vec3 radiance = vec3(0.0);
    vec3 throughput = vec3(1.0);
    uint medium = kNoMaterial;  // transparent volume the ray is travelling inside

    for (uint event = 0u; event < kMaxEvents; ++event) {
        Hit hit;
        if (!traceScene(ray, frame.maxDistance, medium, hit)) {
            radiance += throughput * (event == 0u ? background(ray.dir) : skyRadiance(ray.dir));
            break;
        }
        Material m = materials[hit.material];
        Surface s = surfaceFrom(m);
        vec3 p = ray.origin + ray.dir * hit.t;
        vec3 n = hit.normal;
        vec3 v = -ray.dir;
        float nDotV = max(dot(n, v), 1e-4);
        vec3 outside = p + n * kEpsilon;

        radiance += throughput * s.emission * s.opacity;

        // Sun.
        vec3 sunVis = lightVisibility(Ray(outside, scene.sunDirection), frame.maxDistance);
        if (luminance(sunVis) > 0.0) {
            vec3 diffuse, specular;
            directLight(s, n, v, scene.sunDirection, scene.sunColor * scene.sunIntensity, diffuse,
                        specular);
            radiance += throughput * sunVis * (diffuse * s.opacity + specular);
        }
        // Point lights (nearest kMaxPointLights, chosen by extract).
        for (uint i = 0u; i < scene.pointLightCount; ++i) {
            vec3 toLight = pointLights[i].position - p;
            float dist = length(toLight);
            if (dist >= pointLights[i].range || dist < 1e-4) continue;
            vec3 l = toLight / dist;
            float window = saturate(1.0 - pow(dist / pointLights[i].range, 4.0));
            vec3 light = pointLights[i].color * pointLights[i].intensity * window * window /
                         max(dist * dist, 0.01);
            vec3 vis = lightVisibility(Ray(outside, l), dist - kEpsilon);
            if (luminance(vis) <= 0.0) continue;
            vec3 diffuse, specular;
            directLight(s, n, v, l, light, diffuse, specular);
            radiance += throughput * vis * (diffuse * s.opacity + specular);
        }

        // Sky light, occluded by one AO ray.
        float ao = ambientOcclusion(outside, n, rng);
        vec3 specWeight = environmentBrdf(s.f0, s.roughness, nDotV);
        radiance += throughput * s.diffuseColor * (1.0 - specWeight) * skyIrradiance(n) *
                    scene.ambient * ao * s.opacity;

        vec3 r = reflect(ray.dir, n);
        vec3 blurredSky = mix(skyRadiance(r), skyIrradiance(r), s.roughness);

        if (s.opacity < 0.999) {
            // Transparent: environment reflection, then straight through.
            radiance += throughput * specWeight * blurredSky * ao;
            throughput *= (1.0 - specWeight) * transmittance(m);
            ray = Ray(p - n * kEpsilon, ray.dir);
            medium = hit.material;
        } else if (REFLECTIONS) {
            // One glossy reflection ray per sample; accumulation averages the lobe.
            throughput *= specWeight;
            ray = Ray(outside, sampleGlossy(v, n, s.alpha, nextFloat2(rng)));
            // `medium` is kept: a pool floor's reflection starts inside the water.
        } else {
            radiance += throughput * specWeight * blurredSky * ao;
            break;
        }
        if (luminance(throughput) < 0.01) break;
    }
    return radiance;
}

#endif
