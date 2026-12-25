// Voxels without a fixed size (design v2.5 6.1, ADR-0033): the contents of a group, or the loose voxels of the
// scene. Free of EnTT on purpose: the renderer includes this.
#pragma once

#include "core/gpu_shared.h"

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

namespace vx {

// Each voxel stores a number that means the same material everywhere in the project (ADR-0035).
using MaterialNumber = uint16_t;
inline constexpr MaterialNumber kAir = 0;
inline constexpr MaterialNumber kDefaultNumber = 1; // of the Default material, which always exists

// The world ends here: 8192 x 2048 x 8192 cells around the origin.
inline constexpr glm::ivec3 kWorldLo{-4096, -1024, -4096}, kWorldHi{4096, 1024, 4096};
// A group may stand anywhere in there, so its own cells can be twice as far from its position.
inline constexpr glm::ivec3 kReach{8192, 2048, 8192}; // cells -kReach .. kReach - 1

inline constexpr uint32_t kChunkCells = gpu::kChunk * gpu::kChunk * gpu::kChunk;
inline constexpr uint32_t kBricksPerChunk = gpu::kChunk / gpu::kBrick; // per axis

struct ChunkCoord { // in units of kChunk
    int x = 0, y = 0, z = 0;
    auto operator<=>(const ChunkCoord&) const = default;
};

struct Chunk {
    std::vector<MaterialNumber> cells; // x + 32 * (y + 32 * z); empty when the whole chunk is one material
    MaterialNumber uniform = kAir;     // which one, in that case

    // Derived from the cells:
    uint64_t occupancy = 0;   // which kBrick^3 bricks contain something: bit bx + 4 * (by + 4 * bz)
    uint32_t filled = 0;      // cells that are not air
    glm::u8vec3 lo{0}, hi{0}; // all of them lie in [lo, hi)

    MaterialNumber at(uint32_t index) const { return cells.empty() ? uniform : cells[index]; }
};

// While something is built. makeVolume() turns it into a volume.
using ChunkMap = std::map<ChunkCoord, Chunk>;

struct VoxelVolume {
    // Only those that contain something; in a fixed order, so that files are. A chunk never changes: an edit puts a new
    // one in its place. So a copy of a volume shares all of them until one of the two is edited (design v3 3.1).
    std::map<ChunkCoord, std::shared_ptr<const Chunk>> chunks;

    // Derived from the cells:
    std::map<MaterialNumber, uint64_t> usage; // cells per material, without air
    std::vector<ChunkCoord> dirtyChunks; // changed, new or gone; sorted and unique; drained by World::takeDirtyChunks()

    // Set by the World:
    uint64_t revision = 0; // changes with the cells
    uint64_t identity = 0; // another number = another volume, even with the same id (deleted and brought back)
};

} // namespace vx
