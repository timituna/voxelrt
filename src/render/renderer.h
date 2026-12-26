// The renderer service: a list of passes that run in a fixed order, and the images they hand to each other (design 6.1,
// v4 12.1). It only ever sees a SceneView.
#pragma once

#include "core/settings.h"
#include "gpu/gpu_timer.h"
#include "render/exposure.h"
#include "render/gpu_scene.h"
#include "render/passes/compute_pass.h"
#include "render/resolution_scaler.h"
#include "render/scene_view.h"

#include <array>
#include <chrono>
#include <functional>
#include <memory>
#include <span>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace vx::render {

struct RendererDesc {
    std::filesystem::path shaderDir;
    VkExtent2D extent{1280, 720}; // of the picture
    RenderSettings settings;      // `resolution` is ignored: `extent` is what it means in pixels
    ImageDecoder decodeImage;
    bool debugPrintf = false;
    bool compileInBackground = false; // the old picture stays until new pipelines are ready, instead of waiting for them
};

class Renderer {
public:
    Renderer(gpu::Context& context, const RendererDesc& desc);
    ~Renderer();

    // Changes the size of the picture: waits for the GPU and recreates the images. The view returned by output() changes too.
    void setExtent(VkExtent2D extent);
    VkExtent2D extent() const { return extent_; }
    glm::uvec2 renderSize() const { return renderSize_; } // of the last frame: what the upscaler starts from

    // Cheap. Numbers count from the next frame on. New pipelines are made first, see RendererDesc::compileInBackground.
    void apply(const RenderSettings& settings);
    bool isCompiling() const { return isCompiling_; }

    // What the GPU has done for a frame, for the automatic render scale. `refreshRate` is that of the display, or 0.
    void addGpuTimes(std::span<const gpu::PassTime> passes, float refreshRate = 0.0f);

    // The random numbers and everything that depends on earlier frames start again, so that the next pictures are those of a
    // new renderer. For tests.
    void restartSequence();

    // Call once per frame, before record(), see GpuScene::prepare().
    void prepare(const SceneView& view);

    // Call when the slot's fence has signalled and before record(): the answer to the question that was
    // recorded into this slot the last time, if there was one.
    std::optional<Pick> collectPick(uint32_t frameSlot) { return scene_.collectPick(frameSlot); }

    // Records uploads and all passes. The slot's fence must have signalled.
    void record(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view, gpu::GpuTimer& timer,
                std::optional<PickRequest> pick = std::nullopt);

    // Call instead of record() when the frame is dropped after prepare().
    void skip() { scene_.skip(); }

    // The tone-mapped image, always in VK_IMAGE_LAYOUT_GENERAL and ready for fragment shader reads.
    const gpu::Image& output() const { return output_.image; }

    // Capture (design v4 4): a still picture of any size with many samples, a small piece in every frame. From start to stop,
    // the frames show how far it is, and the scene has to stay as it is. Path traced in any case.
    struct CaptureDesc {
        glm::uvec2 size{1920, 1080};
        uint32_t samples = 512; // for each pixel; 0: until stopCapture()
        uint32_t bounces = 8;
        bool denoise = false; // when it is read
        RenderSettings settings; // the parts about light and materials
    };
    struct CaptureProgress {
        bool isPreparing = false, isDone = false;
        uint32_t samples = 0, wanted = 0; // that every pixel has, and will have; 0: no end
        double part = 0.0;       // from 0 to 1; 0 if there is no end
    };
    static uint64_t captureMemory(glm::uvec2 size, bool denoise); // on the GPU, in bytes
    void startCapture(const CaptureDesc& desc);     // throws gpu::Error if there is not enough memory
    void extendCapture(uint32_t samples); // to so many for each pixel
    void stopCapture();
    std::optional<CaptureProgress> captureProgress() const; // nothing: there is none
    // The picture as it is now, in 32 bits per pixel: RGBA, or RGB with a common exponent. Some rows at a time, because the
    // whole of it can be large. Waits for the GPU.
    void readCapture(bool fullRange, const std::function<void(std::span<const uint32_t> rows)>& take);

    uint32_t samples() const { return stillSamples_; } // since anything has changed
    const std::string& problem() const { return scene_.problem(); } // non-empty: why something is not shown
    bool isMemoryFull() const { return scene_.isMemoryFull(); }     // that is why
    VkDeviceSize voxelMemory() const { return scene_.voxelMemory(); }
    VkDeviceSize imageMemory() const { return scene_.imageMemory(); }
    const MainLamps& lamps() const { return scene_.lamps(); }
    uint64_t chunksUploaded() const { return scene_.chunksUploaded(); } // since the start
    uint32_t maxChunks() const { return scene_.maxChunks(); } // how many can be stored, not counting those of a single material

    // Development builds: swaps in the pipelines when a .spv changed on disk. Returns true if one did.
    bool reloadShaderIfChanged();

private:
    // Which passes run, and with which pipelines. It follows from the settings and from what is in the scene.
    struct Plan {
        Variant pick, sky, primary, light, reflect, filter, combine, grid, caustics, photons, shadows, reuse, paths, frontPaths, history, frontHistory, lightFilter, frontFilter, shadowHistory, shadowFilter, resolve, hazeGrid, haze, upscale, blur, glow, meter, finish;
        glm::uvec3 hazeCells{0}; // of the grid
        bool hasReflections = false;
        bool keepsRaw = false; // the picture that is shown is not the one that the traced light alone would give
        bool followsPaths = false; // other passes light the scene then (ADR-0047)
        bool operator==(const Plan&) const = default;
    };
    struct Images;
    struct Images { // of the render resolution; those that the plan does not need are empty
        RenderImage radiance, ambient, throughput, position, surface, surfaceBefore, front, motion;
        std::array<RenderImage, 3> signal; // as traced; the filter goes back and forth between the others
        // Of the path tracer: as traced, two for the filters, and the mean with earlier frames, now and in the last frame.
        enum : std::size_t { kTraced, kFiltered, kFilteredToo, kMean, kMeanBefore, kStages };
        std::array<RenderImage, kStages> diffuse, specular;
        std::array<RenderBuffer, kStages> shadows; // of the main lights, see shadow_buffer.glsl
        std::array<RenderImage, kStages> frontLight; // of glass and water in front of what is seen, see front.glsl
        RenderImage frontBefore;
        RenderImage lengthMoved, length, lengthBefore; // how much is known from earlier frames, see history.comp
        uint32_t shadowLights = 0; // that these have room for
        RenderImage color, rawColor;
        std::array<RenderBuffer, 2> hazeCells; // now and in the last frame, see haze.glsl
    };

    using Glow = std::vector<RenderImage>; // each one half as wide as the one before; empty: not needed

    struct Blur { // see blur.comp
        RenderImage half, reach, blurred;
    };

    struct Target { // of the passes that light the scene
        Images& images;
        const Plan& plan;
        glm::uvec2 size; // the part of the images that is used
        const RenderSettings& settings;
    };
    struct Capture;

    Plan planFor(const RenderSettings& settings, bool followsPaths, bool hasTime = false) const; // hasTime: for a still picture
    bool request(const Plan& plan); // true: all of its pipelines are ready
    void createImage(RenderImage& image, VkExtent2D extent, VkFormat format, const char* name, bool isNeeded = true);
    void createImages(Images& images, const Plan& plan, VkExtent2D extent);
    void createImages(); // all that are missing
    void createGlow(Glow& glow, const Plan& plan, glm::uvec2 size);
    void dropImages();
    bool makeRoomForShadows(Images& images, const Plan& plan, VkExtent2D extent); // true: the buffers are new
    void prepareScene(const SceneView& view);
    ResolutionScaler::Limits scaleLimits() const;
    gpu::Frame frameFor(const SceneView& view, uint32_t frameSlot, const RenderSettings& settings, bool followsPaths) const;
    void waitForLastFrame(VkCommandBuffer cmd);
    void run(VkCommandBuffer cmd, ComputePass& pass, const Variant& variant, std::initializer_list<Use> uses, glm::uvec2 pixels);
    void recordScene(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer, const Target& target); // everything before the upscaler
    void recordSky(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer, const Plan& plan);
    void recordHaze(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer, const Target& target);
    void recordGlow(VkCommandBuffer cmd, const Variant& down, RenderImage& picture, glm::uvec2 size, Glow& glow);
    void recordBlur(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer);
    void recordMeter(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer);
    float exposureFor(const RenderSettings& settings) const;
    void recordFast(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer, const Target& target);
    void recordPaths(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer, const Target& target);
    void makeRoomForPhotons();
    LightOptions lightOptions(const RenderSettings& settings, bool followsPaths, float seconds) const;
    std::vector<ComputePass*> passes();
    void recordSample(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer);
    // renderer_capture.cpp
    void cleanCapture();
    void prepareCapture(const SceneView& view);
    void recordCapture(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view, gpu::GpuTimer& timer);
    void addCaptureTimes(std::span<const gpu::PassTime> passes);

    gpu::Context& context_;
    GpuScene scene_;
    VkExtent2D extent_;
    bool compileInBackground_;
    RenderSettings settings_, wanted_; // in use, and what apply() has asked for
    Plan plan_;
    bool isReady_ = false, isCompiling_ = false; // is there a plan with pipelines? is there going to be a new one?

    ComputePass pick_, sky_, primary_, light_, reflect_, filter_, combine_, grid_, caustics_, photons_, shadows_, reuse_, paths_, frontPaths_, lightHistory_, lightFilter_, frontHistory_, frontFilter_, shadowHistory_, shadowFilter_, resolve_, hazeGrid_, haze_, upscale_, blur_, glow_, meter_, finish_, captureAdd_, captureTraits_, captureClean_, captureShow_, captureSave_;
    std::unique_ptr<Capture> capture_; // while a large picture is made
    std::chrono::steady_clock::time_point nextShaderCheck_{};

    Images images_;
    std::array<RenderImage, 2> history_; // of the upscaler
    RenderImage still_, picture_, output_;
    Glow glowImages_;
    Blur blurImages_;
    Barriers barriers_;
    uint32_t historyIndex_ = 0; // the one that was written last

    CameraEffects effects_; // of the last view
    float nearFocus_ = 0.0f; // 1 / the distance that is sharp; it follows that of the view
    bool hasFocus_ = false;
    AutomaticExposure exposure_;
    std::array<RenderBuffer, gpu::kFramesInFlight> measured_; // see meter.comp
    std::array<bool, gpu::kFramesInFlight> isMeasured_{};     // in these frames

    ResolutionScaler scaler_;
    float refreshRate_ = 0.0f;
    std::array<float, gpu::kFramesInFlight> scales_{}; // that these frames were drawn with
    glm::uvec2 renderSize_{0}, previousSize_{0};
    CameraView lastCamera_;
    glm::vec2 lastJitter_{0.0f}, lastSize_{0.0f}; // of the last sample
    std::vector<Uuid> lastMainLamps_;
    bool hasChanged_ = true, forgetHistory_ = true, forgetShadows_ = true;
    bool causticsAreOld_ = true;
    bool photonsAreOld_ = true;    // nothing of them can be used again
    bool usesSecondPhotons_ = false; // of the two tables
    bool photonsMoved_ = false;    // the patterns did, in the last frame
    uint32_t photonFrames_ = 0;    // that are in their mean
    std::optional<uint32_t> photonSample_; // of a captured picture: which one they were sent for
    glm::vec2 skyIsFor_{-1.0f};    // how high the sun was and how dusty the air when the tables of the realistic sky were made
    bool skyIsOld_ = true;         // something else of it has changed
    uint32_t stillSamples_ = 0; // since anything has changed
    uint32_t sampleIndex_ = 0;  // of the random numbers: it never starts again
    uint32_t frameIndex_ = 0;
    gpu::Step step_{};          // of the pass that is being recorded
};

} // namespace vx::render
