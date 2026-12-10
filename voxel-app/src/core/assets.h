#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "core/uuid.h"
#include "core/voxel_model.h"

// Assets (design §5.2): voxel data lives here, separate from the entities that
// use it. Entities reference assets by Uuid; code holds generational handles,
// which turn stale (get() returns nullptr) when the asset is destroyed.
namespace vx {

template <class T>
struct AssetHandle {
    uint32_t index = ~0u;
    uint32_t generation = 0;
    bool valid() const { return index != ~0u; }
    friend bool operator==(const AssetHandle&, const AssetHandle&) = default;
};

struct AssetInfo {
    Uuid id;
    std::string name;
    std::filesystem::path source;  // empty = not yet saved
    bool modified = false;
};

class AssetRegistry {  // a service: one per World
public:
    // Fails (invalid handle) if `info.id` is already used.
    AssetHandle<VoxelModel> create(VoxelModel model, AssetInfo info);
    AssetHandle<VoxelModel> find(Uuid id) const;  // invalid handle if absent
    VoxelModel* get(AssetHandle<VoxelModel> handle);  // nullptr if stale; do not store
    const VoxelModel* get(AssetHandle<VoxelModel> handle) const;
    const AssetInfo* info(AssetHandle<VoxelModel> handle) const;
    void destroy(AssetHandle<VoxelModel> handle);

    template <class F>
    void forEach(F&& f) const {  // f(AssetHandle<VoxelModel>, const AssetInfo&, const VoxelModel&)
        for (uint32_t i = 0; i < slots_.size(); ++i) {
            if (slots_[i].model) f(AssetHandle<VoxelModel>{i, slots_[i].generation}, slots_[i].info,
                                   *slots_[i].model);
        }
    }

private:
    struct Slot {
        std::optional<VoxelModel> model;
        AssetInfo info;
        uint32_t generation = 0;
    };
    std::vector<Slot> slots_;
    std::vector<uint32_t> free_;
};

}  // namespace vx
