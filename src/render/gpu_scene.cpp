#include "render/gpu_scene.h"

#include "core/log.h"
#include "gpu/barrier.h"
#include "render/blue_noise.h"
#include "render/bvh.h"
#include "render/empty_space.h"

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
constexpr uint32_t kMostGlow = 60000; // bricks that glow. With the lamps, there are less than 65536 lights
constexpr std::size_t kChunksPerFrame = 88; // with SceneView::spreadUploads: 5.5 MiB. The rest is for everything else

constexpr gpu::Access kComputeRead{VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                                       VK_ACCESS_2_UNIFORM_READ_BIT};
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
    for (uint32_t brick = 0; brick < 64; ++brick) {
        if ((chunk.occupancy >> brick & 1u) == 0) {
            bricks.filled[brick] = gpu::kEmpty;
            continue;
        }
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
    findEmptySpace(glm::uvec3(kChunk / kBrick), bricks.filled);
    std::memcpy(out, &bricks, sizeof(bricks));
}

// Descriptor set 0, in binding order. Every pass that looks at the scene has it.
struct Binding {
    VkDescriptorType type;
    uint32_t count = 1;
};
constexpr Binding kBindings[]{
    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC}, // 0 what changes in every frame
    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER}, // 1 scene
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 2 cells of all chunks
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 3 bricks of all chunks
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 4 blue noise
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 5 lights
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 6 instances
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 7 materials
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 8 pick results
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 9 chunk tables
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 10 tree over the instances
    {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 0}, // 11 images of materials, see mostImages_
    {VK_DESCRIPTOR_TYPE_SAMPLER},        // 12 pixelated
    {VK_DESCRIPTOR_TYPE_SAMPLER},        // 13 smooth
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 14 heights of the water
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 15 tree of the particles
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 16 bricks that glow
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 17 all lights except the main ones
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 18 some of these lights for each region
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 19 maps of caustics
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 20 the sky, see sky.glsl
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 21 where photons are sent
    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, // 22 where they fall, see photons.glsl
};

template <class T> bool sameBytes(const T& a, const T& b) {
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}

} // namespace

GpuScene::GpuScene(gpu::Context& context, ImageDecoder decodeImage)
    : context_(context), decodeImage_(std::move(decodeImage)), staging_(context, kUploadPerFrame), uploadPerFrame_(kUploadPerFrame) {
    createSetLayout();
    createSamplers();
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
    mirror(glowBricks_, "glowing bricks", 16);
    mirror(entries_, "light entries", 16);
    entries_.contents.clear();
    mirror(photonTargets_, "photon targets", 16);
    photonTargets_.contents.clear();
    photonCells_ = gpu::Buffer(context_, {.size = 64, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .memory = gpu::Memory::Device, .name = "photons"});
    caustics_ = gpu::Buffer(context_, {.size = 1024, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .memory = gpu::Memory::Device, .name = "caustics"});
    constexpr uint32_t kSkyPlaces = 6 + gpu::kLostSize.x * gpu::kLostSize.y + gpu::kSpreadSize.x * gpu::kSpreadSize.y + gpu::kSkySize.x * gpu::kSkySize.y;
    sky_ = gpu::Buffer(context_, {.size = kSkyPlaces * sizeof(glm::vec4), .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .memory = gpu::Memory::Device, .name = "sky"});
    lightGrid_ = gpu::Buffer(context_, {.size = VkDeviceSize(gpu::kGridSize.x) * gpu::kGridSize.y * gpu::kGridSize.z * gpu::kGridLights * sizeof(glm::uvec2), .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .memory = gpu::Memory::Device, .name = "light grid"});
    mirror(tables_, "chunk tables", 1024);
    blueNoise_.name = "blue noise";
    blueNoise_.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    update(blueNoise_, makeBlueNoise());
    pickBuffer_ = gpu::Buffer(context_, {.size = sizeof(gpu::PickResult) * gpu::kFramesInFlight,
                                         .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                         .memory = gpu::Memory::Readback,
                                         .name = "pick results"});
    const VkDeviceSize alignment = std::max<VkDeviceSize>(context_.limits().minUniformBufferOffsetAlignment, 1);
    frameStride_ = (sizeof(gpu::Frame) + alignment - 1) / alignment * alignment;
    frames_ = gpu::Buffer(context_, {.size = frameStride_ * gpu::kFramesInFlight, .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, .memory = gpu::Memory::Upload, .name = "frames"});
    water_ = gpu::Buffer(context_, {.size = 1024, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, .memory = gpu::Memory::Device, .name = "water"});
    makeRoom(256);
    uploadNow();
    writeDescriptors();
    buffersReplaced_ = false;
}

void GpuScene::createSetLayout() {
    const VkDevice device = context_.device();
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    std::vector<VkDescriptorPoolSize> poolSizes;
    const VkPhysicalDeviceLimits& limits = context_.limits();
    constexpr uint32_t kForOthers = 64; // what passes have besides
    mostImages_ = std::min({mostImages_, limits.maxPerStageDescriptorSampledImages - kForOthers, limits.maxDescriptorSetSampledImages - kForOthers, limits.maxPerStageResources - kForOthers});
    for (auto [type, count] : kBindings) {
        if (type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) count = mostImages_;
        bindings.push_back({static_cast<uint32_t>(bindings.size()), type, count, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
        poolSizes.push_back({type, count});
    }
    VkDescriptorSetLayoutCreateInfo setInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    setInfo.pBindings = bindings.data();
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    gpu::check(vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout), "create descriptor set layout");
    setLayout_ = gpu::UniqueDescriptorSetLayout(device, setLayout);
    context_.setName(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, setLayout, "scene set layout");

    VkDescriptorPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();
    VkDescriptorPool pool = VK_NULL_HANDLE;
    gpu::check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool), "create descriptor pool");
    descriptorPool_ = gpu::UniqueDescriptorPool(device, pool);
    context_.setName(VK_OBJECT_TYPE_DESCRIPTOR_POOL, pool, "scene descriptor pool");

    VkDescriptorSetAllocateInfo allocateInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocateInfo.descriptorPool = pool;
    allocateInfo.descriptorSetCount = 1;
    allocateInfo.pSetLayouts = &setLayout;
    gpu::check(vkAllocateDescriptorSets(device, &allocateInfo, &set_), "allocate descriptor set");
    context_.setName(VK_OBJECT_TYPE_DESCRIPTOR_SET, set_, "scene set");
}

void GpuScene::createSamplers() {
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

void GpuScene::writeDescriptors() {
    std::vector<VkDescriptorImageInfo> images;
    for (std::size_t i = 0; i < mostImages_; ++i) {
        const VkImageView view = i < textures_.size() ? textures_[i].image.view() : VK_NULL_HANDLE;
        images.push_back({VK_NULL_HANDLE, view ? view : white_.view(), VK_IMAGE_LAYOUT_GENERAL});
    }
    images.push_back({pixelated_.get(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED});
    images.push_back({smooth_.get(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED});
    std::vector<VkDescriptorBufferInfo> buffers{{frames_.handle(), 0, sizeof(gpu::Frame)}};
    for (const gpu::Buffer* buffer : {&scene_.buffer, &cells_, &bricks_, &blueNoise_.buffer, &lights_.buffer, &instances_.buffer, &materials_.buffer,
                                      &pickBuffer_, &tables_.buffer, &nodes_.buffer, &water_, &particles_.buffer, &glowBricks_.buffer, &entries_.buffer, &lightGrid_, &caustics_, &sky_, &photonTargets_.buffer, &photonCells_})
        buffers.push_back({buffer->handle(), 0, VK_WHOLE_SIZE});

    std::vector<VkWriteDescriptorSet> writes;
    const VkDescriptorImageInfo* nextImage = images.data();
    const VkDescriptorBufferInfo* nextBuffer = buffers.data();
    for (auto [type, count] : kBindings) {
        if (type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) count = mostImages_;
        VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = set_;
        write.dstBinding = static_cast<uint32_t>(writes.size());
        write.descriptorCount = count;
        write.descriptorType = type;
        if (type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || type == VK_DESCRIPTOR_TYPE_SAMPLER) write.pImageInfo = std::exchange(nextImage, nextImage + count);
        else write.pBufferInfo = nextBuffer++;
        writes.push_back(write);
    }
    vkUpdateDescriptorSets(context_.device(), static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

void GpuScene::bind(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameSlot) const {
    const auto offset = static_cast<uint32_t>(frameSlot * frameStride_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set_, 1, &offset);
}

void GpuScene::setFrame(uint32_t frameSlot, const gpu::Frame& frame) {
    std::memcpy(frames_.mapped() + frameSlot * frameStride_, &frame, sizeof(frame));
    frames_.flush(frameSlot * frameStride_, sizeof(frame));
}

void GpuScene::waitBeforeChange() {
    if (!buffersReplaced_) context_.waitIdle();
    buffersReplaced_ = true; // the descriptor set has to be written again
}

template <class T> bool GpuScene::update(Mirror<T>& mirror, std::vector<T> now) {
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

uint32_t GpuScene::maxChunks() const {
    const VkDeviceSize inOneBuffer = context_.limits().maxStorageBufferRange / kChunkBytes;
    const VkDeviceSize inMemory = context_.memoryUsage().budget / 4 * 3 / kChunkBytes; // the rest is for the images and other programs
    constexpr VkDeviceSize kCountable = 1u << 17; // by the shader, whose cells are numbered with 32 bits
    return static_cast<uint32_t>(std::min({inOneBuffer, inMemory, kCountable}));
}

void GpuScene::makeRoom(uint32_t chunks) {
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

void GpuScene::release(const Entry& entry) {
    if (!entry.chunk) return;
    const auto slot = slots_.find(entry.chunk);
    if (--slot->second.users > 0) return;
    poolFree_.push_back(slot->second.index);
    slots_.erase(slot);
}

bool GpuScene::updateChunks(const SceneView& view) {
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
                now = {shared->second.index, chunk.get()};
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
        if (now.code == gpu::kEmpty) known.entries.erase(stored);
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
        entry = {shared->second.index, &chunk};
    }
    return true;
}

void GpuScene::updateTables(const SceneView& view, bool chunksChanged) {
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
    const std::size_t most = std::min<std::size_t>(context_.limits().maxStorageBufferRange / sizeof(uint32_t), gpu::kEmpty);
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
        const std::size_t directorySize = std::size_t(known.regions.x) * known.regions.y * known.regions.z;
        tables.resize(first + directorySize, gpu::kEmpty);
        for (const auto& [coord, entry] : known.entries) {
            const glm::ivec3 chunk(coord.x, coord.y, coord.z);
            const glm::uvec3 region((chunk >> 3) - known.regionLo), at(chunk & (kRegion - 1));
            const std::size_t place = first + region.x + known.regions.x * (region.y + known.regions.y * region.z);
            if (tables[place] == gpu::kEmpty) {
                tables[place] = static_cast<uint32_t>(tables.size());
                tables.resize(tables.size() + kPage, gpu::kEmpty);
            }
            tables[tables[place] + at.x + gpu::kRegion * (at.y + gpu::kRegion * at.z)] = entry.code;
        }
        if (tables.size() > most) {
            log::warn("some voxels are not shown: there are too many for the graphics card");
            known.regions = glm::uvec3(0);
            tables.resize(first);
            continue;
        }
        findEmptySpace(known.regions, std::span(tables).subspan(first, directorySize));
        for (std::size_t page = first + directorySize; page < tables.size(); page += kPage)
            findEmptySpace(glm::uvec3(gpu::kRegion), std::span(tables).subspan(page, kPage));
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

namespace {
glm::vec3 meanColour(const ImageRgba8& image) { // as light
    if (image.pixels.empty()) return glm::vec3(1.0f);
    std::array<std::array<uint64_t, 256>, 3> counts{};
    for (std::size_t i = 0; i + 3 < image.pixels.size(); i += 4)
        for (std::size_t c = 0; c < 3; ++c) ++counts[c][image.pixels[i + c]];
    glm::dvec3 sum(0.0);
    for (std::size_t value = 0; value < 256; ++value) {
        const double v = double(value) / 255.0, light = v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
        for (int c = 0; c < 3; ++c) sum[c] += light * double(counts[std::size_t(c)][value]);
    }
    return glm::vec3(sum / (double(image.width) * double(image.height)));
}
} // namespace

// How strongly a material with images for its glow lights the scene follows from their mean (design v4 11.1). The shader looks
// at the images themselves; the mean only says how often it does that.
std::vector<gpu::Material> GpuScene::withMeanGlow(std::vector<gpu::Material> materials) const {
    for (gpu::Material& material : materials) {
        if (material.glowImages == glm::uvec3(0)) continue;
        glm::vec3 mean(0.0f);
        for (uint32_t side = 0; side < kSides; ++side)
            if (const uint32_t image = (material.glowImages[int(side / 2)] >> (16 * (side % 2))) & 0xFFFFu; image != 0) mean += textures_[image - 1].mean / float(kSides);
        material.glow = glm::max(mean, material.albedo * 0.02f); // the user can switch the images off
    }
    return materials;
}

std::vector<gpu::Material> GpuScene::materialsOf(const SceneView& view) const {
    std::vector<gpu::Material> materials = view.materials;
    if (view.images.size() <= mostImages_) return materials;
    for (gpu::Material& material : materials)
        for (glm::uvec3* perSide : {&material.images, &material.bumps, &material.roughnessImages, &material.glowImages})
            for (uint32_t side = 0; side < kSides; ++side)
                if (const uint32_t shift = 16 * (side % 2); (((*perSide)[int(side / 2)] >> shift) & 0xFFFFu) > mostImages_) (*perSide)[int(side / 2)] &= ~(0xFFFFu << shift);
    return materials;
}

void GpuScene::updateTextures(const SceneView& view) {
    if (textures_.size() < view.images.size()) textures_.resize(view.images.size());
    std::vector<std::size_t> changed;
    for (std::size_t i = 0; i < textures_.size(); ++i) {
        const SceneView::ImageView now = i < view.images.size() ? view.images[i] : SceneView::ImageView{};
        if (textures_[i].source == now) continue;
        waitBeforeChange();
        imagesChanged_ = true;
        textures_[i] = {.source = now}; // the memory of the old one first
        if (now.file && i < mostImages_) changed.push_back(i);
    }
    const std::size_t threads = std::max(1u, std::thread::hardware_concurrency());
    for (std::size_t first = 0; first < changed.size(); first += threads) {
        struct Decoded {
            ImageRgba8 pixels;
            glm::vec3 mean;
        };
        std::vector<std::future<Decoded>> decoded;
        for (std::size_t i = first; i < std::min(first + threads, changed.size()); ++i)
            decoded.push_back(std::async(std::launch::async, [&, source = textures_[changed[i]].source] {
                if (!decodeImage_) throw std::runtime_error("no decoder for images");
                ImageRgba8 pixels = decodeImage_(*source.file);
                const glm::vec3 mean = source.isColour ? meanColour(pixels) : glm::vec3(1.0f);
                return Decoded{std::move(pixels), mean};
            }));
        for (std::size_t i = 0; i < decoded.size(); ++i) {
            try {
                const auto [pixels, mean] = decoded[i].get();
                Texture& texture = textures_[changed[first + i]];
                const VkExtent2D extent{pixels.width, pixels.height};
                texture.image = pixels.bright.empty()
                                    ? gpu::makeTexture(context_, extent, std::as_bytes(std::span(pixels.pixels)), "image", texture.source.isColour ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM)
                                    : gpu::makeTexture(context_, extent, std::as_bytes(std::span(pixels.bright)), "bright image", VK_FORMAT_R16G16B16A16_SFLOAT);
                texture.mean = mean;
            } catch (const gpu::Error& error) { // most likely out of memory
                log::warn("an image is not shown: {}", error.what());
            } catch (const std::runtime_error& error) {
                log::warn("an image is not shown: {}", error.what());
                textures_[changed[first + i]].isDamaged = true;
            }
        }
    }
}

VkDeviceSize GpuScene::imageMemory() const {
    VkDeviceSize sum = 0;
    for (const Texture& texture : textures_) {
        if (texture.image.handle() == VK_NULL_HANDLE) continue;
        const VkExtent3D extent = texture.image.extent();
        const VkDeviceSize perPixel = texture.image.format() == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4;
        sum += VkDeviceSize(extent.width) * extent.height * perPixel * 4 / 3; // with the smaller ones for far away
    }
    return sum;
}

// The heights of all waters, one after another. They change in every frame while there are waves.
void GpuScene::updateWater(const SceneView& view) {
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

void GpuScene::updateInstances(const SceneView& view, uint32_t causticSize, gpu::Scene& scene) {
    causticWaters_ = 0;
    std::vector<gpu::VolumeInstance> instances;
    std::vector<Box> boxes;
    std::vector<uint32_t> covering; // those that are transparent somewhere
    std::unordered_map<Uuid, Placed> placed; // in this frame
    uint32_t glowing = 0; // bricks in the list of lights
    drawnEntities_.clear();
    instanceVolumes_.clear();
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
        const auto before = placed_.find(instance.entity);
        const Placed now{instance.worldFromLocal, before == placed_.end() ? nextId() : before->second.id};
        const glm::mat4 rows = glm::transpose(before == placed_.end() ? now.worldFromLocal : before->second.worldFromLocal);
        for (int row = 0; row < 3; ++row) out.previous[row] = rows[row];
        out.id = now.id;
        placed.emplace(instance.entity, now);
        out.regionMin = volume.regionLo;
        out.directory = volume.directory;
        out.regionDims = volume.regions;
        out.priority = instance.priority;
        out.flags = instance.flags | (instance.isOnGrid ? 0u : gpu::kTurned);
        if (before != placed_.end() && before->second.worldFromLocal != now.worldFromLocal) out.flags |= gpu::kMoved;
        out.boxLo = box.lo;
        out.boxHi = box.hi;
        out.imageOffset = instance.imageOffset;
        if (volume.glowCount > 0 && glowing + volume.glowCount <= kMostGlow) { // otherwise only rays find it
            glowing += volume.glowCount;
            out.flags |= gpu::kGlowIsListed;
        }
        if (volume.transparent && instance.isOnGrid) covering.push_back(uint32_t(instances.size()));
        instances.push_back(out);
        if (instance.isOnGrid) {
            const glm::vec3 origin(instance.worldFromLocal[3]);
            boxes.push_back({glm::vec3(box.lo) + origin, glm::vec3(box.hi) + origin});
        } else {
            boxes.push_back(enclosing(box, instance.worldFromLocal));
        }
        drawnEntities_.push_back(instance.entity);
        instanceVolumes_.push_back(view.volumes[instance.volume].volume->identity);
        hasTransparency_ |= volume.transparent;
    }
    for (std::size_t i = 0; i < view.waters.size(); ++i) {
        const WaterView& water = view.waters[i];
        const WaterSurface& surface = *water.surface;
        gpu::VolumeInstance out{};
        out.worldFromLocal = out.localFromWorld = glm::mat4(1.0f); // its cells are those of the world
        out.previous[0] = glm::vec4(water.ripples, 0.0f);
        const gpu::Material& look = view.materials[water.material];
        const bool hasCaustics = causticSize > 0 && water.ripples.x > 0.0f && look.bending > 1.0f && (look.flags & gpu::kCastsCaustics) && causticWaters_ < gpu::kCausticWaters;
        out.previous[1] = {surface.position.y, hasCaustics ? float(causticWaters_++) : -1.0f, 0.0f, 0.0f};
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
        instanceVolumes_.push_back(0);
        hasTransparency_ |= view.materials[water.material].transmission > 0.0f && view.materials[water.material].metallic < 1.0f;
    }
    hasWater_ = !view.waters.empty();
    if (const VkDeviceSize size = VkDeviceSize(causticWaters_) * 2 * gpu::kCausticMaps * causticSize * causticSize * sizeof(uint32_t); size > caustics_.size()) {
        waitBeforeChange();
        caustics_ = {};
        caustics_ = gpu::Buffer(context_, {.size = size, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .memory = gpu::Memory::Device, .name = "caustics"});
    }
    placed_ = std::move(placed);
    if (boxes != boxes_ || view.waters.size() != watersInTree_) {
        boxes_ = std::move(boxes);
        watersInTree_ = view.waters.size();
        std::vector<gpu::Node> nodes = buildTree(boxes_, watersInTree_, gpu::kTreeOrders);
        if (!nodes.empty()) update(nodes_, std::move(nodes));
    }
    const std::size_t nodeCount = boxes_.empty() ? 0 : nodes_.contents.size() / gpu::kTreeOrders;
    for (const uint32_t above : covering)
        forEachOverlap(std::span(nodes_.contents).first(nodeCount), boxes_[above], [&](uint32_t below) {
            if (instances[below].priority < instances[above].priority && !(instances[below].flags & gpu::kWater)) instances[below].flags |= gpu::kMayBeCovered;
        });
    // Something that has just stopped is where it was in the last frame. That changes no picture.
    const auto place = [](gpu::VolumeInstance instance) {
        for (glm::vec4& row : instance.previous) row = glm::vec4(0.0f);
        instance.flags &= ~gpu::kMoved;
        return instance;
    };
    const bool isSame = std::ranges::equal(instances, instances_.contents, [&](const auto& a, const auto& b) { return sameBytes(place(a), place(b)); });
    unseenWrites_ = update(instances_, std::move(instances)) && isSame ? 1 : 0;
    scene.waterCount = uint32_t(view.waters.size());
    scene.firstWater = uint32_t(boxes_.size()) - scene.waterCount;
    scene.nodeCount = static_cast<uint32_t>(nodeCount);
}

// Both change in every frame, so the tree is made anew.
void GpuScene::updateParticles(const SceneView& view, gpu::Scene& scene) {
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

// The bricks that glow, of every volume that is visible. Copies share them, and chunks that have not changed keep theirs.
void GpuScene::updateGlow(const SceneView& view, const LightOptions& options) {
    std::vector<uint64_t> now;
    if (options.usesGlow) {
        const auto glows = [&](const auto& used) { return used.first < view.materials.size() && isLight(view.materials[used.first]); };
        for (const VolumeView& v : view.volumes) {
            if (std::ranges::none_of(v.volume->usage, glows)) continue;
            now.insert(now.end(), {v.volume->identity, v.volume->revision});
        }
    }
    if (!now.empty()) now.push_back(view.materialsRevision);
    if (now == glowVolumes_) return;
    const std::vector<gpu::Material> materials = withMeanGlow(materialsOf(view));
    const bool sameMaterials = !now.empty() && !glowVolumes_.empty() && now.back() == glowVolumes_.back();
    glowVolumes_ = std::move(now);
    std::vector<gpu::GlowBrick> bricks;
    for (const VolumeView& v : view.volumes) {
        GpuVolume& known = volumes_.at(v.volume->identity);
        std::map<ChunkCoord, GpuVolume::Glow> before;
        if (sameMaterials) before = std::move(known.glow);
        known.glow.clear();
        known.firstGlow = static_cast<uint32_t>(bricks.size());
        known.glowCount = 0;
        if (std::ranges::find(glowVolumes_, v.volume->identity) == glowVolumes_.end()) continue;
        for (const auto& [coord, chunk] : v.volume->chunks) {
            const auto old = before.find(coord);
            GpuVolume::Glow glow{chunk, old != before.end() && old->second.chunk == chunk ? std::move(old->second.bricks) : glowOf(*chunk, materials)};
            for (gpu::GlowBrick brick : glow.bricks) {
                brick.corner += glm::ivec3(coord.x, coord.y, coord.z) * int(gpu::kChunk);
                bricks.push_back(brick);
            }
            known.glow.emplace(coord, std::move(glow));
        }
        known.glowCount = static_cast<uint32_t>(bricks.size()) - known.firstGlow;
    }
    update(glowBricks_, std::move(bricks));
}

void GpuScene::updateLights(const SceneView& view, const LightOptions& options, gpu::Scene& scene) {
    std::vector<gpu::Light> lights = view.lights;
    mainLampCount_ = lamps_.choose(lights, view.lightIds, view.camera.position, options);
    for (gpu::Light& light : lights) {
        light.beam = light.exact;
        if (!options.choosesAtRandom && light.exact > 0.0f) light.exact = 1.0f; // there is no other way to it
    }
    scene.lightCount = static_cast<uint32_t>(lights.size());
    const uint32_t others = scene.lightCount - mainLampCount_;
    directLamps_ = std::min(others, options.directLamps);

    std::vector<gpu::LightEntry> entries;
    if (options.choosesAtRandom)
        for (uint32_t i = 0; i < scene.lightCount; ++i) {
            if (i >= mainLampCount_ && i < mainLampCount_ + directLamps_) continue;
            if (const float power = powerOf(lights[i]) * (1.0f - lights[i].exact); power > 0.0f) entries.push_back({i, gpu::kNone, power, 0.0f});
        }
    if (options.usesGlow) {
        for (std::size_t i = 0; i < instanceVolumes_.size(); ++i) {
            if (instanceVolumes_[i] == 0) continue;
            const GpuVolume& volume = volumes_.at(instanceVolumes_[i]);
            if ((instances_.contents[i].flags & gpu::kGlowIsListed) == 0) continue;
            for (uint32_t b = volume.firstGlow; b < volume.firstGlow + volume.glowCount; ++b)
                entries.push_back({b, static_cast<uint32_t>(i), powerOf(glowBricks_.contents[b]), 0.0f});
        }
    }
    double sum = 0.0, all = 0.0;
    for (const gpu::LightEntry& entry : entries) all += entry.power;
    for (gpu::LightEntry& entry : entries) {
        sum += entry.power;
        entry.upTo = static_cast<float>(sum / all);
    }
    if (!entries.empty()) entries.back().upTo = 1.0f;
    scene.entryCount = static_cast<uint32_t>(entries.size());
    update(lights_, std::move(lights));
    update(entries_, std::move(entries));
}

void GpuScene::makeRoomForPhotons(uint32_t cells, uint32_t tables) {
    if (cells == photonCellCount_ && tables == photonTables_) return;
    photonCellCount_ = cells;
    photonTables_ = tables;
    waitBeforeChange();
    photonCells_ = {};
    photonCells_ = gpu::Buffer(context_, {.size = std::max<VkDeviceSize>(cells * tables * kPhotonCellBytes, 64), .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, .memory = gpu::Memory::Device, .name = "photons"});
    writeDescriptors();
    buffersReplaced_ = false;
}

void GpuScene::updatePhotons(const SceneView& view, const LightOptions& options, const gpu::Scene& scene) {
    photons_ = 0;
    photonReach_ = 0.0f;
    photonsMoved_ = photonsAreOthers_ = true;
    if (options.photons.count == 0) return;
    const auto casts = [&](const auto& used) { return used.first < view.materials.size() && (isLens(view.materials[used.first]) || isMirror(view.materials[used.first])); };
    for (const VolumeView& v : view.volumes) {
        GpuVolume& known = volumes_.at(v.volume->identity);
        if (known.castersRevision == v.volume->revision && known.castersMaterials == view.materialsRevision) continue;
        const std::map<ChunkCoord, GpuVolume::Caster> before = std::move(known.casters);
        known.casters.clear();
        const bool sameMaterials = known.castersMaterials == view.materialsRevision;
        known.castersRevision = v.volume->revision;
        known.castersMaterials = view.materialsRevision;
        if (std::ranges::none_of(v.volume->usage, casts)) continue;
        for (const auto& [coord, chunk] : v.volume->chunks) {
            const auto old = before.find(coord);
            known.casters.emplace(coord, GpuVolume::Caster{chunk, sameMaterials && old != before.end() && old->second.chunk == chunk ? old->second.box : casterIn(*chunk, view.materials)});
        }
    }
    std::vector<Caster> casters;
    std::size_t places = 0, things = view.materialsRevision;
    const auto mix = [](std::size_t& hash, const auto& value) {
        hash = std::hash<std::string_view>{}({reinterpret_cast<const char*>(&value), sizeof(value)}) + 0x9E3779B97F4A7C15ull * (hash ^ (hash >> 29));
    };
    for (uint32_t i = 0; i < scene.firstWater; ++i) {
        const GpuVolume& volume = volumes_.at(instanceVolumes_[i]);
        bool isUsed = false;
        for (const auto& [coord, caster] : volume.casters) {
            if (!caster.box) continue;
            casters.push_back({i, caster.box->movedBy(glm::ivec3(coord.x, coord.y, coord.z) * int(gpu::kChunk))});
            isUsed = true;
        }
        if (!isUsed) continue;
        mix(places, instances_.contents[i].worldFromLocal);
        mix(things, instances_.contents[i].id);
        mix(things, volume.revision);
    }
    const std::span<const gpu::Light> lamps = std::span(lights_.contents).first(mainLampCount_);
    for (const gpu::Light& lamp : lamps) mix(places, lamp);
    mix(things, mainLampCount_);
    PhotonPlan plan = planPhotons(casters, instances_.contents, scene, lamps, view.camera.position, options.photons);
    if (plan.targets.empty()) return;
    photons_ = plan.targets.back().first + plan.targets.back().count;
    photonReach_ = plan.reach;
    // The sun may move on a little, as it does all day long.
    constexpr float kStill = 0.9999994f; // cosine of 0.06 degrees
    mix(things, plan.squares);
    photonSquares_ = plan.squares;
    photonsAreOthers_ = std::exchange(photonThings_, things) != things;
    const std::size_t placesBefore = std::exchange(photonPlaces_, places);
    const glm::vec3 sunBefore = std::exchange(photonSun_, scene.sunDirection);
    photonsMoved_ = placesBefore != places || glm::dot(sunBefore, scene.sunDirection) < kStill;
    update(photonTargets_, std::move(plan.targets));
}

bool GpuScene::prepare(const SceneView& view, const LightOptions& options) {
    assert(writes_.empty()); // record() or skip() came after the last call
    updateTextures(view);
    updateTables(view, updateChunks(view));
    gpu::Scene scene = view.scene;
    if (scene.skyImage > mostImages_) scene.skyImage = 0;
    updateWater(view);
    updateGlow(view, options);
    updateInstances(view, options.causticSize, scene);
    updateParticles(view, scene);
    updateLights(view, options, scene);
    updatePhotons(view, options, scene);
    update(scene_, {scene});
    update(materials_, materialsOf(view));
    const auto damaged = std::count_if(textures_.begin(), textures_.end(), [](const Texture& t) { return t.isDamaged; });
    const auto withoutRoom = std::count_if(textures_.begin(), textures_.end(), [](const Texture& t) { return t.source.file && !t.isDamaged && !t.image.view(); });
    const std::size_t tooMany = view.images.size() > mostImages_ ? view.images.size() - mostImages_ : 0;
    isMemoryFull_ = chunksLeftOut_ > 0 || withoutRoom > std::ptrdiff_t(tooMany);
    problem_.clear();
    if (chunksLeftOut_ > 0) problem_ = std::format("The memory of the GPU is full: {} of {} chunks of voxels are not shown.", chunksLeftOut_, chunksLeftOut_ + poolUsed_);
    else if (tooMany > 0) problem_ = std::format("This graphics card can use {} images at once: {} are not shown.", mostImages_, tooMany);
    else if (withoutRoom > 0) problem_ = std::format("The memory of the GPU is full: {} images of materials are not shown.", withoutRoom);
    else if (damaged > 0) problem_ = std::format("{} images of materials are damaged and not shown.", damaged);

    const bool imagesChanged = std::exchange(imagesChanged_, false), changed = imagesChanged || writes_.size() > unseenWrites_;
    VkDeviceSize size = 0;
    for (const Write& write : writes_) size += write.size + 16; // for the alignment
    if (size > uploadPerFrame_) uploadNow();
    if (std::exchange(buffersReplaced_, false)) writeDescriptors();
    return changed;
}

void GpuScene::uploadNow() {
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

void GpuScene::skip() {
    if (!writes_.empty()) uploadNow();
}

void GpuScene::recordUploads(VkCommandBuffer cmd, uint32_t frameSlot) {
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

void GpuScene::askFor(uint32_t frameSlot, const PickRequest& request) {
    picks_[frameSlot] = PendingPick{request, drawnEntities_};
}

std::optional<Pick> GpuScene::collectPick(uint32_t frameSlot) {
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

} // namespace vx::render
