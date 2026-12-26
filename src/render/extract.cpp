#include "render/extract.h"

#include "core/raycast.h"
#include "core/sky.h"
#include "core/systems.h"
#include "core/voxel_ops.h"
#include "core/world.h"

#include <algorithm>
#include <cmath>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

namespace vx::render {
namespace {

const glm::mat4& worldMatrix(const entt::registry& registry, Entity entity) {
    return registry.get<WorldTransform>(entity).worldFromLocal;
}

void extractCamera(const entt::registry& registry, const ViewOptions& options, SceneView& view) {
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
        const CameraEffects* const effects = registry.try_get<CameraEffects>(entity);
        if (effects && options.cameraEffects) view.effects = *effects;
    }
    if (options.camera) {
        const glm::mat3 axes = glm::mat3_cast(options.camera->rotation);
        view.hasCamera = true;
        view.camera.position = options.camera->position;
        view.camera.right = axes[0];
        view.camera.up = axes[1];
        view.camera.forward = -axes[2];
        if (options.camera->fovY) view.camera.fovY = *options.camera->fovY;
    }
}

void extractEnvironment(const World& world, gpu::Scene& scene) {
    const entt::registry& registry = world.registry();
    for (const auto [entity, environment] : registry.view<const Environment>(entt::exclude<Hidden>).each()) {
        scene.skyTop = environment.skyTop;
        scene.skyBottom = environment.skyBottom;
        scene.ambient = environment.ambient;
        // Koschmieder: where 2 % of the light is left, nothing can be told apart any more.
        const float visibility = environment.visibility > 0.0f ? std::max(environment.visibility, 1.0f) : 0.0f;
        scene.hazeDensity = visibility > 0.0f ? 3.912f / visibility : 0.0f;
        scene.hazeHeight = std::max(visibility / 6.0f, 150.0f);
        scene.hazeColor = environment.hazeColor;
        scene.glare = 0.9f * std::clamp(environment.glare, 0.0f, 1.0f); // with 1, no light would leave its way
        scene.fogDensity = 0.1f * environment.fogStrength;
        scene.fogHeight = environment.fogHeight;
    }
    scene.sunDirection = {0.0f, -1.0f, 0.0f};
    scene.skyLight = 0.0f;
    if (const Entity sun = renderedSun(world); sun != entt::null) {
        scene.sunDirection = -glm::normalize(glm::vec3(worldMatrix(registry, sun)[2]));
        scene.sunColor = registry.get<SunLight>(sun).color;
        scene.sunIntensity = registry.get<SunLight>(sun).intensity;
        scene.sunSize = registry.get<SunLight>(sun).size * 0.5f;
    }
    for (const auto [entity, environment] : registry.view<const Environment>(entt::exclude<Hidden>).each()) {
        scene.skyKind = static_cast<uint32_t>(environment.sky);
        scene.skyBrightness = environment.skyBrightness;
        scene.skyTurn = environment.skyRotation;
        scene.night = 1.0f;
        if (environment.sky != SkyKind::Realistic) continue;
        const SkySun sun = sunOf(environment);
        scene.dust = dustOf(environment.air);
        scene.night = nightOf(sun);
        scene.towardsSun = sun.towards;
        scene.skyLight = scene.sunIntensity;
        // The sun of the scene gives the light, and the time of day the rest.
        scene.sunDirection = -sun.towards;
        scene.sunColor = sun.color;
        if (sun.color == glm::vec3(0.0f)) scene.sunIntensity = 0.0f;
    }
}

// Point lights and spotlights: the important ones first, then the ones nearest to the camera (design v3 5.2).
void extractLights(const entt::registry& registry, SceneView& view) {
    struct Candidate {
        bool important;
        float distance;
        Uuid id; // breaks ties, so that the choice does not depend on storage order
        std::size_t kind;
        gpu::Light light;
    };
    std::vector<Candidate> candidates;
    const auto add = [&](Uuid id, const auto& light, const WorldTransform& pose, std::size_t kind, float coneScale, float coneOffset) {
        if (light.intensity <= 0.0f || light.range <= 0.0f) return;
        const bool isPhysical = light.falloff == Falloff::Physical;
        const glm::vec3 position(pose.worldFromLocal[3]);
        candidates.push_back({light.important, glm::distance(position, view.camera.position), id, kind,
                              {.position = position, .range = light.range, .color = light.color, .intensity = light.intensity,
                               .direction = -glm::normalize(glm::vec3(pose.worldFromLocal[2])), .coneScale = coneScale, .coneOffset = coneOffset,
                               .size = light.size, .exact = light.important ? 1.0f : 0.0f, .isPhysical = isPhysical ? 1u : 0u}});
    };
    for (const auto [entity, id, light, pose] : registry.view<const PersistentId, const PointLight, const WorldTransform>(entt::exclude<Hidden>).each())
        add(id.value, light, pose, 0, 0.0f, 1.0f);
    for (const auto [entity, id, light, pose] : registry.view<const PersistentId, const SpotLight, const WorldTransform>(entt::exclude<Hidden>).each()) {
        const float outer = std::cos(light.outerAngle), inner = std::max(std::cos(std::min(light.innerAngle, light.outerAngle)), outer + 1e-4f);
        const float scale = 1.0f / (inner - outer);
        add(id.value, light, pose, 1, scale, -outer * scale);
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return std::tuple(!a.important, a.distance, a.id, a.kind) < std::tuple(!b.important, b.distance, b.id, b.kind);
    });
    for (const Candidate& candidate : candidates) {
        view.lights.push_back(candidate.light);
        view.lightIds.push_back(candidate.id);
    }
}

void extractMaterials(const World& world, SceneView& view) {
    view.materialsRevision = world.materialsRevision();
    Uuid sky;
    for (const auto [entity, environment] : world.registry().view<const Environment>(entt::exclude<Hidden>).each())
        if (environment.sky != SkyKind::Simple) sky = environment.skyImage;
    std::unordered_map<Uuid, uint32_t> images, numbers; // one more than the index; numbers: those for bumps and roughness
    world.assets().images.forEach([&](AssetHandle<ImageAsset> handle, const AssetInfo& info, const ImageAsset& image) {
        if (!image.file) return; // without it the material is plain
        if (view.images.size() <= handle.index) view.images.resize(std::size_t(handle.index) + 1);
        view.images[handle.index] = {image.file}; // indices stay below kMaxImages, see AssetTable
        images.emplace(info.id, handle.index + 1);
        if (info.id == sky) view.scene.skyImage = handle.index + 1;
    });
    // The graphics card converts the colours of an image that it reads, but not the numbers. An image that is used as both is
    // there twice.
    std::vector<Uuid> asNumbers, asColours{sky};
    world.assets().materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo&, const MaterialAsset& m) {
        for (const ImageKind kind : {ImageKind::Bumps, ImageKind::Roughness}) std::ranges::copy(imagesOf(m, kind), std::back_inserter(asNumbers));
        for (const ImageKind kind : {ImageKind::Colour, ImageKind::Glow}) std::ranges::copy(imagesOf(m, kind), std::back_inserter(asColours));
    });
    std::ranges::sort(asNumbers);
    std::ranges::sort(asColours);
    asNumbers.erase(std::ranges::unique(asNumbers).begin(), asNumbers.end());
    for (const Uuid id : asNumbers) {
        const auto known = images.find(id);
        if (known == images.end()) continue;
        uint32_t index = known->second;
        if (std::ranges::binary_search(asColours, id)) {
            if (view.images.size() == gpu::kImages) continue;
            view.images.push_back(view.images[index - 1]);
            index = static_cast<uint32_t>(view.images.size());
        }
        view.images[index - 1].isColour = false;
        numbers.emplace(id, index);
    }
    const auto perSide = [](const MaterialAsset& m, ImageKind kind, const std::unordered_map<Uuid, uint32_t>& known) {
        glm::uvec3 indices(0);
        for (uint32_t side = 0; side < kSides; ++side)
            if (const auto image = known.find(imageOn(m, Side(side), kind)); image != known.end()) indices[int(side / 2)] |= image->second << (16 * (side % 2));
        return indices;
    };
    world.assets().materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset& m) {
        if (view.materials.size() <= info.number) view.materials.resize(std::size_t(info.number) + 1);
        gpu::Material& out = view.materials[info.number];
        out = {.albedo = m.albedo, .roughness = m.roughness, .metallic = m.metallic, .emission = m.emission, .transmission = m.transmission,
               .tintDistance = m.tintDistance, .images = perSide(m, ImageKind::Colour, images), .imageScale = 1.0f / m.imageSize, .flags = (m.filter == TextureFilter::Smooth ? gpu::kSmooth : 0u) | (m.lightsSurroundings ? gpu::kLightsUp : 0u) | (m.castsCaustics ? gpu::kCastsCaustics : 0u),
               .bending = m.bending, .frosting = m.frosting, .glow = m.albedo, .bumps = perSide(m, ImageKind::Bumps, numbers),
               .roughnessImages = perSide(m, ImageKind::Roughness, numbers), .glowImages = perSide(m, ImageKind::Glow, images)};
        if ((out.bumps | out.roughnessImages | out.glowImages) != glm::uvec3(0)) out.flags |= gpu::kHasDetail | (m.flipBumps ? gpu::kFlipBumps : 0u);
    });
}

void extractWater(const World& world, const ViewOptions& options, SceneView& view) {
    constexpr std::size_t kMost = 64;
    view.scene.cameraMedium = gpu::kNone;
    const glm::vec3 camera = view.camera.position;
    for (const Uuid id : world.sceneEntities()) {
        const WaterSurface* const surface = world.registry().try_get<WaterSurface>(world.find(id));
        if (!surface || surface->highest == 0 || view.waters.size() == kMost) continue;
        const MaterialNumber number = world.materialNumber(surface->water.material);
        const WaterMotion* const motion = world.registry().try_get<WaterMotion>(world.find(id));
        const glm::vec3 ripples(surface->water.rippleStrength, surface->water.rippleSize, motion ? motion->ripples : 0.0);
        view.waters.push_back({id, surface, number, options.openGroup.isNull() ? 0u : gpu::kDimmed, ripples});
        const glm::ivec3 cell(glm::floor(glm::clamp(camera, -1e6f, 1e6f)));
        const gpu::Material& look = view.materials[number];
        if (look.transmission > 0.0f && look.metallic < 1.0f && surface->has({cell.x, cell.z}) && cell.y >= surface->corner.y && cell.y < surface->top({cell.x, cell.z}))
            view.scene.cameraMedium = number;
    }
}

void extractVolumes(World& world, const ViewOptions& options, SceneView& view) {
    std::vector<PlacedVolume> placed = placedVolumes(world, options.openGroup);
    std::erase_if(placed, [](const PlacedVolume& v) { return v.volume->chunks.empty(); });
    const std::size_t room = gpu::kMaxInstances - (options.selection ? 1 : 0) - view.waters.size();
    if (placed.size() > room) { // the ones nearest to the camera
        struct Candidate {
            float distance;
            std::size_t index;
            bool operator<(const Candidate& other) const { return std::pair(distance, index) < std::pair(other.distance, other.index); }
        };
        std::vector<Candidate> candidates;
        for (std::size_t i = 0; i < placed.size(); ++i) {
            const CellBox box = *solidBounds(*placed[i].volume);
            const glm::vec3 camera(glm::inverse(placed[i].worldFromLocal) * glm::vec4(view.camera.position, 1.0f)); // as the group sees it
            candidates.push_back({glm::distance(glm::clamp(camera, glm::vec3(box.lo), glm::vec3(box.hi)), camera), i});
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
    const bool hides = !world.registry().view<const NotForCamera>().empty();
    view.scene.hides = hides ? 1u : 0u;
    std::unordered_map<Uuid, uint32_t> indices; // of the volumes, by owner
    for (const PlacedVolume& v : placed) {
        const auto [entry, isNew] = indices.try_emplace(v.owner, static_cast<uint32_t>(view.volumes.size()));
        if (isNew) view.volumes.push_back({v.volume, world.takeDirtyChunks(v.owner)});
        const bool isDimmed = open != entt::null && !isInside(world, world.find(v.entity), open);
        const bool isUnseen = hides && world.registry().all_of<NotForCamera>(world.find(v.entity));
        view.instances.push_back({v.entity, entry->second, v.worldFromLocal, v.isOnGrid, v.priority + 1, (isDimmed ? gpu::kDimmed : 0u) | (isUnseen ? gpu::kNotForCamera : 0u), v.imageOffset});
    }
    if (options.selection && !options.selection->chunks.empty()) {
        const auto level = std::find_if(placed.begin(), placed.end(), [&](const PlacedVolume& v) { return v.entity == options.openGroup; });
        const glm::ivec3 imageOffset = level == placed.end() ? options.selectionOrigin : options.selectionOrigin - level->origin + level->imageOffset;
        view.instances.push_back({{}, static_cast<uint32_t>(view.volumes.size()), glm::translate(glm::mat4(1.0f), glm::vec3(options.selectionOrigin)), true, ~0u,
                                  gpu::kHighlighted, imageOffset});
        view.volumes.push_back({options.selection, std::exchange(options.selection->dirtyChunks, {})});
    }
}


// As the automatic focus of a camera: on what is in the middle of the picture. Water does not count.
float distanceInTheMiddle(const SceneView& view) {
    const Ray ray{view.camera.position, view.camera.forward};
    float nearest = 0.0f;
    for (const InstanceView& instance : view.instances) {
        const glm::mat4 localFromWorld = glm::inverse(instance.worldFromLocal);
        const Ray local{glm::vec3(localFromWorld * glm::vec4(ray.origin, 1.0f)), glm::normalize(glm::mat3(localFromWorld) * ray.direction)};
        const std::optional<VoxelHit> hit = raycast(*view.volumes[instance.volume].volume, local);
        if (hit && hit->distance > 0.0f && (nearest == 0.0f || hit->distance < nearest)) nearest = hit->distance;
    }
    return nearest < view.camera.maxDistance ? nearest : 0.0f;
}
} // namespace

SceneView extract(World& world, const ViewOptions& options) {
    SceneView view;
    view.seconds = options.seconds;
    extractCamera(world.registry(), options, view);
    extractEnvironment(world, view.scene);
    extractLights(world.registry(), view);
    extractMaterials(world, view);
    extractWater(world, options, view);
    extractVolumes(world, options, view);
    if (view.effects.blur > 0.0f) view.focus = view.effects.focusDistance > 0.0f ? view.effects.focusDistance : distanceInTheMiddle(view);
    view.particles = options.particles.first(std::min(options.particles.size(), kMostParticles));
    view.mayHaveParticles = !view.particles.empty() || !world.registry().view<const ParticleEmitter>().empty();
    return view;
}

} // namespace vx::render
