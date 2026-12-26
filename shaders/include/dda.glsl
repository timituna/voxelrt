// Voxel traversal (Amanatides & Woo 1987) in four steps: empty regions, chunks and bricks are crossed together with what is empty
// around them, and so is the empty part of a brick above, below or beside all that is in it. Only the rest is crossed cell by cell.
#ifndef VX_DDA_GLSL
#define VX_DDA_GLSL

struct GridHit {
    float t;
    uint material;
    ivec3 cell;    // of the world; of the volume itself if that is turned
    vec3 normal;   // one of the six directions of the volume's cells
};

// Where a ray that starts inside a transparent material leaves it (design v2 7.1).
struct Leave {
    float t;
    vec3 normal;   // outwards
};

// A surface at most this far behind the place where a ray leaves a material touches it.
const float kTouching = 1e-4;

// What every volume needs to know about a ray.
struct GridRay {
    vec3 origin, dir;   // dir without zeros
    vec3 inv;           // 1 / dir
    ivec3 forward;      // 1 where the ray goes up the axis
};
GridRay gridRay(Ray ray) {
    GridRay r;
    r.origin = ray.origin;
    r.dir = vec3(abs(ray.dir.x) < 1e-20 ? 1e-20 : ray.dir.x,
                 abs(ray.dir.y) < 1e-20 ? 1e-20 : ray.dir.y,
                 abs(ray.dir.z) < 1e-20 ? 1e-20 : ray.dir.z);
    r.inv = 1.0 / r.dir;
    r.forward = ivec3(greaterThan(r.dir, vec3(0.0)));
    return r;
}

// Does a voxel stop a ray that travels through `medium`? Voxels of the same material are one solid.
bool isSurface(uint material, uint medium) {
    if (!TRANSPARENCY || medium == kAir) return true;
    if (medium == kIgnoreTransparent) return transmissionOf(materials[material]) == 0.0;
    return material != medium;
}

// One-hot mask of the axis whose face is crossed first or last. Of faces at the same distance, z comes before y before x:
// always, or a ray could take another way past an edge if the voxels were divided into other blocks.
vec3 minAxis(vec3 v) {
    if (v.x < v.y) return v.x < v.z ? vec3(1, 0, 0) : vec3(0, 0, 1);
    return v.y < v.z ? vec3(0, 1, 0) : vec3(0, 0, 1);
}
vec3 maxAxis(vec3 v) {
    if (v.x >= v.y) return v.x >= v.z ? vec3(1, 0, 0) : vec3(0, 0, 1);
    return v.y >= v.z ? vec3(0, 1, 0) : vec3(0, 0, 1);
}

// The material at a place of a volume, in its own cells. 0: there is no voxel.
uint materialAt(uint instance, ivec3 local) {
    const ivec3 here = local >> 5;
    const uvec3 r = uvec3((here >> 3) - instances[instance].regionMin);
    const uvec3 dims = instances[instance].regionDims;
    if (any(greaterThanEqual(r, dims))) return 0u;
    const uint page = chunkTable[instances[instance].directory + r.x + dims.x * (r.y + dims.y * r.z)];
    const uvec3 c = uvec3(here) & 7u;
    const uint stored = (page & kEmpty) != 0u ? page : chunkTable[page + c.x + 8u * (c.y + 8u * c.z)];
    if ((stored & kUniform) != 0u) return stored & 0xFFFFu;
    if ((stored & kEmpty) != 0u) return 0u;
    const uvec3 b = uvec3(local >> 3) & 3u, p = uvec3(local) & 7u;
    const uint at = (b.x + 4u * (b.y + 4u * b.z)) * 512u + p.x + 8u * (p.y + 8u * p.z);
    return (chunkCells[stored * 16384u + (at >> 1)] >> ((at & 1u) * 16u)) & 0xFFFFu;
}

// Set when a ray had to give up after Frame::maxSteps: nobody knows what is there.
bool ranOut = false;

// While a ray comes from the camera and something must not be in its way (design v3 7.3).
bool isFromCamera = false;

// Of all voxels in one cell of the world, the one with the highest priority is there, and the others are not seen
// (design v2.5 3.3). A ray from outside meets all of them at the same distance. Only one that comes through
// something transparent has to ask: it is in the cell already.
bool isCovered(ivec3 cell, uint priority) {
    const vec3 middle = vec3(cell) + 0.5;
    const uint without = kWater | kTurned | (isFromCamera ? kNotForCamera : 0u);
    for (uint n = 0u; n < scene.nodeCount;) {
        const Node node = nodes[n];
        if (any(lessThan(middle, node.lo)) || any(greaterThan(middle, node.hi))) {
            n = node.next;
            continue;
        }
        ++n;
        if (node.instance != kNone && instances[node.instance].priority > priority && (instances[node.instance].flags & without) == 0u &&
            materialAt(node.instance, cell - ivec3(instances[node.instance].worldFromLocal[3].xyz)) != 0u) return true;
    }
    return false;
}

// The cell that a ray is in when it crosses a face of this axis at t. The place alone is not enough: it is rounded, and
// near an edge the ray could get past the two cells that meet there. What counts is which faces it crossed before.
ivec3 cellAt(GridRay ray, float t, vec3 axis) {
    const ivec3 cell = ivec3(floor(ray.origin + ray.dir * t));
    const vec3 entered = (vec3(cell + 1 - ray.forward) - ray.origin) * ray.inv;
    const vec3 left = (vec3(cell + ray.forward) - ray.origin) * ray.inv;
    const ivec3 isBeforeAxis = ivec3(0, int(axis.x), 1 - int(axis.z)); // at the same distance, see minAxis()
    const ivec3 hasLeft = ivec3(lessThan(left, vec3(t))) | (ivec3(equal(left, vec3(t))) & isBeforeAxis);
    const ivec3 hasEntered = ivec3(lessThan(entered, vec3(t))) | (ivec3(equal(entered, vec3(t))) & isBeforeAxis);
    return cell + (hasLeft + hasEntered - 1) * (ray.forward * 2 - 1);
}

// How far the box around an empty block goes on, in blocks: down and up each axis. See kEmpty.
ivec3 emptyBelow(uint code) { return ivec3(uvec3(code) >> uvec3(0u, 10u, 20u) & 31u); }
ivec3 emptyAbove(uint code) { return ivec3(uvec3(code) >> uvec3(5u, 15u, 25u) & 31u); }

// Walks a ray through the cells of one volume, which lie in the box of `node`. Returns false if nothing is hit
// in [0, tMax] or maxSteps runs out. Distances are always computed from the ray origin and the cells of the
// world, never summed up: there is no drift, and faces in the same place have exactly the same distance in
// every volume.
// Rays are turned into the space of a volume that is not on the grid; distances stay the same.
// `leave` is set if the ray starts in this volume, inside the medium; otherwise leave.t is 0.
bool traceVolume(Node node, GridRay ray, float tMax, uint medium, bool endsWithMedium, out GridHit hit, out Leave leave) {
    leave = Leave(0.0, vec3(0.0));
    const uint flags = instances[node.instance].flags;
    const bool isTurned = (flags & kTurned) != 0u;
    ivec3 boxLo = ivec3(node.lo), boxHi = ivec3(node.hi);
    ivec3 origin = ivec3(instances[node.instance].worldFromLocal[3].xyz);
    if (isTurned) {
        const mat4 m = instances[node.instance].localFromWorld;
        ray = gridRay(Ray((m * vec4(ray.origin, 1.0)).xyz, mat3(m) * ray.dir));
        boxLo = instances[node.instance].boxLo;
        boxHi = instances[node.instance].boxHi;
        origin = ivec3(0);
    }
    const vec3 lo = (vec3(boxLo) - ray.origin) * ray.inv;
    const vec3 hi = (vec3(boxHi) - ray.origin) * ray.inv;
    const vec3 near = min(lo, hi);
    const vec3 far = max(lo, hi);
    const float tBox = max(near.x, max(near.y, near.z));
    const float tExit = min(far.x, min(far.y, far.z));
    float t = max(tBox, 0.0);
    if (t >= tExit || t > tMax) return false;

    const ivec3 regionMin = instances[node.instance].regionMin;
    const uvec3 regionDims = instances[node.instance].regionDims;
    const uint directory = instances[node.instance].directory;
    const ivec3 stepDir = ray.forward * 2 - 1;

    // The axis we last crossed: the entry face, or the dominant direction when starting inside.
    vec3 axis = tBox > 0.0 ? maxAxis(near) : minAxis(-abs(ray.dir));
    ivec3 cell = clamp(tBox > 0.0 ? cellAt(ray, t, axis) : ivec3(floor(ray.origin)), boxLo, boxHi - 1); // of the world
    if (tBox > 0.0) {
        const ivec3 entry = mix(boxHi - 1, boxLo, equal(ray.forward, ivec3(1)));
        cell = ivec3(mix(vec3(cell), vec3(entry), axis));
    }

    ivec3 chunk = ivec3(0x7FFFFFFF);
    uint page = 0u;               // of the region, see VolumeInstance
    uint stored = kEmpty;         // the entry of the chunk, or that of the region if there is nothing in it
    bool inMedium = TRANSPARENCY && medium < kIgnoreTransparent && tBox <= 0.0;
    const bool mayBeCovered = TRANSPARENCY && medium != kAir && !isTurned && (flags & kMayBeCovered) != 0u;
    for (uint i = 0u; i < frame.maxSteps; ++i) {
        const ivec3 local = cell - origin;
        const ivec3 here = local >> 5;
        if (here != chunk) {
            chunk = here;
            const uvec3 r = uvec3((here >> 3) - regionMin);
            page = chunkTable[directory + r.x + regionDims.x * (r.y + regionDims.y * r.z)];
            const uvec3 c = uvec3(here) & 7u;
            stored = (page & kEmpty) != 0u ? page : chunkTable[page + c.x + 8u * (c.y + 8u * c.z)];
        }
        // The block around the cell in which all cells are the same: the whole region or chunk, an empty brick, the
        // empty part of a brick, or just the cell. Empty regions, chunks and bricks are taken together.
        int size = (page & kEmpty) != 0u ? int(kRegion * kChunk) : int(kChunk);
        ivec3 blockLo = ivec3(0), blockHi = ivec3(0); // of a part of a brick; in the brick
        uint empty = 0u;
        uint material = 0u;
        if ((stored & kUniform) != 0u) {
            material = stored & 0xFFFFu;
        } else if ((stored & kEmpty) != 0u) {
            empty = stored;
        } else {
            const uvec3 b = uvec3(local >> 3) & 3u;
            const uint brick = b.x + 4u * (b.y + 4u * b.z);
            size = int(kBrick);
            const uint filled = chunkBricks[stored].filled[brick];
            if ((filled & kEmpty) != 0u) {
                empty = filled;
            } else {
                const uvec3 p = uvec3(local) & 7u;
                const uvec3 first = uvec3(filled) >> uvec3(0u, 3u, 6u) & 7u;
                const uvec3 last = uvec3(filled) >> uvec3(9u, 12u, 15u) & 7u;
                const bvec3 isBefore = lessThan(p, first), isAfter = greaterThan(p, last);
                if (any(isBefore) || any(isAfter)) {
                    // Flat ground is the most frequent reason: look at y first.
                    const int a = isBefore.y || isAfter.y ? 1 : isBefore.x || isAfter.x ? 0 : 2;
                    blockHi = ivec3(kBrick);
                    if (isBefore[a]) blockHi[a] = int(first[a]);
                    else blockLo[a] = int(last[a]) + 1;
                } else {
                    const uint at = brick * 512u + p.x + 8u * (p.y + 8u * p.z);
                    material = (chunkCells[stored * 16384u + (at >> 1)] >> ((at & 1u) * 16u)) & 0xFFFFu;
                    size = 1;
                }
            }
        }
        bool stops = material != 0u && isSurface(material, medium);
        if (stops && mayBeCovered && isCovered(cell, instances[node.instance].priority)) {
            stops = false;
            material = 0u;
            size = 1;
        }
        if (inMedium && (material == 0u || stops)) {
            leave = Leave(t, axis * vec3(stepDir));
            inMedium = false;
            if (endsWithMedium && t > 0.0) tMax = min(tMax, t + kTouching);
        }
        if (stops) {
            hit.t = t;
            hit.material = material;
            hit.cell = cell;
            hit.normal = -axis * vec3(stepDir);
            return true;
        }
        if (size == 1) {
            const vec3 tNext = (vec3(cell + ray.forward) - ray.origin) * ray.inv;
            axis = minAxis(tNext);
            t = dot(tNext, axis);
            cell += ivec3(axis) * stepDir;
        } else {
            // Leave the whole block through its nearest far face.
            const ivec3 corner = cell - (local & (size - 1));
            const ivec3 below = emptyBelow(empty), above = emptyAbove(empty);
            const ivec3 base = corner + blockLo - below * size;
            const ivec3 extent = blockHi.x == 0 ? (below + above + 1) * size : blockHi - blockLo;
            const vec3 tNext = (vec3(base + ray.forward * extent) - ray.origin) * ray.inv;
            axis = minAxis(tNext);
            t = dot(tNext, axis);
            const ivec3 inside = clamp(cellAt(ray, t, axis), base, base + extent - 1);
            const ivec3 beyond = base + ray.forward * (extent + 1) - 1;   // first cell of the next block
            cell = ivec3(mix(vec3(inside), vec3(beyond), axis));
        }
        if (t > tMax || any(lessThan(cell, boxLo)) || any(greaterThanEqual(cell, boxHi))) break;
        if (i + 1u == frame.maxSteps) ranOut = true;
    }
    if (inMedium) leave = Leave(min(t, min(tMax, tExit)), axis * vec3(stepDir));
    return false;
}

#include "water.glsl"
#include "particles.glsl"

bool traceInstance(Node node, GridRay ray, float tMax, uint medium, bool endsWithMedium, out GridHit hit, out Leave leave) {
    if (WATER && (instances[node.instance].flags & kWater) != 0u) return traceWater(node, ray, tMax, medium, hit, leave);
    return traceVolume(node, ray, tMax, medium, endsWithMedium, hit, leave);
}

// A direction of the volume, as the world sees it.
vec3 inWorld(uint instance, vec3 direction) {
    if ((instances[instance].flags & kTurned) == 0u) return direction;
    return normalize(mat3(instances[instance].worldFromLocal) * direction);
}

// The direction of the side that was hit. hit.normal can have been changed by images or ripples.
vec3 sideOf(Hit hit) {
    return hit.instance == kNone ? hit.normal : inWorld(hit.instance, hit.localNormal);
}

// Is there anything in this part of the tree, nearer than tMax?
bool reaches(Node node, GridRay ray, float tMax) {
    const vec3 a = (node.lo - ray.origin) * ray.inv;
    const vec3 b = (node.hi - ray.origin) * ray.inv;
    const vec3 near = min(a, b);
    const vec3 far = max(a, b);
    return max(max(near.x, max(near.y, near.z)), 0.0) <= min(tMax, min(far.x, min(far.y, far.z)));
}

// Far enough from a surface to be on the right side of it, whatever the rounding.
float surfaceBias(vec3 a, vec3 b) {
    const vec3 magnitude = abs(a) + abs(b);
    return 2e-3 + 1e-6 * (magnitude.x + magnitude.y + magnitude.z);
}

// The first node of the tree in which what is near comes first for this ray.
uint treeFor(GridRay ray) {
    return scene.nodeCount * uint(ray.forward.x + 2 * ray.forward.y + 4 * ray.forward.z);
}

// Nearest hit over all volumes. Where several have a voxel in the same cell, the highest priority is seen.
// `endsWithMedium`: what is behind the place where the ray leaves the medium is not looked for.
bool traceScene(Ray ray, float tMax, uint medium, bool endsWithMedium, out Hit hit, out Leave leave) {
    const GridRay r = gridRay(ray);
    hit.t = tMax;
    hit.instance = kNone;
    hit.medium = medium;
    leave = Leave(0.0, vec3(0.0));
    uint priority = 0u;
    const uint tree = treeFor(r);
    for (uint n = 0u; n < scene.nodeCount;) {
        const Node node = nodes[tree + n];
        if (!reaches(node, r, hit.t)) {
            n = node.next;
            continue;
        }
        ++n;
        if (node.instance == kNone) continue;
        if (isFromCamera && (instances[node.instance].flags & kNotForCamera) != 0u) continue;
        GridHit candidate;
        Leave end;
        const bool isHit = traceInstance(node, r, hit.t, medium, endsWithMedium && leave.t == 0.0, candidate, end);
        if (TRANSPARENCY && end.t > leave.t) leave = Leave(end.t, inWorld(node.instance, end.normal));
        if (isHit) {
            const uint candidatePriority = instances[node.instance].priority;
            if (candidate.t < hit.t || hit.instance == kNone || candidatePriority >= priority) {
                priority = candidatePriority;
                hit.t = candidate.t;
                hit.instance = node.instance;
                hit.material = candidate.material;
                hit.cell = candidate.cell;
                hit.localNormal = candidate.normal;
            }
        }
        if (TRANSPARENCY && endsWithMedium && leave.t > 0.0 && leave.t + kTouching < hit.t) {
            hit.t = leave.t + kTouching;
            hit.instance = kNone;
        }
    }
    if (PARTICLES && seesParticles) {
        vec3 normal;
        uint color;
        if (traceParticles(r, hit.t, normal, color)) {
            hit.instance = color;
            hit.material = kParticle;
            hit.cell = ivec3(0);
            hit.normal = hit.localNormal = normal;
            hit.position = ray.origin + hit.t * ray.dir;
            hit.rayOrigin = hit.position + normal * surfaceBias(hit.position, ray.origin);
            return true;
        }
    }
    if (hit.instance == kNone) return false;

    hit.normal = inWorld(hit.instance, hit.localNormal);
    hit.position = ray.origin + hit.t * ray.dir;
    hit.rayOrigin = hit.position + hit.normal * surfaceBias(hit.position, ray.origin);
    return true;
}
bool traceScene(Ray ray, float tMax, uint medium, out Hit hit) {
    Leave leave;
    return traceScene(ray, tMax, medium, false, hit, leave);
}

bool isOccluded(Ray ray, float tMax) {
    const GridRay r = gridRay(ray);
    const uint tree = treeFor(r);
    for (uint n = 0u; n < scene.nodeCount;) {
        const Node node = nodes[tree + n];
        if (!reaches(node, r, tMax)) {
            n = node.next;
            continue;
        }
        ++n;
        GridHit hit;
        Leave leave;
        if (node.instance != kNone && traceInstance(node, r, tMax, kAir, false, hit, leave)) return true;
    }
    return false;
}

#endif
