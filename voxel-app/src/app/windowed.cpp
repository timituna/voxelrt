// Windowed mode: the frame as an ordered list of phases (design §4.1).
// When something happens is decided by its position here; nothing else
// reorders it. Later stages insert phases 4 (scripts) and 5 (simulation).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>

#include "app/options.h"
#include "app/scenes.h"
#include "core/systems.h"
#include "core/world.h"
#include "editor/editor.h"
#include "gpu/context.h"
#include "present/display.h"
#include "present/window.h"
#include "render/extract.h"
#include "render/renderer.h"

namespace vx::app {

std::filesystem::path shaderDirectory();  // headless.cpp

namespace {

VkExtent2D renderExtent(editor::RenderResolution choice, ImVec2 viewportPixels) {
    switch (choice) {
        case editor::RenderResolution::k1080p: return {1920, 1080};
        case editor::RenderResolution::kMatchViewport:
            return {std::max(64u, static_cast<uint32_t>(viewportPixels.x)),
                    std::max(64u, static_cast<uint32_t>(viewportPixels.y))};
        case editor::RenderResolution::k720p:
        default: return {1280, 720};
    }
}

// Destroys the surface after the swapchain and before the instance.
struct SurfaceGuard {
    VkInstance instance;
    VkSurfaceKHR surface;
    ~SurfaceGuard() { vkDestroySurfaceKHR(instance, surface, nullptr); }
};

}  // namespace

int runWindowed(const Options& options) {
    present::Window window(options.width, options.height, "voxel-app");

    // Init order (design §6.1): instance with SDL's extensions -> surface -> device.
    gpu::ContextOptions ctxOptions;
    ctxOptions.validation = options.validation;
    ctxOptions.instanceExtensions = window.vulkanInstanceExtensions();
    ctxOptions.device = options.device;
    gpu::Context ctx(ctxOptions);
    SurfaceGuard surface{ctx.instance(), window.createSurface(ctx.instance())};
    ctx.selectDevice(surface.surface);
    const auto& device = ctx.deviceInfo();
    std::fprintf(stderr, "[info] device: %s (%s); %s\n", device.name.c_str(), device.type.c_str(),
                 ctx.selectionReason().c_str());
    if (device.type != "discrete") {
        std::fprintf(stderr, "[warn] %s is not a discrete GPU; expect lower performance\n",
                     device.name.c_str());
    }

    World world;
    if (!buildScene(options.scene, world)) {
        std::fprintf(stderr, "[error] unknown scene '%s'\n", options.scene.c_str());
        return 2;
    }

    present::Display display(ctx, window, surface.surface, options.vsync);
    render::Renderer renderer(ctx, {shaderDirectory(), options.reflections});
    editor::Editor editor;

    editor::Stats stats;
    stats.device = device.name;
    stats.deviceType = device.type;
    stats.presentMode = display.presentModeName();
    stats.validation = options.validation;
    stats.reflections = options.reflections;

    using Clock = std::chrono::steady_clock;
    auto last = Clock::now();
    double fpsSmoothed = 0.0;
    uint32_t framesShown = 0;

    while (options.quitAfterFrames == 0 || framesShown < options.quitAfterFrames) {
        // ---- 1. platform: SDL events -> ImGui IO; resize requests ------------------------
        window.pollEvents();
        if (window.shouldClose()) break;
        if (!display.beginFrame()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        const auto now = Clock::now();
        const float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
        last = now;
        const uint32_t slot = display.frameSlot();
        stats.gpuTraceMs = renderer.gpuMilliseconds(slot);  // this slot's previous frame

        // Render-resolution changes requested last frame (the device goes idle here,
        // before this frame's GUI references the scene texture).
        renderer.setResolution(renderExtent(editor.resolution(), editor.viewport().sizePixels));
        display.setSceneImage(renderer.outputView(), renderer.outputGeneration());

        // ---- 2. ui: panels read the World (const) and emit Commands -----------------------
        display.newGuiFrame();
        stats.cpuFrameMs = dt * 1000.0;
        fpsSmoothed = fpsSmoothed == 0.0 ? 1.0 / std::max(dt, 1e-4f)
                                         : fpsSmoothed * 0.95 + 0.05 / std::max(dt, 1e-4f);
        stats.fps = fpsSmoothed;
        stats.renderWidth = renderer.resolution().width;
        stats.renderHeight = renderer.resolution().height;
        stats.samples = renderer.sampleCount();
        stats.validationMessages = gpu::Context::validationMessageCount();
        const ImVec2 sceneSize(static_cast<float>(renderer.resolution().width),
                               static_cast<float>(renderer.resolution().height));
        const std::vector<Command> commands =
            editor.drawUi(world, display.sceneTexture(), sceneSize, stats, dt);

        // ---- 3. commands: the only intent-driven write path --------------------------------
        for (const Command& command : commands) {
            const ApplyResult result = world.apply(command);
            if (!result.ok) std::fprintf(stderr, "[warn] command rejected: %s\n", result.error.c_str());
            // v2: undoStack.push(result.inverse)
        }
        world.events().update();  // phase-drained queues (EntityDestroyed)

        // ---- 4. [scripts] and 5. [simulation]: later stages --------------------------------

        // ---- 6. derived: Hierarchy + Transform -> WorldTransform ---------------------------
        propagateTransforms(world);

        // ---- 7. extract: the renderer's only view of the World -----------------------------
        const render::SceneView view = render::extract(world);

        // ---- 8. render: upload -> trace -> ImGui -> submit -> present ----------------------
        renderer.prepare(view, world.assets());
        renderer.record(display.commandBuffer(), view, slot);
        display.endFrame();
        ++framesShown;
    }

    vkDeviceWaitIdle(ctx.device());
    std::printf("windowed: %u frames on %s, last GPU trace %.2f ms\n", framesShown,
                device.name.c_str(), stats.gpuTraceMs);
    if (options.validation) {
        std::fprintf(stderr, "[info] validation messages: %u\n",
                     gpu::Context::validationMessageCount());
        if (gpu::Context::validationMessageCount() > 0) return 3;
    }
    return 0;
}

}  // namespace vx::app
