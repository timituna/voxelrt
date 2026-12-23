// The compressed form of voxels: used by undo, by commands that create groups and by .vxm files (design v2.5
// 6.4, 8). Little-endian and run-length encoded per chunk. The layout is described in docs/v2.5-notes.md.
#pragma once

#include "core/uuid.h"
#include "core/voxel_volume.h"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vx {

inline constexpr uint32_t kVolumeFormatVersion = 3; // versions 1 and 2 had palettes: see decodeOldModel()

// Shared, because commands are copied around while the bytes never change. Null = nothing: no chunk there, or a
// file that is missing.
using EncodedBytes = std::shared_ptr<const std::vector<std::byte>>;

EncodedBytes encodeChunk(const Chunk& chunk); // null if it is empty
std::optional<Chunk> decodeChunk(std::span<const std::byte> bytes); // settled; nullopt = damaged

EncodedBytes encodeVolume(const VoxelVolume& volume); // a whole file
// Checks everything it reads. On failure returns nullopt and says why.
std::optional<VoxelVolume> decodeVolume(std::span<const std::byte> bytes, std::string& error);

// Files of the versions before 0.4 (format 1 and 2). The cells contain slots of the palette, not material numbers.
struct OldModel {
    VoxelVolume volume;
    std::array<Uuid, 256> palette{}; // null = unassigned
};
uint32_t volumeFormatOf(std::span<const std::byte> bytes); // 0 = not such a file
std::optional<OldModel> decodeOldModel(std::span<const std::byte> bytes, std::string& error);

// The number in each cell becomes numbers[number]; the array covers all that are in use.
void renumber(VoxelVolume& volume, std::span<const MaterialNumber> numbers);

} // namespace vx
