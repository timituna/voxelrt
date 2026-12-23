// The renderer service: one compute pipeline, one descriptor set and the images it works on
// (design 6.1, 6.7). It only ever sees a SceneView.
#pragma once

#include "core/settings.h"
#include "gpu/gpu_timer.h"
#include "gpu/resources.h"
#include "gpu/shader.h"
#include "gpu/staging_ring.h"
#include "render/scene_view.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace vx::render {

struct RendererDesc {
    std::filesystem::path shaderDir;
    VkExtent2D extent{1280, 720};
    RenderSettings settings; // `resolution` is ignored: `extent` is what it means in pixels
    bool debugPrintf = false;
};

struct PickRequest { // what is under this pixel of the render image?
    glm::uvec2 pixel{0};
    uint64_t id = 0; // chosen by whoever asks; comes back with the answer
};

struct Pick { // the answer, for the frame in which the question was asked
    PickRequest request;
    Uuid entity;            // null: only the sky
    glm::ivec3 voxel{0};
    glm::ivec3 normal{0};   // of the face that was hit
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
    // uploaded by record(). Large ones, such as a whole project, are uploaded here, waiting for the GPU.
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
    const std::string& problem() const { return problem_; } // non-empty: why some voxels are not shown
    VkDeviceSize voxelMemory() const { return cells_.size() + bricks_.size(); }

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
        const Chunk* chunk = nullptr; // instead of `source`: its cells, in the order of the shader
    };
    struct GpuModel { // what is known about the GPU copy of one voxel model
        AssetHandle<VoxelModel> handle;
        uint64_t revision = 0, materialsRevision = 0;
        std::map<ChunkCoord, uint32_t> chunks; // where they are in the pool
        CellBox box;                           // of everything solid
        std::array<uint32_t, gpu::kPaletteSize> materials{};
        bool transparent = false;              // some of its voxels are
        uint32_t palette = 0, table = 0;       // where its parts of palettes_ and tables_ begin
        glm::ivec3 tableLo{0};
        glm::uvec3 tableSize{0};
        bool isPresent = false;
    };
    struct PendingPick {
        PickRequest request;
        std::vector<Uuid> entities; // of that same frame: GPU instance index -> entity
    };

    void createPipelineLayout();
    gpu::UniquePipeline createPipeline(bool transparency) const;
    void createRenderImages();
    void writeDescriptors();

    void waitBeforeChange(); // before a buffer that the GPU may still use is replaced
    template <class T> bool update(Mirror<T>& mirror, std::vector<T> now); // true if something changed
    void makeRoom(uint32_t chunks); // in the pool, as far as possible
    void release(GpuModel& model);
    bool updateChunks(const SceneView& view); // true if chunks came or went
    void updateModels(const SceneView& view, bool chunksMoved);
    void updateInstances(const SceneView& view, gpu::Scene& scene);
    void updateSelection(const SceneView& view);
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
    // [1] can follow rays through transparent materials. Made when a scene first needs it, because
    // [0] is faster (design v2 7).
    std::array<gpu::UniquePipeline, 2> pipelines_;

    gpu::Image sceneImage_, accumulation_;

    // The pool of chunks: 32 KiB of cells and 8 bytes of bricks each.
    gpu::Buffer cells_, bricks_;
    uint32_t poolSize_ = 0, poolUsed_ = 0; // chunks; those from poolUsed_ on were never needed
    std::vector<uint32_t> poolFree_;       // below poolUsed_
    uint32_t chunksLeftOut_ = 0;           // for lack of memory
    std::map<Uuid, GpuModel> models_;

    Mirror<gpu::Scene> scene_;
    Mirror<gpu::PointLight> lights_;
    Mirror<gpu::Instance> instances_;
    Mirror<uint32_t> palettes_, tables_, selection_;
    Mirror<gpu::Material> materials_;
    Mirror<gpu::Node> nodes_;
    gpu::Buffer pickBuffer_;
    gpu::StagingRing staging_;
    std::vector<Write> writes_;
    bool buffersReplaced_ = false; // since the descriptor set was written
    std::array<std::optional<PendingPick>, gpu::kFramesInFlight> picks_;
    std::vector<Uuid> drawnEntities_; // by instance index
    bool hasTransparency_ = false;    // some visible voxel is transparent
    Uuid selectionEntity_;
    uint64_t selectionRevision_ = 0;
    std::string problem_;
    CameraView lastCamera_;

    bool resetAccumulation_ = true;
    uint32_t sampleCount_ = 0;
    uint32_t frameIndex_ = 0;
};

} // namespace vx::render
