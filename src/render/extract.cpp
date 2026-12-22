#include "render/extract.h"

#include "core/systems.h"
#include "core/world.h"

#include <algorithm>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

namespace vx::render {
namespace {

const glm::mat4& worldMatrix(const entt::registry& registry, Entity entity) {
    return registry.get<WorldTransform>(entity).worldFromLocal;
}

void extractCamera(const entt::registry& registry, SceneView& view) {
    for (const auto [entity, camera, transform] :
         registry.view<const Camera, const WorldTransform, const ActiveCamera>(entt::exclude<Disabled>).each()) {
        const glm::mat4& m = transform.worldFromLocal;
        view.hasCamera = true;
        view.camera = {.position = glm::vec3(m[3]),
                       .right = glm::normalize(glm::vec3(m[0])),
                       .up = glm::normalize(glm::vec3(m[1])),
                       .forward = -glm::normalize(glm::vec3(m[2])),
                       .fovY = camera.fovY,
                       .maxDistance = camera.maxDistance};
    }
}

void extractEnvironment(const World& world, gpu::Scene& scene) {
    const entt::registry& registry = world.registry();
    scene.maxSteps = Environment{}.maxSteps;
    for (const auto [entity, environment] : registry.view<const Environment>(entt::exclude<Disabled>).each()) {
        scene.skyTop = environment.skyTop;
        scene.skyBottom = environment.skyBottom;
        scene.ambient = environment.ambient;
        scene.maxSteps = environment.maxSteps;
    }
    scene.sunDirection = {0.0f, -1.0f, 0.0f};
    if (const Entity sun = renderedSun(world); sun != entt::null) {
        scene.sunDirection = -glm::normalize(glm::vec3(worldMatrix(registry, sun)[2]));
        scene.sunColor = registry.get<SunLight>(sun).color;
        scene.sunIntensity = registry.get<SunLight>(sun).intensity;
    }
}

// The kMaxPointLights lights nearest to the camera (design 6.5).
void extractPointLights(const entt::registry& registry, SceneView& view) {
    struct Candidate {
        float distance;
        Uuid id; // breaks ties, so that the choice does not depend on storage order
        gpu::PointLight light;
    };
    std::vector<Candidate> candidates;
    for (const auto [entity, id, light, transform] :
         registry.view<const PersistentId, const PointLight, const WorldTransform>(entt::exclude<Disabled>).each()) {
        if (light.intensity <= 0.0f || light.range <= 0.0f) continue;
        const glm::vec3 position(transform.worldFromLocal[3]);
        candidates.push_back({glm::distance(position, view.camera.position), id.value,
                              {.position = position, .intensity = light.intensity, .color = light.color, .range = light.range}});
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return std::pair(a.distance, a.id) < std::pair(b.distance, b.id);
    });
    const std::size_t count = std::min<std::size_t>(candidates.size(), gpu::kMaxPointLights);
    for (std::size_t i = 0; i < count; ++i) view.pointLights[i] = candidates[i].light;
    view.scene.pointLightCount = static_cast<uint32_t>(count);
}

// v1 shows one model: the first enabled one in scene order. v2 (G6) turns this into a loop.
void extractModel(World& world, SceneView& view) {
    const entt::registry& registry = world.registry();
    const Entity entity = renderedModel(world);
    if (entity == entt::null) return;
    const Uuid asset = registry.get<VoxelModelRef>(entity).model;
    VoxelModel& model = *world.assets().get(world.assets().find(asset));

    // Local space for the GPU starts at the corner of cell (0,0,0), so the pivot is folded in here.
    gpu::ModelInstance instance{};
    instance.worldFromLocal = glm::translate(worldMatrix(registry, entity), -model.pivot);
    instance.localFromWorld = glm::inverse(instance.worldFromLocal);
    instance.dims = model.dims;
    instance.cellSize = model.cellSize;
    std::copy(model.palette.begin(), model.palette.end(), instance.palette);
    view.instances.push_back(instance);
    view.scene.modelCount = 1;

    view.volume = VolumeView{.asset = asset,
                             .capacity = model.capacity,
                             .dims = model.dims,
                             .cells = model.cells,
                             .occupancy = model.occupancy,
                             .dirtyChunks = std::exchange(model.dirtyChunks, {})};
}

} // namespace

SceneView extract(World& world) {
    SceneView view;
    extractCamera(world.registry(), view);
    extractEnvironment(world, view.scene);
    extractPointLights(world.registry(), view);
    extractModel(world, view);
    return view;
}

} // namespace vx::render
