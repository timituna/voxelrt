#pragma once
#include <array>
#include <cstdint>
#include <filesystem>

#include <vulkan/vulkan.h>

#include "core/assets.h"
#include "core/gpu_shared.h"
#include "gpu/context.h"
#include "render/scene_view.h"

// The renderer service (design §6): one compute pipeline (trace.comp), one
// descriptor set, the scene and accumulation images, and the voxel buffers.
namespace vx::render {

struct RendererOptions {
    std::filesystem::path shaderDir;
    bool reflections = false;  // --reflections specialization constant
    uint32_t maxSamples = 1024;  // accumulation stops here until something changes
};

class Renderer {
public:
    static constexpr uint32_t kFramesInFlight = 2;

    Renderer(gpu::Context& context, RendererOptions options);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Render resolution (design F8). Waits for the device; recreates the images.
    void setResolution(VkExtent2D extent);
    VkExtent2D resolution() const { return extent_; }

    // Before recording: uploads voxel data of models that changed (waits for the
    // device when buffers must grow; fine for M2, dirty chunks come with M3).
    void prepare(const SceneView& view, const AssetRegistry& assets);
    // Phase 8: per-frame uniforms + trace dispatch into slot `frameSlot`.
    void record(VkCommandBuffer cmd, const SceneView& view, uint32_t frameSlot);
    // Headless: copy sceneImage into a buffer of width * height * 4 bytes.
    void recordReadback(VkCommandBuffer cmd, VkBuffer destination) const;

    VkImageView outputView() const { return sceneImage_.view(); }
    // Bumped whenever outputView() changes (present re-registers its texture).
    uint64_t outputGeneration() const { return outputGeneration_; }
    uint32_t sampleCount() const { return sampleIndex_; }
    // GPU time of the trace pass recorded into `frameSlot`; call after its fence.
    double gpuMilliseconds(uint32_t frameSlot);
    void resetAccumulation() { resetNext_ = true; }

private:
    void createPipeline();
    void writeDescriptors();
    void uploadModels(const SceneView& view, const AssetRegistry& assets);

    gpu::Context& ctx_;
    RendererOptions options_;
    VkExtent2D extent_{0, 0};

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet set_ = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkQueryPool queries_ = VK_NULL_HANDLE;
    std::array<bool, kFramesInFlight> queriesWritten_{};

    gpu::Image sceneImage_;
    gpu::Image accumImage_;
    gpu::Buffer sceneBuffer_;
    gpu::Buffer modelBuffer_;
    gpu::Buffer lightBuffer_;
    gpu::Buffer materialBuffer_;
    gpu::Buffer occupancyBuffer_;
    gpu::Buffer brickBuffer_;
    gpu::Buffer keyBuffer_;
    gpu::Buffer valueBuffer_;

    // Per uploaded model: where its data lives in the shared buffers.
    struct Uploaded {
        AssetHandle<VoxelModel> handle;
        uint64_t revision = 0;
        glm::vec3 pivot{0.0f};
        gpu::ModelInstance layout{};
    };
    std::vector<Uploaded> uploaded_;

    uint64_t outputGeneration_ = 0;
    uint32_t sampleIndex_ = 0;
    uint32_t frameCounter_ = 0;
    bool resetNext_ = true;
    gpu::Frame lastFrame_{};
    gpu::Scene lastScene_{};
    std::vector<gpu::ModelInstance> lastModels_;
};

}  // namespace vx::render
