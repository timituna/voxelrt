#include "app/headless.h"

#include "app/capture_job.h"
#include "core/systems.h"
#include "gpu/frame_ring.h"
#include "gpu/gpu_timer.h"
#include "render/extract.h"
#include "render/renderer.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace vx::app {
namespace {

class Statistics {
public:
    void add(const std::vector<gpu::PassTime>& frame) {
        for (const gpu::PassTime& pass : frame) {
            const auto it = std::find_if(series_.begin(), series_.end(), [&](const Series& s) { return s.name == pass.name; });
            Series& series = it == series_.end() ? series_.emplace_back(Series{pass.name, {}}) : *it;
            series.ms.push_back(pass.ms);
        }
    }
    void add(const char* name, double ms) { add({{name, ms}}); }
    void addWithSum(std::vector<gpu::PassTime> frame) {
        if (frame.empty()) return;
        double sum = 0.0;
        for (const gpu::PassTime& pass : frame) sum += pass.ms;
        frame.push_back({"together", sum});
        add(frame);
    }
    std::vector<PassStatistics> summarize() {
        std::vector<PassStatistics> result;
        for (Series& series : series_) {
            std::sort(series.ms.begin(), series.ms.end());
            const std::size_t count = series.ms.size();
            result.push_back({series.name, series.ms[count / 2], series.ms[count - 1 - count / 100], series.ms.back()});
        }
        return result;
    }

private:
    struct Series {
        std::string name;
        std::vector<double> ms;
    };
    std::vector<Series> series_;
};

glm::quat rotation(const CameraPose& pose) {
    return glm::angleAxis(glm::radians(pose.yaw), glm::vec3(0, 1, 0)) * glm::angleAxis(glm::radians(pose.pitch), glm::vec3(1, 0, 0));
}

} // namespace

RenderSettings plainSettings() {
    RenderSettings settings;
    settings.automaticScale = false;
    settings.renderScale = 100;
    settings.upscaler = Upscaler::Simple;
    settings.sharpness = 0.0f;
    settings.filterLight = false;
    settings.waterShadows = WaterShadows::All;
    settings.blurryReflections = true;
    settings.reflectionRoughness = 1.0f;
    settings.lightCutoff = LightCutoff::Low;
    return settings;
}

HeadlessResult renderHeadless(gpu::Context& context, World& world, const HeadlessDesc& desc) {
    render::Renderer renderer(context, {.shaderDir = desc.shaderDir,
                                        .extent = desc.extent,
                                        .settings = desc.settings,
                                        .decodeImage = io::decodeImage,
                                        .debugPrintf = desc.debugPrintf});
    gpu::FrameRing frames(context);
    gpu::GpuTimer timer(context);
    Statistics statistics, play;

    // The same phases as the windowed loop, minus platform, UI and present.
    const auto isDone = [&] { return desc.capture ? renderer.captureProgress() && renderer.captureProgress()->isDone : renderer.samples() >= desc.samples; };
    const bool hasEffects = !world.registry().view<const CameraEffects>().empty();
    const uint32_t before = std::max(desc.playFrames, desc.capture && hasEffects ? gpu::kFramesInFlight + 2 : 0); // so that the exposure is known
    for (uint32_t frame = 0; frame < desc.playFrames || !isDone(); ++frame) {
        if (desc.capture && frame >= before && !renderer.captureProgress()) renderer.startCapture(captureDesc(*desc.capture));
        if (desc.game && frame < desc.playFrames) {
            const auto start = std::chrono::steady_clock::now();
            desc.game->advance(Game::kStep);
            play.add("play", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        } else if (!desc.game) updateDerived(world);
        render::ViewOptions options;
        if (!desc.game) options.seconds = 1e3f; // what changes gradually has had its time
        if (desc.game) options.particles = desc.game->particles();
        if (desc.camera) options.camera = render::ViewOptions::Pose{desc.camera->position, rotation(*desc.camera), desc.camera->fov ? std::optional(glm::radians(*desc.camera->fov)) : std::nullopt};
        const render::SceneView view = render::extract(desc.game ? desc.game->world() : world, options);
        renderer.prepare(view);
        if (renderer.isMemoryFull()) throw gpu::Error(renderer.problem());

        gpu::FrameSlot& slot = frames.waitForSlot();
        const std::vector<gpu::PassTime> times = timer.collect(slot.index);
        if (renderer.captureProgress()) renderer.addGpuTimes(times);
        statistics.addWithSum(times);
        frames.begin(slot);
        timer.begin(slot.cmd, slot.index);
        renderer.record(slot.cmd, slot.index, view, timer);
        frames.submit(slot, VK_NULL_HANDLE);
    }
    context.waitIdle();
    for (uint32_t slot = 0; slot < gpu::kFramesInFlight; ++slot) statistics.addWithSum(timer.collect(slot));

    HeadlessResult result;
    if (desc.capture) {
        renderer.readCapture(desc.capture->format == CaptureFormat::Hdr, [&](std::span<const uint32_t> rows) { result.captured.insert(result.captured.end(), rows.begin(), rows.end()); });
    } else {
        const std::vector<std::byte> bytes = gpu::readImage(context, renderer.output(), 4);
        result.image = {desc.extent.width, desc.extent.height, std::vector<uint8_t>(bytes.size())};
        std::memcpy(result.image.pixels.data(), bytes.data(), bytes.size());
    }
    result.passes = statistics.summarize();
    if (std::vector<PassStatistics> summary = play.summarize(); !summary.empty()) result.play = summary[0];
    return result;
}

} // namespace vx::app
