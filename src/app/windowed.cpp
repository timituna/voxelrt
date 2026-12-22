// The window loop: wiring and the frame phases (design 4.1). This file has one owner; other modules add a
// flag in options.cpp and a construction call here.
#include "app/windowed.h"

#include "app/gui_test.h"
#include "app/paths.h"
#include "app/scenes.h"
#include "app/settings_control.h"
#include "core/log.h"
#include "core/systems.h"
#include "present/display.h"
#include "present/window.h"
#include "render/extract.h"
#include "render/renderer.h"

#if VX_HAS_EDITOR
#include "editor/editor.h"
#endif

#include <chrono>
#include <memory>

namespace vx::app {
namespace {

// Turns the resolution setting into pixels. "Match viewport" waits until the panel stops being resized.
class ResolutionControl {
public:
    glm::uvec2 resolve(const SettingsControl& settings, glm::uvec2 viewport, VkExtent2D current) {
        if (settings.customSize()) return *settings.customSize();
        switch (settings.current().render.resolution) {
        case RenderResolution::R720p: return {1280, 720};
        case RenderResolution::R1080p: return {1920, 1080};
        case RenderResolution::MatchViewport: break;
        }
        const glm::uvec2 now(current.width, current.height);
        if (viewport.x < 16 || viewport.y < 16) return now;
        if (viewport != lastViewport_) {
            lastViewport_ = viewport;
            stableSince_ = std::chrono::steady_clock::now();
        }
        constexpr auto kSettleTime = std::chrono::milliseconds(150);
        return std::chrono::steady_clock::now() - stableSince_ >= kSettleTime ? viewport : now;
    }

private:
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

} // namespace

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

        // A scripted run must not depend on, or change, what the user has set up.
        std::filesystem::path preferences = options.preferences;
        if (preferences.empty() && !options.guiTest) preferences = present::preferencesPath();
        if (!preferences.empty()) std::filesystem::create_directories(preferences);
        const auto preferenceFile = [&](const char* name) { return preferences.empty() ? preferences : preferences / name; };
        SettingsControl settings(preferenceFile("settings.json"), options);
        ResolutionControl resolution;
        const glm::uvec2 initialSize = resolution.resolve(settings, {}, {1280, 720});
        render::Renderer renderer(context, {.shaderDir = baseDir() / "shaders",
                                            .extent = {initialSize.x, initialSize.y},
                                            .settings = settings.current().render,
                                            .debugPrintf = options.debugPrintf});
        gpu::FrameRing frames(context);
        gpu::GpuTimer timer(context);
        present::Display display(context, window, surface.handle(),
                                 {.vsync = settings.current().display.vsync,
                                  .layoutFile = preferenceFile("layout.ini").string()});
        ImTextureID sceneTexture = display.setSceneImage(renderer.output().view());

#if VX_HAS_EDITOR
        editor::Editor editor;
        world.events().sink<EntityDestroyed>().connect<&editor::Editor::onEntityDestroyed>(editor);
        editor::FrameInfo frameInfo;
        frameInfo.deviceName = context.deviceReport().name;
        frameInfo.deviceDriver = context.deviceReport().driver;
        frameInfo.deviceWarning = context.deviceChoice().warning;
        frameInfo.validationActive = context.validationActive();
        if (!display.canDisableVsync())
            frameInfo.unavailableSettings["vsync"] = "This display always waits for the refresh (no other present mode).";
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
            if (!ImGui::IsAnyItemActive()) settings.saveIfChanged(); // not on every step of a drag
            renderer.apply(settings.current().render);
            display.setVsync(settings.current().display.vsync);
            const glm::uvec2 wanted = resolution.resolve(settings, viewport, renderer.extent());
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
            frameInfo.settings = settings.current();
            frameInfo.customSize = settings.customSize();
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
            if (ui.settings) settings.change(*ui.settings);
            if (ui.resolutionPicked) settings.dropCustomSize();
#else
            viewport = drawPlainView(sceneTexture, renderer.extent());
#endif
            if (guiTest)
                running = guiTest->step({.commands = commands,
                                         .changeSettings = [&](const GraphicsSettings& next) {
                                             settings.change(next);
                                             settings.dropCustomSize();
                                         }});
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
        settings.saveIfChanged();
        context.waitIdle();
        if (guiTest) guiTestFailures = guiTest->failures().size() + (running ? 1 : 0); // running = cut short
    }
    if (guiTestFailures > 0) {
        log::error("gui-test: {} checks failed", guiTestFailures);
        return 1;
    }
    return exitCodeFor(*validation);
}

} // namespace vx::app
