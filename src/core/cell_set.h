// A set of cells, one bit each: what is selected in the editor (ADR-0033).
#pragma once

#include "core/voxel_ops.h"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace vx {

class CellSet {
public:
    // Bit x of word y + 32 * z. The renderer reads the same layout.
    using Bits = std::array<uint32_t, gpu::kChunk * gpu::kChunk>;

    bool contains(glm::ivec3 cell) const;
    void add(glm::ivec3 cell, int length = 1); // along +x
    void add(const CellSet& other);
    void remove(const CellSet& other);

    bool empty() const { return chunks_.empty(); }
    std::size_t count() const;
    std::optional<CellBox> bounds() const;
    CellSet movedBy(glm::ivec3 offset) const;
    const std::map<ChunkCoord, Bits>& chunks() const { return chunks_; } // without empty ones
    bool operator==(const CellSet&) const = default;

    // f(glm::ivec3 first, int length) for every run along +x, chunk by chunk.
    template <class F> void forEachRun(F&& f) const {
        for (const auto& [coord, bits] : chunks_) {
            for (uint32_t row = 0; row < bits.size(); ++row) {
                for (uint32_t left = bits[row]; left != 0;) {
                    const int start = std::countr_zero(left);
                    const int length = std::countr_one(left >> start);
                    f(firstCell(coord) + glm::ivec3(start, int(row % gpu::kChunk), int(row / gpu::kChunk)), length);
                    left &= length == 32 ? 0u : ~(((1u << length) - 1u) << start);
                }
            }
        }
    }

private:
    friend CellSet connectedCells(const VoxelModel&, glm::ivec3, bool);
    std::map<ChunkCoord, Bits> chunks_;
};

// The solid cells of the model in a box.
CellSet solidCells(const VoxelModel& model, CellBox box);

// All solid cells that can be reached from `start` through shared faces: of the same palette slot only, or
// whatever they are. Empty if there is nothing at `start`.
CellSet connectedCells(const VoxelModel& model, glm::ivec3 start, bool sameSlot);

// All cells with this palette slot.
CellSet cellsWithSlot(const VoxelModel& model, uint8_t slot);

// The contents of these cells, without the empty ones.
std::vector<VoxelRun> runsIn(const VoxelModel& model, const CellSet& cells);

} // namespace vx
