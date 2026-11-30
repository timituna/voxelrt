#pragma once
#include <cstdint>

#include "vrt/math.h"
#include "vxe/world_view.h"

// Ray traversal of the occupancy grid and physically based shading of cubes.
// Shared by the CPU and CUDA renderers: plain C++ that also compiles as CUDA
// device code, so no std::, no allocation, no recursion.
namespace vxe {

inline constexpr float kPi = 3.14159265358979f;

struct CubeHit {
    bool hit = false;
    IVec3 cell{};  // world position of the hit cube
    float t = 0.0f;
    vrt::Vec3 point{};
    vrt::Vec3 normal{0.0f, 1.0f, 0.0f};
    CubeId cube = kInvalidCube;
};

VRT_HD inline int clampCell(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Slab test against the grid box [0, dim] in grid-local space.
// entryAxis: axis of the face the ray enters through, -1 if it starts inside.
VRT_HD inline bool intersectBox(const float o[3], const float d[3], const float hi[3],
                                float& tEnter, float& tExit, int& entryAxis) {
    float tmin = 0.0f;
    float tmax = 1e30f;
    int axis = -1;
    for (int i = 0; i < 3; ++i) {
        if (fabsf(d[i]) < 1e-12f) {
            if (o[i] < 0.0f || o[i] > hi[i]) return false;
            continue;
        }
        float t1 = (0.0f - o[i]) / d[i];
        float t2 = (hi[i] - o[i]) / d[i];
        if (t1 > t2) {
            const float tmp = t1;
            t1 = t2;
            t2 = tmp;
        }
        if (t1 > tmin) {
            tmin = t1;
            axis = i;
        }
        if (t2 < tmax) tmax = t2;
        if (tmin > tmax) return false;
    }
    tEnter = tmin;
    tExit = tmax;
    entryAxis = axis;
    return true;
}

// Amanatides-Woo DDA over the occupancy grid, as a resumable walker so callers
// can skip cells (e.g. the inside of a water volume) and keep going. All t
// values are measured from ray.origin, so hit.t and hit.point are exact whether
// the ray starts inside or outside the grid.
struct GridWalker {
    int cell[3];
    int step[3];
    int dims[3];
    float tNext[3];
    float tDelta[3];
    float dir[3];
    float t = 0.0f;
    float tExit = 0.0f;
    float maxDistance = 0.0f;
    int axis = -1;  // axis crossed to enter the current cell (-1: ray started here)
    int stepsLeft = 0;
    bool started = false;

    VRT_HD bool init(const GridView& g, const vrt::Ray& ray, float maxDist) {
        if (g.bits == nullptr) return false;
        const float o[3] = {ray.origin.x - static_cast<float>(g.origin.x),
                            ray.origin.y - static_cast<float>(g.origin.y),
                            ray.origin.z - static_cast<float>(g.origin.z)};
        dir[0] = ray.direction.x;
        dir[1] = ray.direction.y;
        dir[2] = ray.direction.z;
        dims[0] = g.dimX;
        dims[1] = g.dimY;
        dims[2] = g.dimZ;
        const float hi[3] = {static_cast<float>(g.dimX), static_cast<float>(g.dimY),
                             static_cast<float>(g.dimZ)};
        float tEnter = 0.0f;
        if (!intersectBox(o, dir, hi, tEnter, tExit, axis)) return false;
        if (tEnter > maxDist || tExit < 0.0f) return false;
        maxDistance = maxDist;
        t = tEnter;
        for (int i = 0; i < 3; ++i) {
            cell[i] = clampCell(static_cast<int>(floorf(o[i] + dir[i] * t)), 0, dims[i] - 1);
            if (fabsf(dir[i]) < 1e-12f) {
                step[i] = 0;
                tNext[i] = 1e30f;
                tDelta[i] = 1e30f;
                continue;
            }
            step[i] = dir[i] > 0.0f ? 1 : -1;
            tDelta[i] = fabsf(1.0f / dir[i]);
            const float boundary = static_cast<float>(cell[i] + (step[i] > 0 ? 1 : 0));
            tNext[i] = (boundary - o[i]) / dir[i];
        }
        stepsLeft = dims[0] + dims[1] + dims[2] + 3;
        started = false;
        return true;
    }

    // Moves to the next occupied cell (the first call also checks the start
    // cell). Returns false once the ray leaves the grid or maxDistance.
    VRT_HD bool nextOccupied(const GridView& g) {
        if (started && !advance()) return false;
        started = true;
        while (stepsLeft-- > 0) {
            if (gridOccupied(g, cell[0], cell[1], cell[2])) return true;
            if (!advance()) return false;
        }
        return false;
    }

    VRT_HD bool advance() {
        int a = 0;
        if (tNext[1] < tNext[a]) a = 1;
        if (tNext[2] < tNext[a]) a = 2;
        if (step[a] == 0) return false;
        t = tNext[a];
        if (t > maxDistance || t > tExit) return false;
        cell[a] += step[a];
        if (cell[a] < 0 || cell[a] >= dims[a]) return false;
        tNext[a] += tDelta[a];
        axis = a;
        return true;
    }

    // Outward normal of the face the ray entered the current cell through.
    VRT_HD vrt::Vec3 entryNormal(vrt::Vec3 fallback) const {
        if (axis < 0) return fallback;
        vrt::Vec3 n{0.0f, 0.0f, 0.0f};
        const float sign = dir[axis] > 0.0f ? -1.0f : 1.0f;
        if (axis == 0) n.x = sign;
        if (axis == 1) n.y = sign;
        if (axis == 2) n.z = sign;
        return n;
    }
};

VRT_HD inline MaterialId cubeMaterial(const WorldView& w, CubeId id) {
    return id < w.cubeCount ? w.cubes[id].material : kInvalidMaterial;
}

// First cube along the ray. Cubes whose material is `skipMaterial` are passed
// through, which is how a ray travels inside a transparent volume.
VRT_HD inline CubeHit traceCubes(const WorldView& w, const vrt::Ray& ray, float maxDistance,
                                 MaterialId skipMaterial = kInvalidMaterial) {
    CubeHit hit;
    const GridView& g = w.grid;
    GridWalker walker;
    if (!walker.init(g, ray, maxDistance)) return hit;
    while (walker.nextOccupied(g)) {
        const IVec3 cell{walker.cell[0] + g.origin.x, walker.cell[1] + g.origin.y,
                         walker.cell[2] + g.origin.z};
        const CubeId id = findCube(w.table, cell);
        if (skipMaterial != kInvalidMaterial && cubeMaterial(w, id) == skipMaterial) continue;
        hit.hit = true;
        hit.cell = cell;
        hit.t = walker.t;
        hit.point = ray.origin + ray.direction * walker.t;
        hit.normal = walker.entryNormal(-ray.direction);
        hit.cube = id;
        return hit;
    }
    return hit;
}

// ---- environment ---------------------------------------------------------------

VRT_HD inline float saturate(float v) { return vrt::clampf(v, 0.0f, 1.0f); }
VRT_HD inline float smoothstepf(float a, float b, float x) {
    const float t = saturate((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

// Thin anti-aliased line every `count` steps of a [0,1) coordinate.
VRT_HD inline float gridLine(float u, float count, float width) {
    const float f = u * count;
    const float d = fabsf(f - floorf(f + 0.5f));  // distance to nearest line, in cells
    return 1.0f - smoothstepf(width * 0.5f, width, d);
}

// Sky gradient above the horizon; below it a darker ground hemisphere with a
// faint latitude/longitude grid. The grid is not geometry: it only gives
// mirrors and metals something to reflect, so empty space stays readable.
VRT_HD inline vrt::Vec3 environmentRadiance(const Environment& env, vrt::Vec3 dir) {
    const float y = dir.y;
    const vrt::Vec3 sky =
        vrt::lerp(env.skyHorizon, env.skyZenith, powf(saturate(y), env.skyExponent));
    vrt::Vec3 ground = vrt::lerp(env.skyHorizon * 0.35f, env.ground, smoothstepf(0.0f, 0.25f, -y));
    if (y < 0.0f && env.groundGrid) {
        const float azimuth = atan2f(dir.z, dir.x) * (0.5f / kPi) + 0.5f;  // 0..1
        const float elevation = asinf(saturate(-y)) * (2.0f / kPi);          // 0..1
        // Warm on one side, cool on the other: an asymmetric surround, so a
        // mirror never reflects exactly what is behind it.
        const float side = 0.5f + 0.5f * cosf(azimuth * 2.0f * kPi);
        const vrt::Vec3 cool{0.55f, 0.75f, 1.35f};
        const vrt::Vec3 warm{1.6f, 1.1f, 0.7f};
        ground = ground * vrt::lerp(cool, warm, side);
        const float lines =
            fmaxf(gridLine(azimuth, 24.0f, 0.03f), gridLine(elevation, 6.0f, 0.03f));
        const float lineFade = smoothstepf(0.0f, 0.08f, -y);  // no lines right at the horizon
        ground = vrt::lerp(ground, env.skyHorizon * 0.3f, 0.6f * lines * lineFade);
    }
    return vrt::lerp(ground, sky, smoothstepf(-0.02f, 0.02f, y));
}

// Cosine-weighted average of environmentRadiance around a normal (cheap analytic fit).
VRT_HD inline vrt::Vec3 environmentIrradiance(const Environment& env, vrt::Vec3 n) {
    const vrt::Vec3 up = vrt::lerp(env.skyHorizon, env.skyZenith, 0.6f);
    const vrt::Vec3 side = vrt::lerp(env.skyHorizon, env.ground, 0.5f);
    const vrt::Vec3 down = vrt::lerp(env.skyHorizon * 0.35f, env.ground, 0.7f);
    const float y = n.y;
    return y >= 0.0f ? vrt::lerp(side, up, y) : vrt::lerp(side, down, -y);
}

VRT_HD inline vrt::Vec3 backgroundRadiance(const Environment& env, vrt::Vec3 dir) {
    vrt::Vec3 color = environmentRadiance(env, dir);
    const vrt::Vec3 toSun = -env.sunDirection;
    const float c = vrt::dot(dir, toSun);
    const float disc = smoothstepf(0.9995f, 0.9998f, c) * 8.0f;
    const float glow = powf(fmaxf(c, 0.0f), 256.0f) * 0.25f;
    color += env.sunColor * (disc + glow);
    return color;
}

// ---- material model (metallic/roughness, GGX) ------------------------------------

struct SurfaceParams {
    vrt::Vec3 diffuseColor{};
    vrt::Vec3 f0{};
    float roughness = 0.5f;
    float alpha = 0.25f;
    vrt::Vec3 emission{};
    float opacity = 1.0f;
    vrt::Vec3 transmittance{};  // light let through one transparent volume
};

// Light that passes through a volume of this material: clear at opacity 0,
// tinted toward baseColor and dimmed as opacity rises, nothing at 1.
VRT_HD inline vrt::Vec3 materialTransmittance(const Material& m) {
    const float opacity = saturate(m.opacity);
    const vrt::Vec3 white{1.0f, 1.0f, 1.0f};
    const vrt::Vec3 tint = vrt::lerp(white, vrt::clamp01(m.baseColor), opacity);
    return tint * (1.0f - opacity);
}

VRT_HD inline SurfaceParams surfaceFromMaterial(const Material& m) {
    SurfaceParams s;
    const float metallic = saturate(m.metallic);
    const vrt::Vec3 base = vrt::clamp01(m.baseColor);
    const float dielectricF0 = 0.08f * saturate(m.specular);
    s.diffuseColor = base * (1.0f - metallic);
    s.f0 = vrt::lerp(vrt::Vec3{dielectricF0, dielectricF0, dielectricF0}, base, metallic);
    s.roughness = vrt::clampf(m.roughness, 0.02f, 1.0f);
    s.alpha = s.roughness * s.roughness;
    s.emission = m.emissiveColor * fmaxf(m.emissiveStrength, 0.0f);
    s.opacity = saturate(m.opacity);
    s.transmittance = materialTransmittance(m);
    return s;
}

VRT_HD inline vrt::Vec3 fresnelSchlick(vrt::Vec3 f0, float cosTheta) {
    const float k = powf(1.0f - saturate(cosTheta), 5.0f);
    return f0 + (vrt::Vec3{1.0f, 1.0f, 1.0f} - f0) * k;
}

VRT_HD inline float ggxD(float nDotH, float alpha) {
    const float a2 = alpha * alpha;
    const float denom = nDotH * nDotH * (a2 - 1.0f) + 1.0f;
    return a2 / (kPi * denom * denom);
}

VRT_HD inline float smithG(float nDotV, float nDotL, float alpha) {
    const float k = alpha * 0.5f;
    const float gv = nDotV / (nDotV * (1.0f - k) + k);
    const float gl = nDotL / (nDotL * (1.0f - k) + k);
    return gv * gl;
}

struct DirectLight {
    vrt::Vec3 diffuse{};
    vrt::Vec3 specular{};
};

// Direct light from the sun: Lambert diffuse + GGX specular, kept apart so
// transparent surfaces can scale only the diffuse part by their opacity.
VRT_HD inline DirectLight directSun(const SurfaceParams& s, vrt::Vec3 n, vrt::Vec3 v, vrt::Vec3 l,
                                    vrt::Vec3 sunColor) {
    DirectLight out;
    const float nDotL = vrt::dot(n, l);
    if (nDotL <= 0.0f) return out;
    const float nDotV = fmaxf(vrt::dot(n, v), 1e-4f);
    const vrt::Vec3 h = vrt::normalize(l + v);
    const float nDotH = saturate(vrt::dot(n, h));
    const float vDotH = saturate(vrt::dot(v, h));
    const vrt::Vec3 f = fresnelSchlick(s.f0, vDotH);
    const vrt::Vec3 specular =
        f * (ggxD(nDotH, s.alpha) * smithG(nDotV, nDotL, s.alpha) / (4.0f * nDotV * nDotL));
    const vrt::Vec3 kd = vrt::Vec3{1.0f, 1.0f, 1.0f} - f;
    out.diffuse = s.diffuseColor * kd * (sunColor * (nDotL / kPi));
    out.specular = specular * sunColor * nDotL;
    return out;
}

// Pre-integrated specular response for image-based light (Karis, "Physically
// Based Shading on Mobile"): how much of the environment a surface reflects.
VRT_HD inline vrt::Vec3 environmentBrdf(vrt::Vec3 f0, float roughness, float nDotV) {
    const float c0x = -1.0f, c0y = -0.0275f, c0z = -0.572f, c0w = 0.022f;
    const float c1x = 1.0f, c1y = 0.0425f, c1z = 1.04f, c1w = -0.04f;
    const float rx = roughness * c0x + c1x;
    const float ry = roughness * c0y + c1y;
    const float rz = roughness * c0z + c1z;
    const float rw = roughness * c0w + c1w;
    const float a004 = fminf(rx * rx, exp2f(-9.28f * nDotV)) * rx + ry;
    const float scale = -1.04f * a004 + rz;
    const float bias = 1.04f * a004 + rw;
    return f0 * scale + vrt::Vec3{bias, bias, bias};
}

VRT_HD inline vrt::Vec3 reflect(vrt::Vec3 d, vrt::Vec3 n) {
    return d - n * (2.0f * vrt::dot(d, n));
}

// How much sunlight reaches a point: 0 behind any solid cube, tinted and
// dimmed by each transparent volume on the way (a run of neighbouring cubes
// with the same material counts once).
VRT_HD inline vrt::Vec3 sunVisibility(const WorldView& w, const vrt::Ray& ray, float maxDistance) {
    vrt::Vec3 visibility{1.0f, 1.0f, 1.0f};
    const GridView& g = w.grid;
    GridWalker walker;
    if (!walker.init(g, ray, maxDistance)) return visibility;
    MaterialId previous = kInvalidMaterial;
    while (walker.nextOccupied(g)) {
        const IVec3 cell{walker.cell[0] + g.origin.x, walker.cell[1] + g.origin.y,
                         walker.cell[2] + g.origin.z};
        const MaterialId mid = cubeMaterial(w, findCube(w.table, cell));
        if (mid >= w.materialCount) return vrt::Vec3{};
        const Material& m = w.materials[mid];
        if (m.opacity >= 0.999f) return vrt::Vec3{};
        if (mid != previous) visibility = visibility * materialTransmittance(m);
        if (vrt::luminance(visibility) < 0.002f) return vrt::Vec3{};
        previous = mid;
    }
    return visibility;
}

struct ShadeSettings {
    int maxBounces = 4;          // reflection/transmission events after the primary hit
    int glossySamples = 8;       // reflection rays averaged on rough opaque surfaces
    float maxDistance = 4096.0f;
};

VRT_HD inline uint32_t hashU32(uint32_t h) {
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

// Local lighting at a hit: emission, sun (shadowed or tinted by transparent
// volumes) and diffuse sky light. Reflection/transmission is up to the caller.
struct ShadedHit {
    bool valid = false;
    SurfaceParams surface{};
    vrt::Vec3 local{};       // light leaving the surface toward the viewer, excl. reflections
    vrt::Vec3 specWeight{};  // fraction of incoming light reflected (environment BRDF)
    vrt::Vec3 reflectDir{};
    vrt::Vec3 blurredEnv{};  // environment seen in reflectDir, blurred by roughness
    vrt::Vec3 outside{};     // just above the hit face
    vrt::Vec3 inside{};      // just below the hit face
    MaterialId material = kInvalidMaterial;
};

VRT_HD inline ShadedHit shadeHit(const WorldView& w, const CubeHit& hit, const vrt::Ray& ray,
                                 const ShadeSettings& settings) {
    ShadedHit out;
    out.material = cubeMaterial(w, hit.cube);
    if (out.material >= w.materialCount) return out;
    const Environment& env = w.environment;
    const vrt::Vec3 white{1.0f, 1.0f, 1.0f};
    const vrt::Vec3 toSun = -env.sunDirection;
    const SurfaceParams s = surfaceFromMaterial(w.materials[out.material]);
    const vrt::Vec3 n = hit.normal;
    const vrt::Vec3 v = -ray.direction;
    const float nDotV = fmaxf(vrt::dot(n, v), 1e-4f);
    out.outside = hit.point + n * 1e-3f;
    out.inside = hit.point - n * 1e-3f;

    vrt::Vec3 local = s.emission * s.opacity;
    const vrt::Vec3 sun = sunVisibility(w, vrt::Ray{out.outside, toSun}, settings.maxDistance);
    if (vrt::luminance(sun) > 0.0f) {
        const DirectLight direct = directSun(s, n, v, toSun, env.sunColor);
        local += sun * (direct.diffuse * s.opacity + direct.specular);
    }
    out.specWeight = environmentBrdf(s.f0, s.roughness, nDotV);
    local += s.diffuseColor * (white - out.specWeight) * environmentIrradiance(env, n) * s.opacity;

    out.reflectDir = reflect(ray.direction, n);
    out.blurredEnv = vrt::lerp(environmentRadiance(env, out.reflectDir),
                               environmentIrradiance(env, out.reflectDir), s.roughness);
    out.local = local;
    out.surface = s;
    out.valid = true;
    return out;
}

// Single-path radiance: mirror-direction reflections and straight-through
// transmission. Rough surfaces fade from the traced reflection to the blurred
// environment. Used directly for secondary rays, and by radiance() below.
VRT_HD inline vrt::Vec3 radianceSinglePath(const WorldView& w, vrt::Ray ray,
                                           const ShadeSettings& settings, MaterialId medium,
                                           int maxBounces, bool primary) {
    const Environment& env = w.environment;
    const vrt::Vec3 white{1.0f, 1.0f, 1.0f};
    vrt::Vec3 color{};
    vrt::Vec3 throughput = white;
    for (int bounce = 0; bounce <= maxBounces; ++bounce) {
        const CubeHit hit = traceCubes(w, ray, settings.maxDistance, medium);
        if (!hit.hit) {
            const bool seesBackground = primary && bounce == 0;
            color += throughput * (seesBackground ? backgroundRadiance(env, ray.direction)
                                                  : environmentRadiance(env, ray.direction));
            break;
        }
        const ShadedHit sh = shadeHit(w, hit, ray, settings);
        if (!sh.valid) {
            color += throughput * vrt::Vec3{1.0f, 0.0f, 1.0f};  // grid/table out of sync
            break;
        }
        color += throughput * sh.local;
        if (sh.surface.opacity < 0.999f) {
            // Transparent: reflection from the environment, then continue
            // straight through, skipping the rest of this volume.
            color += throughput * sh.specWeight * sh.blurredEnv;
            throughput = throughput * (white - sh.specWeight) * sh.surface.transmittance;
            ray = vrt::Ray{sh.inside, ray.direction};
            medium = sh.material;
        } else {
            const float blur = smoothstepf(0.15f, 0.75f, sh.surface.roughness);
            color += throughput * sh.specWeight * sh.blurredEnv * blur;
            throughput = throughput * sh.specWeight * (1.0f - blur);
            // `medium` is kept: a reflection off the floor of a pool starts and
            // stays inside the water, so it must keep skipping the water cubes.
            ray = vrt::Ray{sh.outside, sh.reflectDir};
        }
        if (vrt::luminance(throughput) < 0.01f) break;
    }
    return color;
}

// Full pixel radiance. Like radianceSinglePath, except that on rough opaque
// surfaces the reflection is the average of several rays spread over a cone
// that widens with roughness, so brushed metal blurs what it reflects instead
// of mirroring it. The spread pattern is fixed per pixel (pixelSeed), so the
// image is stable from frame to frame and identical on CPU and GPU.
VRT_HD inline vrt::Vec3 radiance(const WorldView& w, vrt::Ray ray, const ShadeSettings& settings,
                                 uint32_t pixelSeed = 0) {
    const Environment& env = w.environment;
    const vrt::Vec3 white{1.0f, 1.0f, 1.0f};
    vrt::Vec3 color{};
    vrt::Vec3 throughput = white;
    MaterialId medium = kInvalidMaterial;
    for (int bounce = 0; bounce <= settings.maxBounces; ++bounce) {
        const CubeHit hit = traceCubes(w, ray, settings.maxDistance, medium);
        if (!hit.hit) {
            color += throughput * (bounce == 0 ? backgroundRadiance(env, ray.direction)
                                               : environmentRadiance(env, ray.direction));
            break;
        }
        const ShadedHit sh = shadeHit(w, hit, ray, settings);
        if (!sh.valid) {
            color += throughput * vrt::Vec3{1.0f, 0.0f, 1.0f};
            break;
        }
        color += throughput * sh.local;
        const float roughness = sh.surface.roughness;
        if (sh.surface.opacity < 0.999f) {
            color += throughput * sh.specWeight * sh.blurredEnv;
            throughput = throughput * (white - sh.specWeight) * sh.surface.transmittance;
            ray = vrt::Ray{sh.inside, ray.direction};
            medium = sh.material;
        } else if (roughness > 0.08f && roughness < 0.85f && settings.glossySamples > 1) {
            // Glossy: average reflection rays over a cone around the mirror
            // direction (Vogel spiral, rotated per pixel), then stop here.
            const vrt::Vec3 r = sh.reflectDir;
            const vrt::Vec3 helper =
                fabsf(r.y) < 0.9f ? vrt::Vec3{0.0f, 1.0f, 0.0f} : vrt::Vec3{1.0f, 0.0f, 0.0f};
            const vrt::Vec3 t1 = vrt::normalize(vrt::cross(helper, r));
            const vrt::Vec3 t2 = vrt::cross(r, t1);
            const float spread = 2.0f * roughness * roughness;  // tan of the cone half-angle
            const float rotation =
                static_cast<float>(hashU32(pixelSeed * 9781u + static_cast<uint32_t>(bounce)) &
                                   0xffffu) *
                (2.0f * kPi / 65536.0f);
            const int samples = settings.glossySamples;
            const int remaining = settings.maxBounces - bounce - 1;
            vrt::Vec3 sum{};
            for (int i = 0; i < samples; ++i) {
                const float radius =
                    sqrtf((static_cast<float>(i) + 0.5f) / static_cast<float>(samples)) * spread;
                const float angle = static_cast<float>(i) * 2.39996323f + rotation;
                vrt::Vec3 d = vrt::normalize(r + t1 * (cosf(angle) * radius) +
                                             t2 * (sinf(angle) * radius));
                const float below = vrt::dot(d, hit.normal);
                if (below < 0.0f) d = d - hit.normal * (2.0f * below);  // keep it above the face
                sum += remaining >= 0
                           ? radianceSinglePath(w, vrt::Ray{sh.outside, d}, settings, medium,
                                                remaining, false)
                           : environmentRadiance(env, d);
            }
            color += throughput * sh.specWeight * sum * (1.0f / static_cast<float>(samples));
            break;
        } else {
            const float blur = smoothstepf(0.15f, 0.75f, roughness);
            color += throughput * sh.specWeight * sh.blurredEnv * blur;
            throughput = throughput * sh.specWeight * (1.0f - blur);
            ray = vrt::Ray{sh.outside, sh.reflectDir};
        }
        if (vrt::luminance(throughput) < 0.01f) break;
    }
    return color;
}

// ACES filmic fit + sRGB encoding.
VRT_HD inline float acesFilm(float x) {
    const float a = x * (2.51f * x + 0.03f);
    const float b = x * (2.43f * x + 0.59f) + 0.14f;
    return saturate(a / b);
}

VRT_HD inline uint8_t encodeSrgb8(float linear) {
    const float c = saturate(linear);
    const float s = c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(s * 255.0f + 0.5f);
}

VRT_HD inline void writePixel(uint8_t* pixel, vrt::Vec3 color, float exposure) {
    pixel[0] = encodeSrgb8(acesFilm(color.x * exposure));
    pixel[1] = encodeSrgb8(acesFilm(color.y * exposure));
    pixel[2] = encodeSrgb8(acesFilm(color.z * exposure));
    pixel[3] = 255;
}

}  // namespace vxe
