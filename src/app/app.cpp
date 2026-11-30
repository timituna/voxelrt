#include "app/app.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

#include "platform/window_sdl3.h"
#include "present/sdl/sdl_presenter.h"
#include "present/vk/present_vk.h"
#include "render/cpu_voxel_renderer.h"
#include "render/cuda/cuda_voxel_renderer.h"
#include "engine/cube_renderer.h"
#include "engine/scenes.h"
#include "vxe/world.h"
#include "util/log.h"
#include "util/ppm.h"
#include "util/timer.h"
#include "vrt/camera.h"
#include "vrt/math.h"
#include "vrt/scene.h"
#include "vrt/version.h"

namespace app {
namespace {

constexpr float kMouseSensitivity = 0.0025f;
constexpr float kMoveSpeed = 24.0f;

struct Framebuffer {
    std::vector<uint8_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;

    void resize(uint32_t w, uint32_t h) {
        if (w == width && h == height && !pixels.empty()) return;
        width = w;
        height = h;
        pixels.assign(static_cast<size_t>(w) * h * 4, 0);
    }

    vrt::RenderTarget target() {
        vrt::RenderTarget t;
        t.data = pixels.data();
        t.width = width;
        t.height = height;
        t.pitch = width * 4;
        t.space = vrt::MemorySpace::Host;
        return t;
    }
};

struct FlyCameraController {
    float moveSpeed = kMoveSpeed;

    void update(vrt::Camera& camera, const vrt::InputState& input, float dt) const {
        if (input.lookActive) {
            camera.yaw += input.mouseDelta.x * kMouseSensitivity;
            camera.pitch =
                vrt::clampf(camera.pitch - input.mouseDelta.y * kMouseSensitivity, -1.5f, 1.5f);
        }
        vrt::Vec3 movement{};
        const vrt::Vec3 forward = vrt::cameraForward(camera);
        const vrt::Vec3 right = vrt::cameraRight(camera);
        if (input.forward) movement += forward;
        if (input.back) movement -= forward;
        if (input.right) movement += right;
        if (input.left) movement -= right;
        if (input.up) movement.y += 1.0f;
        if (input.down) movement.y -= 1.0f;
        if (vrt::length(movement) > 0.0f) {
            const float speed = moveSpeed * (input.boost ? 3.0f : 1.0f);
            camera.position += vrt::normalize(movement) * (speed * dt);
        }
    }
};

vrt::Camera initialCamera() {
    vrt::Camera camera;
    vrt::cameraLookAt(camera, vrt::Vec3{88.0f, 36.0f, 100.0f}, vrt::Vec3{30.0f, 16.0f, 30.0f});
    camera.fovY = 1.0f;
    return camera;
}

std::unique_ptr<vrt::IRenderer> createRenderer(const std::string& kind, const vrt::Scene& scene) {
    if (kind == "cpu") {
        std::fprintf(stderr, "[info] renderer: cpu-dda\n");
        return std::make_unique<render::CpuVoxelRenderer>(scene);
    }
    if (kind == "cuda") {
        std::string error;
        auto renderer = render::makeCudaVoxelRenderer(scene, error);
        if (!renderer) throw std::runtime_error("CUDA renderer unavailable: " + error);
        std::fprintf(stderr, "[info] renderer: cuda-dda\n");
        return renderer;
    }
    if (kind != "auto") throw std::runtime_error("unknown renderer '" + kind + "'");
    std::string error;
    if (auto renderer = render::makeCudaVoxelRenderer(scene, error)) {
        std::fprintf(stderr, "[info] renderer: cuda-dda\n");
        return renderer;
    }
    std::fprintf(stderr, "[warn] CUDA renderer unavailable (%s); falling back to cpu-dda\n",
                 error.c_str());
    return std::make_unique<render::CpuVoxelRenderer>(scene);
}

vxe::Material cubeMaterial(const AppConfig& config) {
    vxe::Material material;
    if (!vxe::materialPreset(config.material, material)) {
        throw std::runtime_error("unknown material preset '" + config.material + "'");
    }
    if (config.color) {
        const auto& c = *config.color;
        material.baseColor = {c[0], c[1], c[2]};
    }
    if (config.metallic) material.metallic = *config.metallic;
    if (config.roughness) material.roughness = *config.roughness;
    if (config.specular) material.specular = *config.specular;
    if (config.opacity) material.opacity = *config.opacity;
    if (config.emissive) {
        material.emissiveColor = material.baseColor;
        material.emissiveStrength = *config.emissive;
    }
    return material;
}

std::unique_ptr<vrt::IRenderer> createCubeRenderer(const std::string& kind,
                                                   const vxe::World& world) {
    if (kind == "cpu") {
        std::fprintf(stderr, "[info] renderer: cube-cpu\n");
        return vxe::makeCpuCubeRenderer(world);
    }
    std::string error;
    if (kind == "cuda") {
        auto renderer = vxe::makeCudaCubeRenderer(world, error);
        if (!renderer) throw std::runtime_error("CUDA renderer unavailable: " + error);
        std::fprintf(stderr, "[info] renderer: cube-cuda\n");
        return renderer;
    }
    if (kind != "auto") throw std::runtime_error("unknown renderer '" + kind + "'");
    if (auto renderer = vxe::makeCudaCubeRenderer(world, error)) {
        std::fprintf(stderr, "[info] renderer: cube-cuda\n");
        return renderer;
    }
    std::fprintf(stderr, "[warn] CUDA renderer unavailable (%s); falling back to cube-cpu\n",
                 error.c_str());
    return vxe::makeCpuCubeRenderer(world);
}

// Everything that differs between the original demo and the cube engine.
struct SceneSetup {
    std::unique_ptr<vxe::World> world;  // cube engine only; must outlive renderer
    std::unique_ptr<vrt::IRenderer> renderer;
    vrt::Camera camera{};
    float moveSpeed = kMoveSpeed;
};

SceneSetup createScene(const AppConfig& config, bool headless) {
    SceneSetup setup;
    if (config.world == "cube") {
        const vxe::Material material = cubeMaterial(config);
        setup.world = std::make_unique<vxe::World>(vxe::makeFirstCubeWorld(material));
        setup.renderer = createCubeRenderer(config.renderer, *setup.world);
        vrt::cameraLookAt(setup.camera, vrt::Vec3{2.2f, 1.4f, 2.8f}, vrt::Vec3{0.5f, 0.5f, 0.5f});
        setup.camera.fovY = 0.9f;
        setup.moveSpeed = 2.5f;
        std::fprintf(stderr,
                     "[info] world: cube | material '%s' color=(%.2f %.2f %.2f) metallic=%.2f "
                     "roughness=%.2f specular=%.2f emissive=%.2f\n",
                     config.material.c_str(), material.baseColor.x, material.baseColor.y,
                     material.baseColor.z, material.metallic, material.roughness,
                     material.specular, material.emissiveStrength);
        return setup;
    }
    if (config.world == "house") {
        setup.world = std::make_unique<vxe::World>(vxe::makeHouseWorld());
        setup.renderer = createCubeRenderer(config.renderer, *setup.world);
        const float* eye = vxe::kHouseEye;
        const float* at = vxe::kHouseTarget;
        vrt::cameraLookAt(setup.camera, vrt::Vec3{eye[0], eye[1], eye[2]},
                          vrt::Vec3{at[0], at[1], at[2]});
        setup.camera.fovY = 0.9f;
        setup.moveSpeed = 8.0f;
        std::fprintf(stderr, "[info] world: house | %u cubes, %u materials\n",
                     setup.world->cubeCount(), setup.world->materialCount());
        return setup;
    }
    if (config.world != "demo") throw std::runtime_error("unknown world '" + config.world + "'");
    const vrt::Scene scene = vrt::makeDemoScene();
    setup.renderer = createRenderer(config.renderer, scene);
    setup.camera = initialCamera();
    if (headless) setup.camera.fovY = 1.04719755f;
    return setup;
}

uint32_t renderTargetHeight(const AppConfig& config, uint32_t renderWidth, uint32_t winWidth,
                            uint32_t winHeight) {
    if (config.renderWidth != 0 && config.renderHeight != 0) return config.renderHeight;
    const uint32_t h = static_cast<uint32_t>(static_cast<uint64_t>(renderWidth) * winHeight /
                                             std::max(winWidth, 1u));
    return std::max(h, 1u);
}

int runHeadless(const AppConfig& config) {
    SceneSetup setup = createScene(config, true);
    auto& renderer = setup.renderer;

    uint32_t width = config.renderWidth != 0 ? config.renderWidth : config.windowWidth;
    uint32_t height = config.renderHeight != 0 ? config.renderHeight : config.windowHeight;
    if (width < 2 || height < 2) throw std::runtime_error("invalid headless size");

    Framebuffer fb;
    fb.resize(width, height);
    renderer->resize(width, height);

    vrt::FrameParams params;
    params.camera = setup.camera;

    const auto start = util::Clock::now();
    for (int i = 0; i < config.frames; ++i) {
        params.frameIndex = static_cast<uint32_t>(i);
        vrt::RenderTarget target = fb.target();
        renderer->render(params, target);
    }
    const double elapsed = util::secondsSince(start);

    if (!util::writePpm(config.outPath, fb.pixels.data(), width, height, width * 4)) {
        throw std::runtime_error("failed to write " + config.outPath);
    }
    std::printf("rendered %ux%u x %d frame(s) with %s in %.1f ms (%.2f ms/frame)\n", width, height,
                config.frames, renderer->name(), elapsed * 1000.0,
                elapsed * 1000.0 / static_cast<double>(config.frames));
    std::printf("wrote %s\n", config.outPath.c_str());
    return 0;
}

int runInteractive(const AppConfig& config) {
    auto platform = platform::makeSdlPlatform();
    vrt::PlatformConfig platformConfig;
    platformConfig.title = "voxelrt";
    platformConfig.width = config.windowWidth;
    platformConfig.height = config.windowHeight;
    platformConfig.resizable = true;
    platformConfig.enableVulkan = false;  // flipped on when the M2 Vulkan presenter lands
    if (!platform->init(platformConfig)) return 1;

    uint32_t winWidth = 0;
    uint32_t winHeight = 0;
    platform->windowSizeInPixels(winWidth, winHeight);
    uint32_t renderWidth = config.renderWidth != 0 ? config.renderWidth
                                                   : std::min<uint32_t>(winWidth, 960);
    renderWidth = std::max(renderWidth, 64u);
    uint32_t renderHeight = renderTargetHeight(config, renderWidth, winWidth, winHeight);

    SceneSetup setup = createScene(config, false);
    auto& renderer = setup.renderer;
    renderer->resize(renderWidth, renderHeight);

    std::unique_ptr<vrt::IPresenter> presenter =
        config.presenter == "vulkan" ? present::vk::makeVulkanPresenter()
                                     : present::sdl::makeSdlPresenter();
    if (presenter == nullptr || !presenter->init(*platform, renderWidth, renderHeight)) {
        if (config.presenter == "vulkan") {
            std::fprintf(stderr, "[warn] Vulkan presenter unavailable; using SDL presenter\n");
            presenter = present::sdl::makeSdlPresenter();
            if (presenter == nullptr || !presenter->init(*platform, renderWidth, renderHeight)) {
                std::fprintf(stderr, "[error] no presenter available\n");
                platform->shutdown();
                return 1;
            }
        } else {
            std::fprintf(stderr, "[error] presenter init failed\n");
            platform->shutdown();
            return 1;
        }
    }

    Framebuffer fb;
    fb.resize(renderWidth, renderHeight);

    vrt::FrameParams params;
    params.camera = setup.camera;
    FlyCameraController controller;
    controller.moveSpeed = setup.moveSpeed;
    uint32_t frameIndex = 0;
    double titleTimer = 0.0;
    int titleFrames = 0;
    double fps = 0.0;
    auto lastFrame = util::Clock::now();
    auto fpsWindow = lastFrame;

    std::fprintf(stderr, "[info] %s / %s | %ux%u render -> %ux%u window\n", presenter->name(),
                 renderer->name(), renderWidth, renderHeight, winWidth, winHeight);

    while (!platform->shouldClose()) {
        platform->pollEvents();
        if (platform->shouldClose()) break;

        platform->windowSizeInPixels(winWidth, winHeight);
        if (winWidth == 0 || winHeight == 0) continue;

        const uint32_t desiredWidth = config.renderWidth != 0
                                          ? config.renderWidth
                                          : std::min<uint32_t>(winWidth, 960);
        const uint32_t desiredHeight =
            renderTargetHeight(config, desiredWidth, winWidth, winHeight);
        if (desiredWidth != fb.width || desiredHeight != fb.height) {
            fb.resize(desiredWidth, desiredHeight);
            renderer->resize(desiredWidth, desiredHeight);
            presenter->resize(desiredWidth, desiredHeight);
        }

        const auto now = util::Clock::now();
        const float dt = std::min(static_cast<float>(util::secondsSince(lastFrame)), 0.1f);
        lastFrame = now;

        controller.update(params.camera, platform->input(), dt);
        params.frameIndex = frameIndex++;
        params.timeSeconds += dt;

        vrt::RenderTarget target = fb.target();
        renderer->render(params, target);
        presenter->present(fb.pixels.data(), fb.width, fb.height, fb.width * 4);

        ++titleFrames;
        const double sinceWindow = util::secondsSince(fpsWindow);
        if (sinceWindow >= 0.5) {
            fps = titleFrames / sinceWindow;
            char title[128];
            std::snprintf(title, sizeof(title), "voxelrt | %s / %s | %ux%u | %.1f fps",
                          presenter->name(), renderer->name(), fb.width, fb.height, fps);
            platform->setTitle(title);
            titleFrames = 0;
            fpsWindow = util::Clock::now();
        }
        (void)titleTimer;
    }

    presenter->shutdown();
    renderer.reset();
    platform->shutdown();
    return 0;
}

}  // namespace

int run(const AppConfig& config) {
    try {
        switch (config.mode) {
            case AppConfig::Mode::SelfTest:
                return runSelfTest(config.requireGpu, config.skipGpu);
            case AppConfig::Mode::Headless:
                return runHeadless(config);
            case AppConfig::Mode::Interactive:
            default:
                return runInteractive(config);
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[error] %s\n", error.what());
        return 1;
    }
}

}  // namespace app
