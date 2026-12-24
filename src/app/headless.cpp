#include "app/headless.h"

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
    std::vector<PassStatistics> summarize() {
        std::vector<PassStatistics> result;
        for (Series& series : series_) {
            std::sort(series.ms.begin(), series.ms.end());
            result.push_back({series.name, series.ms[series.ms.size() / 2], series.ms.back()});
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

} // namespace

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
    for (uint32_t frame = 0; frame < desc.playFrames || renderer.samples() < desc.samples; ++frame) {
        if (desc.game && frame < desc.playFrames) {
            const auto start = std::chrono::steady_clock::now();
            desc.game->advance(Game::kStep);
            play.add("play", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        } else if (!desc.game) updateDerived(world);
        const render::SceneView view = desc.game ? render::extract(desc.game->world(), {.selection = nullptr, .particles = desc.game->particles()})
                                                 : render::extract(world);
        renderer.prepare(view);
        if (renderer.isMemoryFull()) throw gpu::Error(renderer.problem());

        gpu::FrameSlot& slot = frames.waitForSlot();
        statistics.add(timer.collect(slot.index));
        frames.begin(slot);
        timer.begin(slot.cmd, slot.index);
        renderer.record(slot.cmd, slot.index, view, timer);
        frames.submit(slot, VK_NULL_HANDLE);
    }
    context.waitIdle();
    for (uint32_t slot = 0; slot < gpu::kFramesInFlight; ++slot) statistics.add(timer.collect(slot));

    const std::vector<std::byte> bytes = gpu::readImage(context, renderer.output(), 4);
    HeadlessResult result;
    result.image = {desc.extent.width, desc.extent.height, std::vector<uint8_t>(bytes.size())};
    std::memcpy(result.image.pixels.data(), bytes.data(), bytes.size());
    result.passes = statistics.summarize();
    if (std::vector<PassStatistics> summary = play.summarize(); !summary.empty()) result.play = summary[0];
    return result;
}

} // namespace vx::app
