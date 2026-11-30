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
            const float speed = kMoveSpeed * (input.boost ? 3.0f : 1.0f);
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

uint32_t renderTargetHeight(const AppConfig& config, uint32_t renderWidth, uint32_t winWidth,
                            uint32_t winHeight) {
    if (config.renderWidth != 0 && config.renderHeight != 0) return config.renderHeight;
    const uint32_t h = static_cast<uint32_t>(static_cast<uint64_t>(renderWidth) * winHeight /
                                             std::max(winWidth, 1u));
    return std::max(h, 1u);
}

int runHeadless(const AppConfig& config) {
    const vrt::Scene scene = vrt::makeDemoScene();
    auto renderer = createRenderer(config.renderer, scene);

    uint32_t width = config.renderWidth != 0 ? config.renderWidth : config.windowWidth;
    uint32_t height = config.renderHeight != 0 ? config.renderHeight : config.windowHeight;
    if (width < 2 || height < 2) throw std::runtime_error("invalid headless size");

    Framebuffer fb;
    fb.resize(width, height);
    renderer->resize(width, height);

    vrt::FrameParams params;
    params.camera = initialCamera();
    params.camera.fovY = 1.04719755f;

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
    vrt::Scene scene = vrt::makeDemoScene();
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

    auto renderer = createRenderer(config.renderer, scene);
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
    params.camera = initialCamera();
    FlyCameraController controller;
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
