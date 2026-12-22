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
#include <tuple>

#include <glm/gtc/matrix_transform.hpp>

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
constexpr gpu::Access kHostRead{VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT};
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

// Descriptor set 0, in binding order (design v2 6.2).
struct Binding {
    VkDescriptorType type;
    uint32_t count = 1;
};
constexpr Binding kBindings[]{
    {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},                           // 0 scene image
    {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},                           // 1 accumulation
    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, gpu::kMaxModels}, // 2 voxel cells
    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, gpu::kMaxModels}, // 3 voxel occupancy
    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER},                          // 4 scene
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER},                          // 5 point lights
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER},                          // 6 model instances
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER},                          // 7 palettes
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER},                          // 8 materials
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER},                          // 9 pick results
};

struct ChunkCopies {
    std::vector<VkBufferImageCopy> cells, occupancy;

    void add(const ModelView& volume, ChunkCoord chunk, VkDeviceSize offset, std::byte* memory) {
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

bool isChunkEmpty(const ModelView& volume, ChunkCoord chunk) {
    std::array<std::byte, kChunkOccupancyBytes> bricks;
    packBlock(volume.occupancy, volume.capacity / kBrick,
              glm::uvec3{chunk.x, chunk.y, chunk.z} * kBricksPerChunk, kBricksPerChunk, bricks.data());
    return std::all_of(bricks.begin(), bricks.end(), [](std::byte b) { return b == std::byte{0}; });
}

template <class T> bool sameBytes(const T& a, const T& b) {
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}

// Uploads the part of `now` that differs from `before`. vkCmdUpdateBuffer takes at most 64 KiB.
template <class T> void updateChanged(VkCommandBuffer cmd, const gpu::Buffer& buffer, const std::vector<T>& before, const std::vector<T>& now) {
    std::size_t begin = 0, end = now.size();
    while (begin < end && sameBytes(before[begin], now[begin])) ++begin;
    while (end > begin && sameBytes(before[end - 1], now[end - 1])) --end;
    if (begin < end) vkCmdUpdateBuffer(cmd, buffer.handle(), begin * sizeof(T), (end - begin) * sizeof(T), &now[begin]);
}

template <class T> bool sameContents(const std::vector<T>& a, const std::vector<T>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), sameBytes<T>);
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
    pipelines_[0] = createPipeline(false);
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
    uploadedPalettes_.resize(std::size_t(gpu::kMaxModels) * gpu::kPaletteSize);
    uploadedMaterials_.resize(gpu::kMaxMaterials);
    paletteBuffer_ = deviceBuffer(uploadedPalettes_.size() * sizeof(uint32_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "palettes");
    materialBuffer_ = deviceBuffer(sizeof(gpu::Material) * gpu::kMaxMaterials, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "materials");
    pickBuffer_ = gpu::Buffer(context_, {.size = sizeof(gpu::PickResult) * gpu::kFramesInFlight,
                                         .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                         .memory = gpu::Memory::Readback,
                                         .name = "pick results"});
    context_.submitImmediate([&](VkCommandBuffer cmd) {
        for (const gpu::Buffer* buffer : {&sceneBuffer_, &lightBuffer_, &modelBuffer_, &paletteBuffer_, &materialBuffer_})
            vkCmdFillBuffer(cmd, buffer->handle(), 0, VK_WHOLE_SIZE, 0);
        gpu::memoryBarrier(cmd, kTransferWrite, kComputeRead);
    });

    createRenderImages();
    std::tie(emptyCells_, emptyOccupancy_) = createVolumeImages(glm::uvec3(kBrick), "empty");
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

    std::vector<VkDescriptorSetLayoutBinding> bindings;
    std::vector<VkDescriptorPoolSize> poolSizes;
    for (const Binding& binding : kBindings) {
        bindings.push_back({static_cast<uint32_t>(bindings.size()), binding.type, binding.count, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
        poolSizes.push_back({binding.type, binding.count});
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

gpu::UniquePipeline Renderer::createPipeline(bool transparency) const {
    const gpu::UniqueShaderModule module = gpu::loadShaderModule(context_, shaderPath_);
    const std::array<gpu::SpecConstant, 3> constants{{
        {0, 0},                               // MAX_BOUNCES: direct lighting only
        {1, settings_.reflections ? 1u : 0u}, // REFLECTIONS
        {2, transparency ? 1u : 0u},          // TRANSPARENCY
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

std::pair<gpu::Image, gpu::Image> Renderer::createVolumeImages(glm::uvec3 capacity, const std::string& name) {
    const auto volumeImage = [&](glm::uvec3 size, const std::string& label) {
        return gpu::Image(context_, {.extent = {size.x, size.y, size.z},
                                     .type = VK_IMAGE_TYPE_3D,
                                     .format = VK_FORMAT_R8_UINT,
                                     .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                     .name = label.c_str()});
    };
    std::pair<gpu::Image, gpu::Image> images{volumeImage(capacity, "cells: " + name),
                                             volumeImage(capacity / kBrick, "occupancy: " + name)};
    context_.submitImmediate([&](VkCommandBuffer cmd) {
        const VkClearColorValue zero{};
        const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        for (const gpu::Image* image : {&images.first, &images.second}) {
            vkCmdClearColorImage(cmd, image->handle(), VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &all);
            gpu::imageBarrier(cmd, image->handle(), kTransferWrite, kComputeRead);
        }
    });
    return images;
}

void Renderer::writeDescriptors() {
    const auto imageInfo = [](VkSampler sampler, const gpu::Image& image) {
        return VkDescriptorImageInfo{sampler, image.view(), VK_IMAGE_LAYOUT_GENERAL};
    };
    std::vector<VkDescriptorImageInfo> images{imageInfo(VK_NULL_HANDLE, sceneImage_), imageInfo(VK_NULL_HANDLE, accumulation_)};
    for (const Volume& volume : volumes_) images.push_back(imageInfo(sampler_.get(), volume.cells.view() ? volume.cells : emptyCells_));
    for (const Volume& volume : volumes_) images.push_back(imageInfo(sampler_.get(), volume.occupancy.view() ? volume.occupancy : emptyOccupancy_));
    std::vector<VkDescriptorBufferInfo> buffers;
    for (const gpu::Buffer* buffer : {&sceneBuffer_, &lightBuffer_, &modelBuffer_, &paletteBuffer_, &materialBuffer_, &pickBuffer_})
        buffers.push_back({buffer->handle(), 0, VK_WHOLE_SIZE});

    std::vector<VkWriteDescriptorSet> writes;
    const VkDescriptorImageInfo* nextImage = images.data();
    const VkDescriptorBufferInfo* nextBuffer = buffers.data();
    for (const Binding& binding : kBindings) {
        VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = set_;
        write.dstBinding = static_cast<uint32_t>(writes.size());
        write.descriptorCount = binding.count;
        write.descriptorType = binding.type;
        const bool isImage = binding.type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE || binding.type == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        if (isImage) {
            write.pImageInfo = nextImage;
            nextImage += binding.count;
        } else {
            write.pBufferInfo = nextBuffer;
            nextBuffer += binding.count;
        }
        writes.push_back(write);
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
    context_.waitIdle();
    pipelines_ = {}; // record() makes the one it needs
}

void Renderer::uploadWholeVolume(const Volume& volume, const ModelView& model) {
    constexpr VkDeviceSize kSlot = kChunkBytes + kChunkOccupancyBytes;
    constexpr uint32_t kChunksPerBatch = static_cast<uint32_t>(kWholeVolumeBatch / kSlot);
    std::vector<ChunkCoord> chunks; // only those with content: the images were cleared before
    const glm::uvec3 count = model.capacity / kEditChunk;
    for (uint32_t z = 0; z < count.z; ++z)
        for (uint32_t y = 0; y < count.y; ++y)
            for (uint32_t x = 0; x < count.x; ++x)
                if (!isChunkEmpty(model, {x, y, z})) chunks.push_back({x, y, z});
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
            copies.add(model, chunks[i], offset, staging.mapped() + offset);
        }
        staging.flush(0, VK_WHOLE_SIZE);
        context_.submitImmediate([&](VkCommandBuffer cmd) {
            gpu::memoryBarrier(cmd, {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_NONE}, kTransferWrite);
            copies.record(cmd, staging.handle(), volume.cells, volume.occupancy);
            gpu::memoryBarrier(cmd, kTransferWrite, kComputeRead);
        });
    }
}

Renderer::Volume* Renderer::volumeOf(Uuid asset) {
    const auto it = std::find_if(volumes_.begin(), volumes_.end(), [&](const Volume& v) { return v.asset == asset; });
    return it == volumes_.end() ? nullptr : &*it;
}

// A free array element, or else the one that has not been needed for the longest time.
Renderer::Volume& Renderer::freeVolume(uint64_t now) {
    Volume* best = nullptr;
    for (Volume& volume : volumes_) {
        if (volume.asset.isNull()) return volume;
        if (volume.lastUsed != now && (!best || volume.lastUsed < best->lastUsed)) best = &volume;
    }
    return *best; // exists: at most kMaxModels instances are visible, and this one has no volume yet
}

void Renderer::createVolume(Volume& volume, const ModelView& model) {
    volume = {}; // free the old images first: both may not fit at once
    volume.asset = model.asset;
    volume.capacity = model.capacity;
    volume.dims = model.dims;
    const uint32_t limit = context_.limits().maxImageDimension3D;
    try {
        if (glm::any(glm::greaterThan(model.capacity, glm::uvec3(limit))))
            throw gpu::Error(std::format("this GPU supports 3D images up to {} per side", limit));
        std::tie(volume.cells, volume.occupancy) = createVolumeImages(model.capacity, toString(model.asset));
        uploadWholeVolume(volume, model);
    } catch (const gpu::Error& error) {
        // Most likely out of memory. Keep running and say what is not shown.
        volume.cells = {};
        volume.occupancy = {};
        volume.problem = std::format("cannot show a {} x {} x {} model: {}", model.dims.x, model.dims.y, model.dims.z, error.what());
        log::error("{}", volume.problem);
    }
}

void Renderer::prepare(SceneView& view) {
    const uint64_t now = ++prepareCount_;
    bool imagesChanged = false;
    const auto beforeImageChange = [&] {
        if (!imagesChanged) context_.waitIdle(); // the images and the descriptor set may be in use
        imagesChanged = true;
    };

    // Models that are on the GPU: queue what changed, drop those that are gone or have another size.
    for (Volume& volume : volumes_) {
        if (volume.asset.isNull()) continue;
        const auto model = std::find_if(view.models.begin(), view.models.end(), [&](const ModelView& m) { return m.asset == volume.asset; });
        if (model == view.models.end() || model->capacity != volume.capacity || model->dims != volume.dims) {
            beforeImageChange();
            volume = {};
        } else if (volume.problem.empty() && !model->dirtyChunks.empty()) {
            std::vector<ChunkCoord> merged;
            std::set_union(volume.pending.begin(), volume.pending.end(), model->dirtyChunks.begin(), model->dirtyChunks.end(),
                           std::back_inserter(merged));
            volume.pending = std::move(merged);
        }
    }
    for (const InstanceView& instance : view.instances) {
        if (Volume* volume = volumeOf(view.models[instance.model].asset)) volume->lastUsed = now;
    }
    for (const InstanceView& instance : view.instances) {
        const ModelView& model = view.models[instance.model];
        if (volumeOf(model.asset)) continue;
        beforeImageChange();
        Volume& volume = freeVolume(now);
        createVolume(volume, model);
        volume.lastUsed = now;
    }
    if (!imagesChanged) return;
    writeDescriptors();
    resetAccumulation_ = true;
}

bool Renderer::uploadsPending() const {
    return std::any_of(volumes_.begin(), volumes_.end(), [](const Volume& v) { return !v.pending.empty(); });
}

std::string Renderer::problem() const {
    for (const Volume& volume : volumes_)
        if (!volume.problem.empty() && volume.lastUsed == prepareCount_) return volume.problem;
    return {};
}

bool Renderer::recordUploads(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view) {
    staging_.beginFrame(frameSlot);
    struct Upload {
        Volume* volume;
        ChunkCopies copies;
    };
    std::vector<Upload> uploads;
    bool full = false;
    for (Volume& volume : volumes_) {
        if (volume.pending.empty() || full) continue;
        const auto model = std::find_if(view.models.begin(), view.models.end(), [&](const ModelView& m) { return m.asset == volume.asset; });
        if (model == view.models.end()) continue;
        Upload upload{&volume, {}};
        std::size_t done = 0;
        for (; done < volume.pending.size(); ++done) {
            const auto slice = staging_.allocate(kChunkBytes + kChunkOccupancyBytes);
            full = !slice; // over budget: the rest goes into the next frame
            if (full) break;
            upload.copies.add(*model, volume.pending[done], slice->offset, slice->data);
        }
        volume.pending.erase(volume.pending.begin(), volume.pending.begin() + static_cast<std::ptrdiff_t>(done));
        if (done > 0) uploads.push_back(std::move(upload));
    }
    if (uploads.empty()) return false;
    staging_.endFrame();

    const auto forEachImage = [&](gpu::Access before, gpu::Access after) {
        for (const Upload& upload : uploads)
            for (const gpu::Image* image : {&upload.volume->cells, &upload.volume->occupancy})
                gpu::imageBarrier(cmd, image->handle(), before, after);
    };
    forEachImage(kComputeRead, kTransferWrite);
    for (const Upload& upload : uploads) upload.copies.record(cmd, staging_.buffer(), upload.volume->cells, upload.volume->occupancy);
    forEachImage(kTransferWrite, kComputeRead);
    return true;
}

bool Renderer::recordBufferUpdates(VkCommandBuffer cmd, const SceneView& view) {
    std::vector<gpu::ModelInstance> models;
    std::vector<uint32_t> palettes = uploadedPalettes_;
    drawnEntities_.clear();
    for (const InstanceView& instance : view.instances) {
        const ModelView& model = view.models[instance.model];
        const Volume* volume = volumeOf(model.asset);
        if (!volume || !volume->problem.empty()) continue;
        const auto slot = static_cast<uint32_t>(volume - volumes_.data());
        gpu::ModelInstance out{};
        out.worldFromLocal = glm::translate(glm::mat4(1.0f), instance.origin);
        out.localFromWorld = glm::translate(glm::mat4(1.0f), -instance.origin);
        out.dims = model.dims;
        out.imageIndex = slot;
        out.paletteOffset = slot * gpu::kPaletteSize;
        models.push_back(out);
        drawnEntities_.push_back(instance.entity);
        std::copy(model.materials.begin(), model.materials.end(), palettes.begin() + out.paletteOffset);
    }
    std::vector<gpu::Material> materials = uploadedMaterials_;
    std::copy(view.materials.begin(), view.materials.end(), materials.begin());
    gpu::Scene scene = view.scene;
    scene.modelCount = static_cast<uint32_t>(models.size());
    scene.maxSteps = settings_.maxSteps;
    scene.maxTransparentSurfaces = settings_.maxTransparentSurfaces;

    const bool sceneChanged = !sameBytes(scene, uploadedScene_);
    const bool lightsChanged = !sameBytes(view.pointLights, uploadedLights_);
    const bool modelsChanged = !sameContents(models, uploadedModels_);
    const bool palettesChanged = palettes != uploadedPalettes_;
    const bool materialsChanged = !sameContents(materials, uploadedMaterials_);
    if (!sceneChanged && !lightsChanged && !modelsChanged && !palettesChanged && !materialsChanged) return false;

    gpu::memoryBarrier(cmd, kComputeRead, kTransferWrite); // the previous frame may still be reading
    if (sceneChanged) vkCmdUpdateBuffer(cmd, sceneBuffer_.handle(), 0, sizeof(scene), &scene);
    if (lightsChanged) vkCmdUpdateBuffer(cmd, lightBuffer_.handle(), 0, sizeof(view.pointLights), view.pointLights.data());
    if (modelsChanged && !models.empty())
        vkCmdUpdateBuffer(cmd, modelBuffer_.handle(), 0, models.size() * sizeof(gpu::ModelInstance), models.data());
    updateChanged(cmd, paletteBuffer_, uploadedPalettes_, palettes);
    updateChanged(cmd, materialBuffer_, uploadedMaterials_, materials);
    gpu::memoryBarrier(cmd, kTransferWrite, kComputeRead);

    uploadedScene_ = scene;
    uploadedLights_ = view.pointLights;
    uploadedModels_ = std::move(models);
    uploadedPalettes_ = std::move(palettes);
    uploadedMaterials_ = std::move(materials);
    return true;
}

std::optional<Pick> Renderer::collectPick(uint32_t frameSlot) {
    const std::optional<PendingPick> asked = std::exchange(picks_[frameSlot], std::nullopt);
    if (!asked) return std::nullopt;
    pickBuffer_.invalidate();
    gpu::PickResult result;
    std::memcpy(&result, pickBuffer_.mapped() + frameSlot * sizeof(result), sizeof(result));
    Pick pick{.request = asked->request};
    if (result.hit == 0 || result.instance >= asked->entities.size()) return pick;
    pick.entity = asked->entities[result.instance];
    pick.voxel = glm::ivec3(result.voxel);
    pick.normal[static_cast<int>(result.face / 2)] = result.face % 2 == 1 ? 1 : -1;
    return pick;
}

void Renderer::record(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view, gpu::GpuTimer& timer,
                      std::optional<PickRequest> pick) {
    gpu::UniquePipeline& pipeline = pipelines_[view.hasTransparency ? 1 : 0];
    if (!pipeline.get()) pipeline = createPipeline(view.hasTransparency);

    // a. upload
    const bool chunksChanged = recordUploads(cmd, frameSlot, view);
    const bool buffersChanged = recordBufferUpdates(cmd, view);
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
    frame.cursor = glm::uvec2(gpu::kNoPick);
    frame.pickSlot = frameSlot;
    if (pick && pick->pixel.x < extent_.width && pick->pixel.y < extent_.height) {
        frame.cursor = pick->pixel;
        picks_[frameSlot] = PendingPick{*pick, drawnEntities_};
    }

    // The previous frame's GUI pass may still sample sceneImage; its trace wrote both images.
    gpu::imageBarrier(cmd, sceneImage_.handle(),
                      {kFragmentRead.stage | kComputeWrite.stage, kFragmentRead.access | kComputeWrite.access},
                      kComputeWrite);
    gpu::imageBarrier(cmd, accumulation_.handle(), kComputeReadWrite, kComputeReadWrite);
    gpu::memoryBarrier(cmd, kComputeWrite, kComputeWrite); // the pick buffer is shared by the frames in flight

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline.get());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_.get(), 0, 1, &set_, 0, nullptr);
    vkCmdPushConstants(cmd, pipelineLayout_.get(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(frame), &frame);
    vkCmdDispatch(cmd, (extent_.width + gpu::kLocalSize - 1) / gpu::kLocalSize,
                  (extent_.height + gpu::kLocalSize - 1) / gpu::kLocalSize, 1);

    gpu::imageBarrier(cmd, sceneImage_.handle(), kComputeWrite, kFragmentRead);
    if (picks_[frameSlot]) gpu::memoryBarrier(cmd, kComputeWrite, kHostRead);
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
        std::array<gpu::UniquePipeline, 2> fresh;
        for (std::size_t i = 0; i < fresh.size(); ++i)
            if (pipelines_[i].get()) fresh[i] = createPipeline(i == 1);
        context_.waitIdle();
        pipelines_ = std::move(fresh);
    } catch (const gpu::Error& failure) {
        log::error("shader reload failed, keeping the old one: {}", failure.what());
        return false;
    }
    resetAccumulation_ = true;
    log::info("reloaded {}", shaderPath_.filename().string());
    return true;
}

} // namespace vx::render
