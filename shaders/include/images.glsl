// Images on materials (design v3 6.2, v4 11.1, ADR-0043). Where an image is on a voxel follows from the voxel's place and the
// side that was hit; compute shaders have no derivatives, so its size on the screen follows from distance and angle.
#ifndef VX_IMAGES_GLSL
#define VX_IMAGES_GLSL

#include "image_table.glsl"

struct ImagePlace {
    uint side;          // as in the enum Side
    vec2 place;
    vec2 dx, dy;        // the part of the surface that one sample stands for
    vec3 right, down;   // of the image, as the volume sees them
};

uint imageOn(uvec3 perSide, uint side) {   // one more than its index; 0: there is none
    return (perSide[side >> 1] >> (16u * (side & 1u))) & 0xFFFFu;
}

// `dir` is the direction of the ray and `distance` how far it has travelled since the camera.
ImagePlace imagePlaceOf(Material m, Hit hit, vec3 dir, float distance) {
    ImagePlace at;
    const vec3 axes = abs(hit.localNormal);
    const uint axis = axes.x > 0.5 ? 0u : axes.y > 0.5 ? 1u : 2u;
    const bool isUp = hit.localNormal[axis] > 0.0;
    at.side = 2u * axis + (isUp ? 0u : 1u);

    vec3 position = hit.position;
    if ((instances[hit.instance].flags & kTurned) != 0u) {
        const mat4 localFromWorld = instances[hit.instance].localFromWorld;
        position = (localFromWorld * vec4(position, 1.0)).xyz;
        dir = mat3(localFromWorld) * dir;
    } else {
        position -= instances[hit.instance].worldFromLocal[3].xyz;
    }
    position += vec3(instances[hit.instance].imageOffset);

    // Upright on walls; on the top and the bottom, north is up. Right and down as one sees them from outside.
    const float sign = isUp ? 1.0 : -1.0;
    at.right = axis == 0u ? vec3(0.0, 0.0, -sign) : vec3(sign, 0.0, 0.0);
    at.down = axis == 1u ? vec3(0.0, 0.0, 1.0) : vec3(0.0, -1.0, 0.0);
    at.place = fract(vec2(dot(position, at.right), dot(position, at.down)) * m.imageScale);

    // An ellipse, longer the flatter the ray arrives.
    const float width = distance * frame.footprint;
    const float cosine = abs(dir[axis]);
    const vec3 along = dir - hit.localNormal * dot(dir, hit.localNormal);
    const float flatness = length(along);
    const vec2 major = flatness < 1e-4 ? vec2(1.0, 0.0) : vec2(dot(along, at.right), dot(along, at.down)) / flatness;
    at.dx = major * (width * m.imageScale / max(cosine, 0.02));
    at.dy = vec2(-major.y, major.x) * (width * m.imageScale);
    return at;
}

vec3 readImage(uint image, bool isSmooth, ImagePlace at) {
    if (isSmooth) return textureGrad(sampler2D(images[nonuniformEXT(image - 1u)], smoothSampler), at.place, at.dx, at.dy).rgb;
    return textureGrad(sampler2D(images[nonuniformEXT(image - 1u)], pixelatedSampler), at.place, at.dx, at.dy).rgb;
}

// Turns the normal to what the normal map says, and makes the surface rougher where the map has details that are too small to
// be seen: their mean is shorter than 1.
void addBumps(inout Material m, inout Hit hit, uint image, ImagePlace at, vec3 dir) {
    vec3 mean = readImage(image, (m.flags & kSmooth) != 0u, at) * (255.0 / 127.5) - (128.0 / 127.5);
    if ((m.flags & kFlipBumps) != 0u) mean.y = -mean.y;
    const float size = length(mean);
    if (size < 0.1 || size > 1.3 || mean.z <= 0.0) return;   // no normal map, or white because there was no room for it
    const float alpha = m.roughness * m.roughness, lost = max(1.0 - size - 0.01, 0.0) / size;
    if (lost > 0.0) m.roughness = min(pow(alpha * alpha + 2.0 * lost, 0.25), 1.0);
    const vec3 local = (mean.x * at.right - mean.y * at.down + mean.z * hit.localNormal) / size;
    vec3 turned = inWorld(hit.instance, local);
    // From here, only what faces the ray can be seen.
    const float towards = dot(turned, dir);
    if (towards > -0.02) turned = normalize(turned - (towards + 0.02) * dir);
    hit.normal = turned;
}

// The material of a surface as it is seen, with its images. Bumps change hit.normal; sideOf(hit) stays as it is.
Material seenMaterial(inout Hit hit, vec3 dir, float distance) {
    Material m = materialOf(hit);
    if (PARTICLES && hit.material == kParticle) return m;
    const uint wanted = (m.flags & kHasDetail) != 0u ? kUseColourImages | kUseBumps | kUseRoughness | kUseGlow : kUseColourImages;
    if ((frame.options & wanted) == 0u || ((m.flags & kHasDetail) == 0u && (m.images.x | m.images.y | m.images.z) == 0u)) return m;
    const bool isSmooth = (m.flags & kSmooth) != 0u;
    const ImagePlace at = imagePlaceOf(m, hit, dir, distance);
    uint image = imageOn(m.images, at.side);
    if (image != 0u && (frame.options & kUseColourImages) != 0u) {
        const vec3 color = readImage(image, isSmooth, at);
        m.albedo *= color;
        m.glow *= color;
    }
    if ((m.flags & kHasDetail) == 0u) return m;
    if ((frame.options & kUseGlow) != 0u && (m.glowImages.x | m.glowImages.y | m.glowImages.z) != 0u) {
        image = imageOn(m.glowImages, at.side);
        m.glow = image != 0u ? readImage(image, isSmooth, at) : vec3(0.0);   // sides without one are dark
    }
    image = imageOn(m.roughnessImages, at.side);
    if (image != 0u && (frame.options & kUseRoughness) != 0u) m.roughness *= readImage(image, isSmooth, at).r;
    image = imageOn(m.bumps, at.side);
    if (image != 0u && (frame.options & kUseBumps) != 0u) addBumps(m, hit, image, at, dir);
    return m;
}

#endif
