#pragma once

#include "app/options.h"

#include <filesystem>

namespace vx::app {

// The golden image that --self-test and the golden.test_scene test render (design 7.1).
inline constexpr VkExtent2D kGoldenExtent{320, 180};
inline constexpr uint32_t kGoldenSamples = 8;

// Prints a report about this machine to stdout. Returns the process exit code.
int runSelfTest(const Options& options, const std::filesystem::path& baseDir);

} // namespace vx::app
