// Light that glass and metal gather into patterns (design v4 6.4, ADR-0055). photons.comp follows it from the main lights through
// them to where it falls, and counts it there in small squares on the faces of the voxels.
#ifndef VX_PHOTONS_GLSL
#define VX_PHOTONS_GLSL

#ifndef PHOTONS_ARE_WRITTEN
#define PHOTONS_ARE_WRITTEN readonly
#endif
// A table with frame.photonCells places: of all of them first which square is there (0: none), then the light of this frame, 3
// numbers each, and then the mean of the last frames, likewise. There are two tables in turns, because a square can only go away
// when a new one is made. Where a square is found depends on which one came first, but what is there does not.
layout(set = 0, binding = 22, scalar) PHOTONS_ARE_WRITTEN buffer PhotonBlock { uint photonCells[]; };

const uint kPhotonTries = 256u;     // places where a square can be, one after the other
const float kPhotonsOne = 4096.0;   // stands for light that makes a white picture

// Which materials do that. Must match photon_targets.cpp.
bool isLens(uint material) {
    return bends(material) && (materials[material].flags & kCastsCaustics) != 0u && transmissionOf(materials[material]) > 0.0;
}
bool isMirror(uint material) {
    if (material == kParticle) return false;
    const Material m = materials[material];
    return (m.flags & kCastsCaustics) != 0u && m.metallic > 0.5 && m.roughness <= kRoughestMirror;
}

// The part of the light that photons bring if it is bent or mirrored at this place. Far away from the camera there are none.
float photonPart(vec3 place) {
    return frame.photonReach <= 0.0 ? 0.0 : 1.0 - smoothstep(0.75 * frame.photonReach, frame.photonReach, distance(place, frame.camera.position));
}

bool isWaterAt(uint medium, vec3 place) {
    if (WATER)
        for (uint w = scene.firstWater; w < scene.firstWater + scene.waterCount; ++w)
            if (instances[w].regionDims.z == medium && all(greaterThan(place, vec3(instances[w].boxLo) - 0.01)) && all(lessThan(place, vec3(instances[w].boxHi) + 0.01))) return true;
    return false;
}

// What is left for light that goes straight from a main light to a surface in this medium, and for light that has come through
// the glass `hit` just now.
float straightPart(uint medium, vec3 place) {
    if (frame.photonReach <= 0.0 || medium >= kIgnoreTransparent || !isLens(medium) || isWaterAt(medium, place)) return 1.0;
    return 1.0 - photonPart(place);
}
float straightPart(Hit hit) {
    if (frame.photonReach <= 0.0 || (instances[hit.instance].flags & kWater) != 0u || !isLens(hit.material)) return 1.0;
    return 1.0 - photonPart(hit.position);
}

// Only what falls on rough surfaces is counted.
bool takesPhotons(Surface surface, Hit hit) {
    return frame.photonReach > 0.0 && largest(surface.diffuse) > 0.0 && hit.material != kParticle;
}

// The part of their light that the surface reflects. Nobody knows any more where it came from, so what rough surfaces mirror of it
// is added as if it went everywhere. Smooth ones do not mirror it: rays look for that.
bool mirrorsPhotons(Surface surface) {
    return surface.alpha > 0.25;
}
vec3 reflectedPhotons(Surface surface, vec3 normal, vec3 v) {
    return (surface.diffuse * (1.0 - largest(surface.f0)) + (mirrorsPhotons(surface) ? mirroredShare(surface, max(dot(normal, v), 0.0)) : vec3(0.0))) / PI;
}

// The square around a place on a surface: a number for the face with all others in its plane, and where it is there.
struct PhotonSquare {
    uint plane;
    vec2 at;       // in squares
};
PhotonSquare squareAt(Hit hit) {
    const vec3 local = (instances[hit.instance].localFromWorld * vec4(hit.position, 1.0)).xyz;
    const vec3 side = abs(hit.localNormal);
    const uint axis = side.x > 0.5 ? 0u : side.y > 0.5 ? 1u : 2u;
    const uint depth = uint(int(round(local[axis])) * 2 + (hit.localNormal[axis] > 0.0 ? 1 : 0));
    PhotonSquare square;
    square.plane = pcgHash(depth + pcgHash(instances[hit.instance].id * 4u + axis));
    square.at = vec2(local[(axis + 1u) % 3u], local[(axis + 2u) % 3u]) * float(step_.photonSquares);
    return square;
}
// Which table is in use.
uint photonTable() {
    return (step_.flags & kSecondPhotons) != 0u ? 7u * frame.photonCells : 0u;
}
uint freshPhotons(uint table, uint place) { return table + frame.photonCells + 3u * place; }
uint meanPhotons(uint table, uint place) { return table + 4u * frame.photonCells + 3u * place; }

uint photonKey(uint plane, ivec2 at) {
    return max(pcgHash(uint(at.x) + pcgHash(uint(at.y) + plane)), 1u);
}
uint firstPlaceOf(uint key) {
    return pcgHash(key);   // from the key alone, so that the same key is always at the same place
}
vec3 meanOfSquare(uint plane, ivec2 at) {
    const uint key = photonKey(plane, at), first = firstPlaceOf(key), table = photonTable();
    for (uint i = 0u; i < kPhotonTries; ++i) {
        const uint place = (first + i) & (frame.photonCells - 1u), there = photonCells[table + place];
        if (there == 0u) break;
        if (there != key) continue;
        const uint mean = meanPhotons(table, place);
        return uintBitsToFloat(uvec3(photonCells[mean], photonCells[mean + 1u], photonCells[mean + 2u]));
    }
    return vec3(0.0);
}

// How much light photons bring to a place, for each unit of area.
vec3 photonLight(Hit hit) {
    const PhotonSquare square = squareAt(hit);
    const vec2 corner = floor(square.at - 0.5), f = square.at - 0.5 - corner;
    const ivec2 low = ivec2(corner);
    return mix(mix(meanOfSquare(square.plane, low), meanOfSquare(square.plane, low + ivec2(1, 0)), f.x),
               mix(meanOfSquare(square.plane, low + ivec2(0, 1)), meanOfSquare(square.plane, low + ivec2(1, 1)), f.x), f.y);
}
// The same on average, with one look.
vec3 photonLight(Hit hit, vec2 random) {
    const PhotonSquare square = squareAt(hit);
    return meanOfSquare(square.plane, ivec2(floor(square.at + random - 0.5)));
}

#endif
