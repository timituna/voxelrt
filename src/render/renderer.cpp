#include "render/renderer.h"

#include "core/log.h"
#include "gpu/barrier.h"
#include "render/renderer_parts.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace vx::render {
namespace {

constexpr uint32_t kBlurParts = 4, kBlurPart = 16; // steps of the pass; edge of the squares that know how far blur reaches there
Variant blurPart(Variant blur, uint32_t part) {
    if (!blur.empty()) blur.back() = part;
    return blur;
}
Variant backUp(Variant glow) { // the other half of the pass
    if (!glow.empty()) glow.back() = true;
    return glow;
}

} // namespace

Renderer::Renderer(gpu::Context& context, const RendererDesc& desc)
    : context_(context), scene_(context, desc.decodeImage), extent_(desc.extent), compileInBackground_(desc.compileInBackground),
      settings_(desc.settings), wanted_(desc.settings),
      pick_(context, scene_.setLayout(), desc.shaderDir, "pick", {}, true),
      sky_(context, scene_.setLayout(), desc.shaderDir, "sky", {}, false),
      primary_(context, scene_.setLayout(), desc.shaderDir, "first surfaces",
               {As::Write, As::Write, As::Write, As::Write, As::Write, As::Write, As::Write}, true, desc.debugPrintf ? "primary.printf" : "primary"),
      light_(context, scene_.setLayout(), desc.shaderDir, "light",
             {As::ReadWrite, As::Read, As::Read, As::Read, As::Read, As::Read, As::Write}, true),
      reflect_(context, scene_.setLayout(), desc.shaderDir, "reflections", {As::ReadWrite, As::Read, As::Read, As::Read, As::Read}, true, "reflect"),
      filter_(context, scene_.setLayout(), desc.shaderDir, "filter", {As::Read, As::Write, As::Read, As::Read}, false),
      combine_(context, scene_.setLayout(), desc.shaderDir, "combine",
               {As::Read, As::Read, As::Read, As::Read, As::Read, As::Write, As::Write}, false),
      grid_(context, scene_.setLayout(), desc.shaderDir, "light grid", {}, false, "light_grid"),
      caustics_(context, scene_.setLayout(), desc.shaderDir, "caustics", {}, true),
      photons_(context, scene_.setLayout(), desc.shaderDir, "photons", {}, true),
      shadows_(context, scene_.setLayout(), desc.shaderDir, "shadows", {As::Read, As::Read, As::Read, As::BufferWrite}, true),
      reuse_(context, scene_.setLayout(), desc.shaderDir, "history", {As::Read, As::Read, As::Read, As::Read, As::Read, As::Write, As::Write}, false, "reuse"),
      paths_(context, scene_.setLayout(), desc.shaderDir, "paths", {As::Read, As::Read, As::Read, As::Write, As::Write, As::Read, As::Read}, true),
      frontPaths_(context, scene_.setLayout(), desc.shaderDir, "glass and water", {As::Read, As::Read, As::Read, As::Write, As::Write, As::Read, As::Read}, true, "paths"),
      lightHistory_(context, scene_.setLayout(), desc.shaderDir, "history",
                    {As::Read, As::Read, As::Read, As::Read, As::Read, As::Read, As::Read, As::Read, As::Read, As::Read, As::Write, As::Write, As::Write}, true),
      lightFilter_(context, scene_.setLayout(), desc.shaderDir, "filter", {As::Read, As::Read, As::Read, As::Read, As::Write, As::Write}, false, "light_filter"),
      frontHistory_(context, scene_.setLayout(), desc.shaderDir, "history", {As::Read, As::Read, As::Read, As::Read, As::Write}, true, "front_history"),
      frontFilter_(context, scene_.setLayout(), desc.shaderDir, "filter", {As::Read, As::Read, As::Write}, true, "front_filter"),
      shadowHistory_(context, scene_.setLayout(), desc.shaderDir, "shadow filter",
                     {As::Read, As::Read, As::Read, As::BufferRead, As::BufferRead, As::BufferWrite}, false, "shadow_history"),
      shadowFilter_(context, scene_.setLayout(), desc.shaderDir, "shadow filter", {As::Read, As::BufferRead, As::BufferWrite}, false, "shadow_filter"),
      resolve_(context, scene_.setLayout(), desc.shaderDir, "resolve",
               {As::Read, As::Read, As::Read, As::Read, As::Read, As::Read, As::BufferRead, As::Read, As::Read, As::BufferRead, As::Write, As::Write, As::Read, As::Read, As::Read}, true),
      hazeGrid_(context, scene_.setLayout(), desc.shaderDir, "haze grid", {As::Read, As::BufferRead, As::BufferWrite}, true, "haze_grid"),
      haze_(context, scene_.setLayout(), desc.shaderDir, "haze", {As::Read, As::Read, As::Read, As::ReadWrite, As::ReadWrite, As::BufferRead}, true),
      upscale_(context, scene_.setLayout(), desc.shaderDir, "upscaler",
               {As::Read, As::Read, As::Read, As::Sampled, As::Write, As::ReadWrite, As::Write}, false, "upscale"),
      blur_(context, scene_.setLayout(), desc.shaderDir, "background blur", {As::Sampled, As::Read, As::Sampled, As::ReadWrite}, false, "blur"),
      glow_(context, scene_.setLayout(), desc.shaderDir, "glow", {As::Sampled, As::ReadWrite}, false),
      meter_(context, scene_.setLayout(), desc.shaderDir, "exposure", {As::Sampled, As::BufferWrite}, false, "meter"),
      finish_(context, scene_.setLayout(), desc.shaderDir, "finish", {As::Read, As::Write, As::Sampled}, false),
      captureAdd_(context, scene_.setLayout(), desc.shaderDir, "capture sum", {As::Read, As::ReadWrite}, false, "capture_add"),
      captureTraits_(context, scene_.setLayout(), desc.shaderDir, "capture traits", {As::Read, As::Read, As::Read, As::Read, As::ReadWrite, As::ReadWrite, As::ReadWrite, As::ReadWrite}, true, "capture_traits"),
      captureClean_(context, scene_.setLayout(), desc.shaderDir, "capture denoiser", {As::Read, As::Read, As::Read, As::Read, As::Read, As::Write, As::Read}, true, "capture_clean"),
      captureShow_(context, scene_.setLayout(), desc.shaderDir, "capture view", {As::Sampled, As::Write, As::Sampled}, false, "capture_show"),
      captureSave_(context, scene_.setLayout(), desc.shaderDir, "capture file", {As::Sampled, As::BufferWrite, As::Sampled}, false, "capture_save") {
    for (RenderBuffer& buffer : measured_)
        buffer.buffer = gpu::Buffer(context_, {.size = sizeof(float) * gpu::kMeterSize.x * gpu::kMeterSize.y, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .memory = gpu::Memory::Readback, .name = "measured light"});
    createImages();
}

Renderer::~Renderer() = default;

Renderer::Plan Renderer::planFor(const RenderSettings& s, bool followsPaths, bool hasTime) const {
    const uint32_t surfaceShadows = static_cast<uint32_t>(s.waterShadows);
    const bool reflections = s.reflections && (s.blurryReflections || s.reflectionRoughness > 0.0f);
    const Variant common{scene_.hasTransparency(), scene_.hasWater(), scene_.mayHaveParticles(), reflections, reflections && s.blurryReflections, surfaceShadows};
    // For a pass that some of them mean nothing to, they stay 0, so that it does not get two equal pipelines.
    const auto with = [&](std::initializer_list<SpecId> ids, std::initializer_list<uint32_t> own = {}) {
        Variant variant(common.size());
        for (const SpecId id : ids) variant[std::size_t(id)] = common[std::size_t(id)];
        variant.insert(variant.end(), own);
        return variant;
    };
    using enum SpecId;
    Plan plan;
    plan.followsPaths = followsPaths;
    if (scene_.scene().skyKind != uint32_t(SkyKind::Simple)) plan.sky = with({});
    const auto addHaze = [&] {
        if (!s.haze || !scene_.isHazy() || scene_.scene().cameraMedium != gpu::kNone) return;
        const bool usesGrid = s.beams && !hasTime && s.shadows != Shadows::Off;
        if (usesGrid) plan.hazeGrid = with({Transparency, Water, Particles});
        plan.hazeCells = usesGrid ? hazeGridSize(s.hazeGrid) : glm::uvec3(1);
        plan.haze = with({Transparency, Water, Particles}, {s.beams, usesGrid, plan.keepsRaw, hasTime ? 1u : followsPaths ? 8u : 6u});
    };
    plan.pick = with({Transparency, Water});
    const bool glows = s.glow && effects_.glow > 0.0f;
    if (glows) plan.glow = with({}, {false});
    if (s.backgroundBlur && effects_.blur > 0.0f && !hasTime) plan.blur = with({}, {0u});
    if (s.automaticExposure && effects_.automaticExposure) plan.meter = with({});
    plan.finish = with({}, {glows});
    if (plan.followsPaths) {
        plan.grid = with({});
        if (scene_.causticWaters() > 0) plan.caustics = with({Transparency, Water});
        if (scene_.photonTargets() > 0) plan.photons = with({Transparency, Water});
        plan.shadows = with({Transparency, Water, Particles});
        plan.paths = with({Transparency, Water, Particles, Reflections, BlurryReflections}, {s.bounces > 0, s.ambientOcclusion, false});
        const bool filtersLight = s.filterLight, filtersMirrored = s.filterReflections && plan.paths[std::size_t(BlurryReflections)] != 0;
        const bool usesHistory = s.historyFrames > 0;
        if (usesHistory) plan.reuse = with({});
        if (usesHistory || filtersLight || filtersMirrored) plan.history = with({Transparency, Water, Particles});
        if (filtersLight || filtersMirrored) plan.lightFilter = with({}, {filtersLight, filtersMirrored});
        if (s.shadows == Shadows::Soft) { // others have no grain
            if (usesHistory) plan.shadowHistory = with({});
            if (s.filterShadows) plan.shadowFilter = with({});
        }
        plan.keepsRaw = !plan.history.empty() || !plan.shadowHistory.empty() || !plan.shadowFilter.empty();
        const bool splitsGlass = plan.keepsRaw && scene_.hasTransparency();
        if (splitsGlass) {
            plan.frontPaths = with({Transparency, Water, Particles, Reflections, BlurryReflections, SurfaceShadows}, {s.bounces > 0, false, true});
            plan.frontHistory = plan.frontFilter = with({Transparency, Water});
        }
        plan.primary = with({Transparency, Water, Particles, Reflections, BlurryReflections, SurfaceShadows}, {true, splitsGlass});
        plan.resolve = with({Transparency, Water, Particles}, {plan.keepsRaw, splitsGlass});
        plan.upscale = with({}, {s.upscaler == Upscaler::Temporal, plan.keepsRaw});
        addHaze();
        return plan;
    }
    plan.primary = with({Transparency, Water, Particles, Reflections, BlurryReflections, SurfaceShadows}, {false, false});
    plan.hasReflections = reflections;
    plan.keepsRaw = s.filterLight && s.ambientOcclusion;
    plan.light = with({Transparency, Water, Particles}, {s.ambientOcclusion});
    if (reflections) plan.reflect = with({Transparency, Water, Particles, Reflections, BlurryReflections});
    if (plan.keepsRaw) plan.filter = with({});
    plan.combine = with({}, {plan.keepsRaw});
    plan.upscale = with({}, {s.upscaler == Upscaler::Temporal, plan.keepsRaw});
    addHaze();
    return plan;
}

std::vector<ComputePass*> Renderer::passes() {
    return {&pick_, &sky_, &primary_, &light_, &reflect_, &filter_, &combine_, &grid_, &caustics_, &photons_, &shadows_, &reuse_, &paths_, &frontPaths_, &lightHistory_, &frontHistory_, &lightFilter_, &frontFilter_, &shadowHistory_, &shadowFilter_, &resolve_, &hazeGrid_, &haze_, &upscale_, &blur_, &glow_, &meter_, &finish_, &captureAdd_, &captureTraits_, &captureClean_, &captureShow_, &captureSave_};
}

bool Renderer::request(const Plan& plan) {
    bool isReady = true;
    const auto ask = [&](ComputePass& pass, const Variant& variant) {
        if (!variant.empty() && !pass.request(variant)) isReady = false;
    };
    for (int attempt = 0; attempt < 2; ++attempt) {
        isReady = true;
        ask(pick_, plan.pick);
        ask(primary_, plan.primary);
        ask(light_, plan.light);
        ask(reflect_, plan.reflect);
        ask(filter_, plan.filter);
        ask(combine_, plan.combine);
        ask(grid_, plan.grid);
        ask(caustics_, plan.caustics);
        ask(photons_, plan.photons);
        ask(sky_, plan.sky);
        ask(shadows_, plan.shadows);
        ask(reuse_, plan.reuse);
        ask(paths_, plan.paths);
        ask(frontPaths_, plan.frontPaths);
        ask(lightHistory_, plan.history);
        ask(frontHistory_, plan.frontHistory);
        ask(lightFilter_, plan.lightFilter);
        ask(frontFilter_, plan.frontFilter);
        ask(shadowHistory_, plan.shadowHistory);
        ask(shadowFilter_, plan.shadowFilter);
        ask(resolve_, plan.resolve);
        ask(hazeGrid_, plan.hazeGrid);
        ask(haze_, plan.haze);
        ask(upscale_, plan.upscale);
        if (!plan.blur.empty())
            for (uint32_t part = 0; part < kBlurParts; ++part) ask(blur_, blurPart(plan.blur, part));
        ask(glow_, plan.glow);
        if (!plan.glow.empty()) ask(glow_, backUp(plan.glow));
        ask(meter_, plan.meter);
        ask(finish_, plan.finish);
        if (isReady || compileInBackground_) return isReady;
        for (ComputePass* pass : passes()) pass->finishCompiling();
    }
    return isReady;
}

void Renderer::createImage(RenderImage& image, VkExtent2D extent, VkFormat format, const char* name, bool isNeeded) {
    if (isNeeded == (image.image.handle() != VK_NULL_HANDLE)) return;
    if (!isNeeded) {
        image = {};
        return;
    }
    VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    // Some are cleared, or read by tests.
    if (&image == &output_ || format == kFloat) usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    image.image = gpu::Image(context_, {.extent = {extent.width, extent.height, 1}, .format = format, .usage = usage, .name = name});
}

// Those that the plan needs and that are missing.
void Renderer::createImages(Images& images, const Plan& plan, VkExtent2D extent) {
    const auto create = [&](RenderImage& image, VkFormat format, const char* name, bool isNeeded = true) { createImage(image, extent, format, name, isNeeded); };
    create(images.radiance, kHalf, "radiance");
    create(images.ambient, kHalf, "ambient light");
    create(images.throughput, kHalf, "throughput");
    create(images.position, kFloat, "position");
    create(images.surface, kUint, "surface");
    create(images.front, kUint, "front surface");
    create(images.motion, kHalf, "motion");
    const bool paths = plan.followsPaths;
    const bool usesHistory = !plan.history.empty();
    create(images.surfaceBefore, kUint, "last surface", usesHistory || !plan.shadowHistory.empty());
    create(images.lengthMoved, kHalf, "moved history length", paths);
    create(images.length, kHalf, "history length", usesHistory);
    create(images.lengthBefore, kHalf, "last history length", usesHistory);
    static constexpr std::array<std::array<const char*, 2>, Images::kStages> kLightNames{{
        {"diffuse light", "mirrored light"}, {"filtered diffuse light 1", "filtered mirrored light 1"}, {"filtered diffuse light 2", "filtered mirrored light 2"},
        {"mean diffuse light", "mean mirrored light"}, {"last mean diffuse light", "last mean mirrored light"}}};
    for (std::size_t i = 0; i < Images::kStages; ++i) {
        create(images.diffuse[i], kHalf, kLightNames[i][0], i == Images::kTraced ? paths : usesHistory);
        create(images.specular[i], kHalf, kLightNames[i][1], i == Images::kTraced ? paths : usesHistory);
    }
    const bool splitsGlass = !plan.frontPaths.empty();
    create(images.frontBefore, kUint, "last front surface", splitsGlass);
    for (RenderImage& image : images.frontLight) create(image, kHalf, "light of the front surface", splitsGlass);
    if (!paths) {
        images.shadows = {};
        images.shadowLights = 0;
    }
    create(images.signal[0], kHalf, "signal", !paths);
    create(images.signal[1], kHalf, "filtered signal 1", plan.keepsRaw);
    create(images.signal[2], kHalf, "filtered signal 2", plan.keepsRaw);
    create(images.color, kHalf, "colour");
    for (RenderBuffer& buffer : images.hazeCells) {
        const VkDeviceSize size = VkDeviceSize(plan.hazeCells.x) * plan.hazeCells.y * plan.hazeCells.z * sizeof(glm::uvec3);
        if (buffer.buffer.size() == size) continue;
        buffer.buffer = {};
        if (size > 0) buffer.buffer = gpu::Buffer(context_, {.size = size, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .memory = gpu::Memory::Device, .name = "haze grid"});
    }
    create(images.rawColor, kHalf, "unfiltered colour", plan.keepsRaw);
}

void Renderer::createImages() {
    if (output_.image.handle() == VK_NULL_HANDLE) {
        createImage(output_, extent_, VK_FORMAT_R8G8B8A8_UNORM, "output");
        context_.submitImmediate([&](VkCommandBuffer cmd) { // it may be shown before the first pipelines are ready
            const VkClearColorValue black{.float32 = {0.0f, 0.0f, 0.0f, 1.0f}};
            const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdClearColorImage(cmd, output_.image.handle(), VK_IMAGE_LAYOUT_GENERAL, &black, 1, &all);
            gpu::imageBarrier(cmd, output_.image.handle(), kClear, kFragmentRead);
        });
    }
    if (!isReady_) return;
    createImages(images_, plan_, extent_);
    createImage(history_[0], extent_, kHalf, "upscaler history 0");
    createImage(history_[1], extent_, kHalf, "upscaler history 1");
    createImage(still_, extent_, kFloat, "still picture");
    createImage(picture_, extent_, kHalf, "picture");
    createGlow(glowImages_, plan_, {extent_.width, extent_.height});
    const VkExtent2D half{(extent_.width + 1) / 2, (extent_.height + 1) / 2};
    createImage(blurImages_.half, half, kHalf, "half size", !plan_.blur.empty());
    createImage(blurImages_.reach, {(half.width + kBlurPart - 1) / kBlurPart, (half.height + kBlurPart - 1) / kBlurPart}, kHalf, "reach of blur", !plan_.blur.empty());
    createImage(blurImages_.blurred, half, kHalf, "blurred", !plan_.blur.empty());
}

void Renderer::createGlow(Glow& glow, const Plan& plan, glm::uvec2 size) {
    if (plan.glow.empty()) return glow.clear();
    if (!glow.empty()) return;
    do {
        size = (size + 1u) / 2u;
        createImage(glow.emplace_back(), {size.x, size.y}, kHalf, "glow");
    } while (std::max(size.x, size.y) > 8);
}

bool Renderer::makeRoomForShadows(Images& images, const Plan& plan, VkExtent2D extent) {
    if (!plan.followsPaths) return false; // the buffers go with the images when they are not needed
    const uint32_t lights = scene_.mainLamps() + 1;
    const auto isNeeded = [&](std::size_t stage) {
        if (stage == Images::kTraced) return true;
        return !(stage == Images::kFiltered || stage == Images::kFilteredToo ? plan.shadowFilter : plan.shadowHistory).empty();
    };
    bool isMissing = lights > images.shadowLights;
    for (std::size_t i = 0; i < Images::kStages; ++i) isMissing |= isNeeded(i) && images.shadows[i].buffer.handle() == VK_NULL_HANDLE;
    if (!isMissing) return false;
    context_.waitIdle();
    dropImages();
    images.shadowLights = std::max(images.shadowLights, lights);
    const VkDeviceSize size = VkDeviceSize(extent.width) * extent.height * images.shadowLights * sizeof(uint32_t);
    images.shadows = {}; // first, so that there is room
    for (std::size_t i = 0; i < Images::kStages; ++i)
        if (isNeeded(i)) images.shadows[i].buffer = gpu::Buffer(context_, {.size = size, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .memory = gpu::Memory::Device, .name = "shadows"});
    return true;
}

void Renderer::makeRoomForPhotons() {
    if (!plan_.photons.empty() && scene_.photonTargets() > 0) {
        const uint32_t cells = photonCellsFor(settings_.photons);
        photonsAreOld_ |= cells != scene_.photonCells() || scene_.photonsAreOthers();
        scene_.makeRoomForPhotons(cells, 2);
        // After a jump, nothing of it is where it was. While something goes on moving, a few frames hide the grain.
        const bool moves = scene_.photonsMoved(), moved = std::exchange(photonsMoved_, moves);
        photonFrames_ = photonsAreOld_ || (moves && !moved) ? 1 : std::min(photonFrames_ + 1, moves ? kPhotonFramesMoving : kPhotonFrames);
    } else {
        scene_.makeRoomForPhotons(0, 0);
        photonsAreOld_ = true;
    }
}

LightOptions Renderer::lightOptions(const RenderSettings& s, bool followsPaths, float seconds) const {
    LightOptions options{.mainLamps = s.mainLamps, .seconds = seconds};
    if (!followsPaths) {
        options.directLamps = s.maxLights;
        options.mainLamps = std::min(s.mainLamps, s.maxLights);
        return options;
    }
    options.choosesAtRandom = s.otherLights == OtherLights::Random;
    options.directLamps = options.choosesAtRandom ? 0 : s.maxLights - std::min(s.maxLights, s.mainLamps);
    options.usesGlow = s.glowLights;
    if (s.glassCaustics) options.photons = {s.photons, static_cast<float>(s.photonDistance)};
    options.causticSize = s.caustics && s.ripples && s.bending ? s.causticSize : 0;
    return options;
}

void Renderer::dropImages() {
    for (ComputePass* pass : passes()) pass->forgetSets();
}

void Renderer::setExtent(VkExtent2D extent) {
    if (extent.width == extent_.width && extent.height == extent_.height) return;
    context_.waitIdle();
    extent_ = extent;
    dropImages();
    images_ = {};
    history_ = {};
    still_ = {};
    picture_ = {};
    output_ = {};
    glowImages_.clear();
    blurImages_ = {};
    createImages();
    hasChanged_ = forgetHistory_ = true;
}

void Renderer::apply(const RenderSettings& settings) { wanted_ = settings; }

ResolutionScaler::Limits Renderer::scaleLimits() const {
    const auto part = [](uint32_t percent) { return static_cast<float>(percent) / 100.0f; };
    if (!settings_.automaticScale) return {.lowest = part(settings_.renderScale), .highest = part(settings_.renderScale)};
    const float fps = settings_.matchRefreshRate && refreshRate_ > 0.0f ? refreshRate_ : static_cast<float>(settings_.targetFps);
    return {.targetMs = 1000.0f / fps, .lowest = part(settings_.lowestScale), .highest = part(settings_.highestScale)};
}

void Renderer::addGpuTimes(std::span<const gpu::PassTime> passes, float refreshRate) {
    refreshRate_ = refreshRate;
    if (capture_) return addCaptureTimes(passes);
    const double ms = std::accumulate(passes.begin(), passes.end(), 0.0, [](double sum, const gpu::PassTime& pass) { return sum + pass.ms; });
    if (settings_.automaticScale) scaler_.add(ms, scales_[frameIndex_ % gpu::kFramesInFlight], scaleLimits());
}

void Renderer::restartSequence() {
    hasChanged_ = forgetHistory_ = photonsAreOld_ = true;
    sampleIndex_ = frameIndex_ = 0;
}

void Renderer::prepare(const SceneView& view) {
    if (capture_) return prepareCapture(view);
    prepareScene(view);
    if (!isReady_) return;
    forgetShadows_ |= makeRoomForShadows(images_, plan_, extent_);
    makeRoomForPhotons();
    const std::span<const Uuid> lamps = scene_.lamps().chosen();
    if (!std::ranges::equal(lamps, lastMainLamps_)) {
        lastMainLamps_.assign(lamps.begin(), lamps.end());
        forgetShadows_ = true; // each light has its own place there
    }
}

void Renderer::prepareScene(const SceneView& view) {
    const LightOptions lights = lightOptions(settings_, settings_.usesPaths(), view.seconds);
    hasChanged_ |= scene_.prepare(view, lights);
    causticsAreOld_ |= hasChanged_;
    effects_ = view.effects;
    // Like a lens that turns, not at once. By 1 / distance, because that is what blur depends on.
    const float focus = view.focus > 0.0f ? 1.0f / view.focus : 0.0f;
    nearFocus_ = hasFocus_ ? std::lerp(nearFocus_, focus, 1.0f - std::exp(-8.0f * std::max(view.seconds, 0.0f))) : focus;
    hasFocus_ = view.effects.blur > 0.0f;
    skyIsOld_ |= hasChanged_;

    const Plan plan = planFor(wanted_, wanted_.usesPaths());
    if (isReady_ && wanted_ == settings_ && plan == plan_) {
        isCompiling_ = false;
        return;
    }
    isCompiling_ = !request(plan);
    if (isCompiling_) return; // what there is stays in use
    if (!isReady_ || plan != plan_) {
        context_.waitIdle(); // images may go
        dropImages();
        plan_ = plan;
        isReady_ = true;
        createImages();
        forgetHistory_ = true;
    }
    settings_ = wanted_;
    hasChanged_ = causticsAreOld_ = skyIsOld_ = true;
    LightOptions wantedLights = lightOptions(settings_, settings_.usesPaths(), view.seconds);
    if (wantedLights != lights) {   // its lists were made for the old settings
        wantedLights.seconds = 0.0f;
        scene_.skip();
        scene_.prepare(view, wantedLights);
    }
}

gpu::Frame Renderer::frameFor(const SceneView& view, uint32_t frameSlot, const RenderSettings& s, bool followsPaths) const {
    gpu::Frame frame{};
    frame.camera = viewOf(view.camera, extent_);
    frame.previous = viewOf(forgetHistory_ ? view.camera : lastCamera_, extent_);
    frame.renderSize = renderSize_;
    frame.outputSize = {extent_.width, extent_.height};
    frame.previousSize = previousSize_;
    frame.pickSlot = frameSlot;
    frame.frameIndex = frameIndex_;
    frame.maxSteps = s.maxSteps;
    frame.maxTransparentSurfaces = s.maxTransparentSurfaces;
    frame.maxLights = followsPaths ? scene_.mainLamps() + scene_.directLamps() : s.maxLights;
    frame.shadows = static_cast<uint32_t>(s.shadows);
    frame.unseen = kLightCutoffs[std::size_t(s.lightCutoff)];
    // The temporal upscaler finds details that are smaller than a pixel of the render resolution, so images stay as sharp as
    // the picture can show them.
    const uint32_t lines = s.upscaler == Upscaler::Temporal ? extent_.height : renderSize_.y;
    frame.footprint = 2.0f * frame.camera.tanHalfFovY / (static_cast<float>(lines) * std::sqrt(static_cast<float>(s.samplesPerPixel)));
    frame.aoDistance = static_cast<float>(s.aoDistance);
    frame.aoStrength = s.aoStrength;
    frame.reflectionRoughness = s.reflectionRoughness;
    frame.sharpness = s.upscaler == Upscaler::Temporal || renderSize_ != frame.outputSize ? s.sharpness : 0.0f;
    frame.exposure = exposureFor(s);
    frame.glow = 0.3f * effects_.glow;
    frame.glowSize = std::lerp(0.4f, 0.85f, effects_.glowSize);
    frame.options = (s.colourImages ? gpu::kUseColourImages : 0u) | (s.bumpImages ? gpu::kUseBumps : 0u) | (s.roughnessImages ? gpu::kUseRoughness : 0u) | (s.glowImages ? gpu::kUseGlow : 0u) | (s.bending ? gpu::kBendLight : 0u) |
                    (s.frosting ? gpu::kFrostGlass : 0u) | (s.ripples ? gpu::kShowRipples : 0u) |
                    (s.glassWays == GlassWays::One ? gpu::kOneWay : 0u) | (s.haze && scene_.scene().cameraMedium == gpu::kNone ? gpu::kShowHaze : 0u);
    frame.focus = 1.0f / std::max(nearFocus_, 1e-4f);
    // The hole of a lens does not get larger for things that are far away, so then less gets blurred, as in photographs.
    if (s.backgroundBlur) frame.lensRadius = 0.1f * effects_.blur * frame.camera.tanHalfFovY * std::min(frame.focus, 100.0f);
    frame.hazeGrid = {hazeGridSize(s.hazeGrid), s.hazeFrames};
    frame.hazeFar = scene_.scene().hazeDensity > 0.0f ? std::clamp(3.912f / scene_.scene().hazeDensity, 200.0f, 1500.0f) : 400.0f;
    frame.pictureSize = renderSize_;
    frame.mainLamps = scene_.mainLamps();
    frame.directLamps = scene_.directLamps();
    frame.lightSamples = s.lightSamples;
    frame.bounces = s.bounces;
    frame.brightestDot = s.limitDots ? kBrightestDot : 1e20f;
    frame.restOfBounces = s.guessBounces ? kRestOfBounces : 0.0f;
    frame.causticSize = followsPaths && scene_.causticWaters() > 0 ? s.causticSize : 0;
    if (followsPaths && scene_.photonTargets() > 0 && scene_.photonCells() > 0) {
        frame.photonReach = scene_.photonReach();
        frame.photonTargets = scene_.photonTargets();
        frame.photonCells = scene_.photonCells();
        frame.photonFrames = photonFrames_;
    }
    frame.historyFrames = s.historyFrames;
    frame.extraPaths = s.historyFrames > 0 ? s.extraPaths : 0;
    return frame;
}

void Renderer::run(VkCommandBuffer cmd, ComputePass& pass, const Variant& variant, std::initializer_list<Use> uses, glm::uvec2 pixels) {
    const std::span<const Use> all(uses.begin(), uses.size());
    barriers_.before(cmd, all);
    pass.bind(cmd, variant, all);
    pass.setStep(cmd, step_);
    pass.dispatch(cmd, pixels);
}

void Renderer::recordPaths(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer, const Target& target) {
    auto& [i, plan, size, settings] = target;
    if (scene_.entryCount() > gpu::kLookAtAll) {
        constexpr uint32_t kSlots = gpu::kGridSize.x * gpu::kGridSize.y * gpu::kGridSize.z * gpu::kGridLights;
        gpu::memoryBarrier(cmd, {kComputeWrite.stage, VK_ACCESS_2_SHADER_STORAGE_READ_BIT}, kComputeWrite); // of the sample before
        run(cmd, grid_, plan.grid, {}, {512, kSlots / 512});
        gpu::memoryBarrier(cmd, kComputeWrite, {kComputeWrite.stage, VK_ACCESS_2_SHADER_STORAGE_READ_BIT});
        timer.endPass(cmd, frameSlot, grid_.name());
    }
    if (!plan.caustics.empty() && std::exchange(causticsAreOld_, false)) {
        const uint32_t points = 2 * settings.causticSize; // see caustics.comp
        const auto step = [&](uint32_t pass, glm::uvec2 area) {
            gpu::memoryBarrier(cmd, {kComputeWrite.stage, kComputeWrite.access | VK_ACCESS_2_SHADER_STORAGE_READ_BIT}, {kComputeWrite.stage, kComputeWrite.access | VK_ACCESS_2_SHADER_STORAGE_READ_BIT});
            step_.pass = pass;
            for (step_.groupIndex = 0; step_.groupIndex < 2 * scene_.causticWaters(); ++step_.groupIndex) run(cmd, caustics_, plan.caustics, {}, area);
        };
        step(0, {settings.causticSize, settings.causticSize * gpu::kCausticMaps});
        step(1, {points, points});
        gpu::memoryBarrier(cmd, kComputeWrite, {kComputeWrite.stage, VK_ACCESS_2_SHADER_STORAGE_READ_BIT});
        step_.pass = step_.groupIndex = 0;
        timer.endPass(cmd, frameSlot, caustics_.name());
    }
    // In a captured picture, the squares get smaller, so that the pattern gets sharp, but slower than the grain goes away.
    step_.photonSquares = capture_ ? static_cast<uint32_t>(8.0f * std::min(std::pow(1.0f + 0.25f * float(step_.sampleIndex), 0.25f), 6.0f)) : scene_.photonSquares();
    // Its pieces share the photons of a sample.
    const bool hasPhotons = capture_ && std::exchange(photonSample_, step_.sampleIndex) == step_.sampleIndex;
    if (!plan.photons.empty() && scene_.photonTargets() > 0 && !hasPhotons) {
        const bool keeps = !capture_ && !std::exchange(photonsAreOld_, false);
        usesSecondPhotons_ = !capture_ && !usesSecondPhotons_;
        const auto step = [&](uint32_t pass, uint32_t count) {
            constexpr gpu::Access kChange{kComputeWrite.stage, kComputeWrite.access | VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
            gpu::memoryBarrier(cmd, kChange, kChange);
            step_.pass = pass; // see photons.comp
            step_.groupIndex = count;
            run(cmd, photons_, plan.photons, {}, {gpu::kPhotonsPerRow, (count + gpu::kPhotonsPerRow - 1) / gpu::kPhotonsPerRow});
        };
        step_.flags |= usesSecondPhotons_ ? gpu::kSecondPhotons : 0u;
        step(0, scene_.photonCells());
        if (keeps) step(1, scene_.photonCells());
        step(2, scene_.photons());
        step(3, scene_.photonCells());
        gpu::memoryBarrier(cmd, kComputeWrite, {kComputeWrite.stage, VK_ACCESS_2_SHADER_STORAGE_READ_BIT});
        step_.pass = step_.groupIndex = 0;
        timer.endPass(cmd, frameSlot, photons_.name());
    }
    run(cmd, shadows_, plan.shadows, {{i.throughput, As::Read}, {i.position, As::Read}, {i.surface, As::Read}, {i.shadows[Images::kTraced], As::BufferWrite}}, size);
    timer.endPass(cmd, frameSlot, shadows_.name());
    if (!plan.reuse.empty()) {
        run(cmd, reuse_, plan.reuse, {{i.surface, As::Read}, {i.motion, As::Read}, {i.surfaceBefore, As::Read}, {i.diffuse[Images::kMeanBefore], As::Read},
                                       {i.lengthBefore, As::Read}, {i.diffuse[Images::kFiltered], As::Write}, {i.lengthMoved, As::Write}}, size);
        timer.endPass(cmd, frameSlot, reuse_.name());
    }
    run(cmd, paths_, plan.paths, {{i.throughput, As::Read}, {i.position, As::Read}, {i.surface, As::Read}, {i.diffuse[Images::kTraced], As::Write},
                                   {i.specular[Images::kTraced], As::Write}, {i.lengthMoved, As::Read}, {i.front, As::Read}}, size);
    timer.endPass(cmd, frameSlot, paths_.name());
    const bool splitsGlass = !plan.frontPaths.empty();
    if (splitsGlass) { // it writes one image only, but has room for two
        run(cmd, frontPaths_, plan.frontPaths, {{i.throughput, As::Read}, {i.position, As::Read}, {i.surface, As::Read}, {i.frontLight[Images::kTraced], As::Write},
                                                {i.frontLight[Images::kFiltered], As::Write}, {i.lengthMoved, As::Read}, {i.front, As::Read}}, size);
        timer.endPass(cmd, frameSlot, frontPaths_.name());
    }

    std::size_t light = Images::kTraced, shadow = Images::kTraced;
    if (!plan.history.empty()) {
        run(cmd, lightHistory_, plan.history,
            {{i.position, As::Read}, {i.surface, As::Read}, {i.motion, As::Read}, {i.surfaceBefore, As::Read}, {i.diffuse[light], As::Read}, {i.specular[light], As::Read},
             {i.diffuse[Images::kFiltered], As::Read}, {i.lengthMoved, As::Read}, {i.specular[Images::kMeanBefore], As::Read}, {i.lengthBefore, As::Read},
             {i.diffuse[Images::kMean], As::Write}, {i.specular[Images::kMean], As::Write}, {i.length, As::Write}}, size);
        timer.endPass(cmd, frameSlot, lightHistory_.name());
        light = Images::kMean;
    }
    std::size_t front = Images::kTraced;
    if (splitsGlass) {
        run(cmd, frontHistory_, plan.frontHistory, {{i.front, As::Read}, {i.frontBefore, As::Read}, {i.frontLight[front], As::Read},
                                                    {i.frontLight[Images::kMeanBefore], As::Read}, {i.frontLight[Images::kMean], As::Write}}, size);
        timer.endPass(cmd, frameSlot, frontHistory_.name());
        front = Images::kMean;
    }
    const auto other = [](std::size_t stage) { return stage == Images::kFiltered ? Images::kFilteredToo : Images::kFiltered; };
    if (!plan.lightFilter.empty()) {
        for (step_.pass = 0; step_.pass < settings.filterStrength; ++step_.pass) {
            const std::size_t next = other(light);
            run(cmd, lightFilter_, plan.lightFilter, {{i.surface, As::Read}, {i.length, As::Read}, {i.diffuse[light], As::Read}, {i.specular[light], As::Read},
                                                       {i.diffuse[next], As::Write}, {i.specular[next], As::Write}}, size);
            light = next;
        }
        timer.endPass(cmd, frameSlot, lightFilter_.name());
    }
    if (splitsGlass) {
        for (step_.pass = 0; step_.pass < settings.filterStrength; ++step_.pass) {
            const std::size_t next = other(front);
            run(cmd, frontFilter_, plan.frontFilter, {{i.front, As::Read}, {i.frontLight[front], As::Read}, {i.frontLight[next], As::Write}}, size);
            front = next;
        }
        timer.endPass(cmd, frameSlot, frontFilter_.name());
    }
    if (!plan.shadowHistory.empty()) {
        run(cmd, shadowHistory_, plan.shadowHistory, {{i.surface, As::Read}, {i.motion, As::Read}, {i.surfaceBefore, As::Read}, {i.shadows[shadow], As::BufferRead},
                                                       {i.shadows[Images::kMeanBefore], As::BufferRead}, {i.shadows[Images::kMean], As::BufferWrite}}, size);
        shadow = Images::kMean;
    }
    if (!plan.shadowFilter.empty()) {
        for (step_.pass = 0; step_.pass < std::min(settings.filterStrength, kShadowPasses); ++step_.pass) {
            const std::size_t next = other(shadow);
            run(cmd, shadowFilter_, plan.shadowFilter, {{i.surface, As::Read}, {i.shadows[shadow], As::BufferRead}, {i.shadows[next], As::BufferWrite}}, size);
            shadow = next;
        }
    }
    if (shadow != Images::kTraced) timer.endPass(cmd, frameSlot, shadowFilter_.name());

    RenderImage& raw = plan.keepsRaw ? i.rawColor : i.color;
    RenderImage& frontLight = splitsGlass ? i.frontLight[front] : i.radiance; // an image has to be there in any case
    RenderImage& rawFrontLight = splitsGlass ? i.frontLight[Images::kTraced] : i.radiance;
    run(cmd, resolve_, plan.resolve, {{i.radiance, As::Read}, {i.throughput, As::Read}, {i.position, As::Read}, {i.surface, As::Read}, {i.diffuse[light], As::Read},
                                       {i.specular[light], As::Read}, {i.shadows[shadow], As::BufferRead}, {i.diffuse[Images::kTraced], As::Read},
                                       {i.specular[Images::kTraced], As::Read}, {i.shadows[Images::kTraced], As::BufferRead}, {i.color, As::Write}, {raw, As::Write},
                                       {i.front, As::Read}, {frontLight, As::Read}, {rawFrontLight, As::Read}}, size);
    timer.endPass(cmd, frameSlot, resolve_.name());
}

void Renderer::recordFast(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer, const Target& target) {
    auto& [i, plan, size, settings] = target;
    run(cmd, light_, plan.light, {{i.radiance, As::ReadWrite}, {i.ambient, As::Read}, {i.throughput, As::Read}, {i.position, As::Read},
                                   {i.surface, As::Read}, {i.front, As::Read}, {i.signal[0], As::Write}}, size);
    timer.endPass(cmd, frameSlot, light_.name());
    if (plan.hasReflections) {
        run(cmd, reflect_, plan.reflect, {{i.radiance, As::ReadWrite}, {i.throughput, As::Read}, {i.position, As::Read}, {i.surface, As::Read}, {i.front, As::Read}}, size);
        timer.endPass(cmd, frameSlot, reflect_.name());
    }
    std::size_t signal = 0;
    if (plan.keepsRaw) {
        for (uint32_t pass = 0; pass < settings.filterStrength; ++pass) {
            const std::size_t other = pass % 2 + 1;
            step_.pass = pass;
            run(cmd, filter_, plan.filter, {{i.signal[signal], As::Read}, {i.signal[other], As::Write}, {i.surface, As::Read}, {i.front, As::Read}}, size);
            signal = other;
        }
        timer.endPass(cmd, frameSlot, filter_.name());
    }
    RenderImage& raw = plan.keepsRaw ? i.rawColor : i.color;
    run(cmd, combine_, plan.combine, {{i.radiance, As::Read}, {i.ambient, As::Read}, {i.surface, As::Read}, {i.signal[signal], As::Read}, {i.signal[0], As::Read},
                                       {i.color, As::Write}, {raw, As::Write}}, size);
    timer.endPass(cmd, frameSlot, combine_.name());
}

void Renderer::recordScene(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer, const Target& target) {
    recordSky(cmd, frameSlot, timer, target.plan);
    Images& i = target.images;
    run(cmd, primary_, target.plan.primary, {{i.radiance, As::Write}, {i.ambient, As::Write}, {i.throughput, As::Write}, {i.position, As::Write},
                                             {i.surface, As::Write}, {i.front, As::Write}, {i.motion, As::Write}}, target.size);
    timer.endPass(cmd, frameSlot, primary_.name());
    if (target.plan.followsPaths) recordPaths(cmd, frameSlot, timer, target);
    else recordFast(cmd, frameSlot, timer, target);
    if (!target.plan.haze.empty()) recordHaze(cmd, frameSlot, timer, target);

    // What is now becomes what was before.
    if (i.surfaceBefore.image.handle() != VK_NULL_HANDLE) std::swap(i.surface, i.surfaceBefore);
    if (i.frontBefore.image.handle() != VK_NULL_HANDLE) std::swap(i.front, i.frontBefore);
    std::swap(i.frontLight[Images::kMean], i.frontLight[Images::kMeanBefore]);
    std::swap(i.length, i.lengthBefore);
    std::swap(i.diffuse[Images::kMean], i.diffuse[Images::kMeanBefore]);
    std::swap(i.specular[Images::kMean], i.specular[Images::kMeanBefore]);
    std::swap(i.shadows[Images::kMean], i.shadows[Images::kMeanBefore]);
}

void Renderer::recordSky(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer, const Plan& plan) {
    if (plan.sky.empty() || !std::exchange(skyIsOld_, false)) return;
    const auto step = [&](uint32_t pass, glm::uvec2 area) {
        gpu::memoryBarrier(cmd, {kComputeWrite.stage, kComputeWrite.access | VK_ACCESS_2_SHADER_STORAGE_READ_BIT}, {kComputeWrite.stage, kComputeWrite.access | VK_ACCESS_2_SHADER_STORAGE_READ_BIT});
        step_.pass = pass;
        run(cmd, sky_, plan.sky, {}, area);
    };
    const gpu::Scene& scene = scene_.scene();
    if (scene.skyKind == uint32_t(SkyKind::Realistic)) {
        if (skyIsFor_.y != scene.dust) {
            step(0, gpu::kLostSize);
            step(1, gpu::kSpreadSize);
        }
        if (skyIsFor_ != glm::vec2(scene.towardsSun.y, scene.dust)) step(2, gpu::kSkySize);
        skyIsFor_ = {scene.towardsSun.y, scene.dust};
    }
    step(3, {6, 1});
    gpu::memoryBarrier(cmd, kComputeWrite, {kComputeWrite.stage, VK_ACCESS_2_SHADER_STORAGE_READ_BIT});
    step_.pass = 0;
    timer.endPass(cmd, frameSlot, sky_.name());
}

void Renderer::recordHaze(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer, const Target& target) {
    auto& [i, plan, size, settings] = target;
    if (!plan.hazeGrid.empty()) {
        std::swap(i.hazeCells[0], i.hazeCells[1]);
        run(cmd, hazeGrid_, plan.hazeGrid, {{i.position, As::Read}, {i.hazeCells[1], As::BufferRead}, {i.hazeCells[0], As::BufferWrite}}, {plan.hazeCells.x, plan.hazeCells.y * plan.hazeCells.z});
        timer.endPass(cmd, frameSlot, hazeGrid_.name());
    }
    RenderImage& raw = plan.keepsRaw ? i.rawColor : i.color;
    run(cmd, haze_, plan.haze, {{i.position, As::Read}, {i.surface, As::Read}, {i.front, As::Read}, {i.color, As::ReadWrite}, {raw, As::ReadWrite}, {i.hazeCells[0], As::BufferRead}}, size);
    timer.endPass(cmd, frameSlot, haze_.name());
}

void Renderer::recordSample(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer) {
    Images& i = images_;
    const glm::uvec2 output(extent_.width, extent_.height);
    recordScene(cmd, frameSlot, timer, {images_, plan_, renderSize_, settings_});
    RenderImage& raw = plan_.keepsRaw ? i.rawColor : i.color;
    RenderImage& before = history_[historyIndex_];
    historyIndex_ ^= 1u;
    run(cmd, upscale_, plan_.upscale, {{i.color, As::Read}, {raw, As::Read}, {i.motion, As::Read}, {before, As::Sampled}, {history_[historyIndex_], As::Write},
                                       {still_, As::ReadWrite}, {picture_, As::Write}}, output);
    timer.endPass(cmd, frameSlot, upscale_.name());
}

float Renderer::exposureFor(const RenderSettings& s) const {
    if (!effects_.automaticExposure) return effects_.exposure;
    return effects_.exposure * (s.automaticExposure ? exposure_.value() : s.fixedExposure);
}

void Renderer::recordBlur(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer) {
    const gpu::Step before = step_;
    const glm::vec2 whole(extent_.width, extent_.height), half = glm::ceil(whole / 2.0f), parts = glm::ceil(half / float(kBlurPart));
    Blur& b = blurImages_;
    RenderImage& motion = images_.motion;
    const auto part = [&](uint32_t number, RenderImage& from, glm::vec2 fromSize, RenderImage& reach, RenderImage& to, glm::vec2 toSize) {
        step_.values = {fromSize, toSize};
        run(cmd, blur_, blurPart(plan_.blur, number), {{from, As::Sampled}, {motion, As::Read}, {reach, As::Sampled}, {to, As::ReadWrite}}, glm::uvec2(toSize));
    };
    part(0, picture_, whole, picture_, b.half, half);
    part(1, b.half, half, b.half, b.reach, parts);
    part(2, b.half, half, b.reach, b.blurred, half);
    part(3, b.blurred, half, b.blurred, picture_, whole);
    step_ = before;
    timer.endPass(cmd, frameSlot, blur_.name());
}

void Renderer::recordMeter(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer) {
    run(cmd, meter_, plan_.meter, {{picture_, As::Sampled}, {measured_[frameSlot], As::BufferWrite}}, gpu::kMeterSize);
    gpu::memoryBarrier(cmd, kComputeWrite, kHostRead);
    isMeasured_[frameSlot] = true;
    timer.endPass(cmd, frameSlot, meter_.name());
}

void Renderer::recordGlow(VkCommandBuffer cmd, const Variant& down, RenderImage& picture, glm::uvec2 size, Glow& glow) {
    const Variant up = backUp(down);
    const gpu::Step before = step_;
    std::vector<glm::uvec2> sizes{size};
    RenderImage* from = &picture;
    for (RenderImage& to : glow) {
        sizes.push_back((sizes.back() + 1u) / 2u);
        step_.pass = from == &picture ? 1 : 0;
        step_.values = {sizes[sizes.size() - 2], sizes.back()};
        run(cmd, glow_, down, {{*from, As::Sampled}, {to, As::Write}}, sizes.back());
        from = &to;
    }
    step_.pass = 0;
    for (std::size_t i = glow.size() - 1; i-- > 0;) {
        step_.values = {sizes[i + 2], sizes[i + 1]};
        run(cmd, glow_, up, {{glow[i + 1], As::Sampled}, {glow[i], As::ReadWrite}}, sizes[i + 1]);
    }
    step_ = before;
}

// Its passes have written most images, and the interface may still read the picture.
void Renderer::waitForLastFrame(VkCommandBuffer cmd) {
    gpu::memoryBarrier(cmd, {kFragmentRead.stage | kComputeWrite.stage, kFragmentRead.access | kComputeWrite.access},
                       {kComputeWrite.stage, kComputeWrite.access | VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
}

void Renderer::record(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view, gpu::GpuTimer& timer,
                      std::optional<PickRequest> pick) {
    scene_.record(cmd, frameSlot);
    timer.endPass(cmd, frameSlot, "upload");
    if (capture_) return recordCapture(cmd, frameSlot, view, timer);
    if (!isReady_) return;

    if (std::exchange(isMeasured_[frameSlot], false)) {
        const gpu::Buffer& buffer = measured_[frameSlot].buffer;
        buffer.invalidate();
        exposure_.add({reinterpret_cast<const float*>(buffer.mapped()), std::size_t(gpu::kMeterSize.x) * gpu::kMeterSize.y}, effects_, view.seconds);
    }
    if (view.camera != lastCamera_ || hasChanged_) stillSamples_ = 0;
    const float scale = scaler_.scale(scaleLimits());
    scales_[frameIndex_ % gpu::kFramesInFlight] = scale;
    const glm::uvec2 output(extent_.width, extent_.height);
    renderSize_ = glm::clamp(glm::uvec2(glm::round(glm::vec2(output) * scale)), glm::uvec2(1), output);
    if (previousSize_.x == 0) previousSize_ = renderSize_;
    gpu::Frame frame = frameFor(view, frameSlot, settings_, plan_.followsPaths);
    const bool isPicking = pick && pick->pixel.x < extent_.width && pick->pixel.y < extent_.height;
    if (isPicking) frame.cursor = pick->pixel;
    scene_.setFrame(frameSlot, frame);
    // All passes have the same layout of set 0, so it stays bound while they change.
    scene_.bind(cmd, primary_.layout(), frameSlot);
    waitForLastFrame(cmd);

    if (isPicking) {
        scene_.askFor(frameSlot, *pick);
        run(cmd, pick_, plan_.pick, {}, glm::uvec2(1));
        gpu::memoryBarrier(cmd, kComputeWrite, kHostRead);
        timer.endPass(cmd, frameSlot, pick_.name());
    }
    const bool isTemporal = settings_.upscaler == Upscaler::Temporal;
    for (uint32_t i = 0; i < settings_.samplesPerPixel; ++i) {
        ++stillSamples_;
        step_ = {};
        step_.sampleIndex = sampleIndex_++;
        step_.stillSamples = stillSamples_;
        // The simple upscaler takes the first picture as it is, so it must not look at another place in each frame.
        step_.jitter = isTemporal ? jitterOf(step_.sampleIndex) : jitterOf(stillSamples_ - 1);
        step_.flags = (i == 0 ? gpu::kFirstSample : 0u) | (forgetHistory_ ? gpu::kForgetHistory : 0u) | (stillSamples_ > 1 ? gpu::kStill : 0u) |
                      (forgetShadows_ ? gpu::kForgetShadows : 0u);
        step_.values = {lastJitter_, lastSize_};
        recordSample(cmd, frameSlot, timer);
        forgetHistory_ = forgetShadows_ = false;
        lastJitter_ = step_.jitter;
        lastSize_ = renderSize_;
    }
    if (!plan_.blur.empty()) recordBlur(cmd, frameSlot, timer);
    if (!plan_.meter.empty()) recordMeter(cmd, frameSlot, timer);
    if (!plan_.glow.empty()) {
        recordGlow(cmd, plan_.glow, picture_, output, glowImages_);
        timer.endPass(cmd, frameSlot, glow_.name());
    }
    run(cmd, finish_, plan_.finish, {{picture_, As::Read}, {output_, As::Write}, {plan_.glow.empty() ? picture_ : glowImages_.front(), As::Sampled}}, output);
    gpu::imageBarrier(cmd, output_.image.handle(), kComputeWrite, kFragmentRead);
    timer.endPass(cmd, frameSlot, finish_.name());

    lastCamera_ = view.camera;
    previousSize_ = renderSize_;
    hasChanged_ = false;
    ++frameIndex_;
}

bool Renderer::reloadShaderIfChanged() {
    const auto now = std::chrono::steady_clock::now();
    if (now < nextShaderCheck_) return false;
    nextShaderCheck_ = now + std::chrono::milliseconds(300);
    bool reloaded = false;
    for (ComputePass* pass : passes()) reloaded |= pass->reloadIfChanged();
    hasChanged_ |= reloaded;
    return reloaded;
}

} // namespace vx::render
