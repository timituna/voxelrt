// Voxel traversal (Amanatides & Woo) with a coarse occupancy skip: an outer DDA
// walks 8^3 bricks and only bricks that contain cubes run the inner cell DDA.
// The grid is occupancy only; the material of an occupied cell comes from the
// model's position -> material hash table (same hash as core/voxel_model.h).
#ifndef VX_DDA_GLSL
#define VX_DDA_GLSL

struct Hit {
    float t;        // along the world ray
    vec3 normal;    // world space, unit length, facing the ray
    uint material;  // global index into materials[]
    uint model;
    ivec3 cell;     // model-local cell
};

uint hashCell(uint key) {
    key ^= key >> 16;
    key *= 0x7feb352du;
    key ^= key >> 15;
    key *= 0x846ca68bu;
    key ^= key >> 16;
    return key;
}

bool cellOccupied(uint mi, ivec3 c) {
    uvec3 d = models[mi].dims;
    uint i = uint(c.x) + d.x * (uint(c.y) + d.y * uint(c.z));
    return ((occupancy[models[mi].occupancyOffset + (i >> 5)] >> (i & 31u)) & 1u) != 0u;
}

bool brickOccupied(uint mi, ivec3 b) {
    uvec3 bd = models[mi].brickDims;
    uint i = uint(b.x) + bd.x * (uint(b.y) + bd.y * uint(b.z));
    return brickCounts[models[mi].brickOffset + i] != 0u;
}

// Global material index of an occupied cell, or kNoMaterial.
uint cellMaterial(uint mi, ivec3 c) {
    uint key = uint(c.x) | (uint(c.y) << 10) | (uint(c.z) << 20);
    uint mask = models[mi].tableMask;
    uint base = models[mi].tableOffset;
    uint slot = hashCell(key) & mask;
    for (uint probe = 0u; probe <= mask; ++probe) {
        uint k = tableKeys[base + slot];
        if (k == key) return models[mi].materialOffset + tableMaterials[base + slot];
        if (k == kEmptyKey) return kNoMaterial;
        slot = (slot + 1u) & mask;
    }
    return kNoMaterial;
}

int minAxis(vec3 v) { return v.x < v.y ? (v.x < v.z ? 0 : 2) : (v.y < v.z ? 1 : 2); }

// Nearest cube of model `mi` along the ray within tMax whose material is not
// `skipMaterial` (used to travel inside a transparent volume).
bool traceModel(uint mi, Ray ray, float tMax, uint skipMaterial, inout Hit hit) {
    // Into cell coordinates. d is not renormalized, so t stays the world-ray t.
    vec3 o = (models[mi].localFromWorld * vec4(ray.origin, 1.0)).xyz;
    vec3 d = mat3(models[mi].localFromWorld) * ray.dir;
    d = mix(d, vec3(1e-20) * mix(vec3(-1.0), vec3(1.0), greaterThanEqual(d, vec3(0.0))),
            lessThan(abs(d), vec3(1e-20)));
    vec3 invD = 1.0 / d;
    vec3 dims = vec3(models[mi].dims);

    vec3 t1 = (vec3(0.0) - o) * invD;
    vec3 t2 = (dims - o) * invD;
    vec3 tNear = min(t1, t2);
    vec3 tFar = max(t1, t2);
    float tEnter = max(max(tNear.x, tNear.y), tNear.z);
    float tExit = min(min(tFar.x, tFar.y), tFar.z);
    int axis = tEnter <= 0.0 ? -1 : (tEnter == tNear.x ? 0 : (tEnter == tNear.y ? 1 : 2));
    tEnter = max(tEnter, 0.0);
    tExit = min(tExit, tMax);
    if (tEnter > tExit) return false;

    ivec3 stepDir = ivec3(sign(d));
    ivec3 posStep = max(stepDir, ivec3(0));
    vec3 tDeltaCell = abs(invD);
    const float kB = float(kBrick);
    ivec3 brickDims = ivec3(models[mi].brickDims);

    float t = tEnter;
    ivec3 brick = clamp(ivec3(floor((o + d * t) / kB)), ivec3(0), brickDims - 1);
    vec3 tNextBrick = (vec3(brick + posStep) * kB - o) * invD;
    vec3 tDeltaBrick = tDeltaCell * kB;

    uint maxBrickSteps = uint(brickDims.x + brickDims.y + brickDims.z) + 3u;
    for (uint i = 0u; i < maxBrickSteps; ++i) {
        if (brickOccupied(mi, brick)) {
            float tBrickExit = min(min(min(tNextBrick.x, tNextBrick.y), tNextBrick.z), tExit);
            ivec3 lo = brick * int(kBrick);
            ivec3 hi = lo + int(kBrick) - 1;
            ivec3 cell = clamp(ivec3(floor(o + d * t)), lo, hi);
            vec3 tNextCell = (vec3(cell + posStep) - o) * invD;
            float tc = t;
            int cellAxis = axis;
            for (uint j = 0u; j < 3u * kBrick + 3u; ++j) {
                if (cellOccupied(mi, cell)) {
                    uint material = cellMaterial(mi, cell);
                    if (material != skipMaterial) {
                        vec3 nLocal = vec3(0.0);
                        if (cellAxis >= 0) {
                            nLocal[cellAxis] = -float(stepDir[cellAxis]);
                        } else {
                            nLocal = -normalize(d);  // ray started inside this cube
                        }
                        hit.t = tc;
                        hit.normal = normalize(mat3(models[mi].worldFromLocal) * nLocal);
                        hit.material = material;
                        hit.model = mi;
                        hit.cell = cell;
                        return true;
                    }
                }
                int a = minAxis(tNextCell);
                tc = tNextCell[a];
                if (tc > tBrickExit) break;
                cell[a] += stepDir[a];
                if (cell[a] < lo[a] || cell[a] > hi[a]) break;
                tNextCell[a] += tDeltaCell[a];
                cellAxis = a;
            }
        }
        int a = minAxis(tNextBrick);
        t = tNextBrick[a];
        if (t > tExit) return false;
        brick[a] += stepDir[a];
        if (brick[a] < 0 || brick[a] >= brickDims[a]) return false;
        tNextBrick[a] += tDeltaBrick[a];
        axis = a;
    }
    return false;
}

// Nearest hit over all visible models (v1: one).
bool traceScene(Ray ray, float tMax, uint skipMaterial, out Hit hit) {
    hit.t = tMax;
    hit.normal = vec3(0.0, 1.0, 0.0);
    hit.material = kNoMaterial;
    hit.model = 0u;
    hit.cell = ivec3(0);
    bool found = false;
    for (uint mi = 0u; mi < scene.modelCount; ++mi) {
        Hit h;
        h = hit;
        if (traceModel(mi, ray, hit.t, skipMaterial, h)) {
            hit = h;
            found = true;
        }
    }
    return found;
}

#endif
