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
enum class SceneKind { Default, Test, Models, Glass, Village }; // built-in, for development and tests

struct Options {
    Mode mode = Mode::Windowed;
    std::string headlessOutput;
    std::optional<SceneKind> scene;          // a built-in scene instead of the launcher
    std::string project;                     // open this folder instead of the launcher
    std::string device;                      // empty = automatic
    std::optional<glm::uvec2> size;          // render resolution; unset like the next ones
    bool matchViewport = false;              // --size viewport
    std::optional<bool> vsync, reflections;  // unset = the user's setting (window) or the default (headless)
    uint32_t samples = 16;                   // headless: accumulated frames
    uint32_t frames = 0;                     // windowed: quit after this many; 0 = run until closed
    uint32_t playFrames = 0;                 // headless: play so many frames first
    gpu::Validation validation;              // default depends on the build type
    bool debugPrintf = false;
    bool guiTest = false;
    std::string preferences;                 // directory to use instead of the user's; empty = the user's

    Options();
};

// Throws std::invalid_argument with a message for the user.
Options parseOptions(int argc, const char* const* argv);
std::string usage();
std::string versionText();

// Any validation message is a bug (design 3.3), so it also fails the run.
int exitCodeFor(const gpu::ValidationStats& validation);

} // namespace vx::app
