// The only file in vx_render that includes ECS headers (design §4.2).
#include "render/extract.h"

#include <algorithm>

#include "core/components.h"
#include "core/world.h"

namespace vx::render {

SceneView extract(const World& world) {
    const entt::registry& reg = world.registry();
    SceneView out;

    for (const Entity e :
         reg.view<ActiveCamera, Camera, WorldTransform>(entt::exclude<Disabled>)) {
        const glm::mat4& m = reg.get<WorldTransform>(e).worldFromLocal;
        const Camera& cam = reg.get<Camera>(e);
        out.camera.valid = true;
        out.camera.position = glm::vec3(m[3]);
        out.camera.right = glm::normalize(glm::vec3(m[0]));
        out.camera.up = glm::normalize(glm::vec3(m[1]));
        out.camera.forward = -glm::normalize(glm::vec3(m[2]));
        out.camera.fovY = cam.fovY;
        out.camera.maxDistance = cam.maxDistance;
        break;  // exactly one active camera
    }

    gpu::Scene& s = out.scene;
    s.sunDirection = glm::normalize(glm::vec3(0.4f, 0.8f, 0.3f));
    s.sunIntensity = 0.0f;
    s.sunColor = glm::vec3(1.0f);
    s.skyTop = glm::vec3(0.0f);
    s.skyBottom = glm::vec3(0.4f, 0.65f, 1.0f);
    s.ambient = 1.0f;
    s.maxSteps = 512;
    s.aoRadius = 4.0f;
    for (const Entity e : reg.view<Environment>(entt::exclude<Disabled>)) {
        const Environment& env = reg.get<Environment>(e);
        s.skyTop = env.skyTop;
        s.skyBottom = env.skyBottom;
        s.ambient = env.ambient;
        s.maxSteps = env.maxSteps;
        break;
    }
    for (const Entity e : reg.view<SunLight, WorldTransform>(entt::exclude<Disabled>)) {
        const SunLight& sun = reg.get<SunLight>(e);
        // Light travels along -Z, so the direction toward the sun is +Z.
        s.sunDirection = glm::normalize(glm::vec3(reg.get<WorldTransform>(e).worldFromLocal[2]));
        s.sunColor = sun.color;
        s.sunIntensity = sun.intensity;
        break;
    }

    // Point lights nearest to the camera (design §6.5).
    std::vector<std::pair<float, gpu::PointLight>> lights;
    for (const Entity e : reg.view<PointLight, WorldTransform>(entt::exclude<Disabled>)) {
        const PointLight& pl = reg.get<PointLight>(e);
        gpu::PointLight g{};
        g.position = glm::vec3(reg.get<WorldTransform>(e).worldFromLocal[3]);
        g.intensity = pl.intensity;
        g.color = pl.color;
        g.range = pl.range;
        lights.emplace_back(glm::distance(g.position, out.camera.position), g);
    }
    std::sort(lights.begin(), lights.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t i = 0; i < lights.size() && i < gpu::kMaxPointLights; ++i) {
        out.pointLights.push_back(lights[i].second);
    }
    s.pointLightCount = static_cast<uint32_t>(out.pointLights.size());

    for (const Entity e : reg.view<VoxelModelRef, WorldTransform>(entt::exclude<Disabled>)) {
        if (out.models.size() >= gpu::kMaxModels) break;
        const Uuid asset = reg.get<VoxelModelRef>(e).model;
        const auto handle = world.assets().find(asset);
        if (!handle.valid()) continue;
        out.models.push_back(ModelView{asset, handle, reg.get<WorldTransform>(e).worldFromLocal,
                                       static_cast<uint32_t>(entt::to_integral(e))});
    }
    return out;
}

}  // namespace vx::render
