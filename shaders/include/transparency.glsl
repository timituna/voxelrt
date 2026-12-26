// Rays that go on through transparent materials (design v2 7, ADR-0031). Light passes straight through and
// takes the colour of the material with distance: no bending, no blur.
#ifndef VX_TRANSPARENCY_GLSL
#define VX_TRANSPARENCY_GLSL

#include "ripples.glsl"

struct Path {
    Ray ray;
    uint medium;       // kAir, or the material that the ray is in
    float distance;    // how far it may still go
};

// What is left of the light after this many voxels of the material.
vec3 tint(uint material, float distance) {
    const vec3 colour = clamp(materials[material].albedo, vec3(1e-3), vec3(1.0));
    return pow(colour, vec3(distance / materials[material].tintDistance));
}

// Straight on into the material.
void enter(inout Path path, Hit hit) {
    path.ray.origin = hit.position - sideOf(hit) * surfaceBias(hit.position, path.ray.origin);
    path.medium = hit.material;
    path.distance -= hit.t;
}

// Does the material go on in another volume where a ray leaves this one?
bool goesOn(uint material, vec3 place) {
    for (uint n = 0u; n < scene.nodeCount;) {
        const Node node = nodes[n];
        if (any(lessThan(place, node.lo)) || any(greaterThan(place, node.hi))) {
            n = node.next;
            continue;
        }
        ++n;
        if (node.instance == kNone || (instances[node.instance].flags & kWater) != 0u) continue;
        const vec3 local = (instances[node.instance].localFromWorld * vec4(place, 1.0)).xyz;
        if (materialAt(node.instance, ivec3(floor(local))) == material) return true;
    }
    return false;
}

bool bends(uint medium) {
    return (frame.options & kBendLight) != 0u && medium < kIgnoreTransparent && materials[medium].bending > 1.0;
}
float bendingOf(uint medium) {
    return bends(medium) ? materials[medium].bending : 1.0;
}

#include "photons.glsl"

// Follows the ray to the next surface: a change of material, seen from the air or from inside a material.
// Leaving a material into the air is not one. Tints `light` on the way. False: there is none, or `light` has become
// less than `darkest`.
// With `seesExits`, leaving a material that bends light is a surface, too: its material is kAir, and its normal points
// against the ray.
bool nextSurface(inout Path path, inout vec3 light, float darkest, bool seesExits, out Hit hit) {
    uint left = kAir;   // the material the ray has just come out of
    for (uint i = 0u; i < 16u; ++i) {
        Leave leave;
        const bool isHit = traceScene(path.ray, path.distance, path.medium, true, hit, leave);
        if (path.medium == kIgnoreTransparent) return isHit;
        if (path.medium == kAir) {
            if (!isHit) return false;
            // Two groups of the same material that touch are one solid, too.
            if (left == kAir || hit.t > 0.02 || hit.material != left) return true;
            enter(path, hit);
            left = kAir;
            continue;
        }
        const float inside = isHit ? min(hit.t, leave.t) : leave.t;
        light *= tint(path.medium, inside);
        if (largest(light) < darkest) return false;
        if (isHit && hit.t <= leave.t + kTouching) return true;   // straight into another material
        if (leave.t >= path.distance) return false;
        const vec3 position = path.ray.origin + path.ray.dir * leave.t;
        if (seesExits && bends(path.medium) && !goesOn(path.medium, position + leave.normal * 0.02)) {
            hit.t = leave.t;
            hit.position = position;
            hit.normal = hit.localNormal = -leave.normal;
            hit.rayOrigin = position - leave.normal * surfaceBias(position, path.ray.origin);
            hit.instance = kNone;
            hit.material = kAir;
            hit.medium = path.medium;
            return true;
        }
        path.ray.origin = position + leave.normal * surfaceBias(position, path.ray.origin);
        path.distance -= leave.t;
        left = path.medium;
        path.medium = kAir;
    }
    return false;
}

// The part of light that a smooth surface between two materials reflects. `eta`: bending in front of it, divided by that behind.
float reflectedPart(float cosine, float eta) {
    const float beyond = 1.0 - eta * eta * (1.0 - cosine * cosine);
    if (beyond <= 0.0) return 1.0;   // all of it: that is what a diver sees who looks up at a flat angle
    const float t = sqrt(beyond);
    const float a = (eta * cosine - t) / (eta * cosine + t), b = (cosine - eta * t) / (cosine + eta * t);
    return 0.5 * (a * a + b * b);
}

// Which way the surface of a transparent material faces for light. `distance`: how far away it is on the way to the camera.
// Ripples that are too small to be seen make it rougher.
vec3 facingOf(Hit hit, vec3 dir, float distance, inout Surface surface) {
    float unseen;
    const vec3 normal = rippledNormal(hit.material == kAir ? hit.medium : hit.material, hit.position, hit.normal, dir, distance, unseen);
    if (unseen > 0.0) surface.alpha = sqrt(surface.alpha * surface.alpha + unseen);
    return normal;
}

// What is reflected head-on where light bends, instead of `f0`.
vec3 bentF0(vec3 f0, Hit hit) {
    const float eta = bendingOf(hit.medium) / bendingOf(hit.material), root = (eta - 1.0) / (eta + 1.0);
    return eta != 1.0 ? vec3(root * root) : f0;
}

// Through the surface into the material behind it, which can be the air. `random` is for frosted glass.
void goThrough(inout Path path, Hit hit, vec3 normal, vec2 random) {
    const bool isExit = hit.material == kAir;
    const float eta = bendingOf(hit.medium) / bendingOf(hit.material);
    vec3 dir = eta != 1.0 ? refract(path.ray.dir, normal, eta) : path.ray.dir;   // roughness only blurs what is reflected
    if (dot(dir, dir) < 0.5) dir = path.ray.dir;
    if (!isExit && (frame.options & kFrostGlass) != 0u && materials[hit.material].frosting > 0.0) {
        const float f = materials[hit.material].frosting;
        const float z = 1.0 - 2.0 * random.x, phi = 2.0 * PI * random.y, r = sqrt(max(1.0 - z * z, 0.0));
        dir = normalize(dir + 0.8 * f * f * vec3(r * cos(phi), z, r * sin(phi)));
    }
    const vec3 side = sideOf(hit);
    const float inwards = dot(dir, side);
    if (inwards > -1e-3) dir = normalize(dir - (inwards + 1e-3) * side);
    path.ray.origin = hit.position - side * surfaceBias(hit.position, path.ray.origin);
    path.ray.dir = dir;
    path.medium = hit.material;   // kAir after an exit
    path.distance -= hit.t;
}

// What light does at a transparent surface.
const uint kReflected = 0u, kTransmitted = 1u, kScattered = 2u;   // scattered: by the part of the material that is not transparent

// Chooses one of them at random, turns the path that way, and makes up for the others. Scattered: the path stays where it is.
// `f0` and `diffuse` are those of the surface; `transmission` is the part that goes through.
uint passSurface(inout Path path, inout vec3 light, Hit hit, vec3 normal, Surface surface, float transmission, bool reflects, vec3 random) {
    const vec3 v = -path.ray.dir;
    const bool isExit = hit.material == kAir;
    const float eta = bendingOf(hit.medium) / bendingOf(hit.material);
    vec3 h = normal;
    if (reflects && !isExit && surface.alpha > 0.004) h = sampleVisibleNormal(normal, v, surface.alpha, random.yz);
    const vec3 side = sideOf(hit);
    if (dot(h, v) <= 0.0) h = side;
    const float cosine = clamp(dot(h, v), 0.0, 1.0);
    vec3 fresnel = eta != 1.0 ? vec3(reflectedPart(cosine, eta)) : isExit ? vec3(0.0) : fresnelSchlick(surface.f0, cosine);
    const vec3 mirrored = reflect(path.ray.dir, h);
    const bool canReflect = reflects && dot(mirrored, side) > 1e-3;
    if (eta == 1.0 || !isExit) fresnel *= canReflect ? 1.0 : 0.0;
    const vec3 through = (1.0 - fresnel) * transmission, scattered = isExit ? vec3(0.0) : (1.0 - fresnel) * surface.diffuse;
    const vec3 parts = vec3(largest(fresnel * light), largest(through * light), largest(scattered * light));
    const float all = parts.x + parts.y + parts.z;
    if (all <= 0.0) {
        light = vec3(0.0);
        return kTransmitted;
    }
    const float u = random.x * all;
    if (u < parts.x) {
        light *= fresnel * (all / parts.x);
        path.ray.origin = hit.rayOrigin;
        path.ray.dir = mirrored;
        path.distance -= hit.t;
        return kReflected;
    }
    if (u >= parts.x + parts.y && parts.z > 0.0) {
        light *= (1.0 - fresnel) * (all / parts.z);
        return kScattered;
    }
    light *= through * (all / parts.y);
    goThrough(path, hit, normal, random.yz);
    return kTransmitted;
}

// What arrives of `light`: nothing behind an opaque voxel, a tinted part behind glass, and nothing if that is less than
// `darkest`. With `leavesToPhotons`, light that photons bring to the surface is left out.
vec3 lightThrough(Hit hit, vec3 direction, float distance, vec3 light, float darkest, bool leavesToPhotons) {
    if (!TRANSPARENCY) return isOccluded(Ray(hit.rayOrigin, direction), distance) ? vec3(0.0) : light;
    Path path = Path(Ray(hit.rayOrigin, direction), hit.medium, distance);
    float straight = leavesToPhotons ? straightPart(hit.medium, hit.position) : 1.0;   // the one nearest to the light decides
    for (uint surfaces = 0u; surfaces <= frame.maxTransparentSurfaces; ++surfaces) {
        Hit blocker;
        if (!nextSurface(path, light, darkest, false, blocker)) return largest(light) < darkest ? vec3(0.0) : light * straight;
        const float transmission = transmissionOf(materialOf(blocker));
        if (transmission == 0.0) break;
        light *= transmission;
        if (leavesToPhotons && straightPart(blocker) < 1.0) straight = straightPart(blocker);
        enter(path, blocker);
    }
    return vec3(0.0);
}

#endif
