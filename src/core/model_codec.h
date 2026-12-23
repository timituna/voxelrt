// The compressed form of a voxel model: used by undo, by commands that create models and by .vxm files
// (design v2 5.2, 8.2). Little-endian, run-length encoded per chunk, empty chunks left out, and closed by
// a checksum. The layout is described in docs/v2-notes.md.
#pragma once

#include "core/assets.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vx {

inline constexpr uint32_t kModelFormatVersion = 2;

// Shared, because commands are copied around while the bytes never change.
using EncodedModel = std::shared_ptr<const std::vector<std::byte>>;

EncodedModel encodeModel(const VoxelModel& model);

// Reads every version. Checks everything it reads. On failure returns nullopt and says why.
std::optional<VoxelModel> decodeModel(std::span<const std::byte> bytes, std::string& error);

} // namespace vx
