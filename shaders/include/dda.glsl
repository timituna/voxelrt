// Voxel traversal (Amanatides & Woo 1987) with a coarse occupancy skip: one byte per 8^3 brick says
// whether the brick contains anything, so empty space is crossed a brick at a time.
#ifndef VX_DDA_GLSL
#define VX_DDA_GLSL

struct GridHit {
    float t;
    uint slot;     // palette slot
    ivec3 cell;
    vec3 normal;   // axis-aligned, in grid space
};

// Where a ray that starts inside a transparent material leaves it (design v2 7.1).
struct Leave {
    float t;
    vec3 normal;   // outwards, in grid space
};

// Does a voxel stop a ray that travels through `medium`? Voxels of the same material are one solid.
bool isSurface(uint paletteOffset, uint slot, uint medium) {
    if (!TRANSPARENCY || medium == kAir) return true;
    const uint material = palettes[paletteOffset + slot];
    if (medium == kIgnoreTransparent) return transmissionOf(materials[material]) == 0.0;
    return material != medium;
}

// One-hot mask of the smallest component (exactly one axis, also on ties).
vec3 minAxis(vec3 v) {
    if (v.x < v.y) return v.x < v.z ? vec3(1, 0, 0) : vec3(0, 0, 1);
    return v.y < v.z ? vec3(0, 1, 0) : vec3(0, 0, 1);
}

// Walks the ray o + t*d through a grid of unit cells spanning [0, dims). `d` need not be normalized,
// and t keeps the caller's units. Distances are always computed from the ray origin, never summed up,
// so there is no drift. Returns false if nothing is hit in [0, tMax] or maxSteps runs out.
// `leave` is set if the ray starts in this grid, inside the medium; otherwise leave.t is 0.
bool traceGrid(uint image, uint paletteOffset, vec3 o, vec3 d, ivec3 dims, float tMax, uint maxSteps, uint medium,
               out GridHit hit, out Leave leave) {
    leave = Leave(0.0, vec3(0.0));
    const vec3 safe = vec3(abs(d.x) < 1e-20 ? 1e-20 : d.x,
                           abs(d.y) < 1e-20 ? 1e-20 : d.y,
                           abs(d.z) < 1e-20 ? 1e-20 : d.z);
    const vec3 inv = 1.0 / safe;
    const vec3 lo = -o * inv;
    const vec3 hi = (vec3(dims) - o) * inv;
    const vec3 near = min(lo, hi);
    const vec3 far = max(lo, hi);
    const float tBox = max(near.x, max(near.y, near.z));
    const float tExit = min(tMax, min(far.x, min(far.y, far.z)));
    float t = max(tBox, 0.0);
    if (t >= tExit) return false;

    const ivec3 forward = ivec3(greaterThan(safe, vec3(0.0)));   // 1 where the ray goes up the axis
    const ivec3 stepDir = forward * 2 - 1;

    // The axis we last crossed: the entry face, or the dominant direction when starting inside.
    vec3 axis = tBox > 0.0 ? minAxis(-near) : minAxis(-abs(safe));
    ivec3 cell = clamp(ivec3(floor(o + safe * t)), ivec3(0), dims - 1);
    if (tBox > 0.0) {
        const ivec3 entry = (1 - forward) * (dims - 1);
        cell = ivec3(mix(vec3(cell), vec3(entry), axis));
    }

    ivec3 brick = ivec3(-1);
    bool occupied = false;
    bool inMedium = TRANSPARENCY && medium < kMaxMaterials && tBox <= 0.0;
    for (uint i = 0u; i < maxSteps; ++i) {
        const ivec3 here = cell / int(kBrick);
        if (here != brick) {
            brick = here;
            occupied = texelFetch(voxelOccupancy[nonuniformEXT(image)], brick, 0).r != 0u;
        }

        if (occupied) {
            const uint slot = texelFetch(voxelCells[nonuniformEXT(image)], cell, 0).r;
            const bool stops = slot != 0u && isSurface(paletteOffset, slot, medium);
            if (inMedium && (slot == 0u || stops)) {
                leave = Leave(t, axis * vec3(stepDir));
                inMedium = false;
            }
            if (stops) {
                hit.t = t;
                hit.slot = slot;
                hit.cell = cell;
                hit.normal = -axis * vec3(stepDir);
                return true;
            }
            const vec3 tNext = (vec3(cell + forward) - o) * inv;
            axis = minAxis(tNext);
            t = dot(tNext, axis);
            cell += ivec3(axis) * stepDir;
        } else {
            if (inMedium) {
                leave = Leave(t, axis * vec3(stepDir));
                inMedium = false;
            }
            // Leave the whole brick through its nearest far face.
            const ivec3 base = brick * int(kBrick);
            const vec3 tNext = (vec3(base + forward * int(kBrick)) - o) * inv;
            axis = minAxis(tNext);
            t = dot(tNext, axis);
            const ivec3 inside = clamp(ivec3(floor(o + safe * t)), base, base + int(kBrick) - 1);
            const ivec3 beyond = base + forward * (int(kBrick) + 1) - 1;   // first cell of the next brick
            cell = ivec3(mix(vec3(inside), vec3(beyond), axis));
        }
        if (t >= tExit || any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, dims))) break;
    }
    if (inMedium) leave = Leave(min(t, tExit), axis * vec3(stepDir));
    return false;
}

bool traceModel(uint index, Ray ray, float tMax, uint medium, out GridHit hit, out Leave leave) {
    const vec3 o = (models[index].localFromWorld * vec4(ray.origin, 1.0)).xyz;
    const vec3 d = (models[index].localFromWorld * vec4(ray.dir, 0.0)).xyz;
    return traceGrid(models[index].imageIndex, models[index].paletteOffset, o, d, ivec3(models[index].dims), tMax, scene.maxSteps,
                     medium, hit, leave);
}

// Far enough from a surface to be on the right side of it, whatever the rounding.
float surfaceBias(vec3 a, vec3 b) {
    const vec3 magnitude = abs(a) + abs(b);
    return 2e-3 + 1e-6 * (magnitude.x + magnitude.y + magnitude.z);
}

// Nearest hit over all models. traceGrid leaves at once when the ray misses the model's box or enters it
// behind the nearest hit so far. On ties the first model wins, so their order is stable (design v2 6.1).
bool traceScene(Ray ray, float tMax, uint medium, out Hit hit, out Leave leave) {
    bool found = false;
    vec3 gridNormal = vec3(0.0);
    hit.t = tMax;
    hit.medium = medium;
    leave = Leave(0.0, vec3(0.0));
    for (uint m = 0u; m < scene.modelCount; ++m) {
        GridHit candidate;
        Leave end;
        const bool isHit = traceModel(m, ray, hit.t, medium, candidate, end);
        if (TRANSPARENCY && end.t > leave.t) leave = Leave(end.t, (models[m].worldFromLocal * vec4(end.normal, 0.0)).xyz);
        if (!isHit) continue;
        found = true;
        hit.t = candidate.t;
        hit.model = m;
        hit.slot = candidate.slot;
        hit.cell = candidate.cell;
        gridNormal = candidate.normal;
    }
    if (!found) return false;

    hit.normal = (models[hit.model].worldFromLocal * vec4(gridNormal, 0.0)).xyz;
    hit.position = ray.origin + hit.t * ray.dir;
    hit.rayOrigin = hit.position + hit.normal * surfaceBias(hit.position, ray.origin);
    return true;
}
bool traceScene(Ray ray, float tMax, uint medium, out Hit hit) {
    Leave leave;
    return traceScene(ray, tMax, medium, hit, leave);
}

bool isOccluded(Ray ray, float tMax) {
    for (uint m = 0u; m < scene.modelCount; ++m) {
        GridHit hit;
        Leave leave;
        if (traceModel(m, ray, tMax, kAir, hit, leave)) return true;
    }
    return false;
}

#endif
