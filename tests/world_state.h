// Everything a World holds, in a form that can be compared, and small helpers to fill one.
#pragma once

#include "test.h"

#include "core/systems.h"
#include "core/undo.h"
#include "core/voxel_ops.h"
#include "core/world.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace vxtest {

using namespace vx;

// The voxels of a volume. Chunks never change, so a state shares them with the world, and those that two states share
// need not be compared.
struct Voxels {
    std::map<ChunkCoord, std::shared_ptr<const Chunk>> chunks;
    bool operator==(const Voxels& other) const {
        return std::equal(chunks.begin(), chunks.end(), other.chunks.begin(), other.chunks.end(), [](const auto& a, const auto& b) {
            return a.first == b.first && (a.second == b.second || (a.second->uniform == b.second->uniform && a.second->cells == b.second->cells));
        });
    }
};

struct WorldState {
    struct Definition {
        std::string name;
        bool missing, saved;
        Voxels voxels;
        std::vector<std::pair<Uuid, std::vector<AnyComponent>>> children;
        std::vector<AnyComponent> components;
        glm::ivec3 imageOffset;
        bool operator==(const Definition&) const = default;
    };
    using Material = std::tuple<std::string, MaterialNumber, MaterialAsset>;
    std::vector<std::pair<Uuid, std::vector<AnyComponent>>> entities; // of the scene, in order
    std::vector<AnyComponent> looseEntity;
    Voxels looseVoxels;
    std::map<Uuid, Definition> definitions;
    std::map<Uuid, Material> materials;
    std::map<Uuid, std::string> scripts;
    std::map<Uuid, std::pair<std::string, std::vector<std::byte>>> images; // name and file
    float voxelSize = 0.0f, gravity = 0.0f;
    InputMap input;
    bool operator==(const WorldState&) const = default;
};

inline void checkDerived(const VoxelVolume& volume) { // it must be what the cells say, whatever happened before
    struct Checked {
        std::weak_ptr<const Chunk> chunk;
        std::map<MaterialNumber, uint64_t> usage;
    };
    static std::map<const Chunk*, Checked> known; // those that are still there need no second look
    std::map<MaterialNumber, uint64_t> usage;
    for (const auto& [coord, shared] : volume.chunks) {
        Checked& checked = known[shared.get()];
        if (checked.chunk.lock() != shared) {
            const Chunk& chunk = *shared;
            ChunkMap alone;
            alone[coord] = chunk;
            const VoxelVolume copy = makeVolume(std::move(alone));
            CHECK(copy.chunks.size() == 1); // no empty chunks are kept
            const Chunk& fresh = *copy.chunks.at(coord);
            CHECK(chunk.occupancy == fresh.occupancy && chunk.filled == fresh.filled && chunk.lo == fresh.lo && chunk.hi == fresh.hi);
            CHECK(chunk.cells.empty() == fresh.cells.empty()); // chunks of a single material are stored as one number
            checked = {shared, copy.usage};
        }
        for (const auto& [number, cells] : checked.usage) usage[number] += cells;
    }
    CHECK(usage == volume.usage);
    if (known.size() > 10'000) std::erase_if(known, [](const auto& entry) { return entry.second.chunk.expired(); });
}

inline WorldState capture(const World& world) {
    WorldState state;
    std::size_t mixed = 0;
    const auto voxels = [&](const VoxelVolume& volume) {
        checkDerived(volume);
        for (const auto& [coord, chunk] : volume.chunks) mixed += chunk->cells.empty() ? 0 : 1;
        return Voxels{volume.chunks};
    };
    for (const EntityRecord& record : recordsOf(world, {})) state.entities.emplace_back(record.id, record.components);
    state.looseEntity = snapshot(world.registry(), world.find(kLooseVoxels));
    state.looseVoxels = voxels(world.looseVoxels());
    world.assets().groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo& info, const GroupDefinition& group) {
        WorldState::Definition& d = state.definitions[info.id];
        d = {info.name, info.missing, group.savedAsBlueprint, voxels(group.voxels), {}, group.components, group.imageOffset};
        for (const EntityRecord& child : group.children) d.children.emplace_back(child.id, child.components);
    });
    world.assets().materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset& material) {
        state.materials[info.id] = {info.name, info.number, material};
        CHECK(world.materialId(info.number) == info.id && world.material(info.number) == &material);
    });
    world.assets().scripts.forEach([&](AssetHandle<ScriptFile>, const AssetInfo& info, const ScriptFile&) { state.scripts[info.id] = info.name; });
    world.assets().images.forEach([&](AssetHandle<ImageAsset>, const AssetInfo& info, const ImageAsset& image) {
        state.images[info.id] = {info.name, image.file ? *image.file : std::vector<std::byte>{}};
        CHECK(info.missing == !image.file);
    });
    state.voxelSize = world.voxelSize();
    state.gravity = world.gravity();
    state.input = world.input();
    CHECK(world.mixedChunks() == mixed);
    return state;
}

inline ApplyResult mustApply(World& world, const Command& command) {
    ApplyResult result = world.apply(command);
    CHECK_MSG(result.ok, "{}", result.error);
    return result;
}

inline Uuid addEntity(World& world, std::string name, std::vector<AnyComponent> components = {}, Uuid owner = {}) {
    const Uuid id = generateUuid();
    components.insert(components.begin(), Name{std::move(name)});
    mustApply(world, CreateEntity{id, std::move(components), owner});
    return id;
}
inline Transform at(glm::vec3 position) {
    return {position, {1, 0, 0, 0}};
}
inline MaterialNumber addMaterial(World& world, std::string name, MaterialAsset value = {}) {
    const MaterialNumber number = world.nextMaterialNumber();
    mustApply(world, CreateMaterial{generateUuid(), std::move(name), number, value});
    return number;
}
inline Uuid addDefinition(World& world, const VoxelVolume& volume = {}, std::string name = "definition", std::vector<EntityRecord> children = {}) {
    const Uuid id = generateUuid();
    mustApply(world, CreateDefinition{id, std::move(name), encodeVolume(volume), std::move(children)});
    return id;
}
inline Uuid addGroup(World& world, Uuid definition, glm::ivec3 position = {}, Uuid owner = {}) {
    return addEntity(world, "group", {at(position), GroupRef{definition}}, owner);
}
inline void setVoxels(World& world, Uuid owner, const std::vector<VoxelRun>& runs) {
    mustApply(world, voxelEdit(world, owner, runs));
}
inline void fillBox(VoxelVolume& volume, glm::ivec3 lo, glm::ivec3 hi, uint32_t material) { // [lo, hi)
    std::vector<VoxelRun> runs;
    for (int z = lo.z; z < hi.z; ++z)
        for (int y = lo.y; y < hi.y; ++y) runs.push_back(runAt({lo.x, y, z}, material, hi.x - lo.x));
    applyRuns(volume, runs);
}
inline VoxelVolume solidBox(glm::ivec3 size, uint32_t material = 1) {
    VoxelVolume volume;
    fillBox(volume, glm::ivec3(0), size, material);
    return volume;
}

// 16 x 8 pixels: the left half is red, the right half is blue.
inline std::vector<std::byte> jpegFile() {
    constexpr std::string_view kHex =
        "ffd8ffe000104a46494600010100000100010000ffdb00430006040506050406"
        "060506070706080a100a0a09090a140e0f0c1017141818171416161a1d251f1a"
        "1b231c1616202c20232627292a29191f2d302d283025282928ffdb0043010707"
        "070a080a130a0a13281a161a2828282828282828282828282828282828282828"
        "282828282828282828282828282828282828282828282828282828282828ffc0"
        "0011080008001003012200021101031101ffc400150001010000000000000000"
        "0000000000000006ffc40014100100000000000000000000000000000000ffc4"
        "001501010100000000000000000000000000000506ffc4001811000203000000"
        "0000000000000000000000074482c2ffda000c03010002110311003f008b4901"
        "f5dc9a68ab60c7be4fffd9";
    std::vector<std::byte> bytes;
    for (std::size_t i = 0; i < kHex.size(); i += 2) bytes.push_back(std::byte(std::strtoul(std::string(kHex.substr(i, 2)).c_str(), nullptr, 16)));
    return bytes;
}

// Any command, aimed at things that mostly exist; it may still be invalid.
class RandomCommands {
public:
    RandomCommands(const World& world, uint32_t seed) : world_(world), rng_(seed) {}

    Command next() {
        const auto coord = [&](uint32_t limit) { return int(rng_() % limit); };
        const Uuid definition = anyDefinition(), material = anyMaterial();
        const Uuid owner = rng_() % 2 ? definition : Uuid{};
        const Uuid entity = anyEntity(owner);
        const Uuid script = anyScript();
        switch (rng_() % 34) {
        case 0: return CreateEntity{generateUuid(), {Name{"new"}, Transform{}}, owner, uint32_t(coord(5))};
        case 1:
        case 2: return CreateEntity{generateUuid(), {Name{"new group"}, at({coord(99), coord(9), 0}), GroupRef{definition}}, rng_() % 3 ? Uuid{} : anyDefinition()};
        case 3: return DestroyEntity{entity, owner};
        case 4: return MoveEntity{entity, uint32_t(coord(9)), owner};
        case 5: return SetComponent{entity, ActiveCamera{}, owner};
        case 6: return SetComponent{entity, at({coord(99), 0, 1}), owner};
        case 7: return SetComponent{entity, GroupRef{definition}, owner};
        case 8: return RemoveComponent{entity, rng_() % kComponentTypeCount, owner};
        case 9:
        case 10: return randomEdit(owner);
        case 11: return SaveBlueprint{definition, rng_() % 2 == 0};
        case 12: return CreateDefinition{generateUuid(), "new", encodeVolume(solidBox({1 + coord(40), 3, 40})), {{generateUuid(), {Name{"lamp"}, Transform{}, PointLight{}}}}};
        case 13: return DestroyDefinition{definition};
        case 14: return CreateMaterial{generateUuid(), "new", world_.nextMaterialNumber(), {.roughness = 0.5f}};
        case 15: return DestroyMaterial{material};
        case 16: return SetMaterial{material, {.albedo = {float(coord(100)) / 100.0f, 0, 1}}};
        case 17: return RenameAsset{rng_() % 2 ? definition : material, "renamed " + std::to_string(coord(99))};
        case 18: return SetComponent{entity, Disabled{}, owner};
        case 19: return SetComponent{definition, SpotLight{.intensity = float(coord(9))}, definition};
        case 20: return SetComponent{definition, Scripts{{{script, {{"speed", double(coord(9))}}}}}, definition};
        case 21: return RemoveComponent{definition, rng_() % kComponentTypeCount, definition};
        case 22: return SetComponent{entity, Scripts{{{script, {}}}}, owner};
        case 23: return CreateScript{generateUuid(), "script " + std::to_string(coord(99)) + ".lua"};
        case 24: return DestroyScript{script};
        case 25: return CreateImage{generateUuid(), "image", {image_, {16, 8}}};
        case 26: return DestroyImage{anyImage()};
        case 27: {
            MaterialAsset textured;
            imagesOf(textured, ImageKind(rng_() % kImageKinds))[rng_() % kSides] = anyImage();
            return SetMaterial{material, textured};
        }
        case 28: return SetGravity{float(coord(1100))};
        case 29: return SetInputMap{{{"use", ActionType::Button, {Key(coord(100))}}, {"turn", ActionType(coord(2)), {}, coord(2) == 0}}};
        case 30: return SetComponent{definition, Character{.width = float(coord(300))}, definition};
        case 32: return SetComponent{entity, ParticleEmitter{.source = ParticleSource(coord(3)), .water = entity, .rate = float(coord(99)), .lifetime = float(coord(9))}, owner};
        case 31: {
            Water water{.width = uint32_t(coord(50)), .length = uint32_t(1 + coord(50)), .material = material};
            water.waves[rng_() % kWaves].height = float(coord(9));
            return SetComponent{entity, water, owner};
        }
        default: return SetVoxelSize{0.01f * float(1 + coord(99))};
        }
    }
    EditVolume randomEdit(Uuid owner) {
        std::vector<VoxelRun> runs;
        const auto coord = [&](uint32_t limit) { return int(rng_() % limit); };
        const glm::ivec3 place = rng_() % 4 ? glm::ivec3(-30) : glm::ivec3(coord(999), -coord(999), 0);
        const MaterialNumber material = world_.assets().materials.info(anyMaterial())->number;
        for (int i = 0; i < 20; ++i)
            runs.push_back(runAt(place + glm::ivec3(coord(60), coord(60), coord(60)), rng_() % 3 ? material : 0u, 1 + coord(40)));
        return voxelEdit(world_, owner, runs);
    }

private:
    Uuid anyEntity(Uuid owner) {
        std::vector<Uuid> ids;
        for (const EntityRecord& record : recordsOf(world_, owner)) ids.push_back(record.id);
        return choose(ids);
    }
    Uuid anyDefinition() {
        std::vector<Uuid> ids;
        world_.assets().groups.forEach([&](auto, const AssetInfo& info, const GroupDefinition&) { ids.push_back(info.id); });
        return choose(ids);
    }
    Uuid anyScript() {
        std::vector<Uuid> ids;
        world_.assets().scripts.forEach([&](auto, const AssetInfo& info, const ScriptFile&) { ids.push_back(info.id); });
        return choose(ids);
    }
    Uuid anyImage() {
        std::vector<Uuid> ids;
        world_.assets().images.forEach([&](auto, const AssetInfo& info, const ImageAsset&) { ids.push_back(info.id); });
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
    std::shared_ptr<const std::vector<std::byte>> image_ = std::make_shared<const std::vector<std::byte>>(jpegFile());
};

} // namespace vxtest
