// Command line. Others add a flag here plus a construction call in the app; the loop stays with its
// owner (design 2).
#pragma once

#include "gpu/context.h"

#include <cstdint>
#include <optional>
#include <string>

#include <glm/glm.hpp>

namespace vx::app {

enum class Mode { Windowed, Headless, SelfTest, Help, Version };
enum class SceneKind { Default, Test };

struct Options {
    Mode mode = Mode::Windowed;
    std::string headlessOutput;
    SceneKind scene = SceneKind::Default;
    std::string device;                      // empty = automatic
    std::optional<glm::uvec2> size;          // render resolution; nullopt = 720p
    bool matchViewport = false;              // --size viewport
    uint32_t samples = 16;                   // headless: accumulated frames
    uint32_t frames = 0;                     // windowed: quit after this many; 0 = run until closed
    bool vsync = true;
    bool reflections = false;
    gpu::Validation validation;              // default depends on the build type
    bool debugPrintf = false;
    bool guiTest = false;

    Options();
};

// Throws std::invalid_argument with a message for the user.
Options parseOptions(int argc, const char* const* argv);
std::string usage();
std::string versionText();

} // namespace vx::app
