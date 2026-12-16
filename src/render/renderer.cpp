// src/render/renderer.cpp
#include "render/renderer.h"
#include <algorithm>
#include <cstring>

namespace vx::render {

namespace {

constexpr VkDeviceSize alignUp(VkDeviceSize val, VkDeviceSize align) noexcept {
    return (val + align - 1) & ~(align - 1);
}

} // namespace

bool Renderer::init(gpu::Context& ctx, uint32_t renderWidth, uint32_t renderHeight, const std::filesystem::path& shaderDir) {
    ctx_    = &ctx;
    width_  = renderWidth;
    height_ = renderHeight;

    VkSamplerCreateInfo sampInfo{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampInfo.magFilter    = VK_FILTER_NEAREST;
    sampInfo.minFilter    = VK_FILTER_NEAREST;
    sampInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    vkCreateSampler(ctx_->device(), &sampInfo, nullptr, &sampler_);

    // 512^3 voxel cells + 64^3 brick occupancy
    voxelImage_     = ctx_->createImage3D(512, 512, 512, VK_FORMAT_R8_UINT,
                                          VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    occupancyImage_ = ctx_->createImage3D(64, 64, 64, VK_FORMAT_R8_UINT,
                                          VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);

    // Transition 3D images once to SHADER_READ_ONLY_OPTIMAL
    ctx_->immediateSubmit([&](VkCommandBuffer cmd) {
        VkImageMemoryBarrier2 barriers[2]{};
        for (int i = 0; i < 2; ++i) {
            barriers[i].sType            = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            barriers[i].srcStageMask     = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
            barriers[i].dstStageMask     = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            barriers[i].dstAccessMask    = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
            barriers[i].oldLayout        = VK_IMAGE_LAYOUT_UNDEFINED;
            barriers[i].newLayout        = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barriers[i].image            = (i == 0) ? voxelImage_.handle : occupancyImage_.handle;
            barriers[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        }
        VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.imageMemoryBarrierCount = 2;
        dep.pImageMemoryBarriers    = barriers;
        vkCmdPipelineBarrier2(cmd, &dep);
    });

    constexpr VkDeviceSize kStagingBudget = 8ull * 1024 * 1024; // 8 MiB per frame slot (§9)
    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        sceneUbo_[i]   = ctx_->createBuffer(sizeof(gpu::Scene),
                                            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false);
        lightsSsbo_[i] = ctx_->createBuffer(sizeof(gpu::PointLight) * gpu::kMaxPointLights,
                                            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false);
        modelsSsbo_[i] = ctx_->createBuffer(sizeof(gpu::ModelInstance) * gpu::kMaxModels,
                                            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false);
        stagingRings_[i] = ctx_->createBuffer(kStagingBudget, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    }

    // Descriptor Set 0 Layout (§6.7)
    VkDescriptorSetLayoutBinding bindings[7]{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,         1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,         1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[2] = {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[3] = {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[4] = {4, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,        1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[5] = {5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,        1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[6] = {6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,        1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};

    VkDescriptorSetLayoutCreateInfo dslInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dslInfo.bindingCount = 7;
    dslInfo.pBindings    = bindings;
    vkCreateDescriptorSetLayout(ctx_->device(), &dslInfo, nullptr, &descLayout_);

    VkDescriptorPoolSize poolSizes[] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2 * kFramesInFlight},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * kFramesInFlight},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * kFramesInFlight},
    };
    VkDescriptorPoolCreateInfo dpInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpInfo.maxSets       = kFramesInFlight;
    dpInfo.poolSizeCount = 4;
    dpInfo.pPoolSizes    = poolSizes;
    vkCreateDescriptorPool(ctx_->device(), &dpInfo, nullptr, &descPool_);

    std::array<VkDescriptorSetLayout, kFramesInFlight> setLayouts;
    setLayouts.fill(descLayout_);

    VkDescriptorSetAllocateInfo dsAlloc{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dsAlloc.descriptorPool     = descPool_;
    dsAlloc.descriptorSetCount = kFramesInFlight;
    dsAlloc.pSetLayouts        = setLayouts.data();
    vkAllocateDescriptorSets(ctx_->device(), &dsAlloc, descSets_.data());

    VkPushConstantRange pcRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(gpu::Frame)};
    VkPipelineLayoutCreateInfo plInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plInfo.setLayoutCount         = 1;
    plInfo.pSetLayouts            = &descLayout_;
    plInfo.pushConstantRangeCount = 1;
    plInfo.pPushConstantRanges    = &pcRange;
    vkCreatePipelineLayout(ctx_->device(), &plInfo, nullptr, &pipeLayout_);

    VkShaderModule compMod = ctx_->loadShaderModule(shaderDir / "trace.comp.spv");
    if (!compMod) return false;

    VkComputePipelineCreateInfo cpInfo{.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpInfo.stage  = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                     VK_SHADER_STAGE_COMPUTE_BIT, compMod, "main", nullptr};
    cpInfo.layout = pipeLayout_;
    vkCreateComputePipelines(ctx_->device(), VK_NULL_HANDLE, 1, &cpInfo, nullptr, &pipeline_);
    vkDestroyShaderModule(ctx_->device(), compMod, nullptr);

    createRenderImages(width_, height_);
    updateDescriptors();
    return true;
}

void Renderer::createRenderImages(uint32_t w, uint32_t h) {
    sceneImage_ = ctx_->createImage2D(w, h, VK_FORMAT_R8G8B8A8_UNORM,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    accumImage_ = ctx_->createImage2D(w, h, VK_FORMAT_R32G32B32A32_SFLOAT,
        VK_IMAGE_USAGE_STORAGE_BIT);

    // Permanent GENERAL layout (§6.2)
    ctx_->immediateSubmit([&](VkCommandBuffer cmd) {
        VkImageMemoryBarrier2 barriers[2]{};
        for (int i = 0; i < 2; ++i) {
            barriers[i].sType            = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            barriers[i].srcStageMask     = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
            barriers[i].dstStageMask     = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            barriers[i].dstAccessMask    = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
            barriers[i].oldLayout        = VK_IMAGE_LAYOUT_UNDEFINED;
            barriers[i].newLayout        = VK_IMAGE_LAYOUT_GENERAL;
            barriers[i].image            = (i == 0) ? sceneImage_.handle : accumImage_.handle;
            barriers[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        }
        VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.imageMemoryBarrierCount = 2;
        dep.pImageMemoryBarriers    = barriers;
        vkCmdPipelineBarrier2(cmd, &dep);
    });
}

void Renderer::updateDescriptors() {
    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        VkDescriptorImageInfo img0{VK_NULL_HANDLE, sceneImage_.view, VK_IMAGE_LAYOUT_GENERAL};
        VkDescriptorImageInfo img1{VK_NULL_HANDLE, accumImage_.view, VK_IMAGE_LAYOUT_GENERAL};
        VkDescriptorImageInfo img2{sampler_, voxelImage_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo img3{sampler_, occupancyImage_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorBufferInfo buf4{sceneUbo_[i].handle, 0, sizeof(gpu::Scene)};
        VkDescriptorBufferInfo buf5{lightsSsbo_[i].handle, 0, sizeof(gpu::PointLight) * gpu::kMaxPointLights};
        VkDescriptorBufferInfo buf6{modelsSsbo_[i].handle, 0, sizeof(gpu::ModelInstance) * gpu::kMaxModels};

        VkWriteDescriptorSet writes[7]{};
        writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSets_[i], 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &img0, nullptr, nullptr};
        writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSets_[i], 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &img1, nullptr, nullptr};
        writes[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSets_[i], 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &img2, nullptr, nullptr};
        writes[3] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSets_[i], 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &img3, nullptr, nullptr};
        writes[4] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSets_[i], 4, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &buf4, nullptr};
        writes[5] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSets_[i], 5, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buf5, nullptr};
        writes[6] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descSets_[i], 6, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buf6, nullptr};
        vkUpdateDescriptorSets(ctx_->device(), 7, writes, 0, nullptr);
    }
}

void Renderer::resizeRenderTarget(uint32_t renderWidth, uint32_t renderHeight) {
    if (renderWidth == 0 || renderHeight == 0) return;
    if (renderWidth == width_ && renderHeight == height_) return;
    vkDeviceWaitIdle(ctx_->device());
    ctx_->destroyImage(sceneImage_);
    ctx_->destroyImage(accumImage_);
    width_  = renderWidth;
    height_ = renderHeight;
    createRenderImages(width_, height_);
    updateDescriptors();
    resetAccum_ = true;
}

void Renderer::record(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view) {
    const uint32_t slot = frameSlot % kFramesInFlight;
    auto& staging = stagingRings_[slot];
    uint8_t* dstPtr = static_cast<uint8_t*>(staging.mapped);
    VkDeviceSize offset = 0;

    // 3a. Stage & copy scene UBO, point lights SSBO, and models SSBO via per-frame slot
    const VkDeviceSize sceneBytes = sizeof(gpu::Scene);
    if (offset + sceneBytes <= staging.size) {
        std::memcpy(dstPtr + offset, &view.scene, sceneBytes);
        VkBufferCopy sceneCopy{offset, 0, sceneBytes};
        vkCmdCopyBuffer(cmd, staging.handle, sceneUbo_[slot].handle, 1, &sceneCopy);
        offset = alignUp(offset + sceneBytes, 256);
    }

    const VkDeviceSize lightsBytes = sizeof(gpu::PointLight) *
        std::min<size_t>(view.pointLights.size(), gpu::kMaxPointLights);
    if (lightsBytes > 0 && offset + lightsBytes <= staging.size) {
        std::memcpy(dstPtr + offset, view.pointLights.data(), lightsBytes);
        VkBufferCopy lightsCopy{offset, 0, lightsBytes};
        vkCmdCopyBuffer(cmd, staging.handle, lightsSsbo_[slot].handle, 1, &lightsCopy);
        offset = alignUp(offset + lightsBytes, 256);
    }

    const VkDeviceSize modelsBytes = sizeof(gpu::ModelInstance) *
        std::min<size_t>(view.models.size(), gpu::kMaxModels);
    if (modelsBytes > 0 && offset + modelsBytes <= staging.size) {
        std::memcpy(dstPtr + offset, view.models.data(), modelsBytes);
        VkBufferCopy modelsCopy{offset, 0, modelsBytes};
        vkCmdCopyBuffer(cmd, staging.handle, modelsSsbo_[slot].handle, 1, &modelsCopy);
        offset = alignUp(offset + modelsBytes, 256);
    }

    if (!view.dirtyUploads.empty()) {
        resetAccum_ = true;
        // Transition 3D images to TRANSFER_DST_OPTIMAL
        VkImageMemoryBarrier2 toTransfer[2]{};
        for (int i = 0; i < 2; ++i) {
            toTransfer[i].sType            = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            toTransfer[i].srcStageMask     = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            toTransfer[i].srcAccessMask    = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
            toTransfer[i].dstStageMask     = VK_PIPELINE_STAGE_2_COPY_BIT;
            toTransfer[i].dstAccessMask    = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            toTransfer[i].oldLayout        = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            toTransfer[i].newLayout        = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toTransfer[i].image            = (i == 0) ? voxelImage_.handle : occupancyImage_.handle;
            toTransfer[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        }
        VkDependencyInfo dep0{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep0.imageMemoryBarrierCount = 2;
        dep0.pImageMemoryBarriers    = toTransfer;
        vkCmdPipelineBarrier2(cmd, &dep0);

        for (const auto& up : view.dirtyUploads) {
            size_t totalBytes = up.cellBytes.size() + up.occupancyBytes.size();
            if (offset + totalBytes > staging.size) break;

            std::memcpy(dstPtr + offset, up.cellBytes.data(), up.cellBytes.size());
            VkBufferImageCopy cellRegion{};
            cellRegion.bufferOffset     = offset;
            cellRegion.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            cellRegion.imageOffset      = {int32_t(up.coord.x * gpu::kEditChunk),
                                           int32_t(up.coord.y * gpu::kEditChunk),
                                           int32_t(up.coord.z * gpu::kEditChunk)};
            cellRegion.imageExtent      = {up.extent.x, up.extent.y, up.extent.z};
            vkCmdCopyBufferToImage(cmd, staging.handle, voxelImage_.handle,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cellRegion);
            offset = alignUp(offset + up.cellBytes.size(), 256);

            std::memcpy(dstPtr + offset, up.occupancyBytes.data(), up.occupancyBytes.size());
            VkBufferImageCopy occRegion{};
            occRegion.bufferOffset     = offset;
            occRegion.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            occRegion.imageOffset      = {int32_t(up.brickOffset.x), int32_t(up.brickOffset.y), int32_t(up.brickOffset.z)};
            occRegion.imageExtent      = {up.brickExtent.x, up.brickExtent.y, up.brickExtent.z};
            vkCmdCopyBufferToImage(cmd, staging.handle, occupancyImage_.handle,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &occRegion);
            offset = alignUp(offset + up.occupancyBytes.size(), 256);
        }

        // Transition 3D images back to SHADER_READ_ONLY_OPTIMAL
        VkImageMemoryBarrier2 toSample[2]{};
        for (int i = 0; i < 2; ++i) {
            toSample[i].sType            = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            toSample[i].srcStageMask     = VK_PIPELINE_STAGE_2_COPY_BIT;
            toSample[i].srcAccessMask    = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            toSample[i].dstStageMask     = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            toSample[i].dstAccessMask    = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
            toSample[i].oldLayout        = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toSample[i].newLayout        = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            toSample[i].image            = (i == 0) ? voxelImage_.handle : occupancyImage_.handle;
            toSample[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        }
        VkDependencyInfo dep1{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep1.imageMemoryBarrierCount = 2;
        dep1.pImageMemoryBarriers    = toSample;
        vkCmdPipelineBarrier2(cmd, &dep1);
    }

    // Barrier: UBO/SSBO copy writes -> Compute read, and sceneImage fragment read -> compute write
    VkMemoryBarrier2 memBar{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    memBar.srcStageMask  = VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    memBar.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    memBar.dstStageMask  = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    memBar.dstAccessMask = VK_ACCESS_2_UNIFORM_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    VkDependencyInfo preTraceDep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    preTraceDep.memoryBarrierCount = 1;
    preTraceDep.pMemoryBarriers    = &memBar;
    vkCmdPipelineBarrier2(cmd, &preTraceDep);

    if (glm::distance(lastCamPos_, view.camPos) > 1e-4f || glm::distance(lastCamFwd_, view.camForward) > 1e-4f) {
        resetAccum_ = true;
        lastCamPos_ = view.camPos;
        lastCamFwd_ = view.camForward;
    }
    if (resetAccum_) {
        sampleIndex_ = 0;
        resetAccum_  = false;
    }

    gpu::Frame pc{};
    pc.camPos      = view.camPos;
    pc.tanHalfFovY = std::tan(view.fovY * 0.5f);
    pc.camRight    = view.camRight;
    pc.aspect      = float(width_) / float(height_);
    pc.camUp       = view.camUp;
    pc.frameIndex  = frameIndex_++;
    pc.camForward  = view.camForward;
    pc.sampleIndex = sampleIndex_++;
    pc.jitter      = {0.0f, 0.0f};
    pc.resetAccum  = (pc.sampleIndex == 0) ? 1u : 0u;
    pc.maxDistance = view.maxDistance;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeLayout_, 0, 1, &descSets_[slot], 0, nullptr);
    vkCmdPushConstants(cmd, pipeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(gpu::Frame), &pc);
    vkCmdDispatch(cmd, (width_ + gpu::kLocalSize - 1) / gpu::kLocalSize,
                       (height_ + gpu::kLocalSize - 1) / gpu::kLocalSize, 1);

    // 3b. Barrier sceneImage: COMPUTE write -> FRAGMENT read (ImGui) or TRANSFER_SRC (headless)
    VkImageMemoryBarrier2 postBar{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    postBar.srcStageMask     = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    postBar.srcAccessMask    = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    postBar.dstStageMask     = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COPY_BIT;
    postBar.dstAccessMask    = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT;
    postBar.oldLayout        = VK_IMAGE_LAYOUT_GENERAL;
    postBar.newLayout        = VK_IMAGE_LAYOUT_GENERAL;
    postBar.image            = sceneImage_.handle;
    postBar.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo postDep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    postDep.imageMemoryBarrierCount = 1;
    postDep.pImageMemoryBarriers    = &postBar;
    vkCmdPipelineBarrier2(cmd, &postDep);
}

std::vector<uint8_t> Renderer::renderHeadless(const SceneView& view) {
    VkDeviceSize byteSize = VkDeviceSize(width_) * height_ * 4;
    gpu::Buffer readback = ctx_->createBuffer(byteSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);

    ctx_->immediateSubmit([&](VkCommandBuffer cmd) {
        record(cmd, 0, view);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent      = {width_, height_, 1};
        vkCmdCopyImageToBuffer(cmd, sceneImage_.handle, VK_IMAGE_LAYOUT_GENERAL, readback.handle, 1, &region);
    });

    std::vector<uint8_t> pixels(byteSize);
    std::memcpy(pixels.data(), readback.mapped, byteSize);
    ctx_->destroyBuffer(readback);
    return pixels;
}

void Renderer::shutdown() {
    if (!ctx_ || ctx_->device() == VK_NULL_HANDLE) return;
    vkDeviceWaitIdle(ctx_->device());
    if (pipeline_)   vkDestroyPipeline(ctx_->device(), pipeline_, nullptr);
    if (pipeLayout_) vkDestroyPipelineLayout(ctx_->device(), pipeLayout_, nullptr);
    if (descPool_)   vkDestroyDescriptorPool(ctx_->device(), descPool_, nullptr);
    if (descLayout_) vkDestroyDescriptorSetLayout(ctx_->device(), descLayout_, nullptr);
    if (sampler_)    vkDestroySampler(ctx_->device(), sampler_, nullptr);
    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        ctx_->destroyBuffer(stagingRings_[i]);
        ctx_->destroyBuffer(modelsSsbo_[i]);
        ctx_->destroyBuffer(lightsSsbo_[i]);
        ctx_->destroyBuffer(sceneUbo_[i]);
    }
    ctx_->destroyImage(occupancyImage_);
    ctx_->destroyImage(voxelImage_);
    ctx_->destroyImage(accumImage_);
    ctx_->destroyImage(sceneImage_);
    ctx_ = nullptr;
}

} // namespace vx::render