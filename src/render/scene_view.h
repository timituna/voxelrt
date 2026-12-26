// What the renderer sees of the world: plain data, rebuilt every frame by extract (design 4.1).
#pragma once

#include "core/camera_effects.h"
#include "core/gpu_shared.h"
#include "core/particle.h"
#include "core/uuid.h"
#include "core/voxel_volume.h"
#include "core/water.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <glm/gtc/quaternion.hpp>

namespace vx::render {

struct CameraView {
    glm::vec3 position{0.0f};
    glm::vec3 right{1.0f, 0.0f, 0.0f}, up{0.0f, 1.0f, 0.0f}, forward{0.0f, 0.0f, -1.0f};
    float fovY = 1.0472f;
    float maxDistance = 2000.0f;

    bool operator==(const CameraView&) const = default;
};

struct VolumeView { // voxels that at least one instance shows
    const VoxelVolume* volume = nullptr; // valid until the World changes
    std::vector<ChunkCoord> dirtyChunks; // taken from the volume: now the renderer's responsibility
};

struct Box {
    glm::vec3 lo{0.0f}, hi{0.0f};
    bool operator==(const Box&) const = default;
};

struct InstanceView { // one visible group, the loose voxels, or the selected ones
    Uuid entity;          // null: the selected ones
    uint32_t volume = 0;  // index into SceneView::volumes; linked copies share one
    glm::mat4 worldFromLocal{1.0f}; // moves and turns, nothing else
    bool isOnGrid = true; // it is not turned, and stands on whole voxels
    uint32_t priority = 0; // the highest is seen where several have a voxel in the same cell
    uint32_t flags = 0;    // gpu::kDimmed, gpu::kHighlighted, gpu::kNotForCamera
    glm::ivec3 imageOffset{0}; // see gpu::VolumeInstance
};

struct WaterView { // the water of one entity
    Uuid entity;
    const WaterSurface* surface = nullptr; // valid until the World changes
    MaterialNumber material = kDefaultNumber;
    uint32_t flags = 0; // gpu::kDimmed
    glm::vec3 ripples{0.0f}; // strength, size, time
};

struct ViewOptions {
    // What the editor adds to the picture. Headless images never have it (design v2.5 3.3, 7.3).
    Uuid openGroup; // it and everything in it is seen first, and the rest is dimmed; null = no group is open
    VoxelVolume* selection = nullptr; // drawn over everything else, highlighted. Not const: its dirty chunks are taken
    glm::ivec3 selectionOrigin{0};
    // What the simulation has made (design v3 9). Valid until the view is drawn.
    std::span<const VisibleParticle> particles = {};
    bool cameraEffects = true; // those of the active camera, also if `camera` is another one
    struct Pose {
        glm::vec3 position{0.0f};
        glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
        std::optional<float> fovY;
    };
    std::optional<Pose> camera = {}; // instead of where the active one is
    float seconds = 1.0f / 60.0f;    // since the last frame: for what changes gradually
};

struct SceneView {
    bool hasCamera = false; // false: `camera` is a default and the UI should say so
    CameraView camera;
    CameraEffects effects;
    float focus = 0.0f; // the distance that is sharp, if something gets blurred. 0: as far as one can see
    gpu::Scene scene{};
    std::vector<gpu::Light> lights; // the most important ones first; the settings say how many are used. exact: 1 = marked as important
    std::vector<Uuid> lightIds;     // whose they are
    float seconds = 1.0f / 60.0f;   // since the last frame
    std::vector<VolumeView> volumes;
    std::vector<InstanceView> instances;  // at most gpu::kMaxInstances
    uint32_t instancesLeftOut = 0;        // beyond that limit
    std::vector<WaterView> waters;        // together with the instances not more than that, either
    std::span<const VisibleParticle> particles; // at most kMostParticles
    bool mayHaveParticles = false;        // something can make them, so the renderer gets ready in time
    std::vector<gpu::Material> materials; // by number; [0] is unused
    struct ImageView {
        std::shared_ptr<const std::vector<std::byte>> file; // null = none
        bool isColour = true;             // otherwise bumps or roughness: plain numbers
        bool operator==(const ImageView&) const = default;
    };
    std::vector<ImageView> images;        // that the materials name by index
    uint64_t materialsRevision = 0;       // changes with them
    bool spreadUploads = false;           // many changed chunks may arrive over several frames (design v3 5.3)
};

} // namespace vx::render
