#include "render/extract.h"

#include "core/systems.h"
#include "core/world.h"

#include <algorithm>
#include <unordered_map>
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
    for (const auto [entity, environment] : registry.view<const Environment>(entt::exclude<Disabled>).each()) {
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

void extractMaterials(const World& world, SceneView& view) {
    world.assets().materials.forEach([&](AssetHandle<MaterialAsset> handle, const AssetInfo&, const MaterialAsset& m) {
        if (view.materials.size() <= handle.index) view.materials.resize(handle.index + 1);
        view.materials[handle.index] = {.albedo = m.albedo, .roughness = m.roughness, .metallic = m.metallic,
                                        .emission = m.emission, .transmission = m.transmission, .tintDistance = m.tintDistance};
    });
}

void extractModels(World& world, SceneView& view) {
    const Assets& assets = world.assets();
    const uint32_t defaultMaterial = assets.materials.find(kDefaultMaterial).index;
    std::unordered_map<Uuid, uint32_t> indexOf;
    assets.models.forEach([&](AssetHandle<VoxelModel> handle, const AssetInfo& info, const VoxelModel& model) {
        if (info.missing) return;
        indexOf.emplace(info.id, static_cast<uint32_t>(view.models.size()));
        ModelView& out = view.models.emplace_back();
        out.asset = info.id;
        out.capacity = model.capacity;
        out.dims = model.dims;
        out.cells = model.cells;
        out.occupancy = model.occupancy;
        out.dirtyChunks = world.takeDirtyChunks(handle);
        out.materials.fill(defaultMaterial);
        for (uint32_t slot = 1; slot < gpu::kPaletteSize; ++slot) {
            if (model.palette[slot].isNull()) continue;
            const AssetHandle<MaterialAsset> material = assets.materials.find(model.palette[slot]);
            if (material.isValid()) out.materials[slot] = material.index;
        }
    });

    struct Candidate {
        float distance;
        InstanceView instance;
    };
    std::vector<Candidate> candidates;
    for (const auto [entity, id, ref, transform] :
         world.registry().view<const PersistentId, const VoxelModelRef, const WorldTransform>(entt::exclude<Disabled>).each()) {
        const auto model = indexOf.find(ref.model);
        if (model == indexOf.end()) continue;
        // Only the position counts: models do not rotate, even below a rotated parent (design v2 4.1).
        const glm::vec3 origin = glm::vec3(transform.worldFromLocal[3]) - glm::vec3(assets.models.get(ref.model)->pivot);
        const glm::vec3 nearest = glm::clamp(view.camera.position, origin, origin + glm::vec3(view.models[model->second].dims));
        candidates.push_back({glm::distance(nearest, view.camera.position), {id.value, model->second, origin}});
    }
    if (candidates.size() > gpu::kMaxModels) {
        std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
            return std::pair(a.distance, a.instance.entity) < std::pair(b.distance, b.instance.entity);
        });
        view.instancesLeftOut = static_cast<uint32_t>(candidates.size()) - gpu::kMaxModels;
        candidates.resize(gpu::kMaxModels);
    }
    for (const Candidate& candidate : candidates) view.instances.push_back(candidate.instance);
    for (const InstanceView& instance : view.instances) {
        const VoxelModel& model = *assets.models.get(view.models[instance.model].asset);
        for (uint32_t slot = 1; slot < gpu::kPaletteSize; ++slot) {
            const gpu::Material& m = view.materials[view.models[instance.model].materials[slot]];
            view.hasTransparency |= model.usage[slot] > 0 && m.transmission > 0.0f && m.metallic < 1.0f;
        }
    }
    // A stable order: where two models touch or overlap, the first one wins, also after a reload.
    std::sort(view.instances.begin(), view.instances.end(),
              [](const InstanceView& a, const InstanceView& b) { return a.entity < b.entity; });
}

} // namespace

SceneView extract(World& world) {
    SceneView view;
    extractCamera(world.registry(), view);
    extractEnvironment(world, view.scene);
    extractPointLights(world.registry(), view);
    extractMaterials(world, view);
    extractModels(world, view);
    return view;
}

} // namespace vx::render
