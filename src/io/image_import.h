// Images for materials (design v3 6.1): copied into the project, so that the original may go away.
#pragma once

#include "core/world.h"

#include <filesystem>
#include <vector>

namespace vx::io {

// The commands that put the image on this side of the material. If the project has the same image already, that one is
// used. Throws std::runtime_error with the reason if the file cannot be used.
std::vector<Command> importImage(const std::filesystem::path& file, const World& world, Uuid material, Side side);

} // namespace vx::io
