#include "core/world.h"
#include "editor/editor.h"
#include "gpu/context.h"
#include "io/png_writer.h"
#include "present/display.h"
#include "render/extract.h"
#include "render/renderer.h"
#include <SDL3/SDL.h>
#include <cstring>
#include <filesystem>
#include <iostream>

namespace {

void bootstrapDefaultScene(vx::World& world) {
    // Create default 512^3 capacity voxel model asset
    vx::Uuid modelId = vx::Uuid::generate();
    auto model = vx::VoxelModel::createEmpty({512, 512, 512}, {64, 64, 64});
    world.assets().create(std::move(model), {modelId, "DefaultModel", {}, false});

    // Populate a starter voxel floor + centerpiece via SetVoxels command
    std::vector<vx::VoxelEdit> initialEdits;
    for (uint16_t z = 8; z < 56; ++z) {
        for (uint16_t x = 8; x < 56; ++x) {
            initialEdits.push_back({x, 0, z, 2}); // Grass floor
        }
    }
    for (uint16_t y = 1; y < 14; ++y) {
        for (uint16_t z = 24; z < 40; ++z) {
            for (uint16_t x = 24; x < 40; ++x) {
                uint8_t mat = (y == 13) ? 5 : ((x + z) % 2 == 0 ? 1 : 4);
                initialEdits.push_back({x, y, z, mat});
            }
        }
    }
    world.apply(vx::SetVoxels{modelId, std::move(initialEdits)});

    // Entities created strictly through Commands (§5.4)
    world.apply(vx::CreateEntity{vx::Uuid::generate(), {
        vx::Name{"Scene Settings"},
        vx::Environment{}
    }});

    vx::Transform camTf{};
    camTf.position = {32.0f, 24.0f, 78.0f};
    camTf.rotation = glm::quat(glm::vec3(-0.25f, 0.0f, 0.0f));
    world.apply(vx::CreateEntity{vx::Uuid::generate(), {
        vx::Name{"Main Camera"},
        camTf,
        vx::Camera{},
        vx::ActiveCamera{}
    }});

    vx::Transform sunTf{};
    sunTf.rotation = glm::quat(glm::vec3(-0.9f, 0.5f, 0.0f));
    world.apply(vx::CreateEntity{vx::Uuid::generate(), {
        vx::Name{"Sun Light"},
        sunTf,
        vx::SunLight{}
    }});

    world.apply(vx::CreateEntity{vx::Uuid::generate(), {
        vx::Name{"Voxel Island"},
        vx::Transform{},
        vx::VoxelModelRef{modelId}
    }});
}

} // namespace
int main(int argc, char** argv) {
    bool headless = false;
    bool vsync    = true;
    std::filesystem::path headlessOut = "out.png";

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0 && i + 1 < argc) {
            headless    = true;
            headlessOut = argv[++i];
        } else if (std::strcmp(argv[i], "--vsync") == 0 && i + 1 < argc) {
            vsync = (std::strcmp(argv[++i], "off") != 0);
        }
    }

    vx::World world;
    bootstrapDefaultScene(world);

    vx::gpu::Context gpuCtx;
    vx::present::Display display;
    vx::gpu::ContextCreateInfo ctxInfo{};
    ctxInfo.headless = headless;

#if !defined(NDEBUG)
    ctxInfo.enableValidation = true;
#endif

    if (!headless) {
        if (!display.initWindowAndSurface(gpuCtx, "Voxel Engine (v1)", 1600, 900, vsync)) {
            return 1;
        }
        ctxInfo.requiredInstanceExtensions = display.requiredVulkanExtensions();
    }

    if (!gpuCtx.initInstance(ctxInfo)) {
        return 1;
    }

    if (!headless) {
        if (!gpuCtx.initDevice(display.surface(), ctxInfo)) {
            return 1;
        }
        if (!display.initSwapchainAndImGui(gpuCtx)) {
            return 1;
        }
    } else {
        if (!gpuCtx.initDevice(VK_NULL_HANDLE, ctxInfo)) {
            return 1;
        }
    }

    const char* basePath = SDL_GetBasePath();
    std::filesystem::path shaderDir = std::filesystem::path(basePath ? basePath : ".") / "shaders";

    vx::render::Renderer renderer;
    if (!renderer.init(gpuCtx, 1280, 720, shaderDir)) {
        std::cerr << "[vx_app] Renderer initialization failed\n";
        display.shutdown();
        gpuCtx.shutdown();
        return 1;
    }

    if (headless) {
        vx::propagateTransforms(world.registryForSystems());
        auto view = vx::render::extract(world);
        auto pixels = renderer.renderHeadless(view);
        vx::io::writePng(headlessOut, renderer.width(), renderer.height(), pixels);
        std::cout << "[vx_app] Wrote headless render to " << headlessOut << "\n";
        renderer.shutdown();
        display.shutdown();
        gpuCtx.shutdown();
        return 0;
    }

    display.setSceneImage(renderer.outputView(), renderer.outputSampler());

    vx::editor::Editor editor;
    world.events().sink<vx::EntityDestroyedEvent>().connect<&vx::editor::Editor::onEntityDestroyed>(editor);

    bool shouldQuit    = false;
    bool windowResized = false;
    uint64_t lastTicks = SDL_GetTicksNS();

    while (!shouldQuit) {
        uint64_t now = SDL_GetTicksNS();
        float dt = float(now - lastTicks) * 1e-9f;
        lastTicks = now;
        float fps = dt > 0.0f ? 1.0f / dt : 0.0f;

        // Phase 1: Platform
        display.pollEvents(shouldQuit, windowResized);
        if (windowResized) {
            display.recreateSwapchain();
            windowResized = false;
        }
        if (shouldQuit) break;

        // Phase 2: UI (reads const World&, emits Commands)
        display.beginUiFrame();
        auto uiOut = editor.draw(world, display.sceneTextureId(), fps);

        if (uiOut.renderResChanged) {
            renderer.resizeRenderTarget(uiOut.desiredRenderWidth, uiOut.desiredRenderHeight);
            display.setSceneImage(renderer.outputView(), renderer.outputSampler());
        }

        // Phase 3: Commands (sole intent-driven write path)
        for (const auto& cmd : uiOut.commands) {
            world.apply(cmd);
        }
        world.events().update();

        // Phase 4: [Scripts — post-v2]
        // Phase 5: [Simulation — post-v2 fixed-step physics]

        // Phase 6: Derived transforms
        vx::propagateTransforms(world.registryForSystems());

        // Phase 7: Extract
        auto sceneView = vx::render::extract(world);

        // Phase 8: Render & Present
        if (auto frame = display.beginFrame()) {
            renderer.record(frame->cmd, frame->slot, sceneView);
            display.recordUiAndTransition(frame->cmd, frame->swapchainImageView);
            display.submitAndPresent(*frame);
        }
    }

    renderer.shutdown();
    display.shutdown();
    gpuCtx.shutdown();
    return 0;
}