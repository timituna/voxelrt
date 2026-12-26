// Rendering without a window (design F11): used by --headless, --self-test and the image tests.
#pragma once

#include "app/game.h"
#include "app/options.h"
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
    std::optional<CameraPose> camera; // instead of the active one of the scene
    std::optional<CaptureSettings> capture; // instead of `samples` and `settings`: a picture of its size, made in pieces
};

struct PassStatistics {
    std::string name;
    double medianMs = 0.0, slowestPercentMs = 0.0, worstMs = 0.0; // the second: 1 % of the frames take longer
};

struct HeadlessResult {
    io::ImageRgba8 image;
    std::vector<uint32_t> captured;     // of a capture, instead of `image`: see Renderer::readCapture()
    std::vector<PassStatistics> passes; // empty if the device has no timestamps
    PassStatistics play;                // CPU time per frame of scripts and simulation
};

// Every pixel is the mean of its own samples and nothing else, with all shadows and all weak light: what the image tests
// compare, whatever becomes of the defaults.
RenderSettings plainSettings();

HeadlessResult renderHeadless(gpu::Context& context, World& world, const HeadlessDesc& desc);

} // namespace vx::app
