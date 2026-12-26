// Which lamps are main lights, and all other lights as one list to choose from (design v4 5.2, 5.3, ADR-0049, ADR-0050).
#pragma once

#include "core/gpu_shared.h"
#include "core/uuid.h"
#include "core/voxel_volume.h"
#include "render/photon_targets.h"

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace vx::render {

struct LightOptions {          // what the settings say about lights
    uint32_t mainLamps = 0;    // at most
    uint32_t directLamps = 8;  // so many lamps after them get a ray each
    bool choosesAtRandom = false; // from the list, with the lamps after the direct ones
    bool usesGlow = false;     // the list has what glows
    uint32_t causticSize = 0;  // of the maps of caustics; 0: there are none
    PhotonOptions photons;     // sent to glass and metal
    float seconds = 1.0f / 60.0f; // since the last frame
    bool operator==(const LightOptions&) const = default;
};

// Of the lamps that are marked as important, the ones with the strongest effect at the camera are main lights. One takes the
// place of another only if it is clearly stronger, and then gradually, so that shadows and beams do not jump.
class MainLamps {
public:
    // Puts the main lamps first and sets gpu::Light::exact of all. Returns how many of them have a part in it.
    uint32_t choose(std::vector<gpu::Light>& lights, std::span<const Uuid> ids, glm::vec3 camera, const LightOptions& options);
    uint32_t marked() const { return marked_; } // how many are important
    uint32_t used() const { return used_; }     // and have a place, or will have it in a moment
    std::span<const Uuid> chosen() const { return chosen_; } // that have a part in it, in their order

private:
    std::unordered_map<Uuid, float> parts_; // of the important lamps in the last frame: 1 = main light, 0 = like the others
    std::vector<Uuid> chosen_;
    uint32_t marked_ = 0, used_ = 0;
};

// The bricks of a chunk with voxels that glow, light what is around them, and are not hidden by others. Corners are relative
// to the chunk. At its edges everything counts as visible: what is behind them can change without this chunk.
std::vector<gpu::GlowBrick> glowOf(const Chunk& chunk, std::span<const gpu::Material> materials);
bool isLight(const gpu::Material& material);

// How strongly something shines, seen from one voxel away.
float powerOf(const gpu::GlowBrick& brick);
float powerOf(const gpu::Light& lamp);

} // namespace vx::render
