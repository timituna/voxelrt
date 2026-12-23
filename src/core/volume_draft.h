// Collects changes to a volume before they become one EditVolume command (design v2.5 6.4).
#pragma once

#include "core/cell_set.h"
#include "core/volume_codec.h"

namespace vx {

struct ChunkChange { // what is in a chunk afterwards; null = nothing
    ChunkCoord coord;
    EncodedBytes contents;
};

class VolumeDraft {
public:
    explicit VolumeDraft(const VoxelVolume* base) : base_(base) {} // nullptr: it is empty

    // Cells must be in reach. Later changes win.
    void set(const VoxelRun& run);
    void set(const CellSet& cells, MaterialNumber material); // fast for large ones
    MaterialNumber at(glm::ivec3 cell) const; // with the changes so far

    // Only the chunks that are really different.
    std::vector<ChunkChange> changes();

private:
    Chunk& chunkAt(ChunkCoord coord);

    const VoxelVolume* base_;
    std::map<ChunkCoord, Chunk> touched_; // not settled
    ChunkCoord last_{};
    Chunk* lastChunk_ = nullptr;
};

} // namespace vx
