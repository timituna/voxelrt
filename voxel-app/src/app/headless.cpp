// Headless mode (design F11): Vulkan without a window. Renders `samples`
// accumulated frames of the scene and writes the result as PNG.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include <SDL3/SDL_filesystem.h>

#include "app/options.h"
#include "app/scenes.h"
#include "core/systems.h"
#include "core/world.h"
#include "gpu/context.h"
#include "io/image_io.h"
#include "render/extract.h"
#include "render/renderer.h"

namespace vx::app {

std::filesystem::path shaderDirectory() {
    const char* base = SDL_GetBasePath();
    return std::filesystem::path(base != nullptr ? base : "") / "shaders";
}

int listDevices(const Options& options) {
    gpu::ContextOptions ctxOptions;
    ctxOptions.headless = true;
    ctxOptions.validation = options.validation;
    gpu::Context ctx(ctxOptions);
    const auto devices = ctx.describeDevices();
    for (size_t i = 0; i < devices.size(); ++i) {
        const auto& d = devices[i];
        std::printf("[%zu] %s (%s) Vulkan %u.%u.%u, %s\n    %s, timestamps %s\n", i,
                    d.name.c_str(), d.type.c_str(), VK_API_VERSION_MAJOR(d.apiVersion),
                    VK_API_VERSION_MINOR(d.apiVersion), VK_API_VERSION_PATCH(d.apiVersion),
                    d.driverVersion.c_str(), d.suitable ? "usable" : d.missing.c_str(),
                    d.timestamps ? "yes" : "no");
    }
    return 0;
}

int runHeadless(const Options& options) {
    gpu::ContextOptions ctxOptions;
    ctxOptions.headless = true;
    ctxOptions.validation = options.validation;
    ctxOptions.device = options.device;
    gpu::Context ctx(ctxOptions);
    ctx.selectDevice(VK_NULL_HANDLE);
    const auto& info = ctx.deviceInfo();
    std::fprintf(stderr, "[info] device: %s (%s); %s\n", info.name.c_str(), info.type.c_str(),
                 ctx.selectionReason().c_str());
    if (info.type == "cpu") std::fprintf(stderr, "[warn] software Vulkan device: rendering is slow\n");

    World world;
    if (!buildScene(options.scene, world)) {
        std::fprintf(stderr, "[error] unknown scene '%s'\n", options.scene.c_str());
        return 2;
    }
    propagateTransforms(world);
    const render::SceneView view = render::extract(world);

    render::Renderer renderer(ctx, {shaderDirectory(), options.reflections, options.samples});
    renderer.setResolution({options.width, options.height});
    renderer.prepare(view, world.assets());

    const auto start = std::chrono::steady_clock::now();
    double gpuTotal = 0.0;
    for (uint32_t i = 0; i < options.samples; ++i) {
        ctx.immediateSubmit([&](VkCommandBuffer cmd) { renderer.record(cmd, view, 0); });
        const double ms = renderer.gpuMilliseconds(0);
        if (ms > 0.0) gpuTotal += ms;
    }
    gpu::Buffer readback = ctx.createBuffer(
        static_cast<VkDeviceSize>(options.width) * options.height * 4,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT, gpu::MemoryKind::Readback);
    ctx.immediateSubmit([&](VkCommandBuffer cmd) { renderer.recordReadback(cmd, readback.handle()); });
    const double wall =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

    std::string error;
    if (!io::writePng(options.headlessOut, static_cast<const uint8_t*>(readback.mapped()),
                      options.width, options.height, error)) {
        std::fprintf(stderr, "[error] %s\n", error.c_str());
        return 1;
    }
    std::printf("rendered %s %ux%u, %u samples on %s: %.1f ms GPU (%.2f ms/sample), %.0f ms wall\n",
                options.scene.c_str(), options.width, options.height, options.samples,
                info.name.c_str(), gpuTotal, gpuTotal / options.samples, wall);
    std::printf("wrote %s\n", options.headlessOut.c_str());
    if (options.validation && gpu::Context::validationMessageCount() > 0) {
        std::fprintf(stderr, "[error] %u validation message(s): not validation-clean\n",
                     gpu::Context::validationMessageCount());
        return 3;
    }
    return 0;
}

}  // namespace vx::app
