// Images on materials (design v3 6.2, ADR-0043). Where an image is on a voxel follows from the voxel's place and the
// side that was hit; compute shaders have no derivatives, so its size on the screen follows from distance and angle.
#ifndef VX_IMAGES_GLSL
#define VX_IMAGES_GLSL

layout(set = 0, binding = 11) uniform texture2D images[kImages];
layout(set = 0, binding = 12) uniform sampler pixelatedSampler;
layout(set = 0, binding = 13) uniform sampler smoothSampler;

// The part of the material's colour that comes from its image. `dir` is the direction of the ray and `distance` how far
// it has travelled since the camera.
vec3 imageColor(Material m, Hit hit, vec3 dir, float distance) {
    const vec3 axes = abs(hit.localNormal);
    const uint axis = axes.x > 0.5 ? 0u : axes.y > 0.5 ? 1u : 2u;
    const bool isUp = hit.localNormal[axis] > 0.0;
    const uint side = 2u * axis + (isUp ? 0u : 1u); // as in the enum Side
    const uint image = (m.images[side >> 1] >> (16u * (side & 1u))) & 0xFFFFu;
    if (image == 0u) return vec3(1.0);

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
    const vec3 right = axis == 0u ? vec3(0.0, 0.0, -sign) : vec3(sign, 0.0, 0.0);
    const vec3 down = axis == 1u ? vec3(0.0, 0.0, 1.0) : vec3(0.0, -1.0, 0.0);
    const vec2 place = fract(vec2(dot(position, right), dot(position, down)) * m.imageScale);

    // The part of the surface that one sample stands for: an ellipse, longer the flatter the ray arrives.
    const float width = distance * 2.0 * frame.tanHalfFovY / (float(imageSize(sceneImage).y) * sqrt(float(frame.samples)));
    const float cosine = abs(dir[axis]);
    const vec3 along = dir - hit.localNormal * dot(dir, hit.localNormal);
    const float flatness = length(along);
    const vec2 major = flatness < 1e-4 ? vec2(1.0, 0.0) : vec2(dot(along, right), dot(along, down)) / flatness;
    const vec2 dx = major * (width * m.imageScale / max(cosine, 0.02));
    const vec2 dy = vec2(-major.y, major.x) * (width * m.imageScale);
    if ((m.flags & kSmooth) != 0u) return textureGrad(sampler2D(images[nonuniformEXT(image - 1u)], smoothSampler), place, dx, dy).rgb;
    return textureGrad(sampler2D(images[nonuniformEXT(image - 1u)], pixelatedSampler), place, dx, dy).rgb;
}

// The material of a surface as it is seen: with its image.
Material seenMaterial(Hit hit, vec3 dir, float distance) {
    Material m = materialOf(hit);
    if (PARTICLES && hit.material == kParticle) return m;
    m.albedo *= imageColor(m, hit, dir, distance);
    return m;
}

#endif
