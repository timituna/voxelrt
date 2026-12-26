// One light out of many, chosen at random, the more often the more it matters here (design v4 5.2, 5.3, ADR-0049). The result
// is right on average, however the candidates were found.
#ifndef VX_CHOOSE_LIGHT_GLSL
#define VX_CHOOSE_LIGHT_GLSL

const uint kCandidates = 8u;     // out of more lights than kLookAtAll

// Rays that bounce find voxels that glow, too. Both ways share them by this guess of how likely it is, for each unit of solid
// angle, that a ray is sent to a certain place that is this far away. Any guess gives the right result, as long as both use it.
float glowPdf(float distance) {
    return distance * distance / 128.0;
}

struct LightRay {
    vec3 direction;
    float distance;
    vec3 diffuse;      // what arrives if nothing is in the way, for each kind of reflection, see evaluateLobes()
    vec3 specular;
    bool isMain;       // it comes from a main light
};

// Roughly how much of the light of this entry the place reflects.
float usefulness(LightEntry entry, vec3 origin, vec3 normal, vec3 v, Surface surface) {
    vec3 l;
    if (entry.instance == kNone) {
        float distance;
        const vec3 light = lightFrom(entry.light + 1u, origin, l, distance) * (1.0 - lights[entry.light].exact);
        if (largest(light) <= 0.0) return 0.0;
        float diffuse;
        vec3 specular;
        evaluateLobes(surface, normal, v, l, diffuse, specular);
        return largest(light * (surface.diffuse * diffuse + specular));
    }
    const vec3 middle = (instances[entry.instance].worldFromLocal * vec4(vec3(glowBricks[entry.light].corner) + 0.5 * float(kBrick), 1.0)).xyz;
    const vec3 to = middle - origin;
    const float far2 = max(dot(to, to), 16.0), inverse = inversesqrt(far2);
    const float cosine = clamp(dot(to, normal) * inverse + 7.0 * inverse, 0.0, 1.0);   // some of it may be above the horizon
    if (cosine <= 0.0) return 0.0;
    float diffuse;
    vec3 specular;
    l = to * inverse;
    evaluateLobes(surface, normal, v, normalize(l + normal * max(0.05 - dot(l, normal), 0.0)), diffuse, specular);
    return entry.power / far2 * (largest(surface.diffuse) * cosine / PI + min(largest(specular), 4.0) + 1e-4);
}

// One of the entries, by their power.
uint drawEntry(float random) {
    uint first = 0u, last = scene.entryCount - 1u;
    while (first < last) {
        const uint middle = (first + last) >> 1;
        if (lightEntries[middle].upTo > random) last = middle;
        else first = middle + 1u;
    }
    return first;
}
float shareOfEntry(uint i) {
    return max(lightEntries[i].upTo - (i == 0u ? 0.0 : lightEntries[i - 1u].upTo), 1e-9);
}

// The number of set bit n.
uint findBit(uint brick, uint n) {
    for (uint i = 0u; i < 16u; ++i) {
        uint word = glowBricks[brick].cells[i >> 1][i & 1u];
        const uint count = uint(bitCount(word));
        if (n >= count) {
            n -= count;
            continue;
        }
        for (; n > 0u; --n) word &= word - 1u;
        return i * 32u + uint(findLSB(word));
    }
    return 0u;
}

// A place on a glowing voxel of the brick. Returns its light, divided by how likely this place was.
bool sampleGlow(LightEntry entry, vec3 origin, out vec3 l, out float distance, out vec3 light) {
    const vec2 choice = nextSample2D(), random = nextSample2D();
    const uint count = glowBricks[entry.light].count;
    const uint bit = findBit(entry.light, min(uint(choice.x * float(count)), count - 1u));
    const ivec3 cell = glowBricks[entry.light].corner + ivec3(bit & 7u, (bit >> 3) & 7u, bit >> 6);
    const vec3 from = (instances[entry.instance].localFromWorld * vec4(origin, 1.0)).xyz;
    const vec3 to = from - (vec3(cell) + 0.5);
    // Its sides that can be seen from here, by how large they look.
    const vec3 seen = max(abs(to) - 0.5, 0.0);
    const float all = seen.x + seen.y + seen.z;
    if (all <= 0.0) return false;
    const float u = choice.y * all;
    const uint axis = u < seen.x ? 0u : u < seen.x + seen.y ? 1u : 2u;
    vec3 normal = vec3(0.0), place;
    normal[axis] = to[axis] > 0.0 ? 1.0 : -1.0;
    place[(axis + 1u) % 3u] = float(cell[(axis + 1u) % 3u]) + random.x;
    place[(axis + 2u) % 3u] = float(cell[(axis + 2u) % 3u]) + random.y;
    place[axis] = float(cell[axis]) + 0.5 + 0.5 * normal[axis];
    const vec3 way = place - from;
    distance = length(way);
    const float cosine = -dot(way, normal) / distance;
    if (cosine <= 0.0 || distance < 1e-3) return false;
    l = way / distance;

    Hit hit;
    hit.instance = entry.instance;
    hit.material = materialAt(entry.instance, cell);
    hit.localNormal = normal;
    const Material plain = materials[hit.material];
    if (hit.material == 0u || (plain.flags & kLightsUp) == 0u) return false;   // it has just been changed
    hit.position = (instances[entry.instance].worldFromLocal * vec4(place, 1.0)).xyz;
    l = normalize(mat3(instances[entry.instance].worldFromLocal) * l);
    const Material m = seenMaterial(hit, l, distance);
    light = m.glow * m.emission * (cosine / (distance * distance)) * float(count) * all / seen[axis];
    return true;
}

layout(set = 0, binding = 18, scalar) buffer GridBlock { uvec2 lightGrid[]; };   // see light_grid.comp

ivec3 gridBase() {
    return ivec3(floor(frame.camera.position / float(kGridCell))) - ivec3(kGridSize / 2u);
}

// Chooses among all lights that are no main lights, and among these, too, if `withMain`. False: there is none that matters.
// `medium`: what the place is in. `diffuseShare`, `specularShare`: how likely a ray that bounces next takes the one or the other kind of reflection.
bool chooseLight(vec3 origin, uint medium, vec3 normal, vec3 v, Surface surface, bool withMain, float diffuseShare, float specularShare, out LightRay ray) {
    const float random = nextSample2D().x;
    float u = random, total = 0.0, best = 0.0;
    uint chosen = kNone;           // of lightEntries, or a main light with this added:
    const uint kMain = 0x80000000u;
    const uint mains = withMain ? frame.mainLamps + 1u : 0u;
    const bool looksAtAll = scene.entryCount <= kLookAtAll;
    const uint others = looksAtAll ? scene.entryCount : kCandidates;
    const ivec3 cell = ivec3(floor(origin / float(kGridCell))) - gridBase();
    const bool isInGrid = all(greaterThanEqual(cell, ivec3(0))) && all(lessThan(cell, ivec3(kGridSize)));
    const uint slots = kGridLights * uint(cell.x + int(kGridSize.x) * (cell.y + int(kGridSize.y) * cell.z));
    for (uint i = 0u; i < mains + others; ++i) {
        float use, weight;
        uint index;
        if (i < mains) {
            index = kMain | i;
            vec3 l, specular;
            float distance, diffuse;
            const vec3 light = lightFrom(i, origin, l, distance) * (i == 0u ? 1.0 : lights[i - 1u].exact);
            evaluateLobes(surface, normal, v, l, diffuse, specular);
            use = weight = largest(light * (surface.diffuse * diffuse + specular));
        } else {
            index = i - mains;
            float likely = 1.0;
            if (!looksAtAll) {
                const float draw = nextSample2D().x;
                if (isInGrid) {
                    const uvec2 slot = lightGrid[slots + min(uint(draw * float(kGridLights)), kGridLights - 1u)];
                    if (slot.x >= scene.entryCount) continue;
                    index = slot.x;
                    likely = float(kCandidates) / max(uintBitsToFloat(slot.y), 1e-30);
                } else {
                    index = drawEntry(draw);
                    likely = shareOfEntry(index) * float(kCandidates);
                }
            }
            use = usefulness(lightEntries[index], origin, normal, v, surface);
            weight = use / likely;
        }
        if (weight <= 0.0) continue;
        total += weight;
        if (u * total < weight) {
            u = min(u * total / weight, 0.999999);
            chosen = index;
            best = use;
        } else {
            u = (u * total - weight) / (total - weight);
        }
    }
    if (chosen == kNone) return false;
    ray.isMain = (chosen & kMain) != 0u;

    vec3 light;
    float glow = 0.0;
    if ((chosen & kMain) != 0u || lightEntries[chosen].instance == kNone) {
        const uint i = (chosen & kMain) != 0u ? chosen & 0xFFFFu : lightEntries[chosen].light + 1u;
        light = lightFrom(i, origin, ray.direction, ray.distance);
        if (i > 0u) light *= (chosen & kMain) != 0u ? lights[i - 1u].exact : 1.0 - lights[i - 1u].exact;
        if ((chosen & kMain) != 0u) light *= focusOf(i, medium, origin, ray.direction);
    } else {
        if (!sampleGlow(lightEntries[chosen], origin, ray.direction, ray.distance, light)) return false;
        glow = glowPdf(ray.distance);
        ray.distance = ray.distance * 0.9999 - 0.01;
    }
    light *= total / best;
    float diffuse;
    vec3 specular;
    evaluateLobes(surface, normal, v, ray.direction, diffuse, specular);
    ray.diffuse = light * diffuse;
    ray.specular = light * specular;
    if (glow > 0.0) {   // rays that bounce find the rest
        ray.diffuse *= glow / (glow + diffuseShare * max(dot(normal, ray.direction), 0.0) / PI);
        ray.specular *= glow / (glow + specularShare * mirrorPdf(normal, v, ray.direction, surface.alpha));
    } else if (frame.shadows == kShadowsSoft) {
        const uint i = (chosen & kMain) != 0u ? chosen & 0xFFFFu : lightEntries[chosen].light + 1u;
        softenShadow(i, origin, ray.direction, ray.distance);
    }
    return largest(ray.diffuse) + largest(ray.specular) > 0.0;
}

#endif
