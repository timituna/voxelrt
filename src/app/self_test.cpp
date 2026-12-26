#include "app/self_test.h"

#include "app/headless.h"
#include "app/scenes.h"

#include <cstdio>
#include <format>
#include <string>

namespace vx::app {
namespace {

void print(const std::string& text) {
    std::fputs(text.c_str(), stdout);
    std::fputc('\n', stdout);
}

} // namespace

int runSelfTest(const Options& options, const std::filesystem::path& baseDir) {
    print(versionText() + "Vulkan");
    uint32_t loaderVersion = 0;
    gpu::check(vkEnumerateInstanceVersion(&loaderVersion), "query the loader version");
    print(std::format("  loader {}, headers {}", gpu::versionString(loaderVersion),
                      gpu::versionString(VK_HEADER_VERSION_COMPLETE)));

    gpu::ContextDesc contextDesc;
    contextDesc.validation = options.validation;
    gpu::Context context(contextDesc);
    print(std::format("  validation layer: {}", context.validationActive()                       ? "active"
                                                : options.validation == gpu::Validation::Off ? "off"
                                                                                              : "NOT INSTALLED"));

    const std::vector<gpu::DeviceReport> devices = context.enumerateDevices(VK_NULL_HANDLE);
    print("Devices");
    for (std::size_t i = 0; i < devices.size(); ++i) {
        const gpu::DeviceReport& d = devices[i];
        print(std::format("  [{}] {} - {}, API {}, {}", i, d.name, gpu::toString(d.type), gpu::versionString(d.apiVersion), d.driver));
        std::string line = "      ";
        for (const auto& requirement : d.requirements)
            line += std::format("{} {}  ", requirement.met ? "✓" : "✗", requirement.name);
        print(line);
        print(std::format("      room for {} MiB of voxels, timestamps {}", d.maxStorageBufferRange >> 20, d.timestamps ? "yes" : "no"));
    }

    context.selectDevice(VK_NULL_HANDLE, options.device);
    print(std::format("Selected\n  {} - {}", context.deviceReport().name, context.deviceChoice().reason));
    if (!context.deviceChoice().warning.empty()) print("  note: " + context.deviceChoice().warning);

    World world;
    buildScene(world, SceneKind::Test);
    const HeadlessResult result = renderHeadless(
        context, world, {.shaderDir = baseDir / "shaders", .extent = kGoldenExtent, .samples = kGoldenSamples, .settings = plainSettings()});
    const io::ImageDifference difference =
        io::compare(result.image, io::readPng(baseDir / "golden" / "test_scene.png"));
    const bool matches = io::isWithinGoldenTolerance(difference);
    const uint32_t messages = context.validationStats()->messages;

    print("Rendering");
    for (const PassStatistics& pass : result.passes)
        print(std::format("  {}: {:.3f} ms median at {} x {}", pass.name, pass.medianMs, kGoldenExtent.width, kGoldenExtent.height));
    print(std::format("  golden image: {} (mean difference {:.3f}/255, {:.2f}% outliers)", matches ? "match" : "MISMATCH",
                      difference.meanAbsolute, difference.fractionOutliers * 100.0));
    print(std::format("  validation messages: {}", messages));

    const bool ok = matches && messages == 0;
    print(ok ? "Self-test passed" : "Self-test FAILED");
    return ok ? 0 : 1;
}

} // namespace vx::app
