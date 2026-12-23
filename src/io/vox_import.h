// Reads scenes made with MagicaVoxel (design v2 8.6).
#pragma once

#include "core/volume_codec.h"
#include "core/world.h"

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace vx::io {

struct VoxImport {
    std::vector<Command> commands; // creates everything; meant to be one undo step
    Uuid root;                     // the group with everything that was imported
    std::size_t objects = 0;
};

// Each model becomes a group, and models that are repeated become linked copies. Throws std::runtime_error with
// a message for the user, also if the World would then have more than `mostMixed` chunks that take memory. The
// commands are for this World as it is now.
VoxImport importVox(const std::filesystem::path& file, const World& world);
VoxImport importVox(std::span<const std::byte> bytes, const std::string& name, const World& world, std::size_t mostMixed = kMostMixedChunks);

} // namespace vx::io
