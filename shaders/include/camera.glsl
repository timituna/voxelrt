// From pixels to rays, and from places back to pixels.
#ifndef VX_CAMERA_GLSL
#define VX_CAMERA_GLSL

#include "rng.glsl"

// Through a place in the picture, from 0 to 1.
Ray rayThrough(vec2 place) {
    const vec2 uv = place * 2.0 - 1.0;
    const vec2 offset = vec2(uv.x * frame.camera.aspect, -uv.y) * frame.camera.tanHalfFovY;
    return Ray(frame.camera.position, normalize(frame.camera.forward + offset.x * frame.camera.right + offset.y * frame.camera.up));
}

// Through this pixel of the part that is rendered now, `shift` away from its middle. With a lens, from another place on it for each sample:
// all of these rays meet at the distance that is sharp. All passes get the same one.
Ray cameraRay(uvec2 pixel, vec2 shift) {
    Ray ray = rayThrough((vec2(pixel + frame.origin) + (0.5 + shift)) / vec2(frame.pictureSize));   // bit by bit the same for every part
    if ((frame.options & kHasLens) != 0u) {
        const vec2 random = sampleFor(pixel + frame.origin, 500u);
        const float r = frame.lensRadius * sqrt(random.x), phi = 2.0 * PI * random.y;
        const vec3 sharp = ray.dir * (frame.focus / dot(ray.dir, frame.camera.forward)), offset = r * (cos(phi) * frame.camera.right + sin(phi) * frame.camera.up);
        ray = Ray(ray.origin + offset, normalize(sharp - offset));
    }
    return ray;
}

// Where something in this direction is on the picture, from 0 to 1. Far outside if it is behind the camera.
vec2 onPicture(View view, vec3 offset) {
    const float depth = dot(offset, view.forward);
    if (depth <= 1e-6) return vec2(1e3);
    const vec2 place = vec2(dot(offset, view.right) / view.aspect, -dot(offset, view.up)) / (depth * view.tanHalfFovY);
    return place * 0.5 + 0.5;
}

// Where a place on an object was in the last frame.
vec3 previousPlace(uint instance, vec3 position) {
    if ((instances[instance].flags & kMoved) == 0u) return position;
    const vec4 local = vec4((instances[instance].localFromWorld * vec4(position, 1.0)).xyz, 1.0);
    return vec3(dot(instances[instance].previous[0], local), dot(instances[instance].previous[1], local), dot(instances[instance].previous[2], local));
}

#endif
