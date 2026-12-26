// Lambert + single-scatter GGX with Schlick Fresnel, energy conserving (design 6.5).
#ifndef VX_BRDF_GLSL
#define VX_BRDF_GLSL

struct Surface {
    vec3 emission;  // radiance of its own
    vec3 diffuse;   // diffuse albedo; black for metals
    vec3 f0;        // specular reflectance at normal incidence
    float alpha;    // GGX roughness
};

Surface surfaceOf(Material m) {
    Surface s;
    s.emission = m.albedo * m.emission;
    s.diffuse = m.albedo * (1.0 - m.metallic);
    s.f0 = mix(vec3(0.04), m.albedo, m.metallic);
    s.alpha = max(m.roughness * m.roughness, 0.002);
    return s;
}

vec3 fresnelSchlick(vec3 f0, float cosine) {
    const float k = clamp(1.0 - cosine, 0.0, 1.0);
    const float k2 = k * k;
    return f0 + (1.0 - f0) * (k2 * k2 * k);
}

// BRDF times the cosine at the surface. n, v and l are unit vectors; v and l point away from it.
vec3 evaluateBrdf(Surface s, vec3 n, vec3 v, vec3 l) {
    const float nl = dot(n, l);
    if (nl <= 0.0) return vec3(0.0);
    const float nv = max(dot(n, v), 1e-4);
    const vec3 h = normalize(v + l);
    const float nh = clamp(dot(n, h), 0.0, 1.0);
    const float a2 = s.alpha * s.alpha;

    const float d = nh * nh * (a2 - 1.0) + 1.0;
    const float distribution = a2 / (PI * d * d);
    const float visibility =   // height-correlated Smith, including the 1 / (4 nl nv)
        0.5 / (nl * sqrt(nv * nv * (1.0 - a2) + a2) + nv * sqrt(nl * nl * (1.0 - a2) + a2));
    const vec3 fresnel = fresnelSchlick(s.f0, dot(v, h));

    return ((1.0 - fresnel) * s.diffuse / PI + distribution * visibility * fresnel) * nl;
}

// Orthonormal basis around n (Duff et al. 2017).
mat3 basisAround(vec3 n) {
    const float s = n.z >= 0.0 ? 1.0 : -1.0;
    const float a = -1.0 / (s + n.z);
    const float b = n.x * n.y * a;
    return mat3(vec3(1.0 + s * n.x * n.x * a, s * b, -s * n.x), vec3(b, s + n.y * n.y * a, -n.y), n);
}

vec3 sampleCosineHemisphere(vec3 n, vec2 u) {
    const float r = sqrt(u.x);
    const float phi = 2.0 * PI * u.y;
    return normalize(basisAround(n) * vec3(r * cos(phi), r * sin(phi), sqrt(max(0.0, 1.0 - u.x))));
}

// A GGX microfacet normal among those visible from v (Dupuy & Benyoub 2023).
vec3 sampleVisibleNormal(vec3 n, vec3 v, float alpha, vec2 u) {
    const mat3 basis = basisAround(n);
    const vec3 local = v * basis;   // transpose(basis) * v
    const vec3 stretched = normalize(vec3(local.xy * alpha, local.z));
    const float phi = 2.0 * PI * u.x;
    const float z = (1.0 - u.y) * (1.0 + stretched.z) - stretched.z;
    const float r = sqrt(clamp(1.0 - z * z, 0.0, 1.0));
    const vec3 h = vec3(r * cos(phi), r * sin(phi), z) + stretched;
    return normalize(basis * vec3(h.xy * alpha, max(h.z, 1e-6)));
}

// The same for each kind of reflection alone: x without the colour of the surface, times the cosine, yzw complete.
void evaluateLobes(Surface s, vec3 n, vec3 v, vec3 l, out float diffuse, out vec3 specular) {
    diffuse = 0.0;
    specular = vec3(0.0);
    const float nl = dot(n, l);
    if (nl <= 0.0) return;
    const float nv = max(dot(n, v), 1e-4);
    const vec3 h = normalize(v + l);
    const float nh = clamp(dot(n, h), 0.0, 1.0), a2 = s.alpha * s.alpha;
    const float d = nh * nh * (a2 - 1.0) + 1.0;
    const float distribution = a2 / (PI * d * d);
    const float visibility = 0.5 / (nl * sqrt(nv * nv * (1.0 - a2) + a2) + nv * sqrt(nl * nl * (1.0 - a2) + a2));
    const vec3 fresnel = fresnelSchlick(s.f0, dot(v, h));
    diffuse = (1.0 - largest(fresnel)) * nl / PI;
    specular = distribution * visibility * nl * fresnel;
}

// The part of light from everywhere that a surface mirrors: Karis' fit, 2014.
vec3 mirroredShare(Surface s, float nv) {
    const vec4 r = sqrt(s.alpha) * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
    const float a = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    const vec2 ab = vec2(-1.04, 1.04) * a + r.zw;
    return max(s.f0 * ab.x + ab.y, vec3(1e-3));
}

float smithG1(float cosine, float alpha) {
    const float a2 = alpha * alpha;
    return 2.0 * cosine / (cosine + sqrt(a2 + (1.0 - a2) * cosine * cosine));
}

// How likely sampleVisibleNormal() leads to the direction l, for each unit of solid angle.
float mirrorPdf(vec3 n, vec3 v, vec3 l, float alpha) {
    const vec3 h = normalize(v + l);
    const float nh = clamp(dot(n, h), 0.0, 1.0), nv = max(dot(n, v), 1e-4), a2 = alpha * alpha;
    const float d = nh * nh * (a2 - 1.0) + 1.0;
    return smithG1(nv, alpha) * a2 / (PI * d * d) / (4.0 * nv);
}

// What is left of the light on that way, besides Fresnel's part: the shadowing of both directions, as in evaluateBrdf().
float mirrorShadowing(float nv, float nl, float alpha) {
    const float a2 = alpha * alpha, both = nv * sqrt(a2 + (1.0 - a2) * nl * nl) + nl * sqrt(a2 + (1.0 - a2) * nv * nv);
    return nl * (nv + sqrt(a2 + (1.0 - a2) * nv * nv)) / max(both, 1e-7);
}

#endif
