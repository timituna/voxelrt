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
#include <string>
#include <vector>

namespace vx::render {

struct RendererDesc {
    std::filesystem::path shaderDir;
    VkExtent2D extent{1280, 720};
    RenderSettings settings; // `resolution` is ignored: `extent` is what it means in pixels
    bool debugPrintf = false;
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

    // Call before recording the frame. Creates and fills the voxel images when another model, size or
    // capacity has to be shown (waits for the GPU), and queues dirty chunks otherwise.
    void prepare(SceneView& view);

    // Records uploads and the trace dispatch. The slot's fence must have signalled.
    void record(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view, gpu::GpuTimer& timer);

    // The tone-mapped image, always in VK_IMAGE_LAYOUT_GENERAL and ready for fragment shader reads.
    const gpu::Image& output() const { return sceneImage_; }

    uint32_t samples() const { return sampleCount_; } // accumulated since the last reset
    bool uploadsPending() const { return !pending_.empty(); }
    const std::string& problem() const { return problem_; } // non-empty: why no model is shown

    // Development builds: swaps in the pipeline when the .spv changed on disk. Returns true if it did.
    bool reloadShaderIfChanged();

private:
    struct Volume { // the GPU copy of one voxel model
        Uuid asset;
        glm::uvec3 capacity{0}, dims{0};
        gpu::Image cells, occupancy;
    };

    void createPipelineLayout();
    gpu::UniquePipeline createPipeline() const;
    void createRenderImages();
    void createVolume(glm::uvec3 capacity);
    void uploadWholeVolume(const VolumeView& volume);
    void writeDescriptors();
    bool recordUploads(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view);
    bool recordBufferUpdates(VkCommandBuffer cmd, const SceneView& view, uint32_t modelCount);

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
    gpu::UniquePipeline pipeline_;

    gpu::Image sceneImage_, accumulation_;
    Volume volume_;
    gpu::Buffer sceneBuffer_, lightBuffer_, modelBuffer_;
    gpu::StagingRing staging_;

    std::vector<ChunkCoord> pending_; // dirty chunks not uploaded yet, sorted and unique
    std::string problem_;

    // What the GPU buffers contain, to upload and reset accumulation only on change.
    gpu::Scene uploadedScene_{};
    std::array<gpu::PointLight, gpu::kMaxPointLights> uploadedLights_{};
    std::vector<gpu::ModelInstance> uploadedModels_;
    CameraView lastCamera_;

    bool resetAccumulation_ = true;
    uint32_t sampleCount_ = 0;
    uint32_t frameIndex_ = 0;
};

} // namespace vx::render
