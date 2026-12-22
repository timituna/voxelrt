// Assets live outside the entities that use them (design 5.2, ADR-0019). This header is free of EnTT
// on purpose: the renderer may include it.
#pragma once

#include "core/gpu_shared.h"
#include "core/uuid.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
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

// ---- materials (design v2 4.2, ADR-0026) --------------------------------------------------------
// A voxel holds a palette slot, the slot names a material, and materials are shared by the project.
struct MaterialAsset {
    glm::vec3 albedo{0.8f};     // surface colour; also the tint of transparent materials
    float roughness = 0.8f;
    float metallic = 0.0f;      // 0 = dielectric (plastic, wood, stone, glass)
    float emission = 0.0f;
    float transmission = 0.0f;  // 0 = opaque, 1 = clear
    float tintDistance = 1.0f;  // distance in voxels at which light takes the full tint
    bool operator==(const MaterialAsset&) const = default;
};
static_assert(sizeof(MaterialAsset) == sizeof(gpu::Material));

// Always exists and cannot be deleted; unassigned palette slots show it.
inline constexpr Uuid kDefaultMaterial{0xdefa017000004000ull, 0x8000000000000001ull};

// ---- voxel models -------------------------------------------------------------------------------
inline constexpr uint32_t kDefaultModelDim = 64;
inline constexpr uint32_t kMaxModelDim = 512; // per axis; 512^3 is 128 MiB of cells

struct VoxelModel {
    // Capacity is dims rounded up to whole chunks. Index: x + capX * (y + capY * z).
    std::vector<uint8_t> cells; // 0 = air, 1..255 = palette slot
    glm::uvec3 capacity{0}, dims{0};
    glm::ivec3 pivot{0};        // the corner of this cell sits at the entity's position
    std::array<Uuid, gpu::kPaletteSize> palette{}; // null = unassigned; slot 0 is unused

    // Derived from the cells:
    std::vector<uint8_t> occupancy; // one byte per kBrick^3 brick, 0 = empty
    std::array<uint32_t, gpu::kPaletteSize> usage{}; // cells per slot; usage[0] stays 0
    std::vector<ChunkCoord> dirtyChunks; // sorted and unique; drained by World::takeDirtyChunks()
};

// ---- registry -----------------------------------------------------------------------------------
struct AssetInfo {
    Uuid id;
    std::string name;
    uint64_t revision = 0; // changes with the contents (not the name); unique within the World
    bool missing = false;  // its file could not be read: known by name only, never drawn or changed
};

// Slots are generational, so a stale handle yields nullptr, never a dangling pointer. Pointers
// returned by get()/info() are for immediate use; do not store them.
template <class T> class AssetTable {
public:
    AssetTable() = default;
    AssetTable(const AssetTable&) = delete;
    AssetTable& operator=(const AssetTable&) = delete;

    // The lowest free slot is used, so indices stay below the largest number of assets there ever were.
    AssetHandle<T> create(T value, AssetInfo info) {
        if (info.id.isNull() || byId_.contains(info.id)) throw std::invalid_argument("bad asset id: " + toString(info.id));
        uint32_t index = 0;
        while (index < slots_.size() && slots_[index].asset) ++index;
        if (index == slots_.size()) slots_.emplace_back();
        Slot& slot = slots_[index];
        slot.asset = std::make_unique<Asset>(Asset{std::move(value), std::move(info)});
        const AssetHandle<T> handle{index, slot.generation};
        byId_.emplace(slot.asset->info.id, handle);
        return handle;
    }
    void destroy(AssetHandle<T> handle) {
        const Asset* asset = resolve(handle);
        if (!asset) return;
        byId_.erase(asset->info.id);
        slots_[handle.index].asset.reset();
        ++slots_[handle.index].generation; // invalidates every outstanding handle to this slot
    }

    AssetHandle<T> find(Uuid id) const { // invalid handle if absent
        const auto it = byId_.find(id);
        return it == byId_.end() ? AssetHandle<T>{} : it->second;
    }
    const T* get(AssetHandle<T> handle) const {
        const Asset* asset = resolve(handle);
        return asset ? &asset->value : nullptr;
    }
    T* get(AssetHandle<T> handle) { return const_cast<T*>(std::as_const(*this).get(handle)); }
    const AssetInfo* info(AssetHandle<T> handle) const {
        const Asset* asset = resolve(handle);
        return asset ? &asset->info : nullptr;
    }
    AssetInfo* info(AssetHandle<T> handle) { return const_cast<AssetInfo*>(std::as_const(*this).info(handle)); }

    const T* get(Uuid id) const { return get(find(id)); }
    const AssetInfo* info(Uuid id) const { return info(find(id)); }
    std::size_t count() const { return byId_.size(); }

    // f(AssetHandle<T>, const AssetInfo&, const T&), in slot order.
    template <class F> void forEach(F&& f) const {
        for (uint32_t i = 0; i < slots_.size(); ++i) {
            if (const Asset* asset = slots_[i].asset.get()) f(AssetHandle<T>{i, slots_[i].generation}, asset->info, asset->value);
        }
    }

private:
    struct Asset {
        T value;
        AssetInfo info;
    };
    struct Slot {
        std::unique_ptr<Asset> asset; // null = free
        uint32_t generation = 0;
    };
    const Asset* resolve(AssetHandle<T> handle) const {
        if (handle.index >= slots_.size()) return nullptr;
        const Slot& slot = slots_[handle.index];
        return slot.generation == handle.generation ? slot.asset.get() : nullptr;
    }

    std::vector<Slot> slots_;
    std::unordered_map<Uuid, AssetHandle<T>> byId_;
};

struct Assets {
    AssetTable<VoxelModel> models;
    AssetTable<MaterialAsset> materials; // at most gpu::kMaxMaterials; the slot index is the GPU index
};

} // namespace vx
