// The renderer service: one compute pipeline, one descriptor set and the images it works on
// (design 6.1, 6.7). It only ever sees a SceneView.
#pragma once

#include "core/assets.h"
#include "core/settings.h"
#include "core/voxel_ops.h"
#include "gpu/gpu_timer.h"
#include "gpu/resources.h"
#include "gpu/shader.h"
#include "gpu/staging_ring.h"
#include "render/scene_view.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace vx::render {

struct RendererDesc {
    std::filesystem::path shaderDir;
    VkExtent2D extent{1280, 720};
    RenderSettings settings; // `resolution` is ignored: `extent` is what it means in pixels
    // For the images of materials, PNG or JPEG. Throws std::runtime_error. May be called on several threads at once.
    std::function<ImageRgba8(std::span<const std::byte>)> decodeImage;
    bool debugPrintf = false;
};

struct PickRequest { // what is under this pixel of the render image?
    glm::uvec2 pixel{0};
    uint64_t id = 0; // chosen by whoever asks; comes back with the answer
};

struct Pick { // the answer, for the frame in which the question was asked
    PickRequest request;
    bool hit = false;       // false: only the sky
    Uuid entity;            // the group or the loose voxels; null: the selected voxels
    glm::ivec3 cell{0};     // of the world; of the group itself if that is turned
    glm::ivec3 normal{0};   // of the face that was hit, likewise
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

    // Call once per frame, before record(): brings the GPU's copy of the scene up to date. Small changes are
    // uploaded by record(). Large ones, such as a whole project, are uploaded here, waiting for the GPU, unless
    // SceneView::spreadUploads says that they may take several frames.
    void prepare(const SceneView& view);

    // Call when the slot's fence has signalled and before record(): the answer to the question that was
    // recorded into this slot the last time, if there was one.
    std::optional<Pick> collectPick(uint32_t frameSlot);

    // Records uploads and the trace dispatch. The slot's fence must have signalled.
    void record(VkCommandBuffer cmd, uint32_t frameSlot, const SceneView& view, gpu::GpuTimer& timer,
                std::optional<PickRequest> pick = std::nullopt);

    // Call instead of record() when the frame is dropped after prepare().
    void skip();

    // The tone-mapped image, always in VK_IMAGE_LAYOUT_GENERAL and ready for fragment shader reads.
    const gpu::Image& output() const { return sceneImage_; }

    uint32_t samples() const { return sampleCount_; } // accumulated since the last reset
    const std::string& problem() const { return problem_; } // non-empty: why something is not shown
    bool isMemoryFull() const { return isMemoryFull_; }     // that is why
    VkDeviceSize voxelMemory() const { return cells_.size() + bricks_.size(); }
    uint64_t chunksUploaded() const { return chunksUploaded_; } // since the start
    uint32_t maxChunks() const; // how many can be stored, not counting those of a single material

    // Development builds: swaps in the pipeline when the .spv changed on disk. Returns true if it did.
    bool reloadShaderIfChanged();

private:
    // An array on the GPU and what it contains, so that only changes are uploaded. It grows when needed.
    template <class T> struct Mirror {
        gpu::Buffer buffer;
        std::vector<T> contents;
        VkBufferUsageFlags usage = 0;
        const char* name = "";
    };
    struct Write { // waits for the next upload; the source stays valid until then
        const gpu::Buffer* target;
        VkDeviceSize offset, size;
        const void* source;
        void (*pack)(const Chunk&, std::byte*) = nullptr; // `source` is a chunk, and this writes what the shader reads
    };
    struct Slot { // of the pool. Volumes that share a chunk share its slot
        uint32_t index = 0, users = 0;
        std::shared_ptr<const Chunk> chunk; // keeps the pointer unique for as long as it is a key
    };
    struct Entry {
        uint32_t code = 0;            // as in the chunk table, see gpu_shared.h
        const Chunk* chunk = nullptr; // if it has a slot
    };
    struct GpuVolume { // what is known about the GPU copy of one volume
        std::map<ChunkCoord, Entry> entries;
        std::vector<ChunkCoord> waiting; // changed, but there was no time to upload them yet; sorted
        uint64_t revision = 0, materialsRevision = 0;
        CellBox box;              // of everything solid
        bool transparent = false; // some of its voxels are
        uint32_t directory = 0;   // where it begins in tables_, see gpu_shared.h
        glm::ivec3 regionLo{0};
        glm::uvec3 regions{0};    // 0: it did not fit
        bool isPresent = false;
    };
    struct Texture { // one of the images that materials have
        std::shared_ptr<const std::vector<std::byte>> file; // null: the place is free
        gpu::Image image; // empty: it could not be made, and the material is plain
        bool isDamaged = false;
    };
    struct PendingPick {
        PickRequest request;
        std::vector<Uuid> entities; // of that same frame: GPU instance index -> entity
    };

    void createPipelineLayout();
    gpu::UniquePipeline createPipeline(std::size_t variant) const;
    void createSamplers();
    void createRenderImages();
    void writeDescriptors();

    void waitBeforeChange(); // before a buffer that the GPU may still use is replaced
    template <class T> bool update(Mirror<T>& mirror, std::vector<T> now); // true if something changed
    void makeRoom(uint32_t chunks); // in the pool, as far as possible
    void release(const Entry& entry);
    bool updateChunks(const SceneView& view); // true if the chunk tables have to change
    void updateTables(const SceneView& view, bool chunksChanged);
    void updateInstances(const SceneView& view, gpu::Scene& scene);
    void updateTextures(const SceneView& view);
    void updateWater(const SceneView& view);
    void updateParticles(const SceneView& view, gpu::Scene& scene);
    void uploadNow();
    void recordUploads(VkCommandBuffer cmd, uint32_t frameSlot);

    gpu::Context& context_;
    std::filesystem::path shaderPath_;
    std::filesystem::file_time_type shaderTime_{};
    std::chrono::steady_clock::time_point nextShaderCheck_{};
    VkExtent2D extent_;
    RenderSettings settings_;

    gpu::UniqueDescriptorSetLayout setLayout_;
    gpu::UniquePipelineLayout pipelineLayout_;
    gpu::UniqueDescriptorPool descriptorPool_;
    VkDescriptorSet set_ = VK_NULL_HANDLE;
    // Bit 0: can follow rays through transparent materials (design v2 7). Bit 1: reflections.
    // Bit 2: water. Bit 3: particles. Each is made when it is first needed, because the ones that can do less are faster.
    std::array<gpu::UniquePipeline, 16> pipelines_;

    gpu::Image sceneImage_, accumulation_;

    // The pool of chunks (ADR-0036): 64 KiB of cells and a ChunkBricks each.
    gpu::Buffer cells_, bricks_;
    uint32_t poolSize_ = 0, poolUsed_ = 0; // chunks; those from poolUsed_ on were never needed
    std::vector<uint32_t> poolFree_;       // below poolUsed_
    std::unordered_map<const Chunk*, Slot> slots_; // what is in the pool
    uint32_t chunksLeftOut_ = 0;           // for lack of memory
    uint64_t chunksUploaded_ = 0;
    std::map<uint64_t, GpuVolume> volumes_; // by VoxelVolume::identity; exactly those that are visible

    Mirror<gpu::Scene> scene_;
    Mirror<gpu::Light> lights_;
    Mirror<gpu::VolumeInstance> instances_;
    Mirror<uint32_t> tables_;
    Mirror<gpu::Material> materials_;
    Mirror<gpu::Node> nodes_;
    Mirror<gpu::Node> particles_; // see gpu::kParticle

    struct WaterPlace { // in waterWords_
        std::size_t blocks, columns;
    };
    gpu::Buffer water_;
    std::vector<uint32_t> waterWords_;     // what is in it, see gpu::kWater
    std::vector<WaterPlace> waterPlaces_;  // of each one in SceneView::waters
    std::vector<uint64_t> waterRevisions_; // likewise
    std::vector<Texture> textures_; // by index in SceneView::images
    gpu::Image white_; // for the places without a texture
    gpu::UniqueSampler pixelated_, smooth_;
    std::function<ImageRgba8(std::span<const std::byte>)> decodeImage_;
    gpu::Buffer pickBuffer_;
    gpu::StagingRing staging_;
    VkDeviceSize uploadPerFrame_; // its size
    std::vector<Write> writes_;
    bool buffersReplaced_ = false; // since the descriptor set was written
    std::array<std::optional<PendingPick>, gpu::kFramesInFlight> picks_;
    std::vector<Uuid> drawnEntities_; // by instance index
    std::vector<Box> boxes_;          // likewise: what the tree was made from
    std::size_t watersInTree_ = 0;    // the last ones of boxes_
    bool hasTransparency_ = false;    // some visible voxel or water is transparent
    bool hasWater_ = false;
    bool mayHaveParticles_ = false;
    std::string problem_;
    bool isMemoryFull_ = false;
    CameraView lastCamera_;

    bool resetAccumulation_ = true;
    uint32_t sampleCount_ = 0;
    uint32_t frameIndex_ = 0;
};

} // namespace vx::render
