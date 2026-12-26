// Where photons are sent: to everything that bends or mirrors light into patterns (design v4 6.4, ADR-0055).
#pragma once

#include "core/gpu_shared.h"
#include "core/voxel_ops.h"

#include <optional>
#include <span>
#include <vector>

namespace vx::render {

// Materials that turn light instead of only taking some of it away. As in photons.glsl.
bool isLens(const gpu::Material& material);
bool isMirror(const gpu::Material& material);

// The box around all voxels of a chunk that do so, relative to it.
std::optional<CellBox> casterIn(const Chunk& chunk, std::span<const gpu::Material> materials);

struct Caster {             // the part of a volume in one chunk
    uint32_t instance = 0;
    CellBox box;            // in the cells of the instance
};
struct PhotonOptions {
    uint32_t count = 0;     // in each frame; 0: none
    float distance = 0.0f;  // from the camera, of what gets some
    bool operator==(const PhotonOptions&) const = default;
};
struct PhotonPlan {
    std::vector<gpu::PhotonTarget> targets; // with its photons, one after the other
    uint32_t squares = 8;                   // along the edge of a voxel: as fine as so many photons can show
    float reach = 0.0f;                     // how far away from the camera things really get some: not more than there is room for
};
// Shares the photons among the pairs of a caster and a main light, by how much light arrives there.
PhotonPlan planPhotons(std::span<const Caster> casters, std::span<const gpu::VolumeInstance> instances, const gpu::Scene& scene,
                       std::span<const gpu::Light> mainLamps, glm::vec3 camera, const PhotonOptions& options);

} // namespace vx::render
