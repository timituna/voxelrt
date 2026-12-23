// Voxel traversal (Amanatides & Woo 1987) in three steps: empty chunks and empty bricks are crossed as one,
// and only bricks that contain something cell by cell.
#ifndef VX_DDA_GLSL
#define VX_DDA_GLSL

struct GridHit {
    float t;
    uint slot;     // palette slot
    ivec3 cell;    // of the group
    vec3 normal;   // axis-aligned
};

// Where a ray that starts inside a transparent material leaves it (design v2 7.1).
struct Leave {
    float t;
    vec3 normal;   // outwards
};

// What every group needs to know about a ray.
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
bool isSurface(uint palette, uint slot, uint medium) {
    if (!TRANSPARENCY || medium == kAir) return true;
    const uint material = palettes[palette + slot];
    if (medium == kIgnoreTransparent) return transmissionOf(materials[material]) == 0.0;
    return material != medium;
}

// One-hot mask of the smallest component (exactly one axis, also on ties).
vec3 minAxis(vec3 v) {
    if (v.x < v.y) return v.x < v.z ? vec3(1, 0, 0) : vec3(0, 0, 1);
    return v.y < v.z ? vec3(0, 1, 0) : vec3(0, 0, 1);
}

// Walks a ray through the cells of one group. Returns false if nothing is hit in [0, tMax] or maxSteps
// runs out. Distances are always computed from the ray origin and the cells of the world, never summed up:
// there is no drift, and faces in the same place have exactly the same distance in every group.
// `leave` is set if the ray starts in this group, inside the medium; otherwise leave.t is 0.
bool traceInstance(uint index, GridRay ray, float tMax, uint medium, out GridHit hit, out Leave leave) {
    leave = Leave(0.0, vec3(0.0));
    const Instance group = instances[index];
    const vec3 lo = (vec3(group.lo) - ray.origin) * ray.inv;
    const vec3 hi = (vec3(group.hi) - ray.origin) * ray.inv;
    const vec3 near = min(lo, hi);
    const vec3 far = max(lo, hi);
    const float tBox = max(near.x, max(near.y, near.z));
    const float tExit = min(far.x, min(far.y, far.z));
    float t = max(tBox, 0.0);
    if (t >= tExit || t > tMax) return false;

    const ivec3 stepDir = ray.forward * 2 - 1;

    // The axis we last crossed: the entry face, or the dominant direction when starting inside.
    vec3 axis = tBox > 0.0 ? minAxis(-near) : minAxis(-abs(ray.dir));
    ivec3 cell = clamp(ivec3(floor(ray.origin + ray.dir * t)), group.lo, group.hi - 1); // of the world
    if (tBox > 0.0) {
        const ivec3 entry = mix(group.hi - 1, group.lo, equal(ray.forward, ivec3(1)));
        cell = ivec3(mix(vec3(cell), vec3(entry), axis));
    }

    ivec3 chunk = ivec3(0x7FFFFFFF);
    uint stored = 0u;             // chunk + 1, or 0
    uvec2 bricks = uvec2(0u);
    bool inMedium = TRANSPARENCY && medium < kMaxMaterials && tBox <= 0.0;
    for (uint i = 0u; i < scene.maxSteps; ++i) {
        const ivec3 local = cell - group.origin;
        const ivec3 here = local >> 5;
        if (here != chunk) {
            chunk = here;
            const uvec3 at = uvec3(here - group.tableLo);
            stored = chunkTable[group.table + at.x + group.tableSize.x * (at.y + group.tableSize.y * at.z)];
            if (stored != 0u) bricks = chunkBricks[stored - 1u];
        }
        int size = int(kChunk);   // of the empty block around the cell; 1 = look at the cell itself
        const uvec3 b = uvec3(local >> 3) & 3u;
        const uint brick = b.x + 4u * (b.y + 4u * b.z);
        if (stored != 0u) size = ((brick < 32u ? bricks.x >> brick : bricks.y >> (brick - 32u)) & 1u) != 0u ? 1 : int(kBrick);

        if (size == 1) {
            const uvec3 p = uvec3(local) & 7u;
            const uint at = brick * 512u + p.x + 8u * (p.y + 8u * p.z);
            const uint slot = (chunkCells[(stored - 1u) * 8192u + (at >> 2)] >> ((at & 3u) * 8u)) & 0xFFu;
            const bool stops = slot != 0u && isSurface(group.palette, slot, medium);
            if (inMedium && (slot == 0u || stops)) {
                leave = Leave(t, axis * vec3(stepDir));
                inMedium = false;
            }
            if (stops) {
                hit.t = t;
                hit.slot = slot;
                hit.cell = local;
                hit.normal = -axis * vec3(stepDir);
                return true;
            }
            const vec3 tNext = (vec3(cell + ray.forward) - ray.origin) * ray.inv;
            axis = minAxis(tNext);
            t = dot(tNext, axis);
            cell += ivec3(axis) * stepDir;
        } else {
            if (inMedium) {
                leave = Leave(t, axis * vec3(stepDir));
                inMedium = false;
            }
            // Leave the whole block through its nearest far face.
            const ivec3 base = cell - (local & (size - 1));
            const vec3 tNext = (vec3(base + ray.forward * size) - ray.origin) * ray.inv;
            axis = minAxis(tNext);
            t = dot(tNext, axis);
            const ivec3 inside = clamp(ivec3(floor(ray.origin + ray.dir * t)), base, base + size - 1);
            const ivec3 beyond = base + ray.forward * (size + 1) - 1;   // first cell of the next block
            cell = ivec3(mix(vec3(inside), vec3(beyond), axis));
        }
        if (t > tMax || any(lessThan(cell, group.lo)) || any(greaterThanEqual(cell, group.hi))) break;
    }
    if (inMedium) leave = Leave(min(t, min(tMax, tExit)), axis * vec3(stepDir));
    return false;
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

// Nearest hit over all groups. Where several have a voxel in the same cell, the first of them wins.
bool traceScene(Ray ray, float tMax, uint medium, out Hit hit, out Leave leave) {
    const GridRay r = gridRay(ray);
    hit.t = tMax;
    hit.instance = kNone;
    hit.medium = medium;
    leave = Leave(0.0, vec3(0.0));
    for (uint n = 0u; n < scene.nodeCount;) {
        const Node node = nodes[n];
        if (!reaches(node, r, hit.t)) {
            n = node.next;
            continue;
        }
        ++n;
        if (node.instance == kNone) continue;
        GridHit candidate;
        Leave end;
        const bool isHit = traceInstance(node.instance, r, hit.t, medium, candidate, end);
        if (TRANSPARENCY && end.t > leave.t) leave = end;
        if (!isHit || (candidate.t == hit.t && node.instance > hit.instance)) continue;
        hit.t = candidate.t;
        hit.instance = node.instance;
        hit.slot = candidate.slot;
        hit.cell = candidate.cell;
        hit.normal = candidate.normal;
    }
    if (hit.instance == kNone) return false;

    hit.position = ray.origin + hit.t * ray.dir;
    hit.rayOrigin = hit.position + hit.normal * surfaceBias(hit.position, ray.origin);
    return true;
}
bool traceScene(Ray ray, float tMax, uint medium, out Hit hit) {
    Leave leave;
    return traceScene(ray, tMax, medium, hit, leave);
}

bool isOccluded(Ray ray, float tMax) {
    const GridRay r = gridRay(ray);
    for (uint n = 0u; n < scene.nodeCount;) {
        const Node node = nodes[n];
        if (!reaches(node, r, tMax)) {
            n = node.next;
            continue;
        }
        ++n;
        GridHit hit;
        Leave leave;
        if (node.instance != kNone && traceInstance(node.instance, r, tMax, kAir, hit, leave)) return true;
    }
    return false;
}

// Is the cell selected in the editor? selection[] starts with the first chunk (3) and the number of chunks
// (3) of a table. Each entry is 0 or the place of a chunk's 1024 rows, one bit per cell.
bool isSelected(Hit hit) {
    if (hit.instance != scene.selectedInstance) return false;
    const ivec3 at = (hit.cell >> 5) - ivec3(selection[0], selection[1], selection[2]);
    const ivec3 size = ivec3(selection[3], selection[4], selection[5]);
    if (any(lessThan(at, ivec3(0))) || any(greaterThanEqual(at, size))) return false;
    const int rows = selection[6 + at.x + size.x * (at.y + size.y * at.z)];
    const ivec3 p = hit.cell & 31;
    return rows != 0 && ((selection[rows + p.y + 32 * p.z] >> p.x) & 1) != 0;
}

#endif
