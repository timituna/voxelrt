// Entry point and integrator: flags, wiring and the frame phases (design 4.1). This file has one
// owner; other modules add a flag in options.cpp and a construction call here.
#include "app/headless.h"
#include "app/options.h"
#include "app/paths.h"
#include "app/scenes.h"
#include "app/self_test.h"
#include "core/log.h"
#include "core/systems.h"
#include "render/extract.h"
#include "render/renderer.h"

#if VX_HAS_PRESENT
#include "app/gui_test.h"
#include "present/display.h"
#include "present/window.h"
#endif
#if VX_HAS_EDITOR
#include "editor/editor.h"
#endif

#include <chrono>
#include <cstdio>
#include <exception>
#include <memory>
#include <stdexcept>

namespace vx::app {
namespace {

// Any validation message is a bug (design 3.3), so it also fails the run.
int exitCode(const gpu::ValidationStats& validation) {
    if (validation.messages == 0) return 0;
    log::error("{} validation messages: see above", validation.messages.load());
    return 1;
}

int runHeadless(const Options& options) {
    gpu::ContextDesc contextDesc;
    contextDesc.validation = options.validation;
    contextDesc.debugPrintf = options.debugPrintf;
    auto context = std::make_unique<gpu::Context>(contextDesc);
    const auto validation = context->validationStats();
    context->selectDevice(VK_NULL_HANDLE, options.device);

    const auto start = std::chrono::steady_clock::now();
    World world;
    buildScene(world, options.scene);
    const std::chrono::duration<double> buildTime = std::chrono::steady_clock::now() - start;

    const glm::uvec2 size = options.size.value_or(glm::uvec2(1280, 720));
    const HeadlessResult result = renderHeadless(*context, world,
                                                 {.shaderDir = baseDir() / "shaders",
                                                  .extent = {size.x, size.y},
                                                  .samples = options.samples,
                                                  .reflections = options.reflections,
                                                  .debugPrintf = options.debugPrintf});
    io::writePng(options.headlessOutput, result.image);
    log::info("wrote {} ({} x {}, {} samples; scene built in {:.2f} s)", options.headlessOutput, size.x, size.y,
              options.samples, buildTime.count());
    for (const PassStatistics& pass : result.passes)
        log::info("GPU {}: median {:.3f} ms, worst {:.3f} ms", pass.name, pass.medianMs, pass.worstMs);

    context.reset(); // messages from the destructor count too
    return exitCode(*validation);
}

#if VX_HAS_PRESENT

// What the user asked for; "match viewport" is resolved to pixels once the panel stops being resized.
class ResolutionControl {
public:
    ResolutionControl(bool matchViewport, glm::uvec2 size) : matchViewport_(matchViewport), size_(size) {}

    void set(bool matchViewport, glm::uvec2 size) {
        matchViewport_ = matchViewport;
        if (!matchViewport) size_ = size;
    }
    bool matchesViewport() const { return matchViewport_; }

    glm::uvec2 resolve(glm::uvec2 viewport, VkExtent2D current) {
        const glm::uvec2 now(current.width, current.height);
        if (!matchViewport_) return size_;
        if (viewport.x < 16 || viewport.y < 16) return now;
        if (viewport != lastViewport_) {
            lastViewport_ = viewport;
            stableSince_ = std::chrono::steady_clock::now();
        }
        constexpr auto kSettleTime = std::chrono::milliseconds(150);
        return std::chrono::steady_clock::now() - stableSince_ >= kSettleTime ? viewport : now;
    }

private:
    bool matchViewport_;
    glm::uvec2 size_;
    glm::uvec2 lastViewport_{0};
    std::chrono::steady_clock::time_point stableSince_{};
};

#if !VX_HAS_EDITOR
// Without vx_editor the image simply fills the window.
glm::uvec2 drawPlainView(ImTextureID texture, VkExtent2D size) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImVec2 area = viewport->Size;
    const float zoom = std::min(area.x / float(size.width), area.y / float(size.height));
    const ImVec2 lo((area.x - float(size.width) * zoom) * 0.5f, (area.y - float(size.height) * zoom) * 0.5f);
    const ImVec2 hi(lo.x + float(size.width) * zoom, lo.y + float(size.height) * zoom);
    ImGui::GetBackgroundDrawList()->AddImage(ImTextureRef(texture), lo, hi);
    const ImVec2 density = ImGui::GetIO().DisplayFramebufferScale;
    return {uint32_t(area.x * density.x), uint32_t(area.y * density.y)};
}
#endif

int runWindowed(const Options& options) {
    std::shared_ptr<const gpu::ValidationStats> validation;
    std::size_t guiTestFailures = 0;
    {
        // ---- wiring: construction order is destruction order reversed ----------------------------
        present::Window window("voxel-app", 1600, 900);
        gpu::ContextDesc contextDesc;
        contextDesc.validation = options.validation;
        contextDesc.debugPrintf = options.debugPrintf;
        contextDesc.instanceExtensions = window.vulkanExtensions();
        gpu::Context context(contextDesc);
        validation = context.validationStats();
        const present::Surface surface(window, context.instance());
        context.selectDevice(surface.handle(), options.device);

        World world;
        buildScene(world, options.scene);
        propagateTransforms(world); // the UI phase of the first frame already reads WorldTransform

        ResolutionControl resolution(options.matchViewport, options.size.value_or(glm::uvec2(1280, 720)));
        const glm::uvec2 initialSize = resolution.resolve({}, {1280, 720});
        render::Renderer renderer(context, {.shaderDir = baseDir() / "shaders",
                                            .extent = {initialSize.x, initialSize.y},
                                            .reflections = options.reflections,
                                            .debugPrintf = options.debugPrintf});
        gpu::FrameRing frames(context);
        gpu::GpuTimer timer(context);
        present::Display display(context, window, surface.handle(),
                                 {.vsync = options.vsync, .persistLayout = !options.guiTest});
        ImTextureID sceneTexture = display.setSceneImage(renderer.output().view());

#if VX_HAS_EDITOR
        editor::Editor editor;
        world.events().sink<EntityDestroyed>().connect<&editor::Editor::onEntityDestroyed>(editor);
        editor::FrameInfo frameInfo;
        frameInfo.deviceName = context.deviceReport().name;
        frameInfo.deviceDriver = context.deviceReport().driver;
        frameInfo.deviceWarning = context.deviceChoice().warning;
        frameInfo.validationActive = context.validationActive();
#endif
        std::unique_ptr<GuiTest> guiTest;
        if (options.guiTest) guiTest = std::make_unique<GuiTest>(window, world, renderer, display);

        glm::uvec2 viewport{0};
        std::vector<gpu::PassTime> passTimes;
        std::vector<Command> commands;
        bool running = true;

        for (uint32_t frame = 0; running && (options.frames == 0 || frame < options.frames); ++frame) {
            // ---- 1. platform: events, then everything that needs the device idle -----------------
            if (window.pollEvents().quit) break;
            if (window.pixelSize().width == 0) { // minimized
                window.waitForEvent();
                continue;
            }
            const glm::uvec2 wanted = resolution.resolve(viewport, renderer.extent());
            if (wanted != glm::uvec2(renderer.extent().width, renderer.extent().height)) {
                renderer.setExtent({wanted.x, wanted.y});
                sceneTexture = display.setSceneImage(renderer.output().view());
            }
#ifndef NDEBUG
            renderer.reloadShaderIfChanged();
#endif

            // ---- 2. ui: panels read the World and emit Commands ----------------------------------
            display.beginGui();
#if VX_HAS_EDITOR
            const gpu::MemoryUsage memory = context.memoryUsage();
            frameInfo.sceneTexture = sceneTexture;
            frameInfo.renderSize = {renderer.extent().width, renderer.extent().height};
            frameInfo.resolution = {resolution.matchesViewport(), frameInfo.renderSize};
            frameInfo.vsync = display.vsync();
            frameInfo.samples = renderer.samples();
            frameInfo.renderProblem = renderer.problem();
            frameInfo.memoryUsed = memory.used;
            frameInfo.memoryBudget = memory.budget;
            frameInfo.validationMessages = validation->messages;
            frameInfo.gpuPasses.clear();
            for (const gpu::PassTime& pass : passTimes) frameInfo.gpuPasses.push_back({pass.name, pass.ms});

            editor::Output ui = editor.draw(world, frameInfo);
            viewport = editor.viewportPixels();
            commands = std::move(ui.commands);
            if (ui.resolution) resolution.set(ui.resolution->matchViewport, ui.resolution->size);
            if (ui.vsync) display.setVsync(*ui.vsync);
#else
            viewport = drawPlainView(sceneTexture, renderer.extent());
#endif
            if (guiTest)
                running = guiTest->step({.commands = commands,
                                         .setResolution = [&](bool match, glm::uvec2 size) { resolution.set(match, size); },
                                         .setVsync = [&](bool on) { display.setVsync(on); }});
            display.endGui();

            // ---- 3. commands: the only place where intent changes the World ----------------------
            for (const Command& command : commands) {
                const ApplyResult result = world.apply(command); // v2: result.inverse goes to the undo stack
                if (result.ok) continue;
                log::warn("command rejected: {}", result.error);
#if VX_HAS_EDITOR
                editor.reportError(result.error);
#endif
            }
            commands.clear();
            world.events().update();

            // ---- 4. scripts, 5. simulation: later stages insert themselves here ------------------

            // ---- 6. derived ----------------------------------------------------------------------
            propagateTransforms(world);

            // ---- 7. extract ----------------------------------------------------------------------
            render::SceneView view = render::extract(world);
            renderer.prepare(view);

            // ---- 8. render -----------------------------------------------------------------------
            gpu::FrameSlot& slot = frames.waitForSlot();
            if (std::vector<gpu::PassTime> times = timer.collect(slot.index); !times.empty()) passTimes = std::move(times);
            const std::optional<uint32_t> image = display.acquire(slot);
            if (!image) continue;
            frames.begin(slot);
            timer.begin(slot.cmd, slot.index);
            renderer.record(slot.cmd, slot.index, view, timer);
            display.recordGui(slot.cmd, *image);
            timer.endPass(slot.cmd, slot.index, "gui");
            frames.submit(slot, display.renderDone(*image));
            display.present(*image);
        }
        context.waitIdle();
        if (guiTest) guiTestFailures = guiTest->failures().size() + (running ? 1 : 0); // running = cut short
    }
    if (guiTestFailures > 0) {
        log::error("gui-test: {} checks failed", guiTestFailures);
        return 1;
    }
    return exitCode(*validation);
}

#else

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
