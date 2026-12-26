// Command line. Others add a flag here plus a construction call in the app; the loop stays with its
// owner (design 2).
#pragma once

#include "core/settings.h"
#include "gpu/context.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

namespace vx::app {

enum class Mode { Windowed, Headless, SelfTest, Help, Version };
enum class SceneKind { Default, Test, Models, Glass, Village }; // built-in, for development and tests

struct CameraPose { // in voxels and degrees. Yaw 0 looks north, towards -z, and 90 west
    glm::vec3 position{0.0f};
    float yaw = 0.0f, pitch = 0.0f;
    std::optional<float> fov; // from top to bottom
};

struct Options {
    Mode mode = Mode::Windowed;
    std::string headlessOutput;
    std::optional<SceneKind> scene;          // a built-in scene instead of the launcher
    std::string project;                     // open this folder instead of the launcher
    std::string device;                      // empty = automatic
    std::optional<glm::uvec2> size;          // render resolution; unset like the next ones
    bool matchViewport = false;              // --size viewport
    std::optional<bool> vsync, reflections;  // unset = the user's setting (window) or the default (headless)
    std::optional<RenderMode> renderMode;     // likewise
    std::optional<Preset> preset;
    std::vector<std::pair<std::string, std::string>> settings; // --set NAME=VALUE
    std::optional<CameraPose> camera;        // headless
    bool denoise = false;                    // with `capture`
    bool capture = false;                    // headless: make a picture of any size in pieces
    std::optional<uint32_t> samples;         // headless: accumulated frames, or samples of each pixel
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
