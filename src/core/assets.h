// Assets live outside the entities that use them (design 5.2, ADR-0019). This header is free of EnTT
// on purpose: the renderer may include it.
#pragma once

#include "core/gpu_shared.h"
#include "core/uuid.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

namespace vx {

template <class T> struct AssetHandle {
    uint32_t index = ~0u;
    uint32_t generation = 0;

    bool operator==(const AssetHandle&) const = default;
    bool isValid() const { return index != ~0u; } // may still be stale: get() decides
};

struct ChunkCoord { // in units of kEditChunk
    uint32_t x = 0, y = 0, z = 0;
    auto operator<=>(const ChunkCoord&) const = default;
};

inline constexpr uint32_t kDefaultModelDim = 512;
inline constexpr uint32_t kMaxModelDim = 1024; // per axis; 1024^3 is already 1 GiB of cells

struct VoxelModel {
    // Capacity is a power of two per axis (at least kEditChunk); logical dims <= capacity.
    // Index: x + capX * (y + capY * z).
    std::vector<uint8_t> cells;     // 0 = air, 1..15 = palette index
    std::vector<uint8_t> occupancy; // one byte per kBrick^3 brick, 0 = empty (derived)
    glm::uvec3 capacity{0}, dims{0};
    float cellSize = 1.0f;  // model space; placement comes from the entity Transform
    glm::vec3 pivot{0.0f};  // model-space point that sits at the entity's origin
    std::array<gpu::Material, gpu::kMaterialCount> palette{};
    std::vector<ChunkCoord> dirtyChunks; // sorted and unique; drained by extract
};

struct AssetInfo {
    Uuid id;
    std::string name;
    std::filesystem::path source; // empty = not yet saved
    bool modified = false;
};

// A service: one per World. Slots are generational, so a stale handle yields nullptr, never a
// dangling pointer. Pointers returned by get()/info() are for immediate use; do not store them.
class AssetRegistry {
public:
    AssetRegistry() = default;
    AssetRegistry(const AssetRegistry&) = delete;
    AssetRegistry& operator=(const AssetRegistry&) = delete;

    // The id in `info` must be unused; a null id is replaced by a fresh one.
    AssetHandle<VoxelModel> create(VoxelModel model, AssetInfo info);
    AssetHandle<VoxelModel> find(Uuid id) const; // invalid handle if absent

    VoxelModel* get(AssetHandle<VoxelModel> handle);
    const VoxelModel* get(AssetHandle<VoxelModel> handle) const;
    const AssetInfo* info(AssetHandle<VoxelModel> handle) const;
    void markModified(AssetHandle<VoxelModel> handle);
    void destroy(AssetHandle<VoxelModel> handle);

    std::size_t count() const { return byId_.size(); }

    // f(AssetHandle<VoxelModel>, const AssetInfo&, const VoxelModel&), in creation-slot order.
    template <class F> void forEach(F&& f) const {
        for (uint32_t i = 0; i < slots_.size(); ++i) {
            if (slots_[i].asset) f(AssetHandle<VoxelModel>{i, slots_[i].generation}, slots_[i].asset->info, slots_[i].asset->model);
        }
    }

private:
    struct Asset {
        VoxelModel model;
        AssetInfo info;
    };
    struct Slot {
        std::unique_ptr<Asset> asset; // null = free
        uint32_t generation = 0;
    };
    const Asset* resolve(AssetHandle<VoxelModel> handle) const;

    std::vector<Slot> slots_;
    std::unordered_map<Uuid, AssetHandle<VoxelModel>> byId_;
};

} // namespace vx
