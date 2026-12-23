#include "render/extract.h"

#include "core/systems.h"
#include "core/voxel_ops.h"
#include "core/world.h"

#include <algorithm>
#include <unordered_map>
#include <utility>
#include <vector>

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
    view.materialsRevision = world.materialsRevision();
    world.assets().materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset& m) {
        if (view.materials.size() <= info.number) view.materials.resize(std::size_t(info.number) + 1);
        view.materials[info.number] = {.albedo = m.albedo, .roughness = m.roughness, .metallic = m.metallic,
                                       .emission = m.emission, .transmission = m.transmission, .tintDistance = m.tintDistance};
    });
}

void extractVolumes(World& world, const ViewOptions& options, SceneView& view) {
    std::vector<PlacedVolume> placed = placedVolumes(world, options.openGroup);
    std::erase_if(placed, [](const PlacedVolume& v) { return v.volume->chunks.empty(); });
    const std::size_t room = gpu::kMaxInstances - (options.selection ? 1 : 0);
    if (placed.size() > room) { // the ones nearest to the camera
        struct Candidate {
            float distance;
            std::size_t index;
            bool operator<(const Candidate& other) const { return std::pair(distance, index) < std::pair(other.distance, other.index); }
        };
        std::vector<Candidate> candidates;
        for (std::size_t i = 0; i < placed.size(); ++i) {
            const CellBox box = solidBounds(*placed[i].volume)->movedBy(placed[i].origin);
            candidates.push_back({glm::distance(glm::clamp(view.camera.position, glm::vec3(box.lo), glm::vec3(box.hi)), view.camera.position), i});
        }
        std::nth_element(candidates.begin(), candidates.begin() + std::ptrdiff_t(room), candidates.end());
        std::vector<bool> isLeftOut(placed.size());
        for (std::size_t i = room; i < candidates.size(); ++i) isLeftOut[candidates[i].index] = true;
        view.instancesLeftOut = static_cast<uint32_t>(placed.size() - room);
        std::size_t index = 0;
        std::erase_if(placed, [&](const PlacedVolume&) { return isLeftOut[index++]; });
    }

    const Entity open = options.openGroup.isNull() ? Entity{entt::null} : world.find(options.openGroup);
    view.scene.dimSky = open != entt::null ? 1u : 0u;
    std::unordered_map<Uuid, uint32_t> indices; // of the volumes, by owner
    for (const PlacedVolume& v : placed) {
        const auto [entry, isNew] = indices.try_emplace(v.owner, static_cast<uint32_t>(view.volumes.size()));
        if (isNew) view.volumes.push_back({v.volume, world.takeDirtyChunks(v.owner)});
        const bool isDimmed = open != entt::null && !isInside(world, world.find(v.entity), open);
        view.instances.push_back({v.entity, entry->second, v.origin, v.priority, isDimmed ? gpu::kDimmed : 0u});
    }
    if (options.selection && !options.selection->chunks.empty()) {
        view.instances.push_back({{}, static_cast<uint32_t>(view.volumes.size()), options.selectionOrigin, ~0u, gpu::kHighlighted});
        view.volumes.push_back({options.selection, std::exchange(options.selection->dirtyChunks, {})});
    }
}

} // namespace

SceneView extract(World& world, const ViewOptions& options) {
    SceneView view;
    extractCamera(world.registry(), view);
    extractEnvironment(world, view.scene);
    extractPointLights(world.registry(), view);
    extractMaterials(world, view);
    extractVolumes(world, options, view);
    return view;
}

} // namespace vx::render
