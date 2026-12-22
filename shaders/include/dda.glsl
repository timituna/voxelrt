// Voxel traversal (Amanatides & Woo 1987) with a coarse occupancy skip: one byte per 8^3 brick says
// whether the brick contains anything, so empty space is crossed a brick at a time.
#ifndef VX_DDA_GLSL
#define VX_DDA_GLSL

struct GridHit {
    float t;
    uint material;
    vec3 normal;   // axis-aligned, in grid space
};

// One-hot mask of the smallest component (exactly one axis, also on ties).
vec3 minAxis(vec3 v) {
    if (v.x < v.y) return v.x < v.z ? vec3(1, 0, 0) : vec3(0, 0, 1);
    return v.y < v.z ? vec3(0, 1, 0) : vec3(0, 0, 1);
}

// Walks the ray o + t*d through a grid of unit cells spanning [0, dims). `d` need not be normalized,
// and t keeps the caller's units. Distances are always computed from the ray origin, never summed up,
// so there is no drift. Returns false if nothing is hit in [0, tMax] or maxSteps runs out.
bool traceGrid(vec3 o, vec3 d, ivec3 dims, float tMax, uint maxSteps, out GridHit hit) {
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
    for (uint i = 0u; i < maxSteps; ++i) {
        const ivec3 here = cell / int(kBrick);
        if (here != brick) {
            brick = here;
            occupied = texelFetch(voxelOccupancy, brick, 0).r != 0u;
        }

        if (occupied) {
            const uint material = texelFetch(voxelCells, cell, 0).r;
            if (material != 0u) {
                hit.t = t;
                hit.material = material;
                hit.normal = -axis * vec3(stepDir);
                return true;
            }
            const vec3 tNext = (vec3(cell + forward) - o) * inv;
            axis = minAxis(tNext);
            t = dot(tNext, axis);
            cell += ivec3(axis) * stepDir;
        } else {
            // Leave the whole brick through its nearest far face.
            const ivec3 base = brick * int(kBrick);
            const vec3 tNext = (vec3(base + forward * int(kBrick)) - o) * inv;
            axis = minAxis(tNext);
            t = dot(tNext, axis);
            const ivec3 inside = clamp(ivec3(floor(o + safe * t)), base, base + int(kBrick) - 1);
            const ivec3 beyond = base + forward * (int(kBrick) + 1) - 1;   // first cell of the next brick
            cell = ivec3(mix(vec3(inside), vec3(beyond), axis));
        }
        if (t >= tExit || any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, dims))) return false;
    }
    return false;
}

bool traceModel(uint index, Ray ray, float tMax, out GridHit hit) {
    // The direction is not renormalized, so t stays a world-space distance under any model scale.
    const float toCells = 1.0 / models[index].cellSize;
    const vec3 o = (models[index].localFromWorld * vec4(ray.origin, 1.0)).xyz * toCells;
    const vec3 d = (models[index].localFromWorld * vec4(ray.dir, 0.0)).xyz * toCells;
    return traceGrid(o, d, ivec3(models[index].dims), tMax, scene.maxSteps, hit);
}

// Nearest hit over all models. v1 has one; v2 only makes modelCount larger.
bool traceScene(Ray ray, float tMax, out Hit hit) {
    bool found = false;
    vec3 gridNormal = vec3(0.0);
    hit.t = tMax;
    for (uint m = 0u; m < scene.modelCount; ++m) {
        GridHit candidate;
        if (!traceModel(m, ray, hit.t, candidate)) continue;
        found = true;
        hit.t = candidate.t;
        hit.model = m;
        hit.material = candidate.material;
        gridNormal = candidate.normal;
    }
    if (!found) return false;

    const vec3 worldNormal = (models[hit.model].worldFromLocal * vec4(gridNormal, 0.0)).xyz;
    const float scale = length(worldNormal);   // uniform scale: the length of any transformed unit axis
    hit.normal = worldNormal / scale;
    hit.cellWorld = scale * models[hit.model].cellSize;
    hit.position = ray.origin + hit.t * ray.dir;
    const vec3 magnitude = abs(hit.position) + abs(ray.origin);
    const float bias = 2e-3 * hit.cellWorld + 1e-6 * (magnitude.x + magnitude.y + magnitude.z);
    hit.rayOrigin = hit.position + hit.normal * bias;
    return true;
}

bool isOccluded(Ray ray, float tMax) {
    for (uint m = 0u; m < scene.modelCount; ++m) {
        GridHit hit;
        if (traceModel(m, ray, tMax, hit)) return true;
    }
    return false;
}

#endif
