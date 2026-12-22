#include "core/assets.h"

#include <stdexcept>
#include <utility>

namespace vx {

AssetHandle<VoxelModel> AssetRegistry::create(VoxelModel model, AssetInfo info) {
    if (info.id.isNull()) info.id = generateUuid();
    if (byId_.contains(info.id)) throw std::invalid_argument("asset id already in use: " + toString(info.id));

    uint32_t index = 0;
    while (index < slots_.size() && slots_[index].asset) ++index;
    if (index == slots_.size()) slots_.emplace_back();

    Slot& slot = slots_[index];
    slot.asset = std::make_unique<Asset>(Asset{std::move(model), std::move(info)});
    const AssetHandle<VoxelModel> handle{index, slot.generation};
    byId_.emplace(slot.asset->info.id, handle);
    return handle;
}

AssetHandle<VoxelModel> AssetRegistry::find(Uuid id) const {
    const auto it = byId_.find(id);
    return it == byId_.end() ? AssetHandle<VoxelModel>{} : it->second;
}

const AssetRegistry::Asset* AssetRegistry::resolve(AssetHandle<VoxelModel> handle) const {
    if (handle.index >= slots_.size()) return nullptr;
    const Slot& slot = slots_[handle.index];
    return slot.generation == handle.generation ? slot.asset.get() : nullptr;
}

const VoxelModel* AssetRegistry::get(AssetHandle<VoxelModel> handle) const {
    const Asset* asset = resolve(handle);
    return asset ? &asset->model : nullptr;
}

VoxelModel* AssetRegistry::get(AssetHandle<VoxelModel> handle) {
    return const_cast<VoxelModel*>(std::as_const(*this).get(handle));
}

const AssetInfo* AssetRegistry::info(AssetHandle<VoxelModel> handle) const {
    const Asset* asset = resolve(handle);
    return asset ? &asset->info : nullptr;
}

void AssetRegistry::markModified(AssetHandle<VoxelModel> handle) {
    if (const Asset* asset = resolve(handle)) const_cast<Asset*>(asset)->info.modified = true;
}

void AssetRegistry::destroy(AssetHandle<VoxelModel> handle) {
    const Asset* asset = resolve(handle);
    if (!asset) return;
    byId_.erase(asset->info.id);
    slots_[handle.index].asset.reset();
    ++slots_[handle.index].generation; // invalidates every outstanding handle to this slot
}

} // namespace vx
