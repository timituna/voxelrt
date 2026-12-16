#include "core/world.h"
#include <algorithm>
#include <set>
#include <tuple>

namespace vx {

namespace {

template <class T>
void emplaceOrReplaceComponent(entt::registry& reg, Entity e, const T& val) {
    if constexpr (std::is_empty_v<T>) {
        reg.emplace_or_replace<T>(e);
    } else {
        reg.emplace_or_replace<T>(e, val);
    }
}

template <std::size_t I = 0>
bool hasComponentAtIndex(const entt::registry& reg, Entity e, std::size_t idx) {
    if constexpr (I < std::variant_size_v<AnyComponent>) {
        if (I == idx) {
            using T = std::variant_alternative_t<I, AnyComponent>;
            return reg.all_of<T>(e);
        }
        return hasComponentAtIndex<I + 1>(reg, e, idx);
    }
    return false;
}

template <std::size_t I = 0>
AnyComponent getComponentAtIndex(const entt::registry& reg, Entity e, std::size_t idx) {
    if constexpr (I < std::variant_size_v<AnyComponent>) {
        if (I == idx) {
            using T = std::variant_alternative_t<I, AnyComponent>;
            if constexpr (std::is_empty_v<T>) return AnyComponent{std::in_place_index<I>};
            else return AnyComponent{std::in_place_index<I>, reg.get<T>(e)};
        }
        return getComponentAtIndex<I + 1>(reg, e, idx);
    }
    return AnyComponent{};
}

template <std::size_t I = 0>
void removeComponentAtIndex(entt::registry& reg, Entity e, std::size_t idx) {
    if constexpr (I < std::variant_size_v<AnyComponent>) {
        if (I == idx) {
            using T = std::variant_alternative_t<I, AnyComponent>;
            reg.remove<T>(e);
            return;
        }
        removeComponentAtIndex<I + 1>(reg, e, idx);
    }
}

std::vector<AnyComponent> snapshotComponents(const entt::registry& reg, Entity e) {
    std::vector<AnyComponent> list;
    for (std::size_t i = 0; i < std::variant_size_v<AnyComponent>; ++i) {
        if (hasComponentAtIndex(reg, e, i)) {
            list.push_back(getComponentAtIndex(reg, e, i));
        }
    }
    return list;
}

} // namespace

World::World() {
    registry_.on_construct<PersistentId>().connect<&World::onConstructId>(this);
    registry_.on_destroy<PersistentId>().connect<&World::onDestroyId>(this);
}

void World::onConstructId(entt::registry& r, Entity e) {
    uuidToEntity_[r.get<PersistentId>(e).value] = e;
}

void World::onDestroyId(entt::registry& r, Entity e) {
    uuidToEntity_.erase(r.get<PersistentId>(e).value);
}

Entity World::find(Uuid id) const noexcept {
    auto it = uuidToEntity_.find(id);
    return it != uuidToEntity_.end() ? it->second : entt::null;
}

ApplyResult World::apply(const Command& cmd) {
    return std::visit([this](const auto& c) -> ApplyResult {
        using CmdT = std::decay_t<decltype(c)>;

        if constexpr (std::is_same_v<CmdT, CreateEntity>) {
            if (c.id.isZero()) return {false, "CreateEntity: zero Uuid", {}};
            if (find(c.id) != entt::null) return {false, "CreateEntity: Uuid already exists", {}};

            Entity e = registry_.create();
            registry_.emplace<PersistentId>(e, c.id);
            for (const auto& comp : c.components) {
                std::visit([&](const auto& val) {
                    emplaceOrReplaceComponent(registry_, e, val);
                }, comp);
            }
            if (!registry_.all_of<Name>(e)) {
                registry_.emplace<Name>(e, Name{"Entity"});
            }
            return {true, {}, DestroyEntity{c.id}};

        } else if constexpr (std::is_same_v<CmdT, DestroyEntity>) {
            Entity e = find(c.id);
            if (e == entt::null) return {false, "DestroyEntity: entity not found", {}};

            auto snapshot = snapshotComponents(registry_, e);
            registry_.destroy(e);
            events_.enqueue<EntityDestroyedEvent>(EntityDestroyedEvent{c.id});
            return {true, {}, CreateEntity{c.id, std::move(snapshot)}};

        } else if constexpr (std::is_same_v<CmdT, SetComponent>) {
            Entity e = find(c.id);
            if (e == entt::null) return {false, "SetComponent: entity not found", {}};

            std::size_t idx = c.value.index();
            bool existed = hasComponentAtIndex(registry_, e, idx);
            Command inverse = existed
                ? Command{SetComponent{c.id, getComponentAtIndex(registry_, e, idx)}}
                : Command{RemoveComponent{c.id, idx}};

            // Enforce single ActiveCamera invariant
            if (std::holds_alternative<ActiveCamera>(c.value)) {
                registry_.clear<ActiveCamera>();
            }
            std::visit([&](const auto& val) {
                emplaceOrReplaceComponent(registry_, e, val);
            }, c.value);

            return {true, {}, std::move(inverse)};

        } else if constexpr (std::is_same_v<CmdT, RemoveComponent>) {
            Entity e = find(c.id);
            if (e == entt::null) return {false, "RemoveComponent: entity not found", {}};
            if (c.type >= std::variant_size_v<AnyComponent>) {
                return {false, "RemoveComponent: invalid type index", {}};
            }
            if (!hasComponentAtIndex(registry_, e, c.type)) {
                return {false, "RemoveComponent: component absent", {}};
            }
            AnyComponent oldVal = getComponentAtIndex(registry_, e, c.type);
            removeComponentAtIndex(registry_, e, c.type);
            return {true, {}, SetComponent{c.id, std::move(oldVal)}};

        } else if constexpr (std::is_same_v<CmdT, SetVoxels>) {
            auto h = assets_.find(c.model);
            VoxelModel* m = assets_.get(h);
            if (!m) return {false, "SetVoxels: model not found", {}};

            // Validate all edits first so partial writes never occur (§5.4)
            for (const auto& ed : c.edits) {
                if (ed.x >= m->dims.x || ed.y >= m->dims.y || ed.z >= m->dims.z) {
                    return {false, "SetVoxels: coordinate out of bounds", {}};
                }
                if (ed.material >= gpu::kMaterialCount) {
                    return {false, "SetVoxels: material out of range", {}};
                }
            }

            std::vector<VoxelEdit> invEdits;
            invEdits.reserve(c.edits.size());
            std::set<std::tuple<uint32_t, uint32_t, uint32_t>> touchedBricks;

            for (const auto& ed : c.edits) {
                size_t idx = m->cellIndex(ed.x, ed.y, ed.z);
                uint8_t prev = m->cells[idx];
                invEdits.push_back({ed.x, ed.y, ed.z, prev});
                m->cells[idx] = ed.material;

                touchedBricks.emplace(ed.x / gpu::kBrick, ed.y / gpu::kBrick, ed.z / gpu::kBrick);
                m->markChunkDirty({ed.x / gpu::kEditChunk, ed.y / gpu::kEditChunk, ed.z / gpu::kEditChunk});
            }
            // Reverse inverse order so duplicate coordinates in one batch restore accurately
            std::reverse(invEdits.begin(), invEdits.end());

            for (auto [bx, by, bz] : touchedBricks) {
                m->recomputeBrickOccupancy(bx, by, bz);
            }
            return {true, {}, SetVoxels{c.model, std::move(invEdits)}};

        } else if constexpr (std::is_same_v<CmdT, ResizeModel>) {
            auto h = assets_.find(c.model);
            VoxelModel* m = assets_.get(h);
            if (!m) return {false, "ResizeModel: model not found", {}};
            if (c.dims.x == 0 || c.dims.y == 0 || c.dims.z == 0 ||
                c.dims.x > m->capacity.x || c.dims.y > m->capacity.y || c.dims.z > m->capacity.z) {
                return {false, "ResizeModel: invalid dimensions", {}};
            }
            glm::uvec3 oldDims = m->dims;
            // Clear cells outside new dims
            for (uint32_t z = 0; z < oldDims.z; ++z)
                for (uint32_t y = 0; y < oldDims.y; ++y)
                    for (uint32_t x = 0; x < oldDims.x; ++x)
                        if (x >= c.dims.x || y >= c.dims.y || z >= c.dims.z)
                            m->cells[m->cellIndex(x, y, z)] = 0;

            m->dims = c.dims;
            glm::uvec3 brickDims = (m->capacity + gpu::kBrick - 1u) / gpu::kBrick;
            for (uint32_t bz = 0; bz < brickDims.z; ++bz)
                for (uint32_t by = 0; by < brickDims.y; ++by)
                    for (uint32_t bx = 0; bx < brickDims.x; ++bx)
                        m->recomputeBrickOccupancy(bx, by, bz);
            m->markAllChunksDirty();
            return {true, {}, ResizeModel{c.model, oldDims}};
        }
    }, cmd);
}

} // namespace vx