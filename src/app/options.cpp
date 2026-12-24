#include "app/options.h"

#include "core/log.h"

#include <charconv>
#include <format>
#include <stdexcept>
#include <string_view>

namespace vx::app {
namespace {

uint32_t parseNumber(std::string_view flag, std::string_view text, uint32_t min, uint32_t max) {
    uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || value < min || value > max)
        throw std::invalid_argument(std::format("{}: '{}' is not a number between {} and {}", flag, text, min, max));
    return value;
}

void parseSize(Options& options, std::string_view text) {
    options.matchViewport = text == "viewport";
    options.size.reset();
    if (text == "viewport") return;
    if (text == "720p") options.size = glm::uvec2(1280, 720);
    else if (text == "1080p") options.size = glm::uvec2(1920, 1080);
    else {
        const std::size_t x = text.find('x');
        if (x == std::string_view::npos)
            throw std::invalid_argument(std::format("--size: '{}' is not 720p, 1080p, viewport or WxH", text));
        options.size = glm::uvec2(parseNumber("--size", text.substr(0, x), 16, 8192),
                                  parseNumber("--size", text.substr(x + 1), 16, 8192));
    }
}

gpu::Validation parseValidation(std::string_view text) {
    if (text == "off") return gpu::Validation::Off;
    if (text == "core") return gpu::Validation::Core;
    if (text == "sync") return gpu::Validation::Sync;
    if (text == "gpu") return gpu::Validation::GpuAssisted;
    throw std::invalid_argument(std::format("--validation: '{}' is not off, core, sync or gpu", text));
}

} // namespace

Options::Options()
#ifdef NDEBUG
    : validation(gpu::Validation::Off) {}
#else
    : validation(gpu::Validation::Sync) {}
#endif

Options parseOptions(int argc, const char* const* argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view flag = argv[i];
        const auto value = [&]() -> std::string_view {
            if (i + 1 >= argc) throw std::invalid_argument(std::format("{} needs a value", flag));
            return argv[++i];
        };
        if (flag == "--help" || flag == "-h") options.mode = Mode::Help;
        else if (flag == "--version") options.mode = Mode::Version;
        else if (flag == "--self-test") options.mode = Mode::SelfTest;
        else if (flag == "--headless") {
            options.mode = Mode::Headless;
            options.headlessOutput = value();
        } else if (flag == "--scene") {
            const std::string_view name = value();
            if (name == "default") options.scene = SceneKind::Default;
            else if (name == "test") options.scene = SceneKind::Test;
            else if (name == "models") options.scene = SceneKind::Models;
            else if (name == "glass") options.scene = SceneKind::Glass;
            else if (name == "village") options.scene = SceneKind::Village;
            else throw std::invalid_argument(std::format("--scene: '{}' is not default, test, models, glass or village", name));
        } else if (flag == "--project") options.project = value();
        else if (flag == "--device") options.device = value();
        else if (flag == "--size") parseSize(options, value());
        else if (flag == "--samples") options.samples = parseNumber(flag, value(), 1, 1'000'000);
        else if (flag == "--frames") options.frames = parseNumber(flag, value(), 1, 1'000'000'000);
        else if (flag == "--play") options.playFrames = parseNumber(flag, value(), 1, 1'000'000);
        else if (flag == "--vsync") {
            const std::string_view state = value();
            if (state != "on" && state != "off")
                throw std::invalid_argument(std::format("--vsync: '{}' is not on or off", state));
            options.vsync = state == "on";
        } else if (flag == "--reflections") options.reflections = true;
        else if (flag == "--validation") options.validation = parseValidation(value());
        else if (flag == "--debug-printf") options.debugPrintf = true;
        else if (flag == "--preferences") options.preferences = value();
        else if (flag == "--gui-test") options.guiTest = true;
        else throw std::invalid_argument(std::format("unknown option '{}' (see --help)", flag));
    }
    if (options.guiTest) options.scene = SceneKind::Test; // the script knows its size
    if (options.scene && !options.project.empty()) throw std::invalid_argument("--scene and --project exclude each other");
    if (options.playFrames > 0 && options.mode != Mode::Headless) throw std::invalid_argument("--play needs --headless");
    if (options.mode == Mode::Headless && options.matchViewport)
        throw std::invalid_argument("--size viewport needs a window");
    return options;
}

std::string usage() {
    return "Usage: voxel-app [options]\n"
           "\n"
           "Without options: opens the window with the project launcher.\n"
           "\n"
           "What to open\n"
           "  --project FOLDER      open this project instead of the launcher\n"
           "  --scene NAME          a built-in scene: default, test, models, glass or village.\n"
           "                        Headless uses default\n"
           "\n"
           "Modes\n"
           "  --headless FILE.png   render without a window and write a PNG; prints GPU times\n"
           "  --self-test           report Vulkan devices, render a test image and compare it\n"
           "  --version, --help\n"
           "\n"
           "Rendering. In a window, these override the saved settings for this run.\n"
           "  --size SIZE           render resolution: 720p, 1080p, WxH, or viewport (window only)\n"
           "  --samples N           headless: frames to accumulate (default 16)\n"
           "  --play N              headless: play the project for N frames of 1/60 s first; prints what the\n"
           "                        scripts write. A script error makes the run fail\n"
           "  --reflections         one glossy reflection ray per pixel (slower)\n"
           "  --vsync on|off        window only\n"
           "\n"
           "Device and debugging\n"
           "  --device N|NAME       pick a GPU by index (see --self-test) or part of its name\n"
           "  --validation LEVEL    off, core, sync or gpu (default: sync in dev builds, off in release)\n"
           "  --debug-printf        enable debugPrintfEXT output from the shader\n"
           "  --preferences DIR     keep settings and layout in DIR instead of the user's folder\n"
           "  --frames N            window: quit after N frames\n"
           "  --gui-test            window: run a scripted resize/edit session and report problems\n";
}

std::string versionText() {
#ifdef NDEBUG
    const char* build = "release";
#else
    const char* build = "dev";
#endif
    return std::format("voxel-app {} ({} build)\n", VX_VERSION, build);
}

int exitCodeFor(const gpu::ValidationStats& validation) {
    if (validation.messages == 0) return 0;
    log::error("{} validation messages: see above", validation.messages.load());
    return 1;
}

} // namespace vx::app
