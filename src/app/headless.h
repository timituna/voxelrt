// Rendering without a window (design F11): used by --headless, --self-test and the image tests.
#pragma once

#include "app/game.h"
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
    Game* game = nullptr;    // instead of the World: first so many frames of it, each of 1/60 s, are played and drawn
    uint32_t playFrames = 0;
};

struct PassStatistics {
    std::string name;
    double medianMs = 0.0, worstMs = 0.0;
};

struct HeadlessResult {
    io::ImageRgba8 image;
    std::vector<PassStatistics> passes; // empty if the device has no timestamps
    PassStatistics play;                // CPU time per frame of scripts and simulation
};

HeadlessResult renderHeadless(gpu::Context& context, World& world, const HeadlessDesc& desc);

} // namespace vx::app
