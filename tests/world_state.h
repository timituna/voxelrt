// Everything a World holds, in a form that can be compared, and small helpers to fill one.
#pragma once

#include "test.h"

#include "core/undo.h"
#include "core/voxel_ops.h"
#include "core/world.h"

#include <algorithm>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace vxtest {

using namespace vx;

struct WorldState {
    struct Model {
        std::string name;
        bool missing;
        std::vector<std::byte> contents; // encoded: palette and cells
        bool operator==(const Model&) const = default;
    };
    std::map<Uuid, std::vector<AnyComponent>> entities;
    std::map<Uuid, Model> models;
    std::map<Uuid, std::pair<std::string, MaterialAsset>> materials;
    float voxelSize = 0.0f;
    bool operator==(const WorldState&) const = default;
};

inline WorldState capture(const World& world) {
    WorldState state;
    for (const auto [entity, id] : world.registry().view<const PersistentId>().each())
        state.entities[id.value] = snapshot(world.registry(), entity);
    world.assets().models.forEach([&](AssetHandle<VoxelModel>, const AssetInfo& info, const VoxelModel& model) {
        VoxelModel copy = model; // derived data must be what the cells say, whatever happened before
        rebuildDerived(copy);
        CHECK(copy.usage == model.usage && copy.chunks.size() == model.chunks.size()); // and no empty chunks are kept
        for (const auto& [coord, chunk] : model.chunks) {
            const Chunk& fresh = copy.chunks.at(coord);
            CHECK(chunk.bricks == fresh.bricks && chunk.solid == fresh.solid && chunk.lo == fresh.lo && chunk.hi == fresh.hi);
        }
        state.models[info.id] = {info.name, info.missing, info.missing ? std::vector<std::byte>{} : *encodeModel(model)};
    });
    world.assets().materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset& material) {
        state.materials[info.id] = {info.name, material};
    });
    state.voxelSize = world.voxelSize();
    return state;
}

inline ApplyResult mustApply(World& world, const Command& command) {
    ApplyResult result = world.apply(command);
    CHECK_MSG(result.ok, "{}", result.error);
    return result;
}

inline Uuid addEntity(World& world, std::string name, std::vector<AnyComponent> components = {}) {
    const Uuid id = generateUuid();
    components.insert(components.begin(), Name{std::move(name)});
    mustApply(world, CreateEntity{id, std::move(components)});
    return id;
}
inline Uuid addMaterial(World& world, std::string name, MaterialAsset value = {}) {
    const Uuid id = generateUuid();
    mustApply(world, CreateMaterial{id, std::move(name), value});
    return id;
}
inline Uuid addModel(World& world, const VoxelModel& model = {}, std::string name = "model") {
    const Uuid id = generateUuid();
    mustApply(world, CreateModel{id, std::move(name), encodeModel(model)});
    return id;
}
inline void fillBox(VoxelModel& model, glm::ivec3 lo, glm::ivec3 hi, uint32_t slot) { // [lo, hi)
    std::vector<VoxelRun> runs;
    for (int z = lo.z; z < hi.z; ++z)
        for (int y = lo.y; y < hi.y; ++y) runs.push_back(runAt({lo.x, y, z}, slot, hi.x - lo.x));
    applySetVoxels(model, runs);
}
inline VoxelModel solidBox(glm::ivec3 size, uint32_t slot = 1) {
    VoxelModel model;
    fillBox(model, glm::ivec3(0), size, slot);
    return model;
}
inline const VoxelModel& modelOf(const World& world, Uuid id) {
    return *world.assets().models.get(id);
}

// Any command, aimed at things that mostly exist; it may still be invalid.
class RandomCommands {
public:
    RandomCommands(const World& world, uint32_t seed) : world_(world), rng_(seed) {}

    Command next() {
        const auto coord = [&](uint32_t limit) { return uint16_t(rng_() % limit); };
        const Uuid model = anyModel(), material = anyMaterial(), entity = anyEntity();
        switch (rng_() % 17) {
        case 0: return CreateEntity{generateUuid(), {Name{"new"}, Transform{}}};
        case 1: return CreateEntity{generateUuid(), {Name{"new model"}, Transform{}, VoxelModelRef{model}}};
        case 2: return DestroyEntity{entity};
        case 3: return SetComponent{entity, Hierarchy{rng_() % 3 ? anyEntity() : Uuid{}, coord(9)}};
        case 4: return SetComponent{entity, ActiveCamera{}};
        case 5: return SetComponent{entity, Transform{{float(coord(99)), 0, 1}, {1, 0, 0, 0}}};
        case 6: return RemoveComponent{entity, rng_() % kComponentTypeCount};
        case 7: {
            SetVoxels edit{model, {}};
            const glm::ivec3 place = rng_() % 4 ? glm::ivec3(-30) : glm::ivec3(coord(999), -int(coord(999)), 0);
            for (int i = 0; i < 20; ++i)
                edit.runs.push_back(runAt(place + glm::ivec3(coord(60), coord(60), coord(60)), uint32_t(rng_() % 6), 1 + coord(40)));
            return edit;
        }
        case 8:
            return CreateModel{kLooseModel, "loose", encodeModel(solidBox({1 + coord(40), 2, 3}))}; // replaces them
        case 9: return SetPaletteSlot{model, 1u + coord(5), rng_() % 4 ? material : Uuid{}};
        case 10: return CreateModel{generateUuid(), "new", encodeModel(solidBox({1 + coord(40), 3, 40}))};
        case 11: return DestroyModel{model};
        case 12: return CreateMaterial{generateUuid(), "new", {.roughness = 0.5f}};
        case 13: return DestroyMaterial{material};
        case 14: return SetMaterial{material, {.albedo = {float(coord(100)) / 100.0f, 0, 1}}};
        case 15: return RenameAsset{rng_() % 2 ? model : material, "renamed " + std::to_string(coord(99))};
        default: return SetVoxelSize{0.01f * float(1 + coord(99))};
        }
    }

private:
    Uuid anyEntity() {
        std::vector<Uuid> ids;
        for (const auto [entity, id] : world_.registry().view<const PersistentId>().each()) ids.push_back(id.value);
        std::sort(ids.begin(), ids.end());
        return choose(ids);
    }
    Uuid anyModel() {
        std::vector<Uuid> ids;
        world_.assets().models.forEach([&](auto, const AssetInfo& info, const VoxelModel&) { ids.push_back(info.id); });
        return choose(ids);
    }
    Uuid anyMaterial() {
        std::vector<Uuid> ids;
        world_.assets().materials.forEach([&](auto, const AssetInfo& info, const MaterialAsset&) { ids.push_back(info.id); });
        return choose(ids);
    }
    Uuid choose(const std::vector<Uuid>& ids) { return ids.empty() ? generateUuid() : ids[rng_() % ids.size()]; }

    const World& world_;
    std::mt19937 rng_;
};

} // namespace vxtest
