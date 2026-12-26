// A pattern whose grain is as fine and even as possible (design v4 5.1).
#pragma once

#include <cstdint>
#include <vector>

namespace vx::render {

// gpu::kBlueNoiseSize squared entries that repeat in both directions: each number from 0 to size^2 - 1 once, so that all
// pixels below any threshold are evenly spread. "Void and cluster", Ulichney 1993.
std::vector<uint32_t> makeBlueNoise();

} // namespace vx::render
