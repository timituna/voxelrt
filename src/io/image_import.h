// Images for materials and the sky (design v3 6.1, v4 9.1): copied into the project, so that the original may go away.
#pragma once

#include "core/world.h"

#include <filesystem>
#include <vector>

namespace vx::io {

// The commands that put the image on this side of the material. If the project has the same image already, that one is
// used. Throws std::runtime_error with the reason if the file cannot be used.
std::vector<Command> importImage(const std::filesystem::path& file, const World& world, Uuid material, Side side, ImageKind kind = ImageKind::Colour);
// Likewise for the sky. The scene has to have settings.
std::vector<Command> importSkyImage(const std::filesystem::path& file, const World& world);

} // namespace vx::io
