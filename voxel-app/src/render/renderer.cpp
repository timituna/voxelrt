#include "render/renderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

#include <glm/gtc/matrix_transform.hpp>

namespace vx::render {
namespace {

constexpr uint32_t kBindingCount = 10;

float halton(uint32_t index, uint32_t base) {
    float f = 1.0f;
    float r = 0.0f;
    while (index > 0) {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(index % base);
        index /= base;
    }
    return r;
}

void globalBarrier(VkCommandBuffer cmd, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                   VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    VkMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    barrier.srcStageMask = srcStage;
    barrier.srcAccessMask = srcAccess;
    barrier.dstStageMask = dstStage;
    barrier.dstAccessMask = dstAccess;
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.memoryBarrierCount = 1;
    dep.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(cmd, &dep);
}

// Grows `buffer` to at least `bytes` (never shrinks). Returns true if recreated.
bool ensureBuffer(gpu::Context& ctx, gpu::Buffer& buffer, VkDeviceSize bytes,
                  VkBufferUsageFlags usage) {
    bytes = std::max<VkDeviceSize>(bytes, 256);
    if (buffer && buffer.size() >= bytes) return false;
    buffer = ctx.createBuffer(bytes, usage, gpu::MemoryKind::DeviceLocal);
    return true;
}

}  // namespace

Renderer::Renderer(gpu::Context& context, RendererOptions options)
    : ctx_(context), options_(std::move(options)) {
    VkDevice device = ctx_.device();

    // Descriptor set layout: design §6.7 (bindings 2..8 adapted by ADR-0025).
    std::array<VkDescriptorSetLayoutBinding, kBindingCount> bindings{};
    for (uint32_t i = 0; i < kBindingCount; ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    }
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layoutInfo.bindingCount = kBindingCount;
    layoutInfo.pBindings = bindings.data();
    gpu::check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &setLayout_),
               "vkCreateDescriptorSetLayout");

    std::array<VkDescriptorPoolSize, 3> sizes{{{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2},
                                               {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
                                               {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 7}}};
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = static_cast<uint32_t>(sizes.size());
    poolInfo.pPoolSizes = sizes.data();
    gpu::check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool_), "vkCreateDescriptorPool");
    VkDescriptorSetAllocateInfo allocInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocInfo.descriptorPool = pool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &setLayout_;
    gpu::check(vkAllocateDescriptorSets(device, &allocInfo, &set_), "vkAllocateDescriptorSets");

    createPipeline();

    const VkBufferUsageFlags storage =
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    sceneBuffer_ = ctx_.createBuffer(sizeof(gpu::Scene),
                                     VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                                         VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                     gpu::MemoryKind::DeviceLocal);
    modelBuffer_ = ctx_.createBuffer(sizeof(gpu::ModelInstance) * gpu::kMaxModels, storage,
                                     gpu::MemoryKind::DeviceLocal);
    lightBuffer_ = ctx_.createBuffer(sizeof(gpu::PointLight) * gpu::kMaxPointLights, storage,
                                     gpu::MemoryKind::DeviceLocal);
    ensureBuffer(ctx_, materialBuffer_, 0, storage);
    ensureBuffer(ctx_, occupancyBuffer_, 0, storage);
    ensureBuffer(ctx_, brickBuffer_, 0, storage);
    ensureBuffer(ctx_, keyBuffer_, 0, storage);
    ensureBuffer(ctx_, valueBuffer_, 0, storage);
    ctx_.setName(VK_OBJECT_TYPE_BUFFER, reinterpret_cast<uint64_t>(sceneBuffer_.handle()), "scene");

    if (ctx_.timestampsSupported()) {
        VkQueryPoolCreateInfo q{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        q.queryType = VK_QUERY_TYPE_TIMESTAMP;
        q.queryCount = kFramesInFlight * 2;
        gpu::check(vkCreateQueryPool(device, &q, nullptr, &queries_), "vkCreateQueryPool");
    }
}

Renderer::~Renderer() {
    VkDevice device = ctx_.device();
    vkDeviceWaitIdle(device);
    if (queries_) vkDestroyQueryPool(device, queries_, nullptr);
    if (pipeline_) vkDestroyPipeline(device, pipeline_, nullptr);
    if (pipelineLayout_) vkDestroyPipelineLayout(device, pipelineLayout_, nullptr);
    if (pool_) vkDestroyDescriptorPool(device, pool_, nullptr);
    if (setLayout_) vkDestroyDescriptorSetLayout(device, setLayout_, nullptr);
}

void Renderer::createPipeline() {
    VkDevice device = ctx_.device();
    VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(gpu::Frame)};
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &setLayout_;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &push;
    gpu::check(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &pipelineLayout_),
               "vkCreatePipelineLayout");

    VkShaderModule module = ctx_.loadShaderModule(options_.shaderDir / "trace.comp.spv");
    const VkBool32 reflections = options_.reflections ? VK_TRUE : VK_FALSE;
    VkSpecializationMapEntry entry{0, 0, sizeof(VkBool32)};
    VkSpecializationInfo spec{1, &entry, sizeof(VkBool32), &reflections};
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = module;
    info.stage.pName = "main";
    info.stage.pSpecializationInfo = &spec;
    info.layout = pipelineLayout_;
    const VkResult result =
        vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline_);
    vkDestroyShaderModule(device, module, nullptr);
    gpu::check(result, "vkCreateComputePipelines");
    ctx_.setName(VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<uint64_t>(pipeline_), "trace.comp");
}

void Renderer::setResolution(VkExtent2D extent) {
    extent.width = std::max(extent.width, 8u);
    extent.height = std::max(extent.height, 8u);
    if (extent.width == extent_.width && extent.height == extent_.height && sceneImage_) return;
    vkDeviceWaitIdle(ctx_.device());
    extent_ = extent;
    sceneImage_ = ctx_.createImage(extent, VK_FORMAT_R8G8B8A8_UNORM,
                                   VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    accumImage_ = ctx_.createImage(extent, VK_FORMAT_R32G32B32A32_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT);
    ctx_.setName(VK_OBJECT_TYPE_IMAGE, reinterpret_cast<uint64_t>(sceneImage_.handle()), "sceneImage");
    ctx_.setName(VK_OBJECT_TYPE_IMAGE, reinterpret_cast<uint64_t>(accumImage_.handle()), "accumulation");

    // Both images live in GENERAL for their whole life (design §6.2).
    ctx_.immediateSubmit([&](VkCommandBuffer cmd) {
        std::array<VkImageMemoryBarrier2, 2> barriers{};
        const std::array<VkImage, 2> images{sceneImage_.handle(), accumImage_.handle()};
        for (size_t i = 0; i < 2; ++i) {
            barriers[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            barriers[i].srcStageMask = VK_PIPELINE_STAGE_2_NONE;
            barriers[i].dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            barriers[i].dstAccessMask =
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
            barriers[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            barriers[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
            barriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barriers[i].image = images[i];
            barriers[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        }
        VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dep.imageMemoryBarrierCount = 2;
        dep.pImageMemoryBarriers = barriers.data();
        vkCmdPipelineBarrier2(cmd, &dep);
    });
    writeDescriptors();
    ++outputGeneration_;
    resetNext_ = true;
}

void Renderer::writeDescriptors() {
    std::array<VkDescriptorImageInfo, 2> images{{{VK_NULL_HANDLE, sceneImage_.view(),
                                                  VK_IMAGE_LAYOUT_GENERAL},
                                                 {VK_NULL_HANDLE, accumImage_.view(),
                                                  VK_IMAGE_LAYOUT_GENERAL}}};
    const std::array<const gpu::Buffer*, kBindingCount - 2> buffers{
        &sceneBuffer_, &modelBuffer_,  &materialBuffer_, &occupancyBuffer_,
        &brickBuffer_, &keyBuffer_,    &valueBuffer_,    &lightBuffer_};
    std::array<VkDescriptorBufferInfo, kBindingCount - 2> bufferInfos{};
    std::array<VkWriteDescriptorSet, kBindingCount> writes{};
    for (uint32_t i = 0; i < kBindingCount; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = set_;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        if (i < 2) {
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            writes[i].pImageInfo = &images[i];
        } else {
            bufferInfos[i - 2] = {buffers[i - 2]->handle(), 0, VK_WHOLE_SIZE};
            writes[i].descriptorType =
                i == 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[i].pBufferInfo = &bufferInfos[i - 2];
        }
    }
    vkUpdateDescriptorSets(ctx_.device(), kBindingCount, writes.data(), 0, nullptr);
}

void Renderer::prepare(const SceneView& view, const AssetRegistry& assets) {
    bool changed = view.models.size() != uploaded_.size();
    for (size_t i = 0; !changed && i < view.models.size(); ++i) {
        const VoxelModel* model = assets.get(view.models[i].handle);
        changed = !(uploaded_[i].handle == view.models[i].handle) || model == nullptr ||
                  uploaded_[i].revision != model->revision;
    }
    if (changed) uploadModels(view, assets);
}

void Renderer::uploadModels(const SceneView& view, const AssetRegistry& assets) {
    // Pack every visible model's data into the shared buffers back to back.
    std::vector<gpu::Material> materials;
    std::vector<uint32_t> occupancy, bricks, keys, values;
    std::vector<Uploaded> uploaded;
    for (const ModelView& mv : view.models) {
        const VoxelModel* m = assets.get(mv.handle);
        if (m == nullptr) continue;
        Uploaded u;
        u.handle = mv.handle;
        u.revision = m->revision;
        u.pivot = m->pivot;
        gpu::ModelInstance& g = u.layout;
        g.dims = m->dims;
        g.cellSize = m->cellSize;
        g.brickDims = m->dims / gpu::kBrick;
        g.occupancyOffset = static_cast<uint32_t>(occupancy.size());
        g.brickOffset = static_cast<uint32_t>(bricks.size());
        g.tableOffset = static_cast<uint32_t>(keys.size());
        g.tableMask = static_cast<uint32_t>(m->tableKeys.size() - 1);
        g.materialOffset = static_cast<uint32_t>(materials.size());
        g.materialCount = static_cast<uint32_t>(m->materials.size());
        occupancy.insert(occupancy.end(), m->occupancy.begin(), m->occupancy.end());
        bricks.insert(bricks.end(), m->brickCounts.begin(), m->brickCounts.end());
        keys.insert(keys.end(), m->tableKeys.begin(), m->tableKeys.end());
        // The GPU table maps position -> material directly (cube index is CPU-only).
        for (uint32_t cube : m->tableValues) {
            values.push_back(cube == kNoCube ? gpu::kNoMaterial : m->cubes[cube].material);
        }
        materials.insert(materials.end(), m->materials.begin(), m->materials.end());
        uploaded.push_back(u);
    }

    vkDeviceWaitIdle(ctx_.device());  // old buffers may still be read by frames in flight
    const VkBufferUsageFlags storage =
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    auto bytes = [](const auto& v) { return static_cast<VkDeviceSize>(v.size() * sizeof(v[0])); };
    ensureBuffer(ctx_, materialBuffer_, bytes(materials), storage);
    ensureBuffer(ctx_, occupancyBuffer_, bytes(occupancy), storage);
    ensureBuffer(ctx_, brickBuffer_, bytes(bricks), storage);
    ensureBuffer(ctx_, keyBuffer_, bytes(keys), storage);
    ensureBuffer(ctx_, valueBuffer_, bytes(values), storage);

    const VkDeviceSize total =
        bytes(materials) + bytes(occupancy) + bytes(bricks) + bytes(keys) + bytes(values);
    if (total > 0) {
        gpu::Buffer staging =
            ctx_.createBuffer(total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, gpu::MemoryKind::Upload);
        auto* dst = static_cast<uint8_t*>(staging.mapped());
        struct Copy {
            VkBuffer target;
            VkDeviceSize offset;
            VkDeviceSize size;
        };
        std::vector<Copy> copies;
        VkDeviceSize offset = 0;
        auto stage = [&](const auto& v, const gpu::Buffer& target) {
            const VkDeviceSize n = bytes(v);
            if (n == 0) return;
            std::memcpy(dst + offset, v.data(), n);
            copies.push_back({target.handle(), offset, n});
            offset += n;
        };
        stage(materials, materialBuffer_);
        stage(occupancy, occupancyBuffer_);
        stage(bricks, brickBuffer_);
        stage(keys, keyBuffer_);
        stage(values, valueBuffer_);
        ctx_.immediateSubmit([&](VkCommandBuffer cmd) {
            for (const Copy& c : copies) {
                VkBufferCopy region{c.offset, 0, c.size};
                vkCmdCopyBuffer(cmd, staging.handle(), c.target, 1, &region);
            }
        });
    }
    uploaded_ = std::move(uploaded);
    writeDescriptors();
    resetNext_ = true;
}

void Renderer::record(VkCommandBuffer cmd, const SceneView& view, uint32_t frameSlot) {
    if (!sceneImage_) throw std::runtime_error("Renderer::setResolution was not called");

    // ---- per-frame data -------------------------------------------------------------
    gpu::Frame frame{};
    const CameraView& cam = view.camera;
    frame.camPos = cam.position;
    frame.camRight = cam.right;
    frame.camUp = cam.up;
    frame.camForward = cam.forward;
    frame.tanHalfFovY = std::tan(0.5f * cam.fovY);
    frame.aspect = static_cast<float>(extent_.width) / static_cast<float>(extent_.height);
    frame.maxDistance = cam.maxDistance;

    gpu::Scene scene = view.scene;
    std::vector<gpu::ModelInstance> models;
    for (size_t i = 0; i < view.models.size() && i < uploaded_.size(); ++i) {
        gpu::ModelInstance g = uploaded_[i].layout;
        // cell coordinates -> world: worldFromModel * translate(-pivot) * scale(cellSize).
        g.worldFromLocal = glm::translate(view.models[i].worldFromModel, -uploaded_[i].pivot);
        g.worldFromLocal = glm::scale(g.worldFromLocal, glm::vec3(g.cellSize));
        g.localFromWorld = glm::inverse(g.worldFromLocal);
        g.entityIndex = view.models[i].entityIndex;
        models.push_back(g);
    }
    scene.modelCount = static_cast<uint32_t>(models.size());

    const bool sceneChanged =
        std::memcmp(&scene, &lastScene_, sizeof(scene)) != 0 || models.size() != lastModels_.size() ||
        (!models.empty() &&
         std::memcmp(models.data(), lastModels_.data(), models.size() * sizeof(models[0])) != 0);
    gpu::Frame cameraOnly = frame;
    gpu::Frame lastCameraOnly = lastFrame_;
    cameraOnly.sampleIndex = lastCameraOnly.sampleIndex = 0;
    cameraOnly.frameIndex = lastCameraOnly.frameIndex = 0;
    cameraOnly.jitter = lastCameraOnly.jitter = glm::vec2(0.0f);
    cameraOnly.resetAccum = lastCameraOnly.resetAccum = 0;
    const bool cameraChanged = std::memcmp(&cameraOnly, &lastCameraOnly, sizeof(frame)) != 0;
    if (sceneChanged || cameraChanged) resetNext_ = true;
    if (resetNext_) sampleIndex_ = 0;

    queriesWritten_[frameSlot] = false;
    if (!resetNext_ && sampleIndex_ >= options_.maxSamples) return;  // converged; image stays

    frame.frameIndex = frameCounter_++;
    frame.sampleIndex = sampleIndex_;
    frame.resetAccum = resetNext_ ? 1u : 0u;
    frame.jitter = sampleIndex_ == 0
                       ? glm::vec2(0.0f)
                       : glm::vec2(halton(sampleIndex_, 2) - 0.5f, halton(sampleIndex_, 3) - 0.5f);

    // ---- record -----------------------------------------------------------------------
    // Previous frames' reads of the uniforms/images and ImGui's sampling of sceneImage
    // must finish before we overwrite them.
    globalBarrier(cmd,
                  VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                      VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                  VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT |
                      VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                  VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_SHADER_READ_BIT |
                      VK_ACCESS_2_SHADER_WRITE_BIT);
    vkCmdUpdateBuffer(cmd, sceneBuffer_.handle(), 0, sizeof(scene), &scene);
    if (!models.empty()) {
        vkCmdUpdateBuffer(cmd, modelBuffer_.handle(), 0, models.size() * sizeof(models[0]),
                          models.data());
    }
    if (!view.pointLights.empty()) {
        vkCmdUpdateBuffer(cmd, lightBuffer_.handle(), 0,
                          view.pointLights.size() * sizeof(gpu::PointLight),
                          view.pointLights.data());
    }
    globalBarrier(cmd, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                  VK_ACCESS_2_UNIFORM_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT);

    if (queries_) {
        vkCmdResetQueryPool(cmd, queries_, frameSlot * 2, 2);
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, queries_, frameSlot * 2);
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, 1, &set_, 0,
                            nullptr);
    vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(frame), &frame);
    vkCmdDispatch(cmd, (extent_.width + gpu::kLocalSize - 1) / gpu::kLocalSize,
                  (extent_.height + gpu::kLocalSize - 1) / gpu::kLocalSize, 1);
    if (queries_) {
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, queries_,
                             frameSlot * 2 + 1);
        queriesWritten_[frameSlot] = true;
    }
    // sceneImage is next sampled by ImGui (fragment) or copied for readback.
    globalBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                  VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT);

    lastFrame_ = frame;
    lastScene_ = scene;
    lastModels_ = std::move(models);
    resetNext_ = false;
    ++sampleIndex_;
}

void Renderer::recordReadback(VkCommandBuffer cmd, VkBuffer destination) const {
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {extent_.width, extent_.height, 1};
    vkCmdCopyImageToBuffer(cmd, sceneImage_.handle(), VK_IMAGE_LAYOUT_GENERAL, destination, 1,
                           &region);
    globalBarrier(cmd, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
}

double Renderer::gpuMilliseconds(uint32_t frameSlot) {
    if (!queries_ || !queriesWritten_[frameSlot]) return -1.0;
    uint64_t ticks[2] = {0, 0};
    const VkResult r = vkGetQueryPoolResults(ctx_.device(), queries_, frameSlot * 2, 2,
                                             sizeof(ticks), ticks, sizeof(uint64_t),
                                             VK_QUERY_RESULT_64_BIT);
    if (r != VK_SUCCESS) return -1.0;
    return static_cast<double>(ticks[1] - ticks[0]) * ctx_.timestampPeriodNs() / 1.0e6;
}

}  // namespace vx::render
