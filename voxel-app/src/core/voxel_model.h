#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "core/gpu_shared.h"

// The voxel model asset (design §5.2, adapted by ADR-0025).
//
// A model is a set of unit cubes. Each cube owns its position and a material id
// into the model's material table. The grid does not store materials: it is a
// one-bit-per-cell occupancy field ("is there a cube here?") plus one counter
// per 8^3 brick, both used only to make rays fast. Finding the material of an
// occupied cell goes through a position -> cube hash table.
//
// All of it is plain data; the free functions below are the only code that
// writes it, so cubes, occupancy, bricks and the table never drift apart.
namespace vx::gpu {
inline bool operator==(const Material& a, const Material& b) {
    return a.albedo == b.albedo && a.roughness == b.roughness && a.metallic == b.metallic &&
           a.emission == b.emission && a.opacity == b.opacity;
}
}  // namespace vx::gpu

namespace vx {

using MaterialId = uint32_t;
inline constexpr MaterialId kAir = gpu::kNoMaterial;  // VoxelEdit material that erases
inline constexpr uint32_t kNoCube = 0xffffffffu;

struct Cube {
    glm::u16vec3 position{0};
    MaterialId material = 0;
    friend bool operator==(const Cube&, const Cube&) = default;
};

struct VoxelEdit {
    uint16_t x = 0;
    uint16_t y = 0;
    uint16_t z = 0;
    MaterialId material = kAir;  // kAir = erase
    friend bool operator==(const VoxelEdit&, const VoxelEdit&) = default;
};

struct VoxelModel {
    glm::uvec3 dims{0};                     // cells per axis, multiple of kBrick, <= 1024
    float cellSize = 1.0f;                  // model space; placement comes from Transform
    glm::vec3 pivot{0.0f};                  // model-space origin offset
    std::vector<gpu::Material> materials;   // the material table
    std::vector<Cube> cubes;                // the cubes; order is not meaningful
    // ---- derived from `cubes`, maintained by the functions below ----
    std::vector<uint32_t> occupancy;        // 1 bit per cell, x + dims.x * (y + dims.y * z)
    std::vector<uint32_t> brickCounts;      // cubes per 8^3 brick
    std::vector<uint32_t> tableKeys;        // packed position or gpu::kEmptyKey
    std::vector<uint32_t> tableValues;      // index into `cubes`
    uint64_t revision = 1;                  // bumped on every change; renderers re-upload
};

// Creates an empty model; dims are rounded up to a multiple of kBrick.
VoxelModel makeVoxelModel(glm::uvec3 dims, float cellSize = 1.0f);

bool inBounds(const VoxelModel& model, glm::uvec3 cell);
bool occupied(const VoxelModel& model, glm::uvec3 cell);
// Index into model.cubes, or kNoCube.
uint32_t cubeAt(const VoxelModel& model, glm::uvec3 cell);
// Material id at a cell, or kAir.
MaterialId materialAt(const VoxelModel& model, glm::uvec3 cell);

// Empty string if every edit is in bounds and names an existing material (or kAir).
std::string validateEdits(const VoxelModel& model, std::span<const VoxelEdit> edits);
// Applies edits in order (later edits win). Returns the edits that restore the
// previous state, in the order they must be applied. Assumes validateEdits passed.
std::vector<VoxelEdit> applySetVoxels(VoxelModel& model, std::span<const VoxelEdit> edits);
// Changes dims (rounded to kBrick). Cubes outside the new dims are removed and
// returned as edits that put them back.
std::vector<VoxelEdit> resizeVoxelModel(VoxelModel& model, glm::uvec3 dims);

// Shared by the CPU table and trace.comp (dda.glsl has the same two functions).
inline uint32_t packCell(glm::uvec3 c) { return c.x | (c.y << 10) | (c.z << 20); }
inline uint32_t hashCell(uint32_t key) {
    key ^= key >> 16;
    key *= 0x7feb352du;
    key ^= key >> 15;
    key *= 0x846ca68bu;
    key ^= key >> 16;
    return key;
}

}  // namespace vx
