// src/render/renderer.h
#pragma once
#include "gpu/context.h"
#include "render/extract.h"
#include <array>
#include <filesystem>

namespace vx::render {

class Renderer {
public:
    static constexpr uint32_t kFramesInFlight = 2;

    bool init(gpu::Context& ctx, uint32_t renderWidth, uint32_t renderHeight, const std::filesystem::path& shaderDir);
    void shutdown();

    void resizeRenderTarget(uint32_t renderWidth, uint32_t renderHeight);
    void resetAccumulation() noexcept { resetAccum_ = true; }

    void record(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view);
    std::vector<uint8_t> renderHeadless(const SceneView& view);

    VkImageView outputView() const noexcept { return sceneImage_.view; }
    VkSampler   outputSampler() const noexcept { return sampler_; }
    uint32_t    width() const noexcept { return width_; }
    uint32_t    height() const noexcept { return height_; }

private:
    void createRenderImages(uint32_t w, uint32_t h);
    void updateDescriptors();

    gpu::Context*        ctx_         = nullptr;
    uint32_t             width_       = 1280;
    uint32_t             height_      = 720;
    uint32_t             frameIndex_  = 0;
    uint32_t             sampleIndex_ = 0;
    bool                 resetAccum_  = true;
    glm::vec3            lastCamPos_{0.0f};
    glm::vec3            lastCamFwd_{0.0f};

    gpu::Image           sceneImage_;
    gpu::Image           accumImage_;
    gpu::Image           voxelImage_;
    gpu::Image           occupancyImage_;
    VkSampler            sampler_       = VK_NULL_HANDLE;

    std::array<gpu::Buffer, kFramesInFlight> sceneUbo_;
    std::array<gpu::Buffer, kFramesInFlight> lightsSsbo_;
    std::array<gpu::Buffer, kFramesInFlight> modelsSsbo_;
    std::array<gpu::Buffer, kFramesInFlight> stagingRings_;

    VkDescriptorSetLayout                     descLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool                          descPool_   = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, kFramesInFlight> descSets_{};
    VkPipelineLayout                          pipeLayout_ = VK_NULL_HANDLE;
    VkPipeline                                pipeline_   = VK_NULL_HANDLE;
};

} // namespace vx::render