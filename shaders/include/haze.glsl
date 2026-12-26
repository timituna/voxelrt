// Haze and fog near the ground (design v4 8). How much is in the air depends only on the height, so that its amount along a ray
// can be calculated. Before this file: common.glsl.
#ifndef VX_HAZE_GLSL
#define VX_HAZE_GLSL

const float kFogEdge = 5.0;   // voxels in which the fog at the ground becomes thin

bool isHazy() {
    return (frame.options & kShowHaze) != 0u && (scene.hazeDensity > 0.0 || scene.fogDensity > 0.0);
}

float hazeAt(float y) {   // the part of light that is lost in each voxel
    return scene.hazeDensity * exp(-max(y, 0.0) / scene.hazeHeight) + scene.fogDensity / (1.0 + exp(clamp((y - scene.fogHeight) / kFogEdge, -40.0, 40.0)));
}
float hazeBelow(float y) {   // of all heights up to this one together
    const float haze = scene.hazeDensity * (y < 0.0 ? y : scene.hazeHeight * (1.0 - exp(-y / scene.hazeHeight)));
    const float edge = (y - scene.fogHeight) / kFogEdge;
    return haze - scene.fogDensity * kFogEdge * (edge < 0.0 ? log(1.0 + exp(max(edge, -40.0))) - edge : log(1.0 + exp(-edge)));
}
// Along a ray, up to this distance. What arrives through it is exp(-this).
float hazeAlong(vec3 origin, vec3 dir, float distance) {
    if (abs(dir.y) < 1e-3 || abs(dir.y) * distance < 0.5) return hazeAt(origin.y + 0.5 * dir.y * distance) * distance;
    return max((hazeBelow(origin.y + dir.y * distance) - hazeBelow(origin.y)) / dir.y, 0.0);
}

// The other way round: how far a ray goes until it has met this amount, which there has to be up to `most`.
float hazeReaches(vec3 origin, vec3 dir, float amount, float most) {
    if (scene.fogDensity <= 0.0) {
        if (abs(dir.y) < 1e-3) return min(amount / max(hazeAt(origin.y), 1e-9), most);
        const float below = (hazeBelow(origin.y) + amount * dir.y) / scene.hazeDensity, h = scene.hazeHeight;
        const float y = below < 0.0 ? below : -h * log(max(1.0 - below / h, 1e-6));
        return clamp((y - origin.y) / dir.y, 0.0, most);
    }
    float from = 0.0, to = most;
    for (int i = 0; i < 24 && to - from > 0.02 * from + 0.1; ++i) {
        // Most of it is near, so that at first not the middle is tried, but a much shorter way.
        const float middle = max(sqrt(from * to), 0.1 * to);
        if (hazeAlong(origin, dir, middle) < amount) from = middle;
        else to = middle;
    }
    return 0.5 * (from + to);
}

// The light of the sky that haze scatters towards the camera, for each part of light that it takes away.
vec3 hazeGlow() {
    return scene.hazeColor * mix(skyLight(vec3(0.0, -1.0, 0.0)), skyLight(vec3(0.0, 1.0, 0.0)), 0.5) * scene.ambient;
}

// Of light from this far away. For reflections: there are no beams in them.
vec3 throughHaze(vec3 light, vec3 origin, vec3 dir, float distance) {
    if (!isHazy()) return light;
    const float left = exp(-hazeAlong(origin, dir, distance));
    return light * left + hazeGlow() * (1.0 - left);
}

// How much of the light that comes from `l` goes on towards the camera, in the direction -dir, for each unit of solid angle.
float hazePhase(float cosine) {
    const float g = scene.glare, d = 1.0 + g * g - 2.0 * g * cosine;
    return (1.0 - g * g) / (4.0 * PI * d * sqrt(d));
}

// ---- the grid -----------------------------------------------------------------------------------------------------------
// In front of the camera, cells that become longer with the distance. Each knows how much of each main light reaches it, in 5
// bits: 0 if that is not known, otherwise 1 to 31.
const float kHazeNear = 4.0;

float sliceOf(float distance) {   // from 0 to 1
    return distance <= kHazeNear ? distance / kHazeNear / float(frame.hazeGrid.z)
                                 : (1.0 + float(frame.hazeGrid.z - 1u) * log(distance / kHazeNear) / log(frame.hazeFar / kHazeNear)) / float(frame.hazeGrid.z);
}
float distanceOf(float slice) {
    const float s = slice * float(frame.hazeGrid.z);
    return s <= 1.0 ? s * kHazeNear : kHazeNear * exp((s - 1.0) / float(frame.hazeGrid.z - 1u) * log(frame.hazeFar / kHazeNear));
}
float lightIn(uvec3 cell, uint i) {   // less than 0: not known
    return float(cell[i / 6u] >> 5u * (i % 6u) & 31u) / 30.0 - 1.0 / 30.0;
}
void setLight(inout uvec3 cell, uint i, float part, float random) {
    const uint value = 1u + uint(clamp(part * 30.0 + random, 0.0, 30.0)), at = 5u * (i % 6u);
    cell[i / 6u] = (cell[i / 6u] & ~(31u << at)) | value << at;
}
uint hazeCell(ivec3 cell) {
    return uint(cell.x) + frame.hazeGrid.x * (uint(cell.y) + frame.hazeGrid.y * uint(cell.z));
}

// ---- where the light of a lamp is ---------------------------------------------------------------------------------------
float reachOf(Light lamp) {   // beyond it, its beam is too weak to be seen
    if (lamp.isPhysical == 0u) return lamp.range;
    return 0.2 * lamp.range * sqrt(max(lamp.intensity * largest(lamp.color) * frame.exposure, 0.0) / 2e-3);
}

// The stretch of a ray in the light of a lamp: inside of a sphere, and of a cone if it is a spotlight. False: it misses both.
bool stretchIn(Light lamp, vec3 origin, vec3 dir, float distance, out float from, out float to) {
    const vec3 o = origin - lamp.position;
    const float reach = reachOf(lamp), b = dot(o, dir), h = b * b - dot(o, o) + reach * reach;
    from = 0.0;
    to = 0.0;
    if (h <= 0.0) return false;
    from = max(-b - sqrt(h), 0.0);
    to = min(-b + sqrt(h), distance);
    if (lamp.coneScale > 0.0) {
        const float edge = clamp(-lamp.coneOffset / lamp.coneScale, -0.999, 0.999);   // the cosine where its light ends
        if (edge > 0.0) {
            const float c2 = edge * edge, dv = dot(dir, lamp.direction), ov = dot(o, lamp.direction);
            const float qa = dv * dv - c2, qb = dv * ov - c2 * b, qc = ov * ov - c2 * dot(o, o);
            const float root = qb * qb - qa * qc;
            if (abs(qa) < 1e-6) return to > from;
            if (root <= 0.0) return qa > 0.0 && to > from;   // the ray stays inside, or outside
            const float s = sqrt(root), t0 = min((-qb - s) / qa, (-qb + s) / qa), t1 = max((-qb - s) / qa, (-qb + s) / qa);
            if (qa < 0.0) {   // in between, if that is not the cone behind the lamp
                if (ov + dv * 0.5 * (t0 + t1) <= 0.0) return false;
                from = max(from, t0);
                to = min(to, t1);
            } else if (dv > 0.0) {   // from there on
                from = max(from, t1);
            } else {
                to = min(to, t0);
            }
        }
    }
    return to > from;
}

#endif
