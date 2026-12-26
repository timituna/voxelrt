// The GPU's copy of the scene, and descriptor set 0, through which every pass sees it (design 6.7, v4 12.1). It uploads
// only what has changed, and knows nothing about the passes.
#pragma once

#include "core/assets.h"
#include "core/voxel_ops.h"
#include "gpu/resources.h"
#include "gpu/staging_ring.h"
#include "render/light_list.h"
#include "render/scene_view.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace vx::render {

struct PickRequest { // what is under this pixel of the picture?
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

// For the images of materials, PNG or JPEG. Throws std::runtime_error. May be called on several threads at once.
using ImageDecoder = std::function<ImageRgba8(std::span<const std::byte>)>;

class GpuScene {
public:
    GpuScene(gpu::Context& context, ImageDecoder decodeImage);

    // Once per frame, before record(). Small changes are uploaded by record(). Large ones, such as a whole project, are
    // uploaded here, waiting for the GPU, unless SceneView::spreadUploads says that they may take several frames.
    // Returns whether anything is different from the last time.
    bool prepare(const SceneView& view, const LightOptions& lights = {});
    // When the slot's fence has signalled:
    void setFrame(uint32_t frameSlot, const gpu::Frame& frame);
    void record(VkCommandBuffer cmd, uint32_t frameSlot) { recordUploads(cmd, frameSlot); }
    void skip(); // instead of record(), when the frame is dropped after prepare()

    VkDescriptorSetLayout setLayout() const { return setLayout_.get(); }
    void bind(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameSlot) const; // as set 0

    void askFor(uint32_t frameSlot, const PickRequest& request); // a pass of this frame writes the answer
    std::optional<Pick> collectPick(uint32_t frameSlot);

    bool hasTransparency() const { return hasTransparency_; } // some visible voxel or water is transparent
    bool hasWater() const { return hasWater_; }
    bool mayHaveParticles() const { return mayHaveParticles_; }

    uint32_t mainLamps() const { return mainLampCount_; } // that have a part in the main lights: the first ones in the list
    uint32_t directLamps() const { return directLamps_; } // that come after them and get a ray each
    uint32_t entryCount() const { return static_cast<uint32_t>(entries_.contents.size()); } // of all other lights
    // Photons for glass and metal: how many there are, how far from the camera they go, and whether what they show is another pattern now.
    uint32_t photonTargets() const { return photons_ > 0 ? static_cast<uint32_t>(photonTargets_.contents.size()) : 0; }
    uint32_t photons() const { return photons_; }
    float photonReach() const { return photonReach_; }
    uint32_t photonSquares() const { return photonSquares_; } // along the edge of a voxel
    bool photonsMoved() const { return photonsMoved_; }
    bool photonsAreOthers() const { return photonsAreOthers_; } // nothing of the earlier ones is right
    uint32_t photonCells() const { return photonCellCount_; }
    void makeRoomForPhotons(uint32_t cells, uint32_t tables); // what was in it is lost
    uint32_t causticWaters() const { return causticWaters_; } // that have maps of caustics
    bool isHazy() const { return scene_.contents[0].hazeDensity > 0.0f || scene_.contents[0].fogDensity > 0.0f; }
    const gpu::Scene& scene() const { return scene_.contents[0]; }
    const MainLamps& lamps() const { return lamps_; }

    const std::string& problem() const { return problem_; } // non-empty: why something is not shown
    bool isMemoryFull() const { return isMemoryFull_; }     // that is why
    VkDeviceSize voxelMemory() const { return cells_.size() + bricks_.size(); }
    VkDeviceSize imageMemory() const; // of materials and the sky
    uint64_t chunksUploaded() const { return chunksUploaded_; } // since the start
    uint32_t maxChunks() const; // how many can be stored, not counting those of a single material

    static constexpr VkDeviceSize kPhotonCellBytes = 28; // of one table, see photons.glsl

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
        uint32_t code = gpu::kEmpty;  // as in the chunk table, see gpu_shared.h
        const Chunk* chunk = nullptr; // if it has a slot
    };
    struct GpuVolume { // what is known about the GPU copy of one volume
        std::map<ChunkCoord, Entry> entries;
        std::vector<ChunkCoord> waiting; // changed, but there was no time to upload them yet; sorted
        uint64_t revision = 0, materialsRevision = 0;
        CellBox box;              // of everything solid
        bool transparent = false; // some of its voxels are
        struct Glow {
            std::shared_ptr<const Chunk> chunk;
            std::vector<gpu::GlowBrick> bricks; // relative to it
        };
        std::map<ChunkCoord, Glow> glow; // of the chunks with something that glows
        struct Caster {
            std::shared_ptr<const Chunk> chunk;
            std::optional<CellBox> box; // relative to it
        };
        std::map<ChunkCoord, Caster> casters; // see photon_targets.h
        uint64_t castersRevision = 0, castersMaterials = 0; // for which they were found
        uint32_t firstGlow = 0, glowCount = 0; // in glowBricks_
        uint32_t directory = 0;   // where it begins in tables_, see gpu_shared.h
        glm::ivec3 regionLo{0};
        glm::uvec3 regions{0};    // 0: it did not fit
        bool isPresent = false;
    };
    struct Texture { // one of the images that materials have
        SceneView::ImageView source; // no file: the place is free
        gpu::Image image; // empty: it could not be made, and the material is plain
        glm::vec3 mean{1.0f};
        bool isDamaged = false;
    };
    struct PendingPick {
        PickRequest request;
        std::vector<Uuid> entities; // of that same frame: GPU instance index -> entity
    };
    struct Placed { // where a group was drawn
        glm::mat4 worldFromLocal{1.0f};
        uint32_t id = 0; // see gpu::VolumeInstance
    };
    struct WaterPlace { // in waterWords_
        std::size_t blocks, columns;
    };

    void createSetLayout();
    void createSamplers();
    void writeDescriptors();
    void waitBeforeChange(); // before a buffer that the GPU may still use is replaced
    template <class T> bool update(Mirror<T>& mirror, std::vector<T> now); // true if something changed
    void makeRoom(uint32_t chunks); // in the pool, as far as possible
    void release(const Entry& entry);
    bool updateChunks(const SceneView& view); // true if the chunk tables have to change
    void updateTables(const SceneView& view, bool chunksChanged);
    void updateInstances(const SceneView& view, uint32_t causticSize, gpu::Scene& scene);
    void updateTextures(const SceneView& view);
    std::vector<gpu::Material> materialsOf(const SceneView& view) const; // without images that there is no place for
    std::vector<gpu::Material> withMeanGlow(std::vector<gpu::Material> materials) const;
    void updateGlow(const SceneView& view, const LightOptions& options);
    void updateLights(const SceneView& view, const LightOptions& options, gpu::Scene& scene);
    void updatePhotons(const SceneView& view, const LightOptions& options, const gpu::Scene& scene);
    void updateWater(const SceneView& view);
    void updateParticles(const SceneView& view, gpu::Scene& scene);
    void uploadNow();
    void recordUploads(VkCommandBuffer cmd, uint32_t frameSlot);
    uint32_t nextId() { return lastId_ = lastId_ % 0xFFFFu + 1; }

    gpu::Context& context_;
    gpu::UniqueDescriptorSetLayout setLayout_;
    gpu::UniqueDescriptorPool descriptorPool_;
    VkDescriptorSet set_ = VK_NULL_HANDLE;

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
    Mirror<gpu::GlowBrick> glowBricks_;
    Mirror<gpu::LightEntry> entries_;
    Mirror<gpu::PhotonTarget> photonTargets_;
    Mirror<gpu::VolumeInstance> instances_;
    Mirror<uint32_t> tables_;
    Mirror<gpu::Material> materials_;
    Mirror<gpu::Node> nodes_;
    Mirror<gpu::Node> particles_; // see gpu::kParticle
    Mirror<uint32_t> blueNoise_;

    gpu::Buffer frames_; // one gpu::Frame for each frame in flight
    VkDeviceSize frameStride_ = 0;
    gpu::Buffer water_;
    gpu::Buffer lightGrid_, caustics_, sky_; // written by passes
    uint32_t causticWaters_ = 0;
    gpu::Buffer photonCells_;       // written by a pass, too
    uint32_t photonCellCount_ = 0, photonTables_ = 0;
    uint32_t photons_ = 0;
    float photonReach_ = 0.0f;
    uint32_t photonSquares_ = 8;
    bool photonsMoved_ = true, photonsAreOthers_ = true;
    std::size_t photonPlaces_ = 0, photonThings_ = 0; // hashes of where everything is, and of what there is
    glm::vec3 photonSun_{0.0f};
    std::vector<uint32_t> waterWords_;     // what is in it, see gpu::kWater
    std::vector<WaterPlace> waterPlaces_;  // of each one in SceneView::waters
    std::vector<uint64_t> waterRevisions_; // likewise
    std::vector<Texture> textures_; // by index in SceneView::images
    uint32_t mostImages_ = gpu::kImages; // that the graphics card can choose from
    bool imagesChanged_ = false;    // since the last prepare()
    gpu::Image white_; // for the places without a texture
    gpu::UniqueSampler pixelated_, smooth_;
    ImageDecoder decodeImage_;
    gpu::Buffer pickBuffer_;
    gpu::StagingRing staging_;
    VkDeviceSize uploadPerFrame_; // its size
    std::vector<Write> writes_;
    std::size_t unseenWrites_ = 0; // how many of them change nothing in the picture
    bool buffersReplaced_ = false; // since the descriptor set was written
    std::array<std::optional<PendingPick>, gpu::kFramesInFlight> picks_;
    std::vector<Uuid> drawnEntities_; // by instance index
    std::unordered_map<Uuid, Placed> placed_; // in the last frame
    uint32_t lastId_ = 0;
    std::vector<Box> boxes_;          // by instance index: what the tree was made from
    std::size_t watersInTree_ = 0;    // the last ones of boxes_
    MainLamps lamps_;
    uint32_t mainLampCount_ = 0, directLamps_ = 0;
    std::vector<uint64_t> glowVolumes_; // whose bricks are in glowBricks_, with their revisions
    std::vector<uint64_t> instanceVolumes_; // by instance index: the identity of what it shows; 0: water
    bool hasTransparency_ = false, hasWater_ = false, mayHaveParticles_ = false;
    std::string problem_;
    bool isMemoryFull_ = false;
};

} // namespace vx::render
