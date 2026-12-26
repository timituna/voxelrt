// Entry point: flags and the modes that need no window. The window loop is in windowed.cpp.
#include "app/game.h"
#include "app/capture_job.h"
#include "app/headless.h"
#include "app/options.h"
#include "app/paths.h"
#include "app/script_library.h"
#include "app/self_test.h"
#include "app/session.h"
#include "app/settings_control.h"
#include "core/log.h"
#include "core/systems.h"

#if VX_HAS_PRESENT
#include "app/windowed.h"
#endif

#include <chrono>
#include <cstdio>
#include <exception>
#include <format>
#include <memory>
#include <stdexcept>

namespace vx::app {
namespace {

int runHeadless(const Options& options) {
    gpu::ContextDesc contextDesc;
    contextDesc.validation = options.validation;
    contextDesc.debugPrintf = options.debugPrintf;
    auto context = std::make_unique<gpu::Context>(contextDesc);
    const auto validation = context->validationStats();
    context->selectDevice(VK_NULL_HANDLE, options.device);

    const auto start = std::chrono::steady_clock::now();
    const std::unique_ptr<Session> session = options.project.empty() ? Session::builtIn(options.scene.value_or(SceneKind::Default))
                                                                     : Session::open(options.project);
    for (const std::string& warning : session->warnings()) log::warn("{}", warning);
    const std::chrono::duration<double> buildTime = std::chrono::steady_clock::now() - start;

    std::unique_ptr<Game> game;
    if (options.playFrames > 0) {
        updateDerived(session->world());
        game = std::make_unique<Game>(session->world(), Game::Desc{.scripts = ScriptLibrary(session->folder()).texts(), .graphics = headlessSettings(options)});
    }

    const glm::uvec2 size = options.size.value_or(glm::uvec2(1280, 720));
    const CaptureSettings capture = headlessCapture(options);
    const HeadlessResult result = renderHeadless(*context, session->world(),
                                                 {.shaderDir = baseDir() / "shaders",
                                                  .extent = options.capture ? VkExtent2D{640, 360} : VkExtent2D{size.x, size.y}, // of a capture: only a preview
                                                  .samples = options.samples.value_or(16),
                                                  .settings = headlessSettings(options),
                                                  .debugPrintf = options.debugPrintf,
                                                  .game = game.get(),
                                                  .playFrames = options.playFrames,
                                                  .camera = options.camera,
                                                  .capture = options.capture ? std::optional(capture) : std::nullopt});
    if (!options.capture) io::writePng(options.headlessOutput, result.image);
    else writeCaptured(options.headlessOutput, capture, result.captured);
    log::info("wrote {} ({} x {}, {} samples; scene ready in {:.2f} s)", options.headlessOutput, size.x, size.y,
              options.capture ? capture.samples : options.samples.value_or(16), buildTime.count());
    for (const PassStatistics& pass : result.passes)
        log::info("GPU {}: median {:.3f} ms, slowest 1 % {:.3f} ms, worst {:.3f} ms", pass.name, pass.medianMs, pass.slowestPercentMs, pass.worstMs);

    bool hasScriptError = false;
    if (game) {
        log::info("CPU play: median {:.3f} ms, slowest 1 % {:.3f} ms, worst {:.3f} ms", result.play.medianMs, result.play.slowestPercentMs, result.play.worstMs);
        game->stop();
        for (const ConsoleLine& line : game->console()) {
            const std::string text = std::format("{}{}: {}{}", line.file, line.line > 0 ? std::format(":{}", line.line) : "", line.text, line.count > 1 ? std::format(" (x{})", line.count) : "");
            if (line.kind == ConsoleLine::Kind::Error) log::error("{}", text);
            else if (line.kind == ConsoleLine::Kind::Warning) log::warn("{}", text);
            else log::info("{}", text);
            hasScriptError |= line.kind == ConsoleLine::Kind::Error;
        }
        game.reset();
    }

    context.reset(); // messages from the destructor count too
    return hasScriptError ? 1 : exitCodeFor(*validation);
}

#if !VX_HAS_PRESENT
int runWindowed(const Options&) {
    log::error("this build has no GUI (VX_ENABLE_PRESENT=OFF): use --headless or --self-test");
    return 2;
}
#endif

int run(const Options& options) {
    switch (options.mode) {
    case Mode::Help: std::fputs(usage().c_str(), stdout); return 0;
    case Mode::Version: std::fputs(versionText().c_str(), stdout); return 0;
    case Mode::Headless: return runHeadless(options);
    case Mode::SelfTest: return runSelfTest(options, baseDir());
    case Mode::Windowed: return runWindowed(options);
    }
    return 2;
}

} // namespace
} // namespace vx::app

int main(int argc, char** argv) {
    vx::app::Options options;
    try {
        options = vx::app::parseOptions(argc, argv);
    } catch (const std::invalid_argument& error) {
        std::fprintf(stderr, "voxel-app: %s\n\n%s", error.what(), vx::app::usage().c_str());
        return 2;
    }
    try {
        return vx::app::run(options);
    } catch (const std::exception& error) {
        vx::log::error("{}", error.what());
        return 1;
    }
}
