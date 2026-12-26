// Water is not made of voxels: every column of cells is full of it up to a height, and the CPU sends new heights in each
// frame (design v3 8.2, ADR-0042). Distances are calculated exactly as in dda.glsl, so where water and voxels have a face
// in the same place, both are equally far away and the voxel wins.
#ifndef VX_WATER_GLSL
#define VX_WATER_GLSL

layout(set = 0, binding = 14, scalar) readonly buffer WaterBlock { uint waterHeights[]; };   // see kWater

bool traceWater(Node node, GridRay ray, float tMax, uint medium, out GridHit hit, out Leave leave) {
    leave = Leave(0.0, vec3(0.0));
    const uint material = instances[node.instance].regionDims.z;
    const bool inside = TRANSPARENCY && medium == material;   // then only the way out counts
    if (TRANSPARENCY && !inside && medium != kAir) {
        if (medium != kIgnoreTransparent) return false;       // glass under water: there is no water in it
        if (transmissionOf(materials[material]) != 0.0) return false;
    }
    const ivec3 boxLo = ivec3(node.lo), boxHi = ivec3(node.hi);
    const vec3 lo = (vec3(boxLo) - ray.origin) * ray.inv;
    const vec3 hi = (vec3(boxHi) - ray.origin) * ray.inv;
    const vec3 near = min(lo, hi);
    const vec3 far = max(lo, hi);
    const float tBox = max(near.x, max(near.y, near.z));
    const float tExit = min(far.x, min(far.y, far.z));
    float t = max(tBox, 0.0);
    if (t >= tExit || t > tMax || (inside && tBox > 0.0)) return false;

    const uint columns = instances[node.instance].directory, blocks = uint(instances[node.instance].regionMin.x);
    const int width = boxHi.x - boxLo.x, length = boxHi.z - boxLo.z;
    // The levels of blocks, from 8 x 8 columns to 512 x 512: how many blocks a row has, and where the first one is.
    const ivec4 perRow = (width + ivec4(7, 31, 127, 511)) >> ivec4(3, 5, 7, 9), rows = (length + ivec4(7, 31, 127, 511)) >> ivec4(3, 5, 7, 9);
    const ivec3 counts = perRow.xyz * rows.xyz;
    const ivec4 starts = ivec4(0, counts.x, counts.x + counts.y, counts.x + counts.y + counts.z);
    const ivec3 stepDir = ray.forward * 2 - 1;
    const bool up = ray.forward.y == 1;
    vec3 axis = tBox > 0.0 ? minAxis(-near) : minAxis(-abs(ray.dir));
    ivec3 cell = clamp(ivec3(floor(ray.origin + ray.dir * t)), boxLo, boxHi - 1);   // y does not count
    if (tBox > 0.0) {
        const ivec3 entry = mix(boxHi - 1, boxLo, equal(ray.forward, ivec3(1)));
        cell = ivec3(mix(vec3(cell), vec3(entry), axis));
    }
    // Below its lowest place, the surface is nowhere: a ray in the water has to look for it only above that.
    float tEnd = tExit;
    if (inside) {
        const float tLowest = (float(boxLo.y + instances[node.instance].regionMin.y) - ray.origin.y) * ray.inv.y;
        if (!up) {
            tEnd = min(tExit, tLowest);
        } else if (tLowest > t) {
            t = tLowest;
            axis = vec3(0.0, 1.0, 0.0);
            cell = clamp(ivec3(floor(ray.origin + ray.dir * min(t, tExit))), boxLo, boxHi - 1);
        }
    }
    int level = tBox > 0.0 ? 3 : 0;   // -1: single columns
    for (uint i = 0u; i < frame.maxSteps && t < tEnd && t <= tMax; ++i) {
        const ivec2 local = cell.xz - boxLo.xz;
        const int shift = level < 0 ? 0 : 3 + 2 * level, size = 1 << shift;   // columns that are looked at together
        int height;
        bool isFlat = true;
        if (level < 0) {
            const uint at = uint(local.x + width * local.y);
            height = int((waterHeights[columns + (at >> 1)] >> ((at & 1u) * 16u)) & 0xFFFFu);
        } else {
            const uint both = waterHeights[blocks + uint(starts[level] + (local.x >> shift) + perRow[level] * (local.y >> shift))];
            height = int(inside ? both & 0xFFFFu : both >> 16);
            isFlat = (both & 0xFFFFu) == both >> 16;   // all the same, as in a pool
        }
        const ivec2 base = boxLo.xz + (local & ~(size - 1));
        const float tx = (float(base.x + ray.forward.x * size) - ray.origin.x) * ray.inv.x;
        const float tz = (float(base.y + ray.forward.z * size) - ray.origin.z) * ray.inv.z;
        const float tOut = min(min(tx, tz), tExit);
        const float tTop = (float(boxLo.y + height) - ray.origin.y) * ray.inv.y;   // where the ray crosses the surface
        const bool below = up ? t < tTop : t >= tTop;                              // at the beginning of this block
        const bool crosses = up == below && tTop < tOut;                           // and then on the other side
        if (below != inside || crosses) {
            if (!isFlat) {   // look at smaller blocks
                --level;
                continue;
            }
            if (inside) {
                leave = below ? Leave(tTop, vec3(0.0, 1.0, 0.0)) : Leave(t, axis * vec3(stepDir));
                return false;
            }
            hit.t = below ? t : tTop;
            hit.normal = below ? -axis * vec3(stepDir) : vec3(0.0, 1.0, 0.0);
            hit.material = material;
            const ivec3 at = ivec3(floor(ray.origin + ray.dir * hit.t));
            hit.cell = ivec3(cell.x, clamp(at.y, boxLo.y, boxLo.y + height - 1), cell.z);
            if (!below) hit.cell = ivec3(clamp(at.xz, base, base + size - 1), boxLo.y + height - 1).xzy;
            return hit.t <= tMax;
        }
        t = tOut;
        axis = tx < tz ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 0.0, 1.0);
        const ivec2 beside = clamp(ivec2(floor(ray.origin.xz + ray.dir.xz * t)), base, base + size - 1);
        const ivec2 beyond = base + ray.forward.xz * (size + 1) - 1;
        cell.xz = tx < tz ? ivec2(beyond.x, beside.y) : ivec2(beside.x, beyond.y);
        if (any(lessThan(cell.xz, boxLo.xz)) || any(greaterThanEqual(cell.xz, boxHi.xz))) break;
        const ivec2 next = cell.xz - boxLo.xz;
        if (level < 3 && ((next ^ local) >> (5 + 2 * level)) != ivec2(0)) ++level;   // into another one of the next larger blocks
    }
    if (inside) leave = Leave(min(tExit, tMax), minAxis(far) * vec3(stepDir));
    return false;
}

#endif
