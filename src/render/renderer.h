// The renderer service: a list of passes that run in a fixed order, and the images they hand to each other (design 6.1,
// v4 12.1). It only ever sees a SceneView.
#pragma once

#include "core/settings.h"
#include "gpu/gpu_timer.h"
#include "render/gpu_scene.h"
#include "render/passes/compute_pass.h"
#include "render/resolution_scaler.h"
#include "render/scene_view.h"

#include <array>
#include <chrono>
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

    // How long the GPU has taken for a frame, for the automatic render scale. `refreshRate` is that of the display, or 0.
    void addGpuTime(double ms, float refreshRate = 0.0f);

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

    uint32_t samples() const { return stillSamples_; } // since anything has changed
    const std::string& problem() const { return scene_.problem(); } // non-empty: why something is not shown
    bool isMemoryFull() const { return scene_.isMemoryFull(); }     // that is why
    VkDeviceSize voxelMemory() const { return scene_.voxelMemory(); }
    uint64_t chunksUploaded() const { return scene_.chunksUploaded(); } // since the start
    uint32_t maxChunks() const { return scene_.maxChunks(); } // how many can be stored, not counting those of a single material

    // Development builds: swaps in the pipelines when a .spv changed on disk. Returns true if one did.
    bool reloadShaderIfChanged();

private:
    // Which passes run, and with which pipelines. It follows from the settings and from what is in the scene.
    struct Plan {
        Variant pick, primary, light, reflect, filter, combine, grid, shadows, paths, resolve, upscale, finish;
        bool hasReflections = false, hasFilter = false;
        bool followsPaths = false; // other passes light the scene then (ADR-0047)
        bool operator==(const Plan&) const = default;
    };
    struct Images { // of the render resolution; those that the plan does not need are empty
        RenderImage radiance, ambient, throughput, position, surface, front, motion;
        std::array<RenderImage, 3> signal; // as traced; the filter goes back and forth between the others
        std::array<RenderImage, 3> diffuse, specular; // likewise, of the path tracer
        RenderImage length; // of what is known from earlier frames
        std::array<RenderBuffer, 3> shadows; // of the main lights, see shadow_buffer.glsl
        RenderImage color, rawColor;
    };

    Plan planFor(const RenderSettings& settings) const;
    bool request(const Plan& plan); // true: all of its pipelines are ready
    void createImages(); // those of the plan that are missing
    void dropImages();
    void makeRoomForShadows();
    void prepareScene(const SceneView& view);
    ResolutionScaler::Limits scaleLimits() const;
    gpu::Frame frameFor(const SceneView& view, uint32_t frameSlot) const;
    void run(VkCommandBuffer cmd, ComputePass& pass, const Variant& variant, std::initializer_list<Use> uses, glm::uvec2 pixels);
    void recordFast(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer);
    void recordPaths(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer);
    LightOptions lightOptions(const SceneView& view) const;
    std::vector<ComputePass*> passes();
    void recordSample(VkCommandBuffer cmd, uint32_t frameSlot, gpu::GpuTimer& timer);

    gpu::Context& context_;
    GpuScene scene_;
    VkExtent2D extent_;
    bool compileInBackground_;
    RenderSettings settings_, wanted_; // in use, and what apply() has asked for
    Plan plan_;
    bool isReady_ = false, isCompiling_ = false; // is there a plan with pipelines? is there going to be a new one?

    ComputePass pick_, primary_, light_, reflect_, filter_, combine_, grid_, shadows_, paths_, resolve_, upscale_, finish_;
    uint32_t shadowLights_ = 0; // that images_.shadows has room for
    std::chrono::steady_clock::time_point nextShaderCheck_{};

    Images images_;
    std::array<RenderImage, 2> history_; // of the upscaler
    RenderImage still_, picture_, output_;
    Barriers barriers_;
    uint32_t historyIndex_ = 0; // the one that was written last

    ResolutionScaler scaler_;
    float refreshRate_ = 0.0f;
    std::array<float, gpu::kFramesInFlight> scales_{}; // that these frames were drawn with
    glm::uvec2 renderSize_{0}, previousSize_{0};
    CameraView lastCamera_;
    bool hasChanged_ = true, forgetHistory_ = true;
    uint32_t stillSamples_ = 0; // since anything has changed
    uint32_t sampleIndex_ = 0;  // of the random numbers: it never starts again
    uint32_t frameIndex_ = 0;
    gpu::Step step_{};          // of the pass that is being recorded
};

} // namespace vx::render
