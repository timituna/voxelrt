#include "render/extract.h"

#include "core/systems.h"
#include "core/voxel_ops.h"
#include "core/world.h"

#include <algorithm>
#include <optional>
#include <utility>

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
    for (const auto [entity, environment] : registry.view<const Environment>(entt::exclude<Hidden>).each()) {
        scene.skyTop = environment.skyTop;
        scene.skyBottom = environment.skyBottom;
        scene.ambient = environment.ambient;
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
         registry.view<const PersistentId, const PointLight, const WorldTransform>(entt::exclude<Hidden>).each()) {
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

void extractMaterials(const World& world, SceneView& view) {
    world.assets().materials.forEach([&](AssetHandle<MaterialAsset> handle, const AssetInfo&, const MaterialAsset& m) {
        if (view.materials.size() <= handle.index) view.materials.resize(handle.index + 1);
        view.materials[handle.index] = {.albedo = m.albedo, .roughness = m.roughness, .metallic = m.metallic,
                                        .emission = m.emission, .transmission = m.transmission, .tintDistance = m.tintDistance};
    });
}

void extractModels(World& world, const ViewOptions& options, SceneView& view) {
    const Assets& assets = world.assets();
    view.assets = &assets;
    view.models.reserve(assets.models.count());
    assets.models.forEach([&](AssetHandle<VoxelModel> handle, const AssetInfo& info, const VoxelModel& model) {
        if (!info.missing) view.models.push_back({info.id, handle, info.revision, &model, world.takeDirtyChunks(handle)});
    });

    struct Candidate {
        float distance;
        InstanceView instance;
    };
    std::vector<Candidate> candidates;
    const entt::registry& registry = world.registry();
    for (const auto [entity, id, ref] : registry.view<const PersistentId, const VoxelModelRef>(entt::exclude<Hidden>).each()) {
        const AssetHandle<VoxelModel> handle = assets.models.find(ref.model);
        const VoxelModel* model = assets.models.get(handle);
        const std::optional<glm::ivec3> origin = gridOrigin(registry, entity);
        if (!model || assets.models.info(handle)->missing || model->chunks.empty() || !origin) continue;
        candidates.push_back({0.0f, {id.value, ref.model, *origin}});
    }
    if (candidates.size() > gpu::kMaxInstances) {
        for (Candidate& c : candidates) {
            const CellBox box = *solidBounds(*assets.models.get(c.instance.model));
            const glm::vec3 lo(box.lo + c.instance.origin), hi(box.hi + c.instance.origin);
            c.distance = glm::distance(glm::clamp(view.camera.position, lo, hi), view.camera.position);
        }
        std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
            return std::pair(a.distance, a.instance.entity) < std::pair(b.distance, b.instance.entity);
        });
        view.instancesLeftOut = static_cast<uint32_t>(candidates.size()) - gpu::kMaxInstances;
        candidates.resize(gpu::kMaxInstances);
    }
    for (const Candidate& candidate : candidates) view.instances.push_back(candidate.instance);

    // Where several have a voxel in the same cell, the first one is seen: the one that is being edited, then
    // the other groups in a stable order, also after a reload, and the loose voxels last.
    const auto rank = [&](Uuid entity) { return entity == options.front ? 0 : entity == kLooseVoxels ? 2 : 1; };
    std::sort(view.instances.begin(), view.instances.end(), [&](const InstanceView& a, const InstanceView& b) {
        return std::pair(rank(a.entity), a.entity) < std::pair(rank(b.entity), b.entity);
    });
}

} // namespace

SceneView extract(World& world, const ViewOptions& options) {
    SceneView view;
    extractCamera(world.registry(), view);
    extractEnvironment(world, view.scene);
    extractPointLights(world.registry(), view);
    extractMaterials(world, view);
    view.selection = options.selection;
    extractModels(world, options, view);
    return view;
}

} // namespace vx::render
