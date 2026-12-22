#pragma once

#include <filesystem>

namespace vx::app {

// The directory of the executable. shaders/ and golden/ are next to it.
std::filesystem::path baseDir();

} // namespace vx::app
