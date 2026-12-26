// Rays that go on through transparent materials (design v2 7, ADR-0031). Light passes straight through and
// takes the colour of the material with distance: no bending, no blur.
#ifndef VX_TRANSPARENCY_GLSL
#define VX_TRANSPARENCY_GLSL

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

// Where a ray goes after a transparent surface. Refraction later changes the direction here.
vec3 directionAfter(vec3 direction, Hit hit) {
    return direction;
}

void enter(inout Path path, Hit hit) {
    path.ray.origin = hit.position - hit.normal * surfaceBias(hit.position, path.ray.origin);
    path.ray.dir = directionAfter(path.ray.dir, hit);
    path.medium = hit.material;
    path.distance -= hit.t;
}

// Follows the ray to the next surface: a change of material, seen from the air or from inside a material.
// Leaving a material into the air is not one. Tints `light` on the way. False: there is none, or `light` has become
// less than `darkest`.
bool nextSurface(inout Path path, inout vec3 light, float darkest, out Hit hit) {
    uint left = kAir;   // the material the ray has just come out of
    for (uint i = 0u; i < 16u; ++i) {
        Leave leave;
        const bool isHit = traceScene(path.ray, path.distance, path.medium, true, hit, leave);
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
        path.ray.origin = position + leave.normal * surfaceBias(position, path.ray.origin);
        path.distance -= leave.t;
        left = path.medium;
        path.medium = kAir;
    }
    return false;
}

// What arrives of `light`: nothing behind an opaque voxel, a tinted part behind glass, and nothing if that is less than
// `darkest`.
vec3 lightThrough(Hit hit, vec3 direction, float distance, vec3 light, float darkest) {
    if (!TRANSPARENCY) return isOccluded(Ray(hit.rayOrigin, direction), distance) ? vec3(0.0) : light;
    Path path = Path(Ray(hit.rayOrigin, direction), hit.medium, distance);
    for (uint surfaces = 0u; surfaces <= frame.maxTransparentSurfaces; ++surfaces) {
        Hit blocker;
        if (!nextSurface(path, light, darkest, blocker)) return largest(light) < darkest ? vec3(0.0) : light;
        const float transmission = transmissionOf(materialOf(blocker));
        if (transmission == 0.0) break;
        light *= transmission;
        enter(path, blocker);
    }
    return vec3(0.0);
}

#endif
