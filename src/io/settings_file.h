// settings.json in the user's preferences folder (design v2 3.2, 3.3).
#pragma once

#include "core/settings.h"

#include <filesystem>

namespace vx::io {

// Never fails: a missing or damaged file, or a damaged field in it, means defaults and a log message.
GraphicsSettings loadSettings(const std::filesystem::path& file);

// Logs a warning if the file cannot be written.
void saveSettings(const std::filesystem::path& file, const GraphicsSettings& settings);

} // namespace vx::io
