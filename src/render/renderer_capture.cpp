// Capture (design v4 4): a large still picture, one small piece of it in every frame. Which pieces it is made of depends on the
// speed of the GPU, but the picture does not: every sample of a pixel only depends on its number and its place.
#include "render/renderer.h"
#include "render/renderer_parts.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string_view>
#include <tuple>

namespace vx::render {
namespace {

Variant showVariant(bool withGlow) {
    Variant variant(static_cast<std::size_t>(SpecId::FirstOfPass));
    variant.push_back(withGlow);
    return variant;
}

Variant traitsVariant(const Variant& resolve) { return {resolve.begin(), resolve.begin() + std::ptrdiff_t(SpecId::FirstOfPass)}; } // it looks at the same surfaces

Variant cleanVariant() {
    Variant variant(static_cast<std::size_t>(SpecId::FirstOfPass));
    variant.push_back(kCleanPasses);
    return variant;
}

} // namespace

uint64_t Renderer::captureMemory(glm::uvec2 size, bool denoise) {
    const uint64_t perPixel = 4 * sizeof(float) + (denoise ? 4 * 8 + 2 * sizeof(float) : 0);
    return uint64_t(size.x) * size.y * perPixel + uint64_t(kLargestTile) * kLargestTile * 128 + uint64_t(size.x) * kRowsAtOnce * 4 +
           uint64_t(photonCellsFor(captureSettings().photons)) * GpuScene::kPhotonCellBytes;
}

void Renderer::startCapture(const CaptureDesc& desc) {
    const gpu::MemoryUsage memory = context_.memoryUsage();
    const uint64_t needed = captureMemory(desc.size, desc.denoise), free = memory.budget > memory.used ? memory.budget - memory.used : 0;
    constexpr double kMiB = 1024.0 * 1024.0;
    if (needed > free) throw gpu::Error(std::format("A picture of {} x {} needs {:.0f} MB of the graphics memory, and {:.0f} MB are free.", desc.size.x, desc.size.y, double(needed) / kMiB, double(free) / kMiB));
    context_.waitIdle();
    dropImages();
    capture_ = std::make_unique<Capture>();
    causticsAreOld_ = skyIsOld_ = true;
    photonSample_.reset();
    capture_->desc = desc;
    // Every sample is one of its own, and all of them count the same.
    RenderSettings& settings = capture_->desc.settings;
    settings.filterLight = settings.filterReflections = settings.filterShadows = false;
    settings.historyFrames = 0;
    capture_->tile = {std::min(desc.size.x, kLargestTile), std::min(desc.size.y, kLargestTile)};
    createImage(capture_->sum, {desc.size.x, desc.size.y}, kFloat, "captured picture");
    if (desc.denoise) {
        const VkExtent2D whole{desc.size.x, desc.size.y};
        createImage(capture_->colourSeen, whole, kHalf, "colours in the captured picture");
        createImage(capture_->placeSeen, whole, kHalf, "places in the captured picture");
        createImage(capture_->squares, whole, VK_FORMAT_R32_SFLOAT, "squares of the captured picture");
        createImage(capture_->distances, whole, VK_FORMAT_R32_SFLOAT, "distances in the captured picture");
        for (RenderImage& image : capture_->clean) createImage(image, whole, kHalf, "picture without grain");
    }
    context_.submitImmediate([&](VkCommandBuffer cmd) { // it is shown before all of it has been written
        const VkClearColorValue nothing{.float32 = {0.0f, 0.0f, 0.0f, 0.0f}};
        const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd, capture_->sum.image.handle(), VK_IMAGE_LAYOUT_GENERAL, &nothing, 1, &all);
        gpu::memoryBarrier(cmd, kClear, {kComputeWrite.stage, kComputeWrite.access | VK_ACCESS_2_SHADER_STORAGE_READ_BIT});
    });
}

void Renderer::extendCapture(uint32_t samples) {
    if (capture_) capture_->desc.samples = samples;
}

void Renderer::stopCapture() {
    if (!capture_) return;
    context_.waitIdle();
    dropImages();
    capture_.reset();
    hasChanged_ = causticsAreOld_ = skyIsOld_ = photonsAreOld_ = true;
}

std::optional<Renderer::CaptureProgress> Renderer::captureProgress() const {
    if (!capture_) return std::nullopt;
    const Capture& c = *capture_;
    CaptureProgress progress{.isPreparing = !c.isReady, .isDone = c.isDone(), .samples = c.done, .wanted = c.desc.samples};
    if (c.desc.samples > 0) {
        const double pass = (double(c.at.y) * c.desc.size.x + double(c.at.x) * c.rowHeight) / (double(c.desc.size.x) * c.desc.size.y);
        progress.part = std::min((c.done + pass * c.perPass) / c.desc.samples, 1.0);
    }
    return progress;
}

void Renderer::prepareCapture(const SceneView& view) {
    Capture& c = *capture_;
    if (!c.hasCamera) {
        c.camera = view.camera;
        nearFocus_ = view.focus > 0.0f ? 1.0f / view.focus : 0.0f;
    }
    c.hasCamera = true;
    effects_ = view.effects;
    // Main lamps have their full part at once: nothing fades in a still picture.
    if (scene_.prepare(view, lightOptions(c.desc.settings, true, 1e3f))) {
        causticsAreOld_ = skyIsOld_ = true;
        photonSample_.reset();
        c.restart();
    }
    const Plan plan = planFor(c.desc.settings, true, true);
    if (!c.isReady || plan != c.plan) {
        c.isReady = request(plan);
        const bool canAdd = captureAdd_.request(Variant(std::size_t(SpecId::FirstOfPass)));
        bool canShow = captureShow_.request(showVariant(false));
        if (!plan.glow.empty()) canShow &= captureShow_.request(showVariant(true));
        if (c.desc.denoise) for (const bool isReady : {captureTraits_.request(traitsVariant(plan.resolve)), captureClean_.request(cleanVariant())}) canShow &= isReady;
        if (!compileInBackground_) {
            captureAdd_.finishCompiling();
            captureShow_.finishCompiling();
            captureTraits_.finishCompiling();
            captureClean_.finishCompiling();
        } else c.isReady &= canAdd && canShow;
        if (!c.isReady) return;
        context_.waitIdle();
        dropImages();
        c.plan = plan;
        createImages(c.images, c.plan, c.tile);
        c.glow.clear();
        c.hasGlow = false;
        createGlow(c.glow, c.plan, c.desc.size);
    }
    makeRoomForShadows(c.images, c.plan, c.tile);
    const bool hasPhotons = !c.plan.photons.empty() && scene_.photonTargets() > 0;
    scene_.makeRoomForPhotons(hasPhotons ? photonCellsFor(c.desc.settings.photons) : 0, hasPhotons ? 1 : 0);
    photonFrames_ = 1; // every sample has its own
}

void Renderer::addCaptureTimes(std::span<const gpu::PassTime> passes) {
    Capture& c = *capture_;
    double ms = 0.0; // for the piece alone: the interface and the preview do not get faster with a smaller one
    for (const gpu::PassTime& pass : passes)
        for (const ComputePass* part : {&primary_, &grid_, &shadows_, &paths_, &resolve_, &haze_, &captureAdd_, &captureTraits_})
            if (std::string_view(pass.name) == part->name()) ms += pass.ms;
    const double samples = c.pieces[c.next % gpu::kFramesInFlight]; // the frame that began so many frames ago
    if (samples <= 0.0 || ms <= 0.0) return;
    const double measured = samples / ms;
    c.speed = std::max(measured < c.speed ? measured : std::min(0.5 * (c.speed + measured), 4.0 * c.speed), 1e-3); // slower at once, faster step by step
}

void Renderer::recordCapture(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view, gpu::GpuTimer& timer) {
    Capture& c = *capture_;
    double& samples = c.pieces[c.next++ % gpu::kFramesInFlight];
    samples = 0.0;
    if (!c.isReady) return;
    const Variant plain(static_cast<std::size_t>(SpecId::FirstOfPass));
    if (c.at == glm::uvec2(0) && !c.isDone()) c.perPass = c.wantedPerPass();

    const VkExtent2D whole{c.desc.size.x, c.desc.size.y};
    gpu::Frame frame = frameFor(view, frameSlot, c.desc.settings, true);
    frame.camera = frame.previous = viewOf(c.camera, whole);
    frame.outputSize = {c.tile.width, c.tile.height};
    frame.pictureSize = c.desc.size;
    frame.footprint = 2.0f * frame.camera.tanHalfFovY / float(whole.height);
    frame.bounces = c.desc.bounces;
    frame.historyFrames = frame.extraPaths = 0;
    frame.sharpness = 0.0f;
    if (frame.lensRadius > 0.0f) frame.options |= gpu::kHasLens;
    const bool hasWork = !c.isDone();
    if (hasWork) {
        c.isClean = false;
        const bool isLast = [&] {
            std::tie(frame.origin, frame.renderSize) = c.nextPiece();
            return c.at.y >= c.desc.size.y;
        }();
        scene_.setFrame(frameSlot, frame);
        scene_.bind(cmd, primary_.layout(), frameSlot);
        waitForLastFrame(cmd);
        for (uint32_t i = 0; i < c.perPass; ++i) {
            step_ = {};
            step_.sampleIndex = c.done + i;
            step_.stillSamples = c.done + i + 1;
            step_.jitter = jitterOf(step_.sampleIndex);
            step_.flags = gpu::kForgetHistory;
            recordScene(cmd, frameSlot, timer, {c.images, c.plan, frame.renderSize, c.desc.settings});
            run(cmd, captureAdd_, plain, {{c.images.color, As::Read}, {c.sum, As::ReadWrite}}, frame.renderSize);
            timer.endPass(cmd, frameSlot, captureAdd_.name());
            if (!c.desc.denoise) continue;
            run(cmd, captureTraits_, traitsVariant(c.plan.resolve), {{c.images.color, As::Read}, {c.images.throughput, As::Read}, {c.images.position, As::Read}, {c.images.surface, As::Read},
                                                                     {c.colourSeen, As::ReadWrite}, {c.placeSeen, As::ReadWrite}, {c.squares, As::ReadWrite}, {c.distances, As::ReadWrite}}, frame.renderSize);
            timer.endPass(cmd, frameSlot, captureTraits_.name());
        }
        samples = double(frame.renderSize.x) * frame.renderSize.y * c.perPass;
        if (isLast) {
            c.at = {0, 0};
            c.done += c.perPass;
            if (!c.plan.glow.empty()) {
                recordGlow(cmd, c.plan.glow, c.sum, c.desc.size, c.glow);
                timer.endPass(cmd, frameSlot, glow_.name());
            }
            c.hasGlow = !c.plan.glow.empty();
        }
    } else {
        scene_.setFrame(frameSlot, frame);
        scene_.bind(cmd, primary_.layout(), frameSlot);
        waitForLastFrame(cmd);
    }
    step_ = {};
    RenderImage& picture = c.isClean ? c.clean.front() : c.sum;
    step_.values = {float(extent_.width), float(extent_.height), float(c.desc.size.x), float(c.desc.size.y)};
    run(cmd, captureShow_, showVariant(c.hasGlow), {{picture, As::Sampled}, {output_, As::Write}, {c.hasGlow ? c.glow.front() : picture, As::Sampled}}, {extent_.width, extent_.height});
    gpu::imageBarrier(cmd, output_.image.handle(), kComputeWrite, kFragmentRead);
    timer.endPass(cmd, frameSlot, captureShow_.name());
}

// Each pass is a submission of its own, so that the driver does not take the large ones for a crash.
void Renderer::cleanCapture() {
    Capture& c = *capture_;
    const auto pass = [&](uint32_t number, RenderImage& from, RenderImage& to) {
        context_.submitImmediate([&](VkCommandBuffer cmd) {
            scene_.bind(cmd, captureClean_.layout(), 0);
            waitForLastFrame(cmd);
            step_ = {};
            step_.pass = number;
            run(cmd, captureClean_, cleanVariant(), {{c.sum, As::Read}, {c.squares, As::Read}, {c.colourSeen, As::Read}, {c.placeSeen, As::Read}, {from, As::Read}, {to, As::Write}, {c.distances, As::Read}}, c.desc.size);
        });
    };
    static_assert(kCleanPasses % 2 == 1); // so that the first image has the result
    pass(0, c.clean[0], c.clean[1]);
    for (uint32_t i = 1; i <= kCleanPasses; ++i) pass(i, c.clean[i % 2], c.clean[(i + 1) % 2]);
    if (!c.plan.glow.empty())
        context_.submitImmediate([&](VkCommandBuffer cmd) {
            scene_.bind(cmd, glow_.layout(), 0);
            waitForLastFrame(cmd);
            recordGlow(cmd, c.plan.glow, c.clean[0], c.desc.size, c.glow);
            c.hasGlow = true;
        });
    c.isClean = true;
}

void Renderer::readCapture(bool fullRange, const std::function<void(std::span<const uint32_t>)>& take) {
    Capture& c = *capture_;
    Variant variant(static_cast<std::size_t>(SpecId::FirstOfPass));
    variant.push_back(fullRange);
    context_.waitIdle();
    if (c.desc.denoise && c.isReady && !c.isClean) cleanCapture();
    RenderImage& picture = c.isClean ? c.clean.front() : c.sum;
    const bool showsGlow = c.hasGlow && !fullRange;
    variant.push_back(showsGlow);
    captureSave_.request(variant);
    captureSave_.finishCompiling();
    const glm::uvec2 size = c.desc.size;
    RenderBuffer rows;
    rows.buffer = gpu::Buffer(context_, {.size = VkDeviceSize(size.x) * std::min(size.y, kRowsAtOnce) * sizeof(uint32_t), .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                         .memory = gpu::Memory::Readback, .name = "rows of the captured picture"});
    for (uint32_t y = 0; y < size.y; y += kRowsAtOnce) {
        const uint32_t count = std::min(kRowsAtOnce, size.y - y);
        context_.submitImmediate([&](VkCommandBuffer cmd) {
            scene_.bind(cmd, captureSave_.layout(), 0);
            waitForLastFrame(cmd);
            step_ = {};
            step_.values = {float(y), float(count), float(size.x), float(size.y)};
            run(cmd, captureSave_, variant, {{picture, As::Sampled}, {rows, As::BufferWrite}, {showsGlow ? c.glow.front() : picture, As::Sampled}}, {size.x, count});
            gpu::memoryBarrier(cmd, kComputeWrite, kHostRead);
        });
        rows.buffer.invalidate();
        take({reinterpret_cast<const uint32_t*>(rows.buffer.mapped()), std::size_t(size.x) * count});
    }
    captureSave_.forgetSets(); // the buffer goes
}

} // namespace vx::render
