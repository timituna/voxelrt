// What a pixel shows, as the first pass writes it for the others (design v4 6.2, 7): behind glass and water, that is what is
// seen through them. In front of it there can be a transparent surface, and that is kept, too.
#ifndef VX_SURFACE_GLSL
#define VX_SURFACE_GLSL

// Position image: the place in the world, and how far the ray has gone to get there; negative: only the sky is seen.
// Surface image, 4 x 32 bits:
//   x: index of the instance, 12 bits; face, 3 bits, see faceOf(); flags, see below
//   y: the plane of the face in the cells of its volume, 16 bits; VolumeInstance::id if that is turned, 16 bits. Two
//      pixels with the same y and the same face are in one plane
//   z: number of the material, 16 bits; medium in front of it, 16 bits. Of a particle: its colour
//   w: the direction of the ray that arrived there
// Front image: distance, instance and face, plane, and material and medium of the first transparent surface in the way.
const uint kSeen        = 1u << 15;
const uint kSeenParticle = 1u << 16;
const uint kHasFront    = 1u << 17;
const uint kAoOfFront   = 1u << 18;   // the ray for ambient occlusion starts at the front surface
const uint kShownDimmed = 1u << 19;
const uint kOnlyScatters = 1u << 20;  // only the part of its light that neither passes through nor is mirrored
const uint kMirrored     = 1u << 21;  // seen in a mirror, or through something that bends light: it seems to be somewhere else
const uint kHighlightShift = 24u;     // how strongly it is highlighted, 8 bits

uint faceOf(vec3 normal) {
    const vec3 axes = abs(normal);
    const uint axis = axes.x > 0.5 ? 0u : axes.y > 0.5 ? 1u : 2u;
    return 2u * axis + (normal[axis] > 0.0 ? 1u : 0u);
}
vec3 normalOf(uint face) {
    vec3 normal = vec3(0.0);
    normal[face >> 1] = (face & 1u) != 0u ? 1.0 : -1.0;
    return normal;
}
uint faceIn(uint x) {
    return (x >> 12) & 7u;
}

uint packDirection(vec3 d) {
    d /= abs(d.x) + abs(d.y) + abs(d.z);
    const vec2 folded = (1.0 - abs(d.yx)) * mix(vec2(-1.0), vec2(1.0), greaterThanEqual(d.xy, vec2(0.0)));
    return packSnorm2x16(d.z >= 0.0 ? d.xy : folded);
}
vec3 unpackDirection(uint v) {
    const vec2 e = unpackSnorm2x16(v);
    vec3 d = vec3(e, 1.0 - abs(e.x) - abs(e.y));
    const float t = max(-d.z, 0.0);
    d.xy -= mix(vec2(-t), vec2(t), greaterThanEqual(d.xy, vec2(0.0)));
    return normalize(d);
}

uint packPlane(Hit hit) {
    const uint face = faceOf(hit.localNormal);
    const uint id = (instances[hit.instance].flags & kTurned) != 0u ? instances[hit.instance].id : 0u;
    return (uint(hit.cell[face >> 1] + int(face & 1u)) & 0xFFFFu) | (id << 16);
}
uint packMaterial(Hit hit) {
    return (hit.material & 0xFFFFu) | (hit.medium << 16);
}

// How many voxels one plane is in front of the other; a large number if they do not belong together at all.
int planeDistance(uvec2 a, uvec2 b) {   // x and y of the surface image
    if (faceIn(a.x) != faceIn(b.x) || (a.y >> 16) != (b.y >> 16)) return 1 << 20;
    return abs(bitfieldExtract(int(a.y), 0, 16) - bitfieldExtract(int(b.y), 0, 16));
}

// The hit that was written, from its place and three of its numbers.
Hit unpackHit(vec3 position, float distance, uint x, uint y, uint z) {
    Hit hit;
    hit.t = distance;
    hit.position = position;
    hit.instance = x & 0xFFFu;
    const uint face = faceIn(x);
    hit.localNormal = normalOf(face);
    hit.material = z & 0xFFFFu;
    hit.medium = z >> 16;
    if (hit.medium >= 0xFFFEu) hit.medium |= 0xFFFF0000u;
    hit.normal = hit.localNormal;
    vec3 local = position;
    if ((x & kSeenParticle) != 0u) {
        hit.instance = z;
        hit.material = kParticle;
        hit.medium = kAir;
    } else if ((instances[hit.instance].flags & kTurned) != 0u) {
        hit.normal = normalize(mat3(instances[hit.instance].worldFromLocal) * hit.localNormal);
        local = (instances[hit.instance].localFromWorld * vec4(position, 1.0)).xyz;
    }
    hit.cell = ivec3(floor(local));
    hit.cell[face >> 1] = bitfieldExtract(int(y), 0, 16) - int(face & 1u);
    hit.rayOrigin = position + hit.normal * surfaceBias(position, frame.camera.position);
    return hit;
}

#endif
