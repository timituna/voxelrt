// Rendering without a window (design F11): used by --headless, --self-test and the image tests.
#pragma once

#include "core/settings.h"
#include "core/world.h"
#include "gpu/context.h"
#include "io/image_io.h"

#include <filesystem>
#include <string>
#include <vector>

namespace vx::app {

struct HeadlessDesc {
    std::filesystem::path shaderDir;
    VkExtent2D extent{1280, 720};
    uint32_t samples = 16;
    RenderSettings settings; // the built-in defaults, never the user's file
    bool debugPrintf = false;
};

struct PassStatistics {
    std::string name;
    double medianMs = 0.0, worstMs = 0.0;
};

struct HeadlessResult {
    io::ImageRgba8 image;
    std::vector<PassStatistics> passes; // empty if the device has no timestamps
};

HeadlessResult renderHeadless(gpu::Context& context, World& world, const HeadlessDesc& desc);

} // namespace vx::app
