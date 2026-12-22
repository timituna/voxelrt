// The renderer service: one compute pipeline, one descriptor set and the images it works on
// (design 6.1, 6.7). It only ever sees a SceneView.
#pragma once

#include "core/settings.h"
#include "gpu/gpu_timer.h"
#include "gpu/resources.h"
#include "gpu/shader.h"
#include "gpu/staging_ring.h"
#include "render/scene_view.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vx::render {

struct RendererDesc {
    std::filesystem::path shaderDir;
    VkExtent2D extent{1280, 720};
    RenderSettings settings; // `resolution` is ignored: `extent` is what it means in pixels
    bool debugPrintf = false;
};

struct PickRequest { // what is under this pixel of the render image?
    glm::uvec2 pixel{0};
    uint64_t id = 0; // chosen by whoever asks; comes back with the answer
};

struct Pick { // the answer, for the frame in which the question was asked
    PickRequest request;
    Uuid entity;            // null: only the sky
    glm::ivec3 voxel{0};
    glm::ivec3 normal{0};   // of the face that was hit
};

class Renderer {
public:
    Renderer(gpu::Context& context, const RendererDesc& desc);

    // Changes the render resolution: waits for the GPU and recreates the images. The view returned by
    // output() changes too.
    void setExtent(VkExtent2D extent);
    VkExtent2D extent() const { return extent_; }

    // Does the least work a change needs: nothing, or a new pipeline (waits for the GPU).
    void apply(const RenderSettings& settings);

    // Call before recording the frame. Creates, fills and frees voxel images when models appear, change
    // their size or go away (waits for the GPU, these are rare), and queues dirty chunks otherwise.
    void prepare(SceneView& view);

    // Call when the slot's fence has signalled and before record(): the answer to the question that was
    // recorded into this slot the last time, if there was one.
    std::optional<Pick> collectPick(uint32_t frameSlot);

    // Records uploads and the trace dispatch. The slot's fence must have signalled.
    void record(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view, gpu::GpuTimer& timer,
                std::optional<PickRequest> pick = std::nullopt);

    // The tone-mapped image, always in VK_IMAGE_LAYOUT_GENERAL and ready for fragment shader reads.
    const gpu::Image& output() const { return sceneImage_; }

    uint32_t samples() const { return sampleCount_; } // accumulated since the last reset
    bool uploadsPending() const;
    std::string problem() const; // non-empty: why some model is not shown

    // Development builds: swaps in the pipeline when the .spv changed on disk. Returns true if it did.
    bool reloadShaderIfChanged();

private:
    struct Volume { // the GPU copy of one voxel model: one element of the image arrays
        Uuid asset; // null = free
        glm::uvec3 capacity{0}, dims{0};
        gpu::Image cells, occupancy;
        std::vector<ChunkCoord> pending; // dirty chunks not uploaded yet, sorted and unique
        uint64_t lastUsed = 0;           // prepare() call that last needed it
        std::string problem;             // non-empty: it does not fit, so it is not drawn
    };
    struct PendingPick {
        PickRequest request;
        std::vector<Uuid> entities; // of that same frame: GPU instance index -> entity
    };

    void createPipelineLayout();
    gpu::UniquePipeline createPipeline(bool transparency) const;
    void createRenderImages();
    std::pair<gpu::Image, gpu::Image> createVolumeImages(glm::uvec3 capacity, const std::string& name);
    Volume* volumeOf(Uuid asset);
    Volume& freeVolume(uint64_t now);
    void createVolume(Volume& volume, const ModelView& model);
    void uploadWholeVolume(const Volume& volume, const ModelView& model);
    void writeDescriptors();
    bool recordUploads(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view);
    bool recordBufferUpdates(VkCommandBuffer cmd, const SceneView& view);

    gpu::Context& context_;
    std::filesystem::path shaderPath_;
    std::filesystem::file_time_type shaderTime_{};
    std::chrono::steady_clock::time_point nextShaderCheck_{};
    VkExtent2D extent_;
    RenderSettings settings_;

    gpu::UniqueSampler sampler_;
    gpu::UniqueDescriptorSetLayout setLayout_;
    gpu::UniquePipelineLayout pipelineLayout_;
    gpu::UniqueDescriptorPool descriptorPool_;
    VkDescriptorSet set_ = VK_NULL_HANDLE;
    // [1] can follow rays through transparent materials. Made when a scene first needs it, because
    // [0] is faster (design v2 7).
    std::array<gpu::UniquePipeline, 2> pipelines_;

    gpu::Image sceneImage_, accumulation_;
    std::array<Volume, gpu::kMaxModels> volumes_;
    gpu::Image emptyCells_, emptyOccupancy_; // in the array elements without a model
    uint64_t prepareCount_ = 0;
    gpu::Buffer sceneBuffer_, lightBuffer_, modelBuffer_, paletteBuffer_, materialBuffer_, pickBuffer_;
    gpu::StagingRing staging_;
    std::array<std::optional<PendingPick>, gpu::kFramesInFlight> picks_;

    // What the GPU buffers contain, to upload and reset accumulation only on change.
    gpu::Scene uploadedScene_{};
    std::array<gpu::PointLight, gpu::kMaxPointLights> uploadedLights_{};
    std::vector<gpu::ModelInstance> uploadedModels_;
    std::vector<Uuid> drawnEntities_; // the same instances
    std::vector<uint32_t> uploadedPalettes_;
    std::vector<gpu::Material> uploadedMaterials_;
    CameraView lastCamera_;

    bool resetAccumulation_ = true;
    uint32_t sampleCount_ = 0;
    uint32_t frameIndex_ = 0;
};

} // namespace vx::render
