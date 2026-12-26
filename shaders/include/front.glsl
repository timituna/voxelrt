// The transparent surface in front of what a pixel shows (design v4 6.2, 7, ADR-0051): what it reflects and scatters is kept
// apart from what is seen through it, so that filters can smooth both, each along its own surface. After trace.glsl.
#ifndef VX_FRONT_GLSL
#define VX_FRONT_GLSL

struct Front {
    Hit     hit;
    Surface surface;       // without the light that passes through
    vec3    dir;           // of the ray that arrives there
    float   transmission;
    vec3    throughput;    // the part of its light that arrives at the camera
};

bool isFrosted(uint material) {
    return (frame.options & kFrostGlass) != 0u && frame.bounces > 0u && materials[material].frosting > 0.0;
}

// `stored`: the pixel of the front image. There has to be such a surface.
Front frontAt(ivec2 pixel, uvec4 stored) {
    Front front;
    const Ray ray = cameraRay(uvec2(pixel), step_.jitter);
    const float distance = uintBitsToFloat(stored.x);
    front.dir = ray.dir;
    front.hit = unpackHit(ray.origin + ray.dir * distance, distance, stored.y, stored.z, stored.w);
    front.surface = surfaceOf(seenMaterial(front.hit, ray.dir, distance));
    front.transmission = transmissionOf(materialOf(front.hit));
    front.surface.f0 = bentF0(front.surface.f0, front.hit);
    front.hit.normal = facingOf(front.hit, ray.dir, distance, front.surface);
    front.surface.diffuse *= (1.0 - front.transmission) * (1.0 - fresnelSchlick(front.surface.f0, max(dot(front.hit.normal, -ray.dir), 0.0)));
    front.throughput = scene.cameraMedium != kAir ? tint(scene.cameraMedium, distance) : vec3(1.0);
    return front;
}

// The light of the front image is divided by this, so that its filters do not blur how much a surface reflects.
float frontWeight(Front front) {
    return max(largest(mirroredShare(front.surface, max(dot(front.hit.normal, -front.dir), 0.0))) + largest(front.surface.diffuse) +
               (isFrosted(front.hit.material) ? front.transmission : 0.0), 0.02);
}

#endif
