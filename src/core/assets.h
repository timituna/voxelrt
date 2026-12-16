#pragma once
#include "core/components.h"
#include "core/gpu_shared.h"
#include <algorithm>
#include <array>
#include <filesystem>
#include <unordered_map>
#include <vector>

namespace vx {

template <class T>
struct AssetHandle {
    uint32_t index      = ~0u;
    uint32_t generation = 0;
    bool valid() const noexcept { return index != ~0u; }
    bool operator==(const AssetHandle&) const noexcept = default;
};

struct ChunkCoord {
    uint32_t x = 0, y = 0, z = 0;
    bool operator==(const ChunkCoord&) const noexcept = default;
};

struct VoxelModel {
    std::vector<uint8_t> cells;      // 0 = air, 1..15 = palette index
    std::vector<uint8_t> occupancy;  // 1 byte per 8^3 brick (derived)
    glm::uvec3           capacity{0};
    glm::uvec3           dims{0};
    float                cellSize = 1.0f;
    glm::vec3            pivot{0.0f};
    std::array<gpu::Material, gpu::kMaterialCount> palette{};
    std::vector<ChunkCoord> dirtyChunks;

    static VoxelModel createEmpty(glm::uvec3 cap = {512, 512, 512}, glm::uvec3 logicalDims = {64, 64, 64}) {
        VoxelModel m;
        m.capacity = cap;
        m.dims     = glm::min(logicalDims, cap);
        m.cells.assign(size_t(cap.x) * cap.y * cap.z, 0);
        glm::uvec3 brickDims = (cap + gpu::kBrick - 1u) / gpu::kBrick;
        m.occupancy.assign(size_t(brickDims.x) * brickDims.y * brickDims.z, 0);

        // Default palette entries
        m.palette[1] = {{0.78f, 0.78f, 0.80f}, 0.75f, 0.0f, 0.0f}; // Stone
        m.palette[2] = {{0.24f, 0.58f, 0.22f}, 0.85f, 0.0f, 0.0f}; // Grass
        m.palette[3] = {{0.85f, 0.25f, 0.20f}, 0.45f, 0.0f, 0.0f}; // Clay Red
        m.palette[4] = {{0.95f, 0.72f, 0.22f}, 0.25f, 0.9f, 0.0f}; // Gold
        m.palette[5] = {{0.30f, 0.85f, 1.00f}, 0.20f, 0.0f, 4.0f}; // Emissive Cyan
        return m;
    }

    size_t cellIndex(uint32_t x, uint32_t y, uint32_t z) const noexcept {
        return size_t(x) + size_t(capacity.x) * (size_t(y) + size_t(capacity.y) * size_t(z));
    }

    uint8_t get(uint32_t x, uint32_t y, uint32_t z) const noexcept {
        if (x >= dims.x || y >= dims.y || z >= dims.z) return 0;
        return cells[cellIndex(x, y, z)];
    }

    void recomputeBrickOccupancy(uint32_t bx, uint32_t by, uint32_t bz) {
        glm::uvec3 brickDims = (capacity + gpu::kBrick - 1u) / gpu::kBrick;
        if (bx >= brickDims.x || by >= brickDims.y || bz >= brickDims.z) return;
        uint8_t nonEmpty = 0;
        uint32_t x0 = bx * gpu::kBrick, x1 = std::min(x0 + gpu::kBrick, dims.x);
        uint32_t y0 = by * gpu::kBrick, y1 = std::min(y0 + gpu::kBrick, dims.y);
        uint32_t z0 = bz * gpu::kBrick, z1 = std::min(z0 + gpu::kBrick, dims.z);
        for (uint32_t z = z0; z < z1 && !nonEmpty; ++z)
            for (uint32_t y = y0; y < y1 && !nonEmpty; ++y)
                for (uint32_t x = x0; x < x1; ++x)
                    if (cells[cellIndex(x, y, z)] != 0) { nonEmpty = 1; break; }
        size_t bIdx = size_t(bx) + size_t(brickDims.x) * (size_t(by) + size_t(brickDims.y) * size_t(bz));
        occupancy[bIdx] = nonEmpty;
    }

    void markChunkDirty(ChunkCoord c) {
        if (std::find(dirtyChunks.begin(), dirtyChunks.end(), c) == dirtyChunks.end())
            dirtyChunks.push_back(c);
    }

    void markAllChunksDirty() {
        dirtyChunks.clear();
        glm::uvec3 chunks = (dims + gpu::kEditChunk - 1u) / gpu::kEditChunk;
        for (uint32_t z = 0; z < chunks.z; ++z)
            for (uint32_t y = 0; y < chunks.y; ++y)
                for (uint32_t x = 0; x < chunks.x; ++x)
                    dirtyChunks.push_back({x, y, z});
    }
};

struct AssetInfo {
    Uuid                  id;
    std::string           name;
    std::filesystem::path source;
    bool                  modified = false;
};

class AssetRegistry {
public:
    AssetHandle<VoxelModel> create(VoxelModel model, AssetInfo info) {
        uint32_t idx = ~0u;
        if (!freeList_.empty()) {
            idx = freeList_.back();
            freeList_.pop_back();
        } else {
            idx = static_cast<uint32_t>(slots_.size());
            slots_.emplace_back();
        }
        auto& slot      = slots_[idx];
        slot.alive      = true;
        slot.model      = std::move(model);
        slot.info       = std::move(info);
        byUuid_[slot.info.id] = {idx, slot.generation};
        return {idx, slot.generation};
    }

    AssetHandle<VoxelModel> find(Uuid id) const {
        auto it = byUuid_.find(id);
        return it != byUuid_.end() ? it->second : AssetHandle<VoxelModel>{};
    }

    VoxelModel* get(AssetHandle<VoxelModel> h) {
        if (h.index >= slots_.size()) return nullptr;
        auto& s = slots_[h.index];
        return (s.alive && s.generation == h.generation) ? &s.model : nullptr;
    }

    const VoxelModel* get(AssetHandle<VoxelModel> h) const {
        if (h.index >= slots_.size()) return nullptr;
        const auto& s = slots_[h.index];
        return (s.alive && s.generation == h.generation) ? &s.model : nullptr;
    }

    const AssetInfo* info(AssetHandle<VoxelModel> h) const {
        if (h.index >= slots_.size()) return nullptr;
        const auto& s = slots_[h.index];
        return (s.alive && s.generation == h.generation) ? &s.info : nullptr;
    }

    void destroy(AssetHandle<VoxelModel> h) {
        if (h.index >= slots_.size()) return;
        auto& s = slots_[h.index];
        if (!s.alive || s.generation != h.generation) return;
        byUuid_.erase(s.info.id);
        s.alive = false;
        s.model = {};
        s.generation++;
        freeList_.push_back(h.index);
    }

    template <class F>
    void forEach(F&& fn) const {
        for (uint32_t i = 0; i < slots_.size(); ++i) {
            if (slots_[i].alive) {
                fn(AssetHandle<VoxelModel>{i, slots_[i].generation}, slots_[i].info, slots_[i].model);
            }
        }
    }

private:
    struct Slot {
        uint32_t   generation = 1;
        bool       alive      = false;
        VoxelModel model;
        AssetInfo  info;
    };
    std::vector<Slot>                                  slots_;
    std::vector<uint32_t>                              freeList_;
    std::unordered_map<Uuid, AssetHandle<VoxelModel>, UuidHash> byUuid_;
};

} // namespace vx