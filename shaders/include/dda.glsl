// shaders/include/dda.glsl
bool intersectAABB(vec3 ro, vec3 rd, vec3 bmin, vec3 bmax, out float tEnter, out float tExit) {
    vec3 invDir = 1.0 / rd;
    vec3 t0 = (bmin - ro) * invDir;
    vec3 t1 = (bmax - ro) * invDir;
    vec3 tmin = min(t0, t1);
    vec3 tmax = max(t0, t1);
    tEnter = max(max(tmin.x, tmin.y), tmin.z);
    tExit  = min(min(tmax.x, tmax.y), tmax.z);
    return tExit >= max(tEnter, 0.0);
}

bool traceModelDDA(uint modelIdx, vec3 worldRo, vec3 worldRd, float maxT, inout Hit bestHit) {
    ModelInstance inst = uModels[modelIdx];
    vec3 ro = (inst.localFromWorld * vec4(worldRo, 1.0)).xyz / inst.cellSize;
    vec3 rd = normalize((inst.localFromWorld * vec4(worldRd, 0.0)).xyz);

    vec3 boxMax = vec3(inst.dims);
    float tEnter, tExit;
    if (!intersectAABB(ro, rd, vec3(0.0), boxMax, tEnter, tExit)) return false;

    float tStart = max(tEnter + 1e-4, 0.0);
    vec3 pos = ro + rd * tStart;
    ivec3 mapPos = clamp(ivec3(floor(pos)), ivec3(0), ivec3(inst.dims) - 1);

    ivec3 stepDir = ivec3(sign(rd));
    vec3 deltaDist = abs(vec3(1.0) / max(abs(rd), vec3(1e-7)));
    vec3 sideDist = (sign(rd) * (vec3(mapPos) - pos) + (sign(rd) * 0.5) + 0.5) * deltaDist;

    vec3 mask = vec3(0.0);
    bool hitAny = false;

    for (uint i = 0u; i < uScene.maxSteps; ++i) {
        if (any(lessThan(mapPos, ivec3(0))) || any(greaterThanEqual(mapPos, ivec3(inst.dims)))) break;

        // Coarse 8^3 occupancy check
        ivec3 brickPos = mapPos >> 3;
        uint occ = texelFetch(uOccupancy, brickPos, 0).r;
        if (occ != 0u) {
            uint matId = texelFetch(uVoxelCells, mapPos + ivec3(inst.atlasOffset), 0).r;
            if (matId != 0u) {
                float tLocal = tStart + dot(mask, sideDist - deltaDist);
                vec3 localHitPos = ro + rd * tLocal;
                vec3 worldHitPos = (inst.worldFromLocal * vec4(localHitPos * inst.cellSize, 1.0)).xyz;
                float tWorld = length(worldHitPos - worldRo);
                if (tWorld < bestHit.t && tWorld <= maxT) {
                    bestHit.valid      = true;
                    bestHit.t          = tWorld;
                    bestHit.normal     = normalize((inst.worldFromLocal * vec4(-mask * vec3(stepDir), 0.0)).xyz);
                    bestHit.materialId = matId;
                    bestHit.modelIdx   = modelIdx;
                    hitAny = true;
                }
                break;
            }
        }

        bvec3 b1 = lessThanEqual(sideDist.xyz, min(sideDist.yzx, sideDist.zxy));
        mask = vec3(b1);
        sideDist += mask * deltaDist;
        mapPos   += ivec3(mask) * stepDir;
    }
    return hitAny;
}