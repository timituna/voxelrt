// Voxels that scripts change (design v3 5.3). Many scripts change one cell after another, so the chunks that they touch
// stay open until somebody has to see the result.
#pragma once

#include "core/voxel_ops.h"
#include "core/world.h"

#include <map>
#include <utility>

namespace vx::play {

class VoxelEdits {
public:
    MaterialNumber at(const World& world, Uuid owner, glm::ivec3 cell) const; // with the changes so far
    void set(const World& world, Uuid owner, const CellBox& cells, MaterialNumber material); // in reach; later ones win
    void finish(World& world); // writes everything into the world
    std::size_t openChunks() const { return open_.size(); }
    std::size_t mixedChunks() const { return mixed_; } // of the open ones: those that take memory

private:
    using Key = std::pair<Uuid, ChunkCoord>;
    std::map<Key, Chunk> open_; // not settled
    std::size_t mixed_ = 0;
};

} // namespace vx::play
