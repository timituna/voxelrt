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
#include <utility>

namespace vx::render {
namespace {

constexpr VkDeviceSize kChunkBytes = kChunkCells;
constexpr VkDeviceSize kBrickBytes = sizeof(Chunk::bricks);

constexpr VkDeviceSize kUploadPerFrame = 8ull << 20; // more than this is uploaded at once, waiting for the GPU
constexpr VkDeviceSize kUploadBatch = 32ull << 20;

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
                    for (uint32_t y = by; y < by + kBrick; ++y, out += kBrick)
                        std::memcpy(out, &chunk.cells[bx + kChunk * (y + kChunk * z)], kBrick);
}

// Descriptor set 0, in binding order (design v2 6.2).
constexpr VkDescriptorType kBindings[]{
    VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  // 0 scene image
    VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  // 1 accumulation
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, // 2 cells of all chunks
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, // 3 bricks of all chunks
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, // 4 scene
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, // 5 point lights
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, // 6 instances
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, // 7 palettes
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, // 8 materials
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, // 9 pick results
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, // 10 chunk tables
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, // 11 tree over the instances
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, // 12 selected cells
};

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
      extent_(desc.extent), settings_(desc.settings), staging_(context, kUploadPerFrame) {
    createPipelineLayout();
    pipelines_[0] = createPipeline(false);
    shaderTime_ = std::filesystem::last_write_time(shaderPath_);

    const auto mirror = [&]<class T>(Mirror<T>& m, const char* name, std::size_t count = 1, VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) {
        m.name = name;
        m.usage = usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        update(m, std::vector<T>(count));
    };
    mirror(scene_, "scene", 1, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    mirror(lights_, "point lights", gpu::kMaxPointLights);
    mirror(materials_, "materials", gpu::kMaxMaterials);
    mirror(instances_, "instances", 64);
    mirror(nodes_, "tree", 128);
    mirror(palettes_, "palettes", std::size_t(gpu::kPaletteSize) * 16);
    mirror(tables_, "chunk tables", 1024);
    mirror(selection_, "selected cells", 1024);
    pickBuffer_ = gpu::Buffer(context_, {.size = sizeof(gpu::PickResult) * gpu::kFramesInFlight,
                                         .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                         .memory = gpu::Memory::Readback,
                                         .name = "pick results"});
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
    for (const VkDescriptorType type : kBindings) {
        bindings.push_back({static_cast<uint32_t>(bindings.size()), type, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
        poolSizes.push_back({type, 1});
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

void Renderer::writeDescriptors() {
    const std::array<VkDescriptorImageInfo, 2> images{{{VK_NULL_HANDLE, sceneImage_.view(), VK_IMAGE_LAYOUT_GENERAL},
                                                       {VK_NULL_HANDLE, accumulation_.view(), VK_IMAGE_LAYOUT_GENERAL}}};
    std::vector<VkDescriptorBufferInfo> buffers;
    for (const gpu::Buffer* buffer : {&cells_, &bricks_, &scene_.buffer, &lights_.buffer, &instances_.buffer, &palettes_.buffer, &materials_.buffer,
                                      &pickBuffer_, &tables_.buffer, &nodes_.buffer, &selection_.buffer})
        buffers.push_back({buffer->handle(), 0, VK_WHOLE_SIZE});

    std::vector<VkWriteDescriptorSet> writes;
    const VkDescriptorImageInfo* nextImage = images.data();
    const VkDescriptorBufferInfo* nextBuffer = buffers.data();
    for (const VkDescriptorType type : kBindings) {
        VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = set_;
        write.dstBinding = static_cast<uint32_t>(writes.size());
        write.descriptorCount = 1;
        write.descriptorType = type;
        if (type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) write.pImageInfo = nextImage++;
        else write.pBufferInfo = nextBuffer++;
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

void Renderer::makeRoom(uint32_t chunks) {
    const VkDeviceSize limit = std::min<VkDeviceSize>(context_.limits().maxStorageBufferRange / kChunkBytes, 1u << 19); // what the shader can count
    const auto most = static_cast<uint32_t>(limit);
    const uint32_t needed = std::min(chunks, most);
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

void Renderer::release(GpuModel& model) {
    for (const auto& [coord, slot] : model.chunks) poolFree_.push_back(slot);
    model.chunks.clear();
}

bool Renderer::updateChunks(const SceneView& view) {
    bool moved = false;
    for (auto& [id, model] : models_) model.isPresent = false;
    for (const ModelView& m : view.models) {
        const auto known = models_.find(m.asset);
        if (known != models_.end()) known->second.isPresent = known->second.handle == m.handle;
    }
    const std::size_t freeBefore = poolFree_.size();
    for (auto it = models_.begin(); it != models_.end();) {
        if (it->second.isPresent) {
            ++it;
            continue;
        }
        release(it->second);
        it = models_.erase(it);
        moved = true;
    }

    struct Wanted {
        GpuModel* model;
        ChunkCoord coord;
        const Chunk* chunk;
    };
    std::vector<Wanted> added;
    const auto write = [&](uint32_t slot, const Chunk& chunk) {
        writes_.push_back({&cells_, slot * kChunkBytes, kChunkBytes, nullptr, &chunk});
        writes_.push_back({&bricks_, slot * kBrickBytes, kBrickBytes, &chunk.bricks});
    };
    for (const ModelView& m : view.models) {
        const auto [entry, isNew] = models_.try_emplace(m.asset);
        GpuModel& model = entry->second;
        if (isNew) {
            model.handle = m.handle;
            for (const auto& [coord, chunk] : m.model->chunks) added.push_back({&model, coord, &chunk});
            moved = true;
            continue;
        }
        for (const ChunkCoord coord : m.dirtyChunks) {
            const auto now = m.model->chunks.find(coord);
            const auto stored = model.chunks.find(coord);
            if (now == m.model->chunks.end()) {
                if (stored == model.chunks.end()) continue;
                poolFree_.push_back(stored->second);
                model.chunks.erase(stored);
                moved = true;
            } else if (stored != model.chunks.end()) {
                write(stored->second, now->second);
            } else {
                added.push_back({&model, coord, &now->second});
            }
        }
    }
    if (chunksLeftOut_ > 0 && poolFree_.size() > freeBefore) { // perhaps everything fits now: start again
        models_.clear();
        poolFree_.clear();
        poolUsed_ = chunksLeftOut_ = 0;
        writes_.clear();
        updateChunks(view);
        return true;
    }
    if (added.empty()) return moved;

    const std::size_t used = poolUsed_ - poolFree_.size();
    makeRoom(static_cast<uint32_t>(used + added.size()));
    for (const Wanted& wanted : added) {
        uint32_t slot = 0;
        if (!poolFree_.empty()) {
            slot = poolFree_.back();
            poolFree_.pop_back();
        } else if (poolUsed_ < poolSize_) {
            slot = poolUsed_++;
        } else {
            ++chunksLeftOut_;
            continue;
        }
        wanted.model->chunks.emplace(wanted.coord, slot);
        write(slot, *wanted.chunk);
    }
    return true;
}

// Palettes, tables and boxes.
void Renderer::updateModels(const SceneView& view, bool chunksMoved) {
    const Assets& assets = *view.assets;
    bool palettesChanged = chunksMoved;
    for (const ModelView& m : view.models) {
        GpuModel& model = models_.at(m.asset);
        if (model.revision == m.revision && model.materialsRevision == assets.materialsRevision) continue;
        if (model.revision != m.revision) model.box = solidBounds(*m.model).value_or(CellBox{});
        model.revision = m.revision;
        model.materialsRevision = assets.materialsRevision;
        model.transparent = false;
        model.materials.fill(assets.materials.find(kDefaultMaterial).index);
        for (uint32_t slot = 1; slot < gpu::kPaletteSize; ++slot) {
            if (m.model->palette[slot].isNull()) continue;
            const AssetHandle<MaterialAsset> handle = assets.materials.find(m.model->palette[slot]);
            const MaterialAsset* material = assets.materials.get(handle);
            if (!material) continue;
            model.materials[slot] = handle.index;
            model.transparent |= m.model->usage[slot] > 0 && material->transmission > 0.0f && material->metallic < 1.0f;
        }
        palettesChanged = true;
    }
    if (palettesChanged) {
        std::vector<uint32_t> palettes;
        palettes.reserve(models_.size() * gpu::kPaletteSize);
        for (auto& [id, model] : models_) {
            model.palette = static_cast<uint32_t>(palettes.size());
            palettes.insert(palettes.end(), model.materials.begin(), model.materials.end());
        }
        update(palettes_, std::move(palettes));
    }
    if (!chunksMoved) return;
    std::vector<uint32_t> tables;
    for (auto& [id, model] : models_) {
        if (model.chunks.empty()) continue;
        glm::ivec3 lo(kReach), hi(-kReach);
        for (const auto& [coord, slot] : model.chunks) {
            lo = glm::min(lo, glm::ivec3(coord.x, coord.y, coord.z));
            hi = glm::max(hi, glm::ivec3(coord.x, coord.y, coord.z) + 1);
        }
        model.table = static_cast<uint32_t>(tables.size());
        model.tableLo = lo;
        model.tableSize = glm::uvec3(hi - lo);
        const auto place = [&](ChunkCoord c) {
            const glm::uvec3 at(glm::ivec3(c.x, c.y, c.z) - lo);
            return model.table + at.x + std::size_t(model.tableSize.x) * (at.y + std::size_t(model.tableSize.y) * at.z);
        };
        tables.resize(tables.size() + std::size_t(model.tableSize.x) * model.tableSize.y * model.tableSize.z);
        for (const auto& [coord, slot] : model.chunks) tables[place(coord)] = slot + 1;
    }
    update(tables_, std::move(tables));
}

void Renderer::updateInstances(const SceneView& view, gpu::Scene& scene) {
    std::vector<gpu::Instance> instances;
    drawnEntities_.clear();
    hasTransparency_ = false;
    scene.selectedInstance = gpu::kNone;
    for (const InstanceView& instance : view.instances) {
        const auto found = models_.find(instance.model);
        if (found == models_.end() || found->second.chunks.empty()) continue;
        const GpuModel& model = found->second;
        // Chunks may be left out for lack of memory: stay inside the table.
        const glm::ivec3 tableLo = model.tableLo * int(gpu::kChunk), tableHi = tableLo + glm::ivec3(model.tableSize * gpu::kChunk);
        gpu::Instance out{};
        out.origin = instance.origin;
        out.palette = model.palette;
        out.lo = instance.origin + glm::max(model.box.lo, tableLo);
        out.table = model.table;
        out.hi = instance.origin + glm::min(model.box.hi, tableHi);
        out.tableLo = model.tableLo;
        out.tableSize = model.tableSize;
        if (instance.entity == view.selection.entity) scene.selectedInstance = static_cast<uint32_t>(instances.size());
        instances.push_back(out);
        drawnEntities_.push_back(instance.entity);
        hasTransparency_ |= model.transparent;
    }
    if (update(instances_, std::move(instances))) update(nodes_, buildTree(instances_.contents));
    scene.nodeCount = static_cast<uint32_t>(nodes_.contents.size());
    if (instances_.contents.empty()) scene.nodeCount = 0;
}

// See isSelected() in shaders/include/dda.glsl.
void Renderer::updateSelection(const SceneView& view) {
    const SelectionView& selection = view.selection;
    if (selection.entity == selectionEntity_ && selection.revision == selectionRevision_) return;
    selectionEntity_ = selection.entity;
    selectionRevision_ = selection.revision;
    std::vector<uint32_t> words(7);
    if (selection.cells && !selection.cells->empty()) {
        glm::ivec3 lo(kReach), hi(-kReach);
        for (const auto& [coord, bits] : selection.cells->chunks()) {
            lo = glm::min(lo, glm::ivec3(coord.x, coord.y, coord.z));
            hi = glm::max(hi, glm::ivec3(coord.x, coord.y, coord.z) + 1);
        }
        const glm::ivec3 size = hi - lo;
        for (int i = 0; i < 3; ++i) {
            words[std::size_t(i)] = static_cast<uint32_t>(lo[i]);
            words[std::size_t(3 + i)] = static_cast<uint32_t>(size[i]);
        }
        words.resize(6 + std::size_t(size.x) * std::size_t(size.y) * std::size_t(size.z));
        for (const auto& [coord, bits] : selection.cells->chunks()) {
            const glm::ivec3 at = glm::ivec3(coord.x, coord.y, coord.z) - lo;
            words[6 + std::size_t(at.x) + std::size_t(size.x) * (std::size_t(at.y) + std::size_t(size.y) * std::size_t(at.z))] = static_cast<uint32_t>(words.size());
            words.insert(words.end(), bits.begin(), bits.end());
        }
    }
    update(selection_, std::move(words));
}

void Renderer::prepare(const SceneView& view) {
    assert(writes_.empty()); // record() or skip() came after the last call
    updateModels(view, updateChunks(view));
    updateSelection(view);
    gpu::Scene scene = view.scene;
    scene.maxSteps = settings_.maxSteps;
    scene.maxTransparentSurfaces = settings_.maxTransparentSurfaces;
    updateInstances(view, scene);
    update(scene_, {scene});
    update(lights_, {view.pointLights.begin(), view.pointLights.end()});
    std::vector<gpu::Material> materials(gpu::kMaxMaterials);
    std::copy(view.materials.begin(), view.materials.end(), materials.begin());
    update(materials_, std::move(materials));
    problem_ = chunksLeftOut_ == 0 ? std::string() : std::format("The memory of the GPU is full: {} of {} chunks of voxels are not shown.",
                                                                 chunksLeftOut_, chunksLeftOut_ + poolUsed_);

    if (!writes_.empty()) resetAccumulation_ = true;
    VkDeviceSize size = 0;
    for (const Write& write : writes_) size += write.size + 16; // for the alignment
    if (size > kUploadPerFrame) uploadNow();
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
                if (write.chunk || used == kUploadBatch) break; // chunks are not divided
                size = kUploadBatch - used;
            }
            if (write.chunk) packCells(*write.chunk, staging.mapped() + used);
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
        if (write.chunk) packCells(*write.chunk, slice->data);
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
    pick.entity = asked->entities[result.instance];
    pick.voxel = result.voxel;
    pick.normal[static_cast<int>(result.face / 2)] = result.face % 2 == 1 ? 1 : -1;
    return pick;
}

void Renderer::record(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view, gpu::GpuTimer& timer,
                      std::optional<PickRequest> pick) {
    gpu::UniquePipeline& pipeline = pipelines_[hasTransparency_ ? 1 : 0];
    if (!pipeline.get()) pipeline = createPipeline(hasTransparency_);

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
    frame.jitter = jitterFor(sampleCount_);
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
