// Small upright cubes with a colour each (design v3 9). They have a tree of their own, whose leaves are the cubes; see
// kParticle in gpu_shared.h. Only rays that come from the camera look for them.
#ifndef VX_PARTICLES_GLSL
#define VX_PARTICLES_GLSL

layout(set = 0, binding = 15, scalar) readonly buffer ParticleBlock { Node particleNodes[]; };

// While a ray comes from the camera.
bool seesParticles = false;

// The nearest one before `t`, seen from outside.
bool traceParticles(GridRay ray, inout float t, out vec3 normal, out uint color) {
    bool isHit = false;
    for (uint n = 0u; n < scene.particleNodes;) {
        const Node node = particleNodes[n];
        const vec3 a = (node.lo - ray.origin) * ray.inv;
        const vec3 b = (node.hi - ray.origin) * ray.inv;
        const vec3 near = min(a, b);
        const vec3 far = max(a, b);
        const float begin = max(near.x, max(near.y, near.z)), end = min(far.x, min(far.y, far.z));
        if (begin > end || end < 0.0 || begin >= t) {
            n = node.next;
            continue;
        }
        ++n;
        if (node.instance == kNone || begin < 0.0) continue;
        isHit = true;
        t = begin;
        color = node.instance;
        normal = -minAxis(-near) * vec3(ray.forward * 2 - 1);
    }
    return isHit;
}

#endif
