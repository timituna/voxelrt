// Reads scenes made with MagicaVoxel (design v2 8.6).
#pragma once

#include "core/commands.h"

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace vx::io {

struct VoxImport {
    std::vector<Command> commands; // creates everything; meant to be one undo step
    Uuid root;                     // the entity that all imported objects are children of
    std::size_t objects = 0;
};

// Throws std::runtime_error with a message for the user. `rootOrder` is the place among the root entities.
VoxImport importVox(const std::filesystem::path& file, uint32_t rootOrder = 0);
VoxImport importVox(std::span<const std::byte> bytes, const std::string& name, uint32_t rootOrder = 0);

} // namespace vx::io
