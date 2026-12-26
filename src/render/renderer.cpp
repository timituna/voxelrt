#include "render/renderer.h"

#include "core/log.h"
#include "gpu/barrier.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vx::render {
namespace {

constexpr gpu::Access kFragmentRead{VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
constexpr gpu::Access kComputeWrite{VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
constexpr gpu::Access kHostRead{VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT};
constexpr gpu::Access kClear{VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};

// Light that would add less than this to a pixel is not looked for. The tone mapping shows everything below 1.8e-4 as black.
constexpr float kLightCutoffs[] = {2e-5f, 1e-3f, 4e-3f};
// Light that has bounced is cut off there. White paper in the sun is about 1.
constexpr float kBrightestDot = 16.0f;
// What the bounces that are not traced add is taken to be this part of the light of the last one, times its colour, and so on.
constexpr float kRestOfBounces = 0.6f;

// Where inside its pixel the sample number n is, from -0.5 to 0.5: Roberts' R2 sequence, which fills the square evenly at
// every length. The first one is in the middle.
glm::vec2 jitterOf(uint32_t n) {
    const glm::dvec2 step(0.75487766624669276, 0.56984029099805327);
    return glm::vec2(glm::fract(glm::dvec2(0.5) + step * double(n % (1u << 20))) - 0.5);
}

gpu::View viewOf(const CameraView& camera, VkExtent2D extent) {
    gpu::View view{};
    view.position = camera.position;
    view.right = camera.right;
    view.up = camera.up;
    view.forward = camera.forward;
    view.tanHalfFovY = std::tan(camera.fovY * 0.5f);
    view.aspect = static_cast<float>(extent.width) / static_cast<float>(extent.height);
    view.maxDistance = camera.maxDistance;
    return view;
}

} // namespace

Renderer::Renderer(gpu::Context& context, const RendererDesc& desc)
    : context_(context), scene_(context, desc.decodeImage), extent_(desc.extent), compileInBackground_(desc.compileInBackground),
      settings_(desc.settings), wanted_(desc.settings),
      pick_(context, scene_.setLayout(), desc.shaderDir, "pick", {}, true),
      primary_(context, scene_.setLayout(), desc.shaderDir, "first surfaces",
               {As::Write, As::Write, As::Write, As::Write, As::Write, As::Write, As::Write}, true, desc.debugPrintf ? "primary.printf" : "primary"),
      light_(context, scene_.setLayout(), desc.shaderDir, "light",
             {As::ReadWrite, As::Read, As::Read, As::Read, As::Read, As::Read, As::Write}, true),
      reflect_(context, scene_.setLayout(), desc.shaderDir, "reflections", {As::ReadWrite, As::Read, As::Read, As::Read, As::Read}, true, "reflect"),
      filter_(context, scene_.setLayout(), desc.shaderDir, "filter", {As::Read, As::Write, As::Read, As::Read}, false),
      combine_(context, scene_.setLayout(), desc.shaderDir, "combine",
               {As::Read, As::Read, As::Read, As::Read, As::Read, As::Write, As::Write}, false),
      grid_(context, scene_.setLayout(), desc.shaderDir, "light grid", {}, false, "light_grid"),
      shadows_(context, scene_.setLayout(), desc.shaderDir, "shadows", {As::Read, As::Read, As::Read, As::BufferWrite}, true),
      paths_(context, scene_.setLayout(), desc.shaderDir, "paths", {As::Read, As::Read, As::Read, As::Write, As::Write, As::Read}, true),
      resolve_(context, scene_.setLayout(), desc.shaderDir, "resolve",
               {As::Read, As::Read, As::Read, As::Read, As::Read, As::Read, As::BufferRead, As::Read, As::Read, As::BufferRead, As::Write, As::Write}, true),
      upscale_(context, scene_.setLayout(), desc.shaderDir, "upscaler",
               {As::Read, As::Read, As::Read, As::Sampled, As::Write, As::ReadWrite, As::Write}, false, "upscale"),
      finish_(context, scene_.setLayout(), desc.shaderDir, "finish", {As::Read, As::Write}, false) {
    createImages();
}

Renderer::~Renderer() = default;

Renderer::Plan Renderer::planFor(const RenderSettings& s) const {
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
    plan.followsPaths = s.usesPaths();
    plan.pick = with({Transparency, Water});
    plan.primary = with({Transparency, Water, Particles, Reflections, BlurryReflections, SurfaceShadows}, {plan.followsPaths});
    if (plan.followsPaths) {
        plan.grid = with({});
        plan.shadows = with({Transparency, Water, Particles});
        plan.paths = with({Transparency, Water, Particles, Reflections, BlurryReflections}, {s.bounces > 0, s.ambientOcclusion});
        plan.resolve = with({Particles}, {plan.hasFilter});
        plan.upscale = with({}, {s.upscaler == Upscaler::Temporal, plan.hasFilter});
        plan.finish = with({});
        return plan;
    }
    plan.hasReflections = reflections;
    plan.hasFilter = s.filterLight && s.ambientOcclusion;
    plan.light = with({Transparency, Water, Particles}, {s.ambientOcclusion});
    if (reflections) plan.reflect = with({Transparency, Water, Particles, Reflections, BlurryReflections});
    if (plan.hasFilter) plan.filter = with({});
    plan.combine = with({}, {plan.hasFilter});
    plan.upscale = with({}, {s.upscaler == Upscaler::Temporal, plan.hasFilter});
    plan.finish = with({});
    return plan;
}

std::vector<ComputePass*> Renderer::passes() {
    return {&pick_, &primary_, &light_, &reflect_, &filter_, &combine_, &grid_, &shadows_, &paths_, &resolve_, &upscale_, &finish_};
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
        ask(shadows_, plan.shadows);
        ask(paths_, plan.paths);
        ask(resolve_, plan.resolve);
        ask(upscale_, plan.upscale);
        ask(finish_, plan.finish);
        if (isReady || compileInBackground_) return isReady;
        for (ComputePass* pass : passes()) pass->finishCompiling();
    }
    return isReady;
}

void Renderer::createImages() {
    const auto create = [&](RenderImage& image, VkFormat format, const char* name, bool isNeeded = true) {
        if (isNeeded == (image.image.handle() != VK_NULL_HANDLE)) return;
        if (!isNeeded) {
            image = {};
            return;
        }
        VkImageUsageFlags usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        if (&image == &output_) usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        image.image = gpu::Image(context_, {.extent = {extent_.width, extent_.height, 1}, .format = format, .usage = usage, .name = name});
    };
    constexpr VkFormat kHalf = VK_FORMAT_R16G16B16A16_SFLOAT, kFloat = VK_FORMAT_R32G32B32A32_SFLOAT, kUint = VK_FORMAT_R32G32B32A32_UINT;
    if (output_.image.handle() == VK_NULL_HANDLE) {
        create(output_, VK_FORMAT_R8G8B8A8_UNORM, "output");
        context_.submitImmediate([&](VkCommandBuffer cmd) { // it may be shown before the first pipelines are ready
            const VkClearColorValue black{.float32 = {0.0f, 0.0f, 0.0f, 1.0f}};
            const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdClearColorImage(cmd, output_.image.handle(), VK_IMAGE_LAYOUT_GENERAL, &black, 1, &all);
            gpu::imageBarrier(cmd, output_.image.handle(), kClear, kFragmentRead);
        });
    }
    if (!isReady_) return;
    create(images_.radiance, kHalf, "radiance");
    create(images_.ambient, kHalf, "ambient light");
    create(images_.throughput, kHalf, "throughput");
    create(images_.position, kFloat, "position");
    create(images_.surface, kUint, "surface");
    create(images_.front, kUint, "front surface");
    create(images_.motion, kHalf, "motion");
    const bool paths = plan_.followsPaths;
    create(images_.diffuse[0], kHalf, "diffuse light", paths);
    create(images_.specular[0], kHalf, "mirrored light", paths);
    create(images_.length, kHalf, "history length", paths);
    if (!paths) {
        images_.shadows = {};
        shadowLights_ = 0;
    }
    create(images_.signal[0], kHalf, "signal", !paths);
    create(images_.signal[1], kHalf, "filtered signal 1", plan_.hasFilter);
    create(images_.signal[2], kHalf, "filtered signal 2", plan_.hasFilter);
    create(images_.color, kHalf, "colour");
    create(images_.rawColor, kHalf, "unfiltered colour", plan_.hasFilter);
    create(history_[0], kHalf, "upscaler history 0");
    create(history_[1], kHalf, "upscaler history 1");
    create(still_, kFloat, "still picture");
    create(picture_, kHalf, "picture");
}

void Renderer::makeRoomForShadows() {
    if (!isReady_ || !plan_.followsPaths) return; // the buffer goes with the images when it is not needed
    const uint32_t lights = scene_.mainLamps() + 1;
    if (lights <= shadowLights_) return;
    context_.waitIdle();
    dropImages();
    shadowLights_ = lights;
    const VkDeviceSize size = VkDeviceSize(extent_.width) * extent_.height * lights * sizeof(uint32_t);
    images_.shadows[0].buffer = {};
    images_.shadows[0].buffer = gpu::Buffer(context_, {.size = size, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .memory = gpu::Memory::Device, .name = "shadows"});
}

LightOptions Renderer::lightOptions(const SceneView& view) const {
    const RenderSettings& s = settings_;
    LightOptions options{.mainLamps = s.mainLamps, .seconds = view.seconds};
    if (!s.usesPaths()) {
        options.directLamps = s.maxLights;
        options.mainLamps = std::min(s.mainLamps, s.maxLights);
        return options;
    }
    options.choosesAtRandom = s.otherLights == OtherLights::Random;
    options.directLamps = options.choosesAtRandom ? 0 : s.maxLights - std::min(s.maxLights, s.mainLamps);
    options.usesGlow = s.glowLights;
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
    shadowLights_ = 0;
    history_ = {};
    still_ = {};
    picture_ = {};
    output_ = {};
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

void Renderer::addGpuTime(double ms, float refreshRate) {
    refreshRate_ = refreshRate;
    if (settings_.automaticScale) scaler_.add(ms, scales_[frameIndex_ % gpu::kFramesInFlight], scaleLimits());
}

void Renderer::restartSequence() {
    hasChanged_ = forgetHistory_ = true;
    sampleIndex_ = frameIndex_ = 0;
}

void Renderer::prepare(const SceneView& view) {
    prepareScene(view);
    makeRoomForShadows();
}

void Renderer::prepareScene(const SceneView& view) {
    LightOptions lights = lightOptions(view);
    hasChanged_ |= scene_.prepare(view, lights);

    const Plan plan = planFor(wanted_);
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
    hasChanged_ = true;
    LightOptions wantedLights = lightOptions(view);
    if (wantedLights != lights) {   // its lists were made for the old settings
        wantedLights.seconds = 0.0f;
        scene_.skip();
        scene_.prepare(view, wantedLights);
    }
}

gpu::Frame Renderer::frameFor(const SceneView& view, uint32_t frameSlot) const {
    gpu::Frame frame{};
    frame.camera = viewOf(view.camera, extent_);
    frame.previous = viewOf(forgetHistory_ ? view.camera : lastCamera_, extent_);
    frame.renderSize = renderSize_;
    frame.outputSize = {extent_.width, extent_.height};
    frame.previousSize = previousSize_;
    frame.pickSlot = frameSlot;
    frame.frameIndex = frameIndex_;
    frame.maxSteps = settings_.maxSteps;
    frame.maxTransparentSurfaces = settings_.maxTransparentSurfaces;
    frame.maxLights = settings_.usesPaths() ? scene_.mainLamps() + scene_.directLamps() : settings_.maxLights;
    frame.shadows = static_cast<uint32_t>(settings_.shadows);
    frame.unseen = kLightCutoffs[std::size_t(settings_.lightCutoff)];
    // The temporal upscaler finds details that are smaller than a pixel of the render resolution, so images stay as sharp as
    // the picture can show them.
    const uint32_t lines = settings_.upscaler == Upscaler::Temporal ? extent_.height : renderSize_.y;
    frame.footprint = 2.0f * frame.camera.tanHalfFovY / (static_cast<float>(lines) * std::sqrt(static_cast<float>(settings_.samplesPerPixel)));
    frame.aoDistance = static_cast<float>(settings_.aoDistance);
    frame.aoStrength = settings_.aoStrength;
    frame.reflectionRoughness = settings_.reflectionRoughness;
    frame.sharpness = settings_.upscaler == Upscaler::Temporal || renderSize_ != frame.outputSize ? settings_.sharpness : 0.0f;
    frame.exposure = 1.0f;
    frame.options = (settings_.colourImages ? gpu::kUseColourImages : 0u) | (settings_.bending ? gpu::kBendLight : 0u) |
                    (settings_.frosting ? gpu::kFrostGlass : 0u) | (settings_.ripples ? gpu::kShowRipples : 0u);
    frame.pictureSize = renderSize_;
    frame.mainLamps = scene_.mainLamps();
    frame.directLamps = scene_.directLamps();
    frame.lightSamples = settings_.lightSamples;
    frame.bounces = settings_.bounces;
    frame.brightestDot = settings_.limitDots ? kBrightestDot : 1e20f;
    frame.restOfBounces = kRestOfBounces;
    frame.historyFrames = settings_.historyFrames;
    frame.extraPaths = settings_.historyFrames > 0 ? settings_.extraPaths : 0;
    return frame;
}

void Renderer::run(VkCommandBuffer cmd, ComputePass& pass, const Variant& variant, std::initializer_list<Use> uses, glm::uvec2 pixels) {
    const std::span<const Use> all(uses.begin(), uses.size());
    barriers_.before(cmd, all);
    pass.bind(cmd, variant, all);
    pass.setStep(cmd, step_);
    pass.dispatch(cmd, pixels);
}

void Renderer::recordPaths(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer) {
    Images& i = images_;
    if (scene_.entryCount() > gpu::kLookAtAll) {
        constexpr uint32_t kSlots = gpu::kGridSize.x * gpu::kGridSize.y * gpu::kGridSize.z * gpu::kGridLights;
        gpu::memoryBarrier(cmd, {kComputeWrite.stage, VK_ACCESS_2_SHADER_STORAGE_READ_BIT}, kComputeWrite); // of the sample before
        run(cmd, grid_, plan_.grid, {}, {512, kSlots / 512});
        gpu::memoryBarrier(cmd, kComputeWrite, {kComputeWrite.stage, VK_ACCESS_2_SHADER_STORAGE_READ_BIT});
        timer.endPass(cmd, frameSlot, grid_.name());
    }
    run(cmd, shadows_, plan_.shadows, {{i.throughput, As::Read}, {i.position, As::Read}, {i.surface, As::Read}, {i.shadows[0], As::BufferWrite}}, renderSize_);
    timer.endPass(cmd, frameSlot, shadows_.name());
    run(cmd, paths_, plan_.paths, {{i.throughput, As::Read}, {i.position, As::Read}, {i.surface, As::Read}, {i.diffuse[0], As::Write}, {i.specular[0], As::Write},
                                   {i.length, As::Read}}, renderSize_);
    timer.endPass(cmd, frameSlot, paths_.name());
    RenderImage& raw = plan_.hasFilter ? i.rawColor : i.color;
    run(cmd, resolve_, plan_.resolve, {{i.radiance, As::Read}, {i.throughput, As::Read}, {i.position, As::Read}, {i.surface, As::Read}, {i.diffuse[0], As::Read}, {i.specular[0], As::Read},
                                       {i.shadows[0], As::BufferRead}, {i.diffuse[0], As::Read}, {i.specular[0], As::Read}, {i.shadows[0], As::BufferRead}, {i.color, As::Write}, {raw, As::Write}}, renderSize_);
    timer.endPass(cmd, frameSlot, resolve_.name());
}

void Renderer::recordFast(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer) {
    Images& i = images_;
    run(cmd, light_, plan_.light, {{i.radiance, As::ReadWrite}, {i.ambient, As::Read}, {i.throughput, As::Read}, {i.position, As::Read},
                                   {i.surface, As::Read}, {i.front, As::Read}, {i.signal[0], As::Write}}, renderSize_);
    timer.endPass(cmd, frameSlot, light_.name());
    if (plan_.hasReflections) {
        run(cmd, reflect_, plan_.reflect, {{i.radiance, As::ReadWrite}, {i.throughput, As::Read}, {i.position, As::Read}, {i.surface, As::Read}, {i.front, As::Read}}, renderSize_);
        timer.endPass(cmd, frameSlot, reflect_.name());
    }
    std::size_t signal = 0;
    if (plan_.hasFilter) {
        for (uint32_t pass = 0; pass < settings_.filterStrength; ++pass) {
            const std::size_t target = pass % 2 + 1;
            step_.pass = pass;
            run(cmd, filter_, plan_.filter, {{i.signal[signal], As::Read}, {i.signal[target], As::Write}, {i.surface, As::Read}, {i.front, As::Read}}, renderSize_);
            signal = target;
        }
        timer.endPass(cmd, frameSlot, filter_.name());
    }
    RenderImage& raw = plan_.hasFilter ? i.rawColor : i.color;
    run(cmd, combine_, plan_.combine, {{i.radiance, As::Read}, {i.ambient, As::Read}, {i.surface, As::Read}, {i.signal[signal], As::Read}, {i.signal[0], As::Read},
                                       {i.color, As::Write}, {raw, As::Write}}, renderSize_);
    timer.endPass(cmd, frameSlot, combine_.name());
}

void Renderer::recordSample(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer) {
    Images& i = images_;
    const glm::uvec2 output(extent_.width, extent_.height);
    run(cmd, primary_, plan_.primary, {{i.radiance, As::Write}, {i.ambient, As::Write}, {i.throughput, As::Write}, {i.position, As::Write},
                                       {i.surface, As::Write}, {i.front, As::Write}, {i.motion, As::Write}}, renderSize_);
    timer.endPass(cmd, frameSlot, primary_.name());
    if (plan_.followsPaths) recordPaths(cmd, frameSlot, timer);
    else recordFast(cmd, frameSlot, timer);
    RenderImage& raw = plan_.hasFilter ? i.rawColor : i.color;
    RenderImage& before = history_[historyIndex_];
    historyIndex_ ^= 1u;
    run(cmd, upscale_, plan_.upscale, {{i.color, As::Read}, {raw, As::Read}, {i.motion, As::Read}, {before, As::Sampled}, {history_[historyIndex_], As::Write},
                                       {still_, As::ReadWrite}, {picture_, As::Write}}, output);
    timer.endPass(cmd, frameSlot, upscale_.name());
}

void Renderer::record(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view, gpu::GpuTimer& timer,
                      std::optional<PickRequest> pick) {
    scene_.record(cmd, frameSlot);
    timer.endPass(cmd, frameSlot, "upload");
    if (!isReady_) return;

    if (view.camera != lastCamera_ || hasChanged_) stillSamples_ = 0;
    const float scale = scaler_.scale(scaleLimits());
    scales_[frameIndex_ % gpu::kFramesInFlight] = scale;
    const glm::uvec2 output(extent_.width, extent_.height);
    renderSize_ = glm::clamp(glm::uvec2(glm::round(glm::vec2(output) * scale)), glm::uvec2(1), output);
    if (previousSize_.x == 0) previousSize_ = renderSize_;
    gpu::Frame frame = frameFor(view, frameSlot);
    const bool isPicking = pick && pick->pixel.x < extent_.width && pick->pixel.y < extent_.height;
    if (isPicking) frame.cursor = pick->pixel;
    scene_.setFrame(frameSlot, frame);
    // All passes have the same layout of set 0, so it stays bound while they change.
    scene_.bind(cmd, primary_.layout(), frameSlot);
    // The passes of the frame before have written most images, and the interface may still read the picture.
    gpu::memoryBarrier(cmd, {kFragmentRead.stage | kComputeWrite.stage, kFragmentRead.access | kComputeWrite.access},
                       {kComputeWrite.stage, kComputeWrite.access | VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});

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
        step_.flags = (i == 0 ? gpu::kFirstSample : 0u) | (forgetHistory_ ? gpu::kForgetHistory : 0u) | (stillSamples_ > 1 ? gpu::kStill : 0u);
        recordSample(cmd, frameSlot, timer);
        forgetHistory_ = false;
    }
    run(cmd, finish_, plan_.finish, {{picture_, As::Read}, {output_, As::Write}}, output);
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
