// Lambert diffuse + single-scatter GGX specular with Schlick Fresnel.
#ifndef VX_BRDF_GLSL
#define VX_BRDF_GLSL

struct Surface {
    vec3 diffuseColor;
    vec3 f0;
    float roughness;
    float alpha;
    float opacity;
    vec3 emission;
};

Surface surfaceFrom(Material m) {
    Surface s;
    float metallic = saturate(m.metallic);
    vec3 albedo = clamp(m.albedo, vec3(0.0), vec3(1.0));
    s.diffuseColor = albedo * (1.0 - metallic);
    s.f0 = mix(vec3(0.04), albedo, metallic);
    s.roughness = clamp(m.roughness, 0.03, 1.0);
    s.alpha = s.roughness * s.roughness;
    s.opacity = saturate(m.opacity);
    s.emission = albedo * max(m.emission, 0.0);
    return s;
}

// Light let through one transparent volume: clear at opacity 0, tinted toward
// albedo and dimmed as opacity rises, nothing at 1.
vec3 transmittance(Material m) {
    float opacity = saturate(m.opacity);
    return mix(vec3(1.0), clamp(m.albedo, vec3(0.0), vec3(1.0)), opacity) * (1.0 - opacity);
}

vec3 fresnelSchlick(vec3 f0, float cosTheta) {
    return f0 + (1.0 - f0) * pow(1.0 - saturate(cosTheta), 5.0);
}

float ggxD(float nDotH, float alpha) {
    float a2 = alpha * alpha;
    float d = nDotH * nDotH * (a2 - 1.0) + 1.0;
    return a2 / (kPi * d * d);
}

float smithG(float nDotV, float nDotL, float alpha) {
    float k = alpha * 0.5;
    return (nDotV / (nDotV * (1.0 - k) + k)) * (nDotL / (nDotL * (1.0 - k) + k));
}

// Outgoing radiance toward v from light arriving along l with radiance `light`.
// Split so transparent surfaces can scale only the diffuse part by opacity.
void directLight(Surface s, vec3 n, vec3 v, vec3 l, vec3 light, out vec3 diffuse,
                 out vec3 specular) {
    diffuse = vec3(0.0);
    specular = vec3(0.0);
    float nDotL = dot(n, l);
    if (nDotL <= 0.0) return;
    float nDotV = max(dot(n, v), 1e-4);
    vec3 h = normalize(l + v);
    float nDotH = saturate(dot(n, h));
    vec3 f = fresnelSchlick(s.f0, saturate(dot(v, h)));
    specular = f * (ggxD(nDotH, s.alpha) * smithG(nDotV, nDotL, s.alpha) / (4.0 * nDotV * nDotL)) *
               light * nDotL;
    diffuse = (1.0 - f) * s.diffuseColor / kPi * light * nDotL;
}

// Pre-integrated environment response (Karis, mobile approximation).
vec3 environmentBrdf(vec3 f0, float roughness, float nDotV) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * nDotV)) * r.x + r.y;
    vec2 ab = vec2(-1.04, 1.04) * a004 + r.zw;
    return f0 * ab.x + ab.y;
}

// A reflection direction inside the GGX lobe around the mirror direction
// (sampled half vector), kept above the surface.
vec3 sampleGlossy(vec3 v, vec3 n, float alpha, vec2 u) {
    float a2 = alpha * alpha;
    float cosTheta = sqrt((1.0 - u.x) / (1.0 + (a2 - 1.0) * u.x));
    float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
    float phi = 2.0 * kPi * u.y;
    vec3 helper = abs(n.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 t = normalize(cross(helper, n));
    vec3 b = cross(n, t);
    vec3 h = normalize(t * (sinTheta * cos(phi)) + b * (sinTheta * sin(phi)) + n * cosTheta);
    vec3 l = reflect(-v, h);
    if (dot(l, n) <= 0.0) l = reflect(-v, n);
    return l;
}

#endif
