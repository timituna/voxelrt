#include "render/renderer.h"

#include "core/log.h"
#include "gpu/barrier.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <iterator>
#include <span>

namespace vx::render {
namespace {

using gpu::kBrick;
using gpu::kEditChunk;

constexpr uint32_t kBricksPerChunk = kEditChunk / kBrick;
constexpr VkDeviceSize kChunkBytes = VkDeviceSize(kEditChunk) * kEditChunk * kEditChunk;
constexpr VkDeviceSize kChunkOccupancyBytes = VkDeviceSize(kBricksPerChunk) * kBricksPerChunk * kBricksPerChunk;

constexpr VkDeviceSize kUploadBudgetPerFrame = 8ull << 20; // design 9: the rest carries over
constexpr VkDeviceSize kWholeVolumeBatch = 32ull << 20;

constexpr gpu::Access kComputeRead{VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                                       VK_ACCESS_2_UNIFORM_READ_BIT};
constexpr gpu::Access kComputeReadWrite{VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                        VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
constexpr gpu::Access kComputeWrite{VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
constexpr gpu::Access kFragmentRead{VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
constexpr gpu::Access kTransferWrite{VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};

// Copies one edge^3 block out of a grid with x-major rows into tightly packed staging memory.
void packBlock(std::span<const uint8_t> source, glm::uvec3 gridSize, glm::uvec3 origin, uint32_t edge, std::byte* out) {
    for (uint32_t z = 0; z < edge; ++z) {
        for (uint32_t y = 0; y < edge; ++y) {
            const std::size_t row =
                origin.x + std::size_t(gridSize.x) * ((origin.y + y) + std::size_t(gridSize.y) * (origin.z + z));
            std::memcpy(out, &source[row], edge);
            out += edge;
        }
    }
}

VkBufferImageCopy blockRegion(VkDeviceSize bufferOffset, glm::uvec3 origin, uint32_t edge) {
    VkBufferImageCopy region{};
    region.bufferOffset = bufferOffset;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageOffset = {int32_t(origin.x), int32_t(origin.y), int32_t(origin.z)};
    region.imageExtent = {edge, edge, edge};
    return region;
}

struct ChunkCopies {
    std::vector<VkBufferImageCopy> cells, occupancy;

    void add(const VolumeView& volume, ChunkCoord chunk, VkDeviceSize offset, std::byte* memory) {
        const glm::uvec3 c{chunk.x, chunk.y, chunk.z};
        packBlock(volume.cells, volume.capacity, c * kEditChunk, kEditChunk, memory);
        packBlock(volume.occupancy, volume.capacity / kBrick, c * kBricksPerChunk, kBricksPerChunk, memory + kChunkBytes);
        cells.push_back(blockRegion(offset, c * kEditChunk, kEditChunk));
        occupancy.push_back(blockRegion(offset + kChunkBytes, c * kBricksPerChunk, kBricksPerChunk));
    }
    void record(VkCommandBuffer cmd, VkBuffer source, const gpu::Image& cellImage, const gpu::Image& occupancyImage) const {
        vkCmdCopyBufferToImage(cmd, source, cellImage.handle(), VK_IMAGE_LAYOUT_GENERAL, uint32_t(cells.size()), cells.data());
        vkCmdCopyBufferToImage(cmd, source, occupancyImage.handle(), VK_IMAGE_LAYOUT_GENERAL, uint32_t(occupancy.size()),
                               occupancy.data());
    }
};

bool isChunkEmpty(const VolumeView& volume, ChunkCoord chunk) {
    std::array<std::byte, kChunkOccupancyBytes> bricks;
    packBlock(volume.occupancy, volume.capacity / kBrick,
              glm::uvec3{chunk.x, chunk.y, chunk.z} * kBricksPerChunk, kBricksPerChunk, bricks.data());
    return std::all_of(bricks.begin(), bricks.end(), [](std::byte b) { return b == std::byte{0}; });
}

template <class T> bool sameBytes(const T& a, const T& b) {
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}

// Sub-pixel camera offset of sample i. The first sample goes through the pixel centre.
glm::vec2 jitterFor(uint32_t sample) {
    const auto unit = [](uint32_t v) { return static_cast<float>(v >> 8) / 16777216.0f; };
    return {unit(sample * 3242174889u + (1u << 31)) - 0.5f, unit(sample * 2447445414u + (1u << 31)) - 0.5f};
}

} // namespace

Renderer::Renderer(gpu::Context& context, const RendererDesc& desc)
    : context_(context),
      shaderPath_(desc.shaderDir / (desc.debugPrintf ? "trace.printf.comp.spv" : "trace.comp.spv")),
      extent_(desc.extent), settings_(desc.settings), staging_(context, kUploadBudgetPerFrame) {
    createPipelineLayout();
    pipeline_ = createPipeline();
    shaderTime_ = std::filesystem::last_write_time(shaderPath_);

    const auto deviceBuffer = [&](VkDeviceSize size, VkBufferUsageFlags usage, const char* name) {
        return gpu::Buffer(context_, {.size = size,
                                      .usage = usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                      .memory = gpu::Memory::Device,
                                      .name = name});
    };
    sceneBuffer_ = deviceBuffer(sizeof(gpu::Scene), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, "scene");
    lightBuffer_ = deviceBuffer(sizeof(gpu::PointLight) * gpu::kMaxPointLights, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "point lights");
    modelBuffer_ = deviceBuffer(sizeof(gpu::ModelInstance) * gpu::kMaxModels, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "model instances");
    context_.submitImmediate([&](VkCommandBuffer cmd) {
        vkCmdFillBuffer(cmd, sceneBuffer_.handle(), 0, VK_WHOLE_SIZE, 0);
        vkCmdFillBuffer(cmd, lightBuffer_.handle(), 0, VK_WHOLE_SIZE, 0);
        vkCmdFillBuffer(cmd, modelBuffer_.handle(), 0, VK_WHOLE_SIZE, 0);
        gpu::memoryBarrier(cmd, kTransferWrite, kComputeRead);
    });

    createRenderImages();
    createVolume(glm::uvec3(kEditChunk)); // a small empty volume, so the descriptor set is always valid
    writeDescriptors();
}

void Renderer::createPipelineLayout() {
    const VkDevice device = context_.device();

    VkSamplerCreateInfo samplerInfo{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samplerInfo.magFilter = VK_FILTER_NEAREST;
    samplerInfo.minFilter = VK_FILTER_NEAREST;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler = VK_NULL_HANDLE;
    gpu::check(vkCreateSampler(device, &samplerInfo, nullptr, &sampler), "create sampler");
    sampler_ = gpu::UniqueSampler(device, sampler);
    context_.setName(VK_OBJECT_TYPE_SAMPLER, sampler, "voxel sampler");

    constexpr std::array<VkDescriptorType, 7> kTypes{
        VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,         VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    std::vector<VkDescriptorPoolSize> poolSizes;
    for (uint32_t i = 0; i < kTypes.size(); ++i) {
        bindings.push_back({i, kTypes[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
        poolSizes.push_back({kTypes[i], 1});
    }
    VkDescriptorSetLayoutCreateInfo setInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    setInfo.pBindings = bindings.data();
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    gpu::check(vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout), "create descriptor set layout");
    setLayout_ = gpu::UniqueDescriptorSetLayout(device, setLayout);
    context_.setName(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, setLayout, "trace set layout");

    const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(gpu::Frame)};
    VkPipelineLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &setLayout;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    gpu::check(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout), "create pipeline layout");
    pipelineLayout_ = gpu::UniquePipelineLayout(device, layout);
    context_.setName(VK_OBJECT_TYPE_PIPELINE_LAYOUT, layout, "trace pipeline layout");

    VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();
    VkDescriptorPool pool = VK_NULL_HANDLE;
    gpu::check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool), "create descriptor pool");
    descriptorPool_ = gpu::UniqueDescriptorPool(device, pool);
    context_.setName(VK_OBJECT_TYPE_DESCRIPTOR_POOL, pool, "trace descriptor pool");

    VkDescriptorSetAllocateInfo allocateInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocateInfo.descriptorPool = pool;
    allocateInfo.descriptorSetCount = 1;
    allocateInfo.pSetLayouts = &setLayout;
    gpu::check(vkAllocateDescriptorSets(device, &allocateInfo, &set_), "allocate descriptor set");
    context_.setName(VK_OBJECT_TYPE_DESCRIPTOR_SET, set_, "trace set");
}

gpu::UniquePipeline Renderer::createPipeline() const {
    const gpu::UniqueShaderModule module = gpu::loadShaderModule(context_, shaderPath_);
    const std::array<gpu::SpecConstant, 2> constants{{
        {0, 0},                      // MAX_BOUNCES: direct lighting only in v1/v2
        {1, settings_.reflections ? 1u : 0u}, // REFLECTIONS
    }};
    return gpu::createComputePipeline(context_, pipelineLayout_.get(), module.get(), constants, "trace pipeline");
}

void Renderer::createRenderImages() {
    const VkExtent3D extent{extent_.width, extent_.height, 1};
    sceneImage_ = gpu::Image(context_, {.extent = extent,
                                        .type = VK_IMAGE_TYPE_2D,
                                        .format = VK_FORMAT_R8G8B8A8_UNORM,
                                        .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                        .name = "sceneImage"});
    accumulation_ = gpu::Image(context_, {.extent = extent,
                                          .type = VK_IMAGE_TYPE_2D,
                                          .format = VK_FORMAT_R32G32B32A32_SFLOAT,
                                          .usage = VK_IMAGE_USAGE_STORAGE_BIT,
                                          .name = "accumulation"});
    resetAccumulation_ = true;
}

void Renderer::createVolume(glm::uvec3 capacity) {
    const auto volumeImage = [&](glm::uvec3 size, const char* name) {
        return gpu::Image(context_, {.extent = {size.x, size.y, size.z},
                                     .type = VK_IMAGE_TYPE_3D,
                                     .format = VK_FORMAT_R8_UINT,
                                     .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                     .name = name});
    };
    volume_ = {}; // free the old images first: both may not fit at once
    volume_.cells = volumeImage(capacity, "voxel cells");
    volume_.occupancy = volumeImage(capacity / kBrick, "voxel occupancy");
    volume_.capacity = capacity;
    context_.submitImmediate([&](VkCommandBuffer cmd) {
        const VkClearColorValue zero{};
        const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        for (const gpu::Image* image : {&volume_.cells, &volume_.occupancy}) {
            vkCmdClearColorImage(cmd, image->handle(), VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &all);
            gpu::imageBarrier(cmd, image->handle(), kTransferWrite, kComputeRead);
        }
    });
}

void Renderer::writeDescriptors() {
    const auto imageInfo = [](VkSampler sampler, const gpu::Image& image) {
        return VkDescriptorImageInfo{sampler, image.view(), VK_IMAGE_LAYOUT_GENERAL};
    };
    const std::array<VkDescriptorImageInfo, 4> images{
        imageInfo(VK_NULL_HANDLE, sceneImage_), imageInfo(VK_NULL_HANDLE, accumulation_),
        imageInfo(sampler_.get(), volume_.cells), imageInfo(sampler_.get(), volume_.occupancy)};
    const std::array<VkDescriptorBufferInfo, 3> buffers{{{sceneBuffer_.handle(), 0, VK_WHOLE_SIZE},
                                                         {lightBuffer_.handle(), 0, VK_WHOLE_SIZE},
                                                         {modelBuffer_.handle(), 0, VK_WHOLE_SIZE}}};
    std::array<VkWriteDescriptorSet, 7> writes{};
    for (uint32_t binding = 0; binding < writes.size(); ++binding) {
        VkWriteDescriptorSet& write = writes[binding];
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = set_;
        write.dstBinding = binding;
        write.descriptorCount = 1;
        if (binding < 4) {
            write.descriptorType =
                binding < 2 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &images[binding];
        } else {
            write.descriptorType = binding == 4 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.pBufferInfo = &buffers[binding - 4];
        }
    }
    vkUpdateDescriptorSets(context_.device(), static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

void Renderer::setExtent(VkExtent2D extent) {
    if (extent.width == extent_.width && extent.height == extent_.height) return;
    context_.waitIdle();
    extent_ = extent;
    sceneImage_ = {};
    accumulation_ = {};
    createRenderImages();
    writeDescriptors();
}

void Renderer::apply(const RenderSettings& settings) {
    if (settings == settings_) return;
    const bool newPipeline = settings.reflections != settings_.reflections;
    settings_ = settings;
    resetAccumulation_ = true;
    if (!newPipeline) return; // values the shader reads every frame
    gpu::UniquePipeline fresh = createPipeline();
    context_.waitIdle();
    pipeline_ = std::move(fresh);
}

void Renderer::uploadWholeVolume(const VolumeView& volume) {
    constexpr VkDeviceSize kSlot = kChunkBytes + kChunkOccupancyBytes;
    constexpr uint32_t kChunksPerBatch = static_cast<uint32_t>(kWholeVolumeBatch / kSlot);
    std::vector<ChunkCoord> chunks; // only those with content: the image was cleared before
    const glm::uvec3 count = (volume.dims + kEditChunk - 1u) / kEditChunk;
    for (uint32_t z = 0; z < count.z; ++z)
        for (uint32_t y = 0; y < count.y; ++y)
            for (uint32_t x = 0; x < count.x; ++x)
                if (!isChunkEmpty(volume, {x, y, z})) chunks.push_back({x, y, z});
    if (chunks.empty()) return;

    const gpu::Buffer staging(context_, {.size = std::min<VkDeviceSize>(chunks.size(), kChunksPerBatch) * kSlot,
                                         .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                         .memory = gpu::Memory::Upload,
                                         .name = "volume upload"});
    for (std::size_t begin = 0; begin < chunks.size(); begin += kChunksPerBatch) {
        const std::size_t end = std::min(chunks.size(), begin + kChunksPerBatch);
        ChunkCopies copies;
        for (std::size_t i = begin; i < end; ++i) {
            const VkDeviceSize offset = (i - begin) * kSlot;
            copies.add(volume, chunks[i], offset, staging.mapped() + offset);
        }
        staging.flush(0, VK_WHOLE_SIZE);
        context_.submitImmediate([&](VkCommandBuffer cmd) {
            gpu::memoryBarrier(cmd, {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_NONE}, kTransferWrite);
            copies.record(cmd, staging.handle(), volume_.cells, volume_.occupancy);
            gpu::memoryBarrier(cmd, kTransferWrite, kComputeRead);
        });
    }
}

void Renderer::prepare(SceneView& view) {
    if (!view.volume) {
        problem_.clear();
        return;
    }
    VolumeView& wanted = *view.volume;
    if (wanted.asset == volume_.asset && wanted.capacity == volume_.capacity && wanted.dims == volume_.dims) {
        if (!problem_.empty()) return; // nothing on the GPU to update
        std::vector<ChunkCoord> merged;
        std::set_union(pending_.begin(), pending_.end(), wanted.dirtyChunks.begin(), wanted.dirtyChunks.end(),
                       std::back_inserter(merged));
        pending_ = std::move(merged);
        return;
    }

    // Another model or another size: full upload (design 5.7).
    context_.waitIdle();
    pending_.clear();
    problem_.clear();
    resetAccumulation_ = true;
    const uint32_t limit = context_.limits().maxImageDimension3D;
    try {
        if (glm::any(glm::greaterThan(wanted.capacity, glm::uvec3(limit))))
            throw gpu::Error(std::format("this GPU supports 3D images up to {} per side", limit));
        createVolume(wanted.capacity);
        writeDescriptors();
        uploadWholeVolume(wanted);
    } catch (const gpu::Error& error) {
        // Most likely out of memory after growing a model. Keep running and say why nothing is shown.
        problem_ = std::format("cannot show the {} x {} x {} model: {}", wanted.dims.x, wanted.dims.y, wanted.dims.z,
                               error.what());
        log::error("{}", problem_);
        createVolume(glm::uvec3(kEditChunk));
        writeDescriptors();
    }
    volume_.asset = wanted.asset;
    volume_.capacity = wanted.capacity;
    volume_.dims = wanted.dims;
}

bool Renderer::recordUploads(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view) {
    staging_.beginFrame(frameSlot);
    if (pending_.empty() || !view.volume || !problem_.empty()) return false;

    ChunkCopies copies;
    std::size_t done = 0;
    while (done < pending_.size()) {
        const auto slice = staging_.allocate(kChunkBytes + kChunkOccupancyBytes);
        if (!slice) break; // over budget: the rest goes into the next frame
        copies.add(*view.volume, pending_[done], slice->offset, slice->data);
        ++done;
    }
    staging_.endFrame();
    pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(done));

    for (const gpu::Image* image : {&volume_.cells, &volume_.occupancy})
        gpu::imageBarrier(cmd, image->handle(), kComputeRead, kTransferWrite);
    copies.record(cmd, staging_.buffer(), volume_.cells, volume_.occupancy);
    for (const gpu::Image* image : {&volume_.cells, &volume_.occupancy})
        gpu::imageBarrier(cmd, image->handle(), kTransferWrite, kComputeRead);
    return true;
}

bool Renderer::recordBufferUpdates(VkCommandBuffer cmd, const SceneView& view, uint32_t modelCount) {
    gpu::Scene scene = view.scene;
    scene.modelCount = modelCount;
    scene.maxSteps = settings_.maxSteps;
    const std::vector<gpu::ModelInstance> models(view.instances.begin(), view.instances.begin() + modelCount);

    const bool sceneChanged = !sameBytes(scene, uploadedScene_);
    const bool lightsChanged = !sameBytes(view.pointLights, uploadedLights_);
    const bool modelsChanged =
        models.size() != uploadedModels_.size() ||
        !std::equal(models.begin(), models.end(), uploadedModels_.begin(), sameBytes<gpu::ModelInstance>);
    if (!sceneChanged && !lightsChanged && !modelsChanged) return false;

    gpu::memoryBarrier(cmd, kComputeRead, kTransferWrite); // the previous frame may still be reading
    if (sceneChanged) vkCmdUpdateBuffer(cmd, sceneBuffer_.handle(), 0, sizeof(scene), &scene);
    if (lightsChanged) vkCmdUpdateBuffer(cmd, lightBuffer_.handle(), 0, sizeof(view.pointLights), view.pointLights.data());
    if (modelsChanged && !models.empty())
        vkCmdUpdateBuffer(cmd, modelBuffer_.handle(), 0, models.size() * sizeof(gpu::ModelInstance), models.data());
    gpu::memoryBarrier(cmd, kTransferWrite, kComputeRead);

    uploadedScene_ = scene;
    uploadedLights_ = view.pointLights;
    uploadedModels_ = models;
    return true;
}

void Renderer::record(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view, gpu::GpuTimer& timer) {
    const uint32_t modelCount = problem_.empty() ? static_cast<uint32_t>(view.instances.size()) : 0;

    // a. upload
    const bool chunksChanged = recordUploads(cmd, frameSlot, view);
    const bool buffersChanged = recordBufferUpdates(cmd, view, modelCount);
    timer.endPass(cmd, frameSlot, "upload");

    if (chunksChanged || buffersChanged || view.camera != lastCamera_) resetAccumulation_ = true;
    lastCamera_ = view.camera;
    if (resetAccumulation_) sampleCount_ = 0;

    // b. trace
    gpu::Frame frame{};
    frame.camPos = view.camera.position;
    frame.camRight = view.camera.right;
    frame.camUp = view.camera.up;
    frame.camForward = view.camera.forward;
    frame.tanHalfFovY = std::tan(view.camera.fovY * 0.5f);
    frame.aspect = static_cast<float>(extent_.width) / static_cast<float>(extent_.height);
    frame.maxDistance = view.camera.maxDistance;
    frame.frameIndex = frameIndex_++;
    frame.sampleIndex = sampleCount_;
    frame.resetAccum = resetAccumulation_ ? 1u : 0u;
    frame.jitter = jitterFor(sampleCount_);

    // The previous frame's GUI pass may still sample sceneImage; its trace wrote both images.
    gpu::imageBarrier(cmd, sceneImage_.handle(),
                      {kFragmentRead.stage | kComputeWrite.stage, kFragmentRead.access | kComputeWrite.access},
                      kComputeWrite);
    gpu::imageBarrier(cmd, accumulation_.handle(), kComputeReadWrite, kComputeReadWrite);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_.get());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_.get(), 0, 1, &set_, 0, nullptr);
    vkCmdPushConstants(cmd, pipelineLayout_.get(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(frame), &frame);
    vkCmdDispatch(cmd, (extent_.width + gpu::kLocalSize - 1) / gpu::kLocalSize,
                  (extent_.height + gpu::kLocalSize - 1) / gpu::kLocalSize, 1);

    gpu::imageBarrier(cmd, sceneImage_.handle(), kComputeWrite, kFragmentRead);
    timer.endPass(cmd, frameSlot, "trace");

    resetAccumulation_ = false;
    ++sampleCount_;
}

bool Renderer::reloadShaderIfChanged() {
    const auto now = std::chrono::steady_clock::now();
    if (now < nextShaderCheck_) return false;
    nextShaderCheck_ = now + std::chrono::milliseconds(300);

    std::error_code error;
    const auto time = std::filesystem::last_write_time(shaderPath_, error);
    if (error || time == shaderTime_) return false;
    shaderTime_ = time;
    try {
        gpu::UniquePipeline fresh = createPipeline();
        context_.waitIdle();
        pipeline_ = std::move(fresh);
    } catch (const gpu::Error& failure) {
        log::error("shader reload failed, keeping the old one: {}", failure.what());
        return false;
    }
    resetAccumulation_ = true;
    log::info("reloaded {}", shaderPath_.filename().string());
    return true;
}

} // namespace vx::render
