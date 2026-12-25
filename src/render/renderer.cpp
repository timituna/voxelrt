#include "render/renderer.h"

#include "core/log.h"
#include "gpu/barrier.h"
#include "render/bvh.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <format>
#include <future>
#include <iterator>
#include <thread>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

namespace vx::render {
namespace {

constexpr VkDeviceSize kChunkBytes = kChunkCells * sizeof(MaterialNumber);
constexpr VkDeviceSize kBrickBytes = sizeof(gpu::ChunkBricks);

constexpr VkDeviceSize kUploadPerFrame = 8ull << 20; // more than this is uploaded at once, waiting for the GPU
constexpr VkDeviceSize kUploadBatch = 32ull << 20;
constexpr std::size_t kChunksPerFrame = 88; // with SceneView::spreadUploads: 5.5 MiB. The rest is for everything else

constexpr gpu::Access kComputeRead{VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                                       VK_ACCESS_2_UNIFORM_READ_BIT};
constexpr gpu::Access kComputeReadWrite{VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                        VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
constexpr gpu::Access kComputeWrite{VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
constexpr gpu::Access kFragmentRead{VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
constexpr gpu::Access kHostRead{VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT};
constexpr gpu::Access kTransferWrite{VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};

// The cells of a chunk brick by brick, as shaders/include/dda.glsl reads them: what a ray visits is close together.
void packCells(const Chunk& chunk, std::byte* out) {
    using gpu::kBrick, gpu::kChunk;
    for (uint32_t bz = 0; bz < kChunk; bz += kBrick)
        for (uint32_t by = 0; by < kChunk; by += kBrick)
            for (uint32_t bx = 0; bx < kChunk; bx += kBrick)
                for (uint32_t z = bz; z < bz + kBrick; ++z)
                    for (uint32_t y = by; y < by + kBrick; ++y, out += kBrick * sizeof(MaterialNumber))
                        std::memcpy(out, &chunk.cells[bx + kChunk * (y + kChunk * z)], kBrick * sizeof(MaterialNumber));
}

void packBricks(const Chunk& chunk, std::byte* out) {
    using gpu::kBrick, gpu::kChunk;
    gpu::ChunkBricks bricks{};
    std::memcpy(&bricks.occupancy, &chunk.occupancy, sizeof(chunk.occupancy));
    for (uint32_t brick = 0; brick < 64; ++brick) {
        if ((chunk.occupancy >> brick & 1u) == 0) continue;
        const MaterialNumber* corner = &chunk.cells[(brick % 4 + kChunk * (brick / 4 % 4 + kChunk * (brick / 16))) * kBrick];
        glm::uvec3 first(kBrick), last(0);
        std::array<MaterialNumber, kBrick> across{}; // all rows in one
        for (uint32_t z = 0; z < kBrick; ++z)
            for (uint32_t y = 0; y < kBrick; ++y) {
                const MaterialNumber* row = corner + kChunk * (y + kChunk * z);
                MaterialNumber any = 0;
                for (uint32_t x = 0; x < kBrick; ++x) {
                    across[x] = MaterialNumber(across[x] | row[x]);
                    any = MaterialNumber(any | row[x]);
                }
                if (any == kAir) continue;
                first = glm::min(first, glm::uvec3(kBrick, y, z));
                last = glm::max(last, glm::uvec3(0, y, z));
            }
        for (uint32_t x = 0; x < kBrick; ++x) {
            if (across[x] == kAir) continue;
            first.x = std::min(first.x, x);
            last.x = x;
        }
        bricks.filled[brick] = first.x | first.y << 3 | first.z << 6 | last.x << 9 | last.y << 12 | last.z << 15;
    }
    std::memcpy(out, &bricks, sizeof(bricks));
}

// Descriptor set 0, in binding order.
struct Binding {
    VkDescriptorType type;
    uint32_t count = 1;
};
constexpr Binding kBindings[]{
    {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},  // 0 scene image
    {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},  // 1 accumulation
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 2 cells of all chunks
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 3 bricks of all chunks
    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER}, // 4 scene
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 5 lights
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 6 instances
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 7 materials
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 8 pick results
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 9 chunk tables
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 10 tree over the instances
    {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, gpu::kImages}, // 11 images of materials
    {VK_DESCRIPTOR_TYPE_SAMPLER},        // 12 pixelated
    {VK_DESCRIPTOR_TYPE_SAMPLER},        // 13 smooth
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 14 heights of the water
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 15 tree of the particles
};

template <class T> bool sameBytes(const T& a, const T& b) {
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}

} // namespace

Renderer::Renderer(gpu::Context& context, const RendererDesc& desc)
    : context_(context),
      shaderPath_(desc.shaderDir / (desc.debugPrintf ? "trace.printf.comp.spv" : "trace.comp.spv")),
      extent_(desc.extent), settings_(desc.settings), decodeImage_(desc.decodeImage), staging_(context, kUploadPerFrame), uploadPerFrame_(kUploadPerFrame) {
    createPipelineLayout();
    gpu::loadShaderModule(context_, shaderPath_); // if it is missing or broken, say so now. record() makes the pipeline
    createSamplers();
    shaderTime_ = std::filesystem::last_write_time(shaderPath_);

    const auto mirror = [&]<class T>(Mirror<T>& m, const char* name, std::size_t count = 1, VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) {
        m.name = name;
        m.usage = usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        update(m, std::vector<T>(count));
    };
    mirror(scene_, "scene", 1, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    mirror(lights_, "lights", 8);
    mirror(materials_, "materials", 256);
    mirror(instances_, "instances", 64);
    mirror(nodes_, "tree", 128);
    mirror(particles_, "particles", 64);
    mirror(tables_, "chunk tables", 1024);
    pickBuffer_ = gpu::Buffer(context_, {.size = sizeof(gpu::PickResult) * gpu::kFramesInFlight,
                                         .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                         .memory = gpu::Memory::Readback,
                                         .name = "pick results"});
    water_ = gpu::Buffer(context_, {.size = 1024, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, .memory = gpu::Memory::Device, .name = "water"});
    makeRoom(256);
    createRenderImages();
    uploadNow();
    writeDescriptors();
    buffersReplaced_ = false;
}

void Renderer::createPipelineLayout() {
    const VkDevice device = context_.device();

    std::vector<VkDescriptorSetLayoutBinding> bindings;
    std::vector<VkDescriptorPoolSize> poolSizes;
    for (const auto [type, count] : kBindings) {
        bindings.push_back({static_cast<uint32_t>(bindings.size()), type, count, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
        poolSizes.push_back({type, count});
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

void Renderer::createSamplers() {
    const auto create = [&](VkFilter magnified, const char* name) {
        VkSamplerCreateInfo info{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        info.magFilter = magnified;
        info.minFilter = VK_FILTER_LINEAR;
        info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        info.maxLod = VK_LOD_CLAMP_NONE;
        info.maxAnisotropy = std::min(context_.maxAnisotropy(), 8.0f);
        info.anisotropyEnable = info.maxAnisotropy > 1.0f ? VK_TRUE : VK_FALSE;
        VkSampler sampler = VK_NULL_HANDLE; // it repeats in every direction
        gpu::check(vkCreateSampler(context_.device(), &info, nullptr, &sampler), "create sampler");
        context_.setName(VK_OBJECT_TYPE_SAMPLER, sampler, name);
        return gpu::UniqueSampler(context_.device(), sampler);
    };
    pixelated_ = create(VK_FILTER_NEAREST, "pixelated");
    smooth_ = create(VK_FILTER_LINEAR, "smooth");
    const std::array<std::byte, 4> white{std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    white_ = gpu::makeTexture(context_, {1, 1}, white, "no texture");
}

gpu::UniquePipeline Renderer::createPipeline(std::size_t variant) const {
    const gpu::UniqueShaderModule module = gpu::loadShaderModule(context_, shaderPath_);
    const std::array<gpu::SpecConstant, 5> constants{{
        {0, 0},                               // MAX_BOUNCES: direct lighting only
        {1, uint32_t(variant >> 1 & 1)},      // REFLECTIONS
        {2, uint32_t(variant & 1)},           // TRANSPARENCY
        {3, uint32_t(variant >> 2 & 1)},      // WATER
        {4, uint32_t(variant >> 3)},          // PARTICLES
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

void Renderer::writeDescriptors() {
    std::vector<VkDescriptorImageInfo> images{{VK_NULL_HANDLE, sceneImage_.view(), VK_IMAGE_LAYOUT_GENERAL},
                                              {VK_NULL_HANDLE, accumulation_.view(), VK_IMAGE_LAYOUT_GENERAL}};
    for (std::size_t i = 0; i < gpu::kImages; ++i) {
        const VkImageView view = i < textures_.size() ? textures_[i].image.view() : VK_NULL_HANDLE;
        images.push_back({VK_NULL_HANDLE, view ? view : white_.view(), VK_IMAGE_LAYOUT_GENERAL});
    }
    images.push_back({pixelated_.get(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED});
    images.push_back({smooth_.get(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED});
    std::vector<VkDescriptorBufferInfo> buffers;
    for (const gpu::Buffer* buffer : {&cells_, &bricks_, &scene_.buffer, &lights_.buffer, &instances_.buffer, &materials_.buffer,
                                      &pickBuffer_, &tables_.buffer, &nodes_.buffer, &water_, &particles_.buffer})
        buffers.push_back({buffer->handle(), 0, VK_WHOLE_SIZE});

    std::vector<VkWriteDescriptorSet> writes;
    const VkDescriptorImageInfo* nextImage = images.data();
    const VkDescriptorBufferInfo* nextBuffer = buffers.data();
    for (const auto [type, count] : kBindings) {
        VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = set_;
        write.dstBinding = static_cast<uint32_t>(writes.size());
        write.descriptorCount = count;
        write.descriptorType = type;
        if (type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER || type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) write.pBufferInfo = nextBuffer++;
        else write.pImageInfo = std::exchange(nextImage, nextImage + count);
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
    settings_ = settings; // record() makes a pipeline if it needs another one
    resetAccumulation_ = true;
}

// ---- the scene on the GPU ------------------------------------------------------------------------

void Renderer::waitBeforeChange() {
    if (!buffersReplaced_) context_.waitIdle();
    buffersReplaced_ = true; // the descriptor set has to be written again
}

template <class T> bool Renderer::update(Mirror<T>& mirror, std::vector<T> now) {
    if (now.size() * sizeof(T) > mirror.buffer.size()) {
        waitBeforeChange();
        const VkDeviceSize size = std::max<VkDeviceSize>(now.size() * sizeof(T), mirror.buffer.size() * 2);
        mirror.buffer = {}; // both may not fit
        mirror.buffer = gpu::Buffer(context_, {.size = size, .usage = mirror.usage, .memory = gpu::Memory::Device, .name = mirror.name});
        mirror.contents.clear();
    }
    const std::size_t common = std::min(now.size(), mirror.contents.size());
    std::size_t begin = 0, end = now.size();
    while (begin < common && sameBytes(mirror.contents[begin], now[begin])) ++begin;
    if (now.size() == mirror.contents.size())
        while (end > begin && sameBytes(mirror.contents[end - 1], now[end - 1])) --end;
    const bool changed = begin < end || now.size() != mirror.contents.size();
    mirror.contents = std::move(now);
    if (begin < end) writes_.push_back({&mirror.buffer, begin * sizeof(T), (end - begin) * sizeof(T), &mirror.contents[begin]});
    return changed;
}

uint32_t Renderer::maxChunks() const {
    const VkDeviceSize inOneBuffer = context_.limits().maxStorageBufferRange / kChunkBytes;
    const VkDeviceSize inMemory = context_.memoryUsage().budget / 4 * 3 / kChunkBytes; // the rest is for the images and other programs
    constexpr VkDeviceSize kCountable = 1u << 17; // by the shader, whose cells are numbered with 32 bits
    return static_cast<uint32_t>(std::min({inOneBuffer, inMemory, kCountable}));
}

void Renderer::makeRoom(uint32_t chunks) {
    const uint32_t most = maxChunks(), needed = std::min(chunks, most);
    if (needed <= poolSize_) return;
    for (const uint32_t size : {std::min(std::max(needed, poolSize_ * 2), most), needed}) { // room for more if possible
        try {
            constexpr VkBufferUsageFlags kUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            gpu::Buffer cells(context_, {.size = size * kChunkBytes, .usage = kUsage, .memory = gpu::Memory::Device, .name = "chunk cells"});
            gpu::Buffer bricks(context_, {.size = size * kBrickBytes, .usage = kUsage, .memory = gpu::Memory::Device, .name = "chunk bricks"});
            waitBeforeChange();
            if (poolUsed_ > 0) {
                context_.submitImmediate([&](VkCommandBuffer cmd) {
                    const VkBufferCopy oldCells{0, 0, poolUsed_ * kChunkBytes}, oldBricks{0, 0, poolUsed_ * kBrickBytes};
                    vkCmdCopyBuffer(cmd, cells_.handle(), cells.handle(), 1, &oldCells);
                    vkCmdCopyBuffer(cmd, bricks_.handle(), bricks.handle(), 1, &oldBricks);
                    gpu::memoryBarrier(cmd, kTransferWrite, {kComputeRead.stage | kTransferWrite.stage, kComputeRead.access | kTransferWrite.access});
                });
            }
            cells_ = std::move(cells);
            bricks_ = std::move(bricks);
            poolSize_ = size;
            return;
        } catch (const gpu::Error& error) { // most likely out of memory
            log::warn("no room for {} chunks of voxels: {}", size, error.what());
        }
    }
}

void Renderer::release(const Entry& entry) {
    if (!entry.chunk) return;
    const auto slot = slots_.find(entry.chunk);
    if (--slot->second.users > 0) return;
    poolFree_.push_back(slot->second.index);
    slots_.erase(slot);
}

bool Renderer::updateChunks(const SceneView& view) {
    bool changed = false;
    const std::size_t freeBefore = poolFree_.size();
    struct Wanted {
        GpuVolume* volume;
        ChunkCoord coord;
        std::shared_ptr<const Chunk> chunk;
    };
    std::vector<Wanted> added; // chunks that need a slot of their own
    std::size_t room = view.spreadUploads ? kChunksPerFrame : ~std::size_t(0);
    const auto write = [&](uint32_t slot, const Chunk& chunk) {
        ++chunksUploaded_;
        writes_.push_back({&cells_, slot * kChunkBytes, kChunkBytes, &chunk, packCells});
        writes_.push_back({&bricks_, slot * kBrickBytes, kBrickBytes, &chunk, packBricks});
    };
    const auto show = [&](GpuVolume& known, ChunkCoord coord, const std::shared_ptr<const Chunk>& chunk) {
        const auto stored = known.entries.find(coord);
        const Entry before = stored == known.entries.end() ? Entry{} : stored->second;
        Entry now;
        if (chunk && !chunk->cells.empty()) {
            if (before.chunk == chunk.get()) return;
            if (const auto shared = slots_.find(chunk.get()); shared != slots_.end()) {
                ++shared->second.users;
                now = {shared->second.index + 1, chunk.get()};
            } else if (room == 0) {
                known.waiting.push_back(coord); // what was there before stays for a moment
                return;
            } else {
                --room;
                const auto old = before.chunk ? slots_.find(before.chunk) : slots_.end();
                if (old == slots_.end() || old->second.users > 1) {
                    added.push_back({&known, coord, chunk});
                    return;
                }
                const Slot slot{old->second.index, 1, chunk}; // nobody else needs the old contents
                slots_.erase(old);
                slots_.emplace(chunk.get(), slot);
                write(slot.index, *chunk);
                stored->second.chunk = chunk.get();
                return;
            }
        } else if (chunk) {
            now.code = gpu::kUniform | chunk->uniform;
        }
        if (now.code == before.code) return;
        release(before);
        changed = true;
        if (now.code == 0) known.entries.erase(stored);
        else known.entries[coord] = now;
    };

    for (auto& [id, known] : volumes_) known.isPresent = false;
    for (const VolumeView& v : view.volumes) {
        const auto [entry, isNew] = volumes_.try_emplace(v.volume->identity);
        GpuVolume& known = entry->second;
        known.isPresent = true;
        if (isNew) {
            changed = true;
            for (const auto& [coord, chunk] : v.volume->chunks) show(known, coord, chunk);
            continue;
        }
        std::vector<ChunkCoord> coords;
        std::set_union(known.waiting.begin(), known.waiting.end(), v.dirtyChunks.begin(), v.dirtyChunks.end(), std::back_inserter(coords));
        known.waiting.clear();
        for (const ChunkCoord coord : coords) {
            const auto now = v.volume->chunks.find(coord);
            show(known, coord, now == v.volume->chunks.end() ? nullptr : now->second);
        }
    }
    for (auto it = volumes_.begin(); it != volumes_.end();) { // after the new ones, which may share their chunks
        if (it->second.isPresent) {
            ++it;
            continue;
        }
        for (const auto& [coord, entry] : it->second.entries) release(entry);
        it = volumes_.erase(it);
        changed = true;
    }
    if (chunksLeftOut_ > 0 && poolFree_.size() > freeBefore) { // perhaps everything fits now: start again
        volumes_.clear();
        slots_.clear();
        poolFree_.clear();
        poolUsed_ = chunksLeftOut_ = 0;
        writes_.clear();
        updateChunks(view);
        return true;
    }
    if (added.empty()) return changed;

    makeRoom(static_cast<uint32_t>(slots_.size() + added.size()));
    for (Wanted& wanted : added) {
        const Chunk& chunk = *wanted.chunk;
        Entry& entry = wanted.volume->entries[wanted.coord];
        release(entry);
        entry = {};
        auto shared = slots_.find(&chunk); // two of the new volumes may have it
        if (shared == slots_.end()) {
            uint32_t index = 0;
            if (!poolFree_.empty()) {
                index = poolFree_.back();
                poolFree_.pop_back();
            } else if (poolUsed_ < poolSize_) {
                index = poolUsed_++;
            } else {
                ++chunksLeftOut_;
                wanted.volume->entries.erase(wanted.coord);
                continue;
            }
            shared = slots_.emplace(&chunk, Slot{index, 0, std::move(wanted.chunk)}).first;
            write(index, chunk);
        }
        ++shared->second.users;
        entry = {shared->second.index + 1, &chunk};
    }
    return true;
}

void Renderer::updateTables(const SceneView& view, bool chunksChanged) {
    const auto isTransparent = [&](MaterialNumber number) {
        return number < view.materials.size() && view.materials[number].transmission > 0.0f && view.materials[number].metallic < 1.0f;
    };
    for (const VolumeView& v : view.volumes) {
        GpuVolume& known = volumes_.at(v.volume->identity);
        if (known.revision == v.volume->revision && known.materialsRevision == view.materialsRevision) continue;
        known.box = solidBounds(*v.volume).value_or(CellBox{});
        known.revision = v.volume->revision;
        known.materialsRevision = view.materialsRevision;
        known.transparent = std::any_of(v.volume->usage.begin(), v.volume->usage.end(), [&](const auto& used) { return isTransparent(used.first); });
    }
    if (!chunksChanged) return;
    const std::size_t most = context_.limits().maxStorageBufferRange / sizeof(uint32_t);
    constexpr int kRegion = int(gpu::kRegion);
    constexpr std::size_t kPage = gpu::kRegion * gpu::kRegion * gpu::kRegion;
    std::vector<uint32_t> tables;
    for (auto& [id, known] : volumes_) {
        known.regions = glm::uvec3(0);
        if (known.entries.empty()) continue;
        glm::ivec3 lo(kReach.x), hi(-kReach.x);
        for (const auto& [coord, entry] : known.entries) {
            lo = glm::min(lo, glm::ivec3(coord.x, coord.y, coord.z));
            hi = glm::max(hi, glm::ivec3(coord.x, coord.y, coord.z));
        }
        const std::size_t first = tables.size();
        known.directory = static_cast<uint32_t>(first);
        known.regionLo = lo >> 3;
        known.regions = glm::uvec3((hi >> 3) - known.regionLo + 1);
        tables.resize(first + std::size_t(known.regions.x) * known.regions.y * known.regions.z);
        for (const auto& [coord, entry] : known.entries) {
            const glm::ivec3 chunk(coord.x, coord.y, coord.z);
            const glm::uvec3 region((chunk >> 3) - known.regionLo), at(chunk & (kRegion - 1));
            const std::size_t place = first + region.x + known.regions.x * (region.y + known.regions.y * region.z);
            if (tables[place] == 0) {
                tables[place] = static_cast<uint32_t>(tables.size());
                tables.resize(tables.size() + kPage);
            }
            tables[tables[place] + at.x + gpu::kRegion * (at.y + gpu::kRegion * at.z)] = entry.code;
        }
        if (tables.size() > most) {
            log::warn("some voxels are not shown: there are too many for the graphics card");
            known.regions = glm::uvec3(0);
            tables.resize(first);
        }
    }
    update(tables_, std::move(tables));
}

namespace {
// Around a box that may be turned.
Box enclosing(const CellBox& box, const glm::mat4& worldFromLocal) {
    Box all{glm::vec3(1e30f), glm::vec3(-1e30f)};
    for (int corner = 0; corner < 8; ++corner) {
        const glm::vec3 local(corner & 1 ? box.hi.x : box.lo.x, corner & 2 ? box.hi.y : box.lo.y, corner & 4 ? box.hi.z : box.lo.z);
        const glm::vec3 p(worldFromLocal * glm::vec4(local, 1.0f));
        all = {glm::min(all.lo, p), glm::max(all.hi, p)};
    }
    constexpr float kRounding = 1e-2f;
    return {all.lo - kRounding, all.hi + kRounding};
}
} // namespace

void Renderer::updateTextures(const SceneView& view) {
    if (textures_.size() < view.images.size()) textures_.resize(view.images.size());
    std::vector<std::size_t> changed;
    for (std::size_t i = 0; i < textures_.size(); ++i) {
        const auto& now = i < view.images.size() ? view.images[i] : nullptr;
        if (textures_[i].file == now) continue;
        waitBeforeChange();
        resetAccumulation_ = true;
        textures_[i] = {now, {}, false}; // the memory of the old one first
        if (now) changed.push_back(i);
    }
    const std::size_t threads = std::max(1u, std::thread::hardware_concurrency());
    for (std::size_t first = 0; first < changed.size(); first += threads) {
        std::vector<std::future<ImageRgba8>> decoded;
        for (std::size_t i = first; i < std::min(first + threads, changed.size()); ++i)
            decoded.push_back(std::async(std::launch::async, [&, file = textures_[changed[i]].file] {
                if (!decodeImage_) throw std::runtime_error("no decoder for images");
                return decodeImage_(*file);
            }));
        for (std::size_t i = 0; i < decoded.size(); ++i) {
            try {
                const ImageRgba8 pixels = decoded[i].get();
                textures_[changed[first + i]].image = gpu::makeTexture(context_, {pixels.width, pixels.height}, std::as_bytes(std::span(pixels.pixels)), "material image");
            } catch (const gpu::Error& error) { // most likely out of memory
                log::warn("an image of a material is not shown: {}", error.what());
            } catch (const std::runtime_error& error) {
                log::warn("an image of a material is not shown: {}", error.what());
                textures_[changed[first + i]].isDamaged = true;
            }
        }
    }
}

// The heights of all waters, one after another. They change in every frame while there are waves.
void Renderer::updateWater(const SceneView& view) {
    std::vector<uint64_t> revisions;
    for (const WaterView& water : view.waters) revisions.push_back(water.surface->revision);
    if (revisions == waterRevisions_) return;
    waterRevisions_ = std::move(revisions);
    waterPlaces_.clear();
    std::size_t words = 0;
    for (const WaterView& water : view.waters) {
        waterPlaces_.push_back({words, words + water.surface->blocks.size()});
        words = waterPlaces_.back().columns + (water.surface->heights.size() + 1) / 2;
    }
    if (words == 0) return;
    waterWords_.resize(words);
    for (std::size_t i = 0; i < view.waters.size(); ++i) {
        const WaterSurface& surface = *view.waters[i].surface;
        std::memcpy(&waterWords_[waterPlaces_[i].blocks], surface.blocks.data(), surface.blocks.size() * sizeof(uint32_t));
        waterWords_[waterPlaces_[i].columns + (surface.heights.size() - 1) / 2] = 0; // the last one may be half empty
        std::memcpy(&waterWords_[waterPlaces_[i].columns], surface.heights.data(), surface.heights.size() * sizeof(uint16_t));
    }
    const VkDeviceSize size = words * sizeof(uint32_t);
    if (size > water_.size()) {
        waitBeforeChange();
        water_ = {};
        water_ = gpu::Buffer(context_, {.size = size, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, .memory = gpu::Memory::Device, .name = "water"});
        uploadPerFrame_ = kUploadPerFrame + size; // it is on its way in every frame, together with everything else
        staging_ = gpu::StagingRing(context_, uploadPerFrame_);
    }
    writes_.push_back({&water_, 0, size, waterWords_.data()});
}

void Renderer::updateInstances(const SceneView& view, gpu::Scene& scene) {
    std::vector<gpu::VolumeInstance> instances;
    std::vector<Box> boxes;
    std::vector<uint32_t> covering; // those that are transparent somewhere
    drawnEntities_.clear();
    hasTransparency_ = false;
    for (const InstanceView& instance : view.instances) {
        const GpuVolume& volume = volumes_.at(view.volumes[instance.volume].volume->identity);
        if (volume.regions.x == 0) continue;
        // Chunks may be left out for lack of memory: stay inside the directory.
        constexpr int kCells = int(gpu::kRegion * gpu::kChunk);
        const CellBox known{volume.regionLo * kCells, (volume.regionLo + glm::ivec3(volume.regions)) * kCells};
        const CellBox box{glm::max(volume.box.lo, known.lo), glm::min(volume.box.hi, known.hi)};
        if (box.isEmpty()) continue;
        gpu::VolumeInstance out{};
        out.worldFromLocal = instance.worldFromLocal;
        out.localFromWorld = glm::inverse(instance.worldFromLocal);
        out.regionMin = volume.regionLo;
        out.directory = volume.directory;
        out.regionDims = volume.regions;
        out.priority = instance.priority;
        out.flags = instance.flags | (instance.isOnGrid ? 0u : gpu::kTurned);
        out.boxLo = box.lo;
        out.boxHi = box.hi;
        out.imageOffset = instance.imageOffset;
        if (volume.transparent && instance.isOnGrid) covering.push_back(uint32_t(instances.size()));
        instances.push_back(out);
        if (instance.isOnGrid) {
            const glm::vec3 origin(instance.worldFromLocal[3]);
            boxes.push_back({glm::vec3(box.lo) + origin, glm::vec3(box.hi) + origin});
        } else {
            boxes.push_back(enclosing(box, instance.worldFromLocal));
        }
        drawnEntities_.push_back(instance.entity);
        hasTransparency_ |= volume.transparent;
    }
    for (std::size_t i = 0; i < view.waters.size(); ++i) {
        const WaterView& water = view.waters[i];
        const WaterSurface& surface = *water.surface;
        gpu::VolumeInstance out{};
        out.worldFromLocal = out.localFromWorld = glm::mat4(1.0f); // its cells are those of the world
        out.regionMin.x = int(waterPlaces_[i].blocks);
        out.regionMin.y = surface.lowest;
        out.directory = uint32_t(waterPlaces_[i].columns);
        out.regionDims.z = water.material;
        out.flags = water.flags | gpu::kWater;
        out.boxLo = surface.corner;
        out.boxHi = surface.corner + glm::ivec3(surface.size.x, surface.highest, surface.size.y);
        instances.push_back(out); // the lowest priority: voxels are seen where both are
        boxes.push_back({glm::vec3(out.boxLo), glm::vec3(out.boxHi)});
        drawnEntities_.push_back(water.entity);
        hasTransparency_ |= view.materials[water.material].transmission > 0.0f && view.materials[water.material].metallic < 1.0f;
    }
    hasWater_ = !view.waters.empty();
    if (boxes != boxes_ || view.waters.size() != watersInTree_) {
        boxes_ = std::move(boxes);
        watersInTree_ = view.waters.size();
        std::vector<gpu::Node> nodes = buildTree(boxes_, watersInTree_);
        if (!nodes.empty()) update(nodes_, std::move(nodes));
    }
    for (const uint32_t above : covering)
        forEachOverlap(nodes_.contents, boxes_[above], [&](uint32_t below) {
            if (instances[below].priority < instances[above].priority && !(instances[below].flags & gpu::kWater)) instances[below].flags |= gpu::kMayBeCovered;
        });
    update(instances_, std::move(instances));
    scene.nodeCount = boxes_.empty() ? 0u : static_cast<uint32_t>(nodes_.contents.size());
}

// Both change in every frame, so the tree is made anew.
void Renderer::updateParticles(const SceneView& view, gpu::Scene& scene) {
    mayHaveParticles_ = view.mayHaveParticles;
    scene.particleNodes = 0;
    if (view.particles.empty()) return;
    std::vector<Box> boxes;
    boxes.reserve(view.particles.size());
    for (const VisibleParticle& particle : view.particles) boxes.push_back({particle.position - particle.size * 0.5f, particle.position + particle.size * 0.5f});
    std::vector<gpu::Node> nodes = buildTree(boxes);
    for (gpu::Node& node : nodes) {
        if (node.instance == gpu::kNone) continue;
        const glm::uvec3 color(glm::sqrt(glm::clamp(view.particles[node.instance].color, 0.0f, 1.0f)) * 1023.0f + 0.5f);
        node.instance = color.r | color.g << 10 | color.b << 20;
    }
    scene.particleNodes = uint32_t(nodes.size());
    update(particles_, std::move(nodes));
}

void Renderer::prepare(const SceneView& view) {
    assert(writes_.empty()); // record() or skip() came after the last call
    updateTextures(view);
    updateTables(view, updateChunks(view));
    gpu::Scene scene = view.scene;
    scene.maxSteps = settings_.maxSteps;
    scene.maxTransparentSurfaces = settings_.maxTransparentSurfaces;
    updateWater(view);
    updateInstances(view, scene);
    updateParticles(view, scene);
    scene.lightCount = static_cast<uint32_t>(std::min<std::size_t>(view.lights.size(), settings_.maxLights)); // the first ones matter most
    update(lights_, view.lights);
    update(scene_, {scene});
    update(materials_, view.materials);
    const auto damaged = std::count_if(textures_.begin(), textures_.end(), [](const Texture& t) { return t.isDamaged; });
    const auto withoutRoom = std::count_if(textures_.begin(), textures_.end(), [](const Texture& t) { return t.file && !t.isDamaged && !t.image.view(); });
    isMemoryFull_ = chunksLeftOut_ > 0 || withoutRoom > 0;
    problem_.clear();
    if (chunksLeftOut_ > 0) problem_ = std::format("The memory of the GPU is full: {} of {} chunks of voxels are not shown.", chunksLeftOut_, chunksLeftOut_ + poolUsed_);
    else if (withoutRoom > 0) problem_ = std::format("The memory of the GPU is full: {} images of materials are not shown.", withoutRoom);
    else if (damaged > 0) problem_ = std::format("{} images of materials are damaged and not shown.", damaged);

    if (!writes_.empty()) resetAccumulation_ = true;
    VkDeviceSize size = 0;
    for (const Write& write : writes_) size += write.size + 16; // for the alignment
    if (size > uploadPerFrame_) uploadNow();
    if (std::exchange(buffersReplaced_, false)) writeDescriptors();
}

void Renderer::uploadNow() {
    const gpu::Buffer staging(context_, {.size = kUploadBatch, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT, .memory = gpu::Memory::Upload, .name = "large upload"});
    std::size_t next = 0;
    VkDeviceSize done = 0; // of writes_[next]
    while (next < writes_.size()) {
        struct Copy {
            VkBuffer target;
            VkBufferCopy region;
        };
        std::vector<Copy> copies;
        for (VkDeviceSize used = 0; next < writes_.size();) {
            const Write& write = writes_[next];
            VkDeviceSize size = write.size - done;
            if (used + size > kUploadBatch) {
                if (write.pack || used == kUploadBatch) break; // chunks are not divided
                size = kUploadBatch - used;
            }
            if (write.pack) write.pack(*static_cast<const Chunk*>(write.source), staging.mapped() + used);
            else std::memcpy(staging.mapped() + used, static_cast<const std::byte*>(write.source) + done, size);
            copies.push_back({write.target->handle(), {used, write.offset + done, size}});
            used += size;
            done += size;
            if (done == write.size) {
                ++next;
                done = 0;
            }
        }
        staging.flush(0, VK_WHOLE_SIZE);
        context_.submitImmediate([&](VkCommandBuffer cmd) {
            gpu::memoryBarrier(cmd, kComputeRead, kTransferWrite);
            for (const Copy& copy : copies) vkCmdCopyBuffer(cmd, staging.handle(), copy.target, 1, &copy.region);
            gpu::memoryBarrier(cmd, kTransferWrite, {kComputeRead.stage | kTransferWrite.stage, kComputeRead.access | kTransferWrite.access});
        });
    }
    writes_.clear();
}

void Renderer::skip() {
    if (!writes_.empty()) uploadNow();
}

void Renderer::recordUploads(VkCommandBuffer cmd, uint32_t frameSlot) {
    if (writes_.empty()) return;
    staging_.beginFrame(frameSlot);
    gpu::memoryBarrier(cmd, kComputeRead, kTransferWrite); // the previous frame may still be reading
    for (const Write& write : writes_) {
        const std::optional<gpu::StagingRing::Slice> slice = staging_.allocate(write.size); // prepare() made sure that all fit
        if (write.pack) write.pack(*static_cast<const Chunk*>(write.source), slice->data);
        else std::memcpy(slice->data, write.source, write.size);
        const VkBufferCopy region{slice->offset, write.offset, write.size};
        vkCmdCopyBuffer(cmd, staging_.buffer(), write.target->handle(), 1, &region);
    }
    staging_.endFrame();
    gpu::memoryBarrier(cmd, kTransferWrite, kComputeRead);
    writes_.clear();
}

std::optional<Pick> Renderer::collectPick(uint32_t frameSlot) {
    const std::optional<PendingPick> asked = std::exchange(picks_[frameSlot], std::nullopt);
    if (!asked) return std::nullopt;
    pickBuffer_.invalidate();
    gpu::PickResult result;
    std::memcpy(&result, pickBuffer_.mapped() + frameSlot * sizeof(result), sizeof(result));
    Pick pick{.request = asked->request};
    if (result.hit == 0 || result.instance >= asked->entities.size()) return pick;
    pick.hit = true;
    pick.entity = asked->entities[result.instance];
    pick.cell = result.cell;
    pick.normal[static_cast<int>(result.face / 2)] = result.face % 2 == 1 ? 1 : -1;
    return pick;
}

void Renderer::record(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view, gpu::GpuTimer& timer,
                      std::optional<PickRequest> pick) {
    const std::size_t variant = (hasTransparency_ ? 1u : 0u) | (settings_.reflections ? 2u : 0u) | (hasWater_ ? 4u : 0u) | (mayHaveParticles_ ? 8u : 0u);
    gpu::UniquePipeline& pipeline = pipelines_[variant];
    if (!pipeline.get()) pipeline = createPipeline(variant);

    // a. upload
    recordUploads(cmd, frameSlot);
    timer.endPass(cmd, frameSlot, "upload");

    if (view.camera != lastCamera_) resetAccumulation_ = true;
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
    frame.samples = settings_.samplesPerPixel;
    frame.cursor = glm::uvec2(gpu::kNone);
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
    sampleCount_ += settings_.samplesPerPixel;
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
        decltype(pipelines_) fresh;
        for (std::size_t i = 0; i < fresh.size(); ++i)
            if (pipelines_[i].get()) fresh[i] = createPipeline(i);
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
