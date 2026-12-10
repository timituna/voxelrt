#include "core/assets.h"

namespace vx {

AssetHandle<VoxelModel> AssetRegistry::create(VoxelModel model, AssetInfo info) {
    if (!info.id.valid() || find(info.id).valid()) return {};
    uint32_t index = 0;
    if (!free_.empty()) {
        index = free_.back();
        free_.pop_back();
    } else {
        index = static_cast<uint32_t>(slots_.size());
        slots_.emplace_back();
    }
    Slot& slot = slots_[index];
    slot.model = std::move(model);
    slot.info = std::move(info);
    return AssetHandle<VoxelModel>{index, slot.generation};
}

AssetHandle<VoxelModel> AssetRegistry::find(Uuid id) const {
    for (uint32_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].model && slots_[i].info.id == id) {
            return AssetHandle<VoxelModel>{i, slots_[i].generation};
        }
    }
    return {};
}

VoxelModel* AssetRegistry::get(AssetHandle<VoxelModel> h) {
    if (h.index >= slots_.size()) return nullptr;
    Slot& s = slots_[h.index];
    return s.model && s.generation == h.generation ? &*s.model : nullptr;
}

const VoxelModel* AssetRegistry::get(AssetHandle<VoxelModel> h) const {
    if (h.index >= slots_.size()) return nullptr;
    const Slot& s = slots_[h.index];
    return s.model && s.generation == h.generation ? &*s.model : nullptr;
}

const AssetInfo* AssetRegistry::info(AssetHandle<VoxelModel> h) const {
    if (h.index >= slots_.size()) return nullptr;
    const Slot& s = slots_[h.index];
    return s.model && s.generation == h.generation ? &s.info : nullptr;
}

void AssetRegistry::destroy(AssetHandle<VoxelModel> h) {
    if (get(h) == nullptr) return;
    Slot& s = slots_[h.index];
    s.model.reset();
    s.info = {};
    ++s.generation;
    free_.push_back(h.index);
}

}  // namespace vx
