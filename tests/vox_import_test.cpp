// The .vox import (design v2 8.6). The files are put together here, byte by byte, by the published
// description of the format, so that the library is not tested against itself.
#include "test.h"
#include "world_state.h"

#include "core/undo.h"
#include "core/voxel_ops.h"
#include "io/files.h"
#include "io/vox_import.h"
#include "temp_dir.h"

#include <array>
#include <cstdlib>
#include <cstring>
#include <random>
#include <stdexcept>

using namespace vx;
using namespace vxtest;

namespace {

struct Bytes {
    std::vector<std::byte> data;
    Bytes& number(uint32_t value) {
        const auto bytes = std::as_bytes(std::span(&value, 1));
        data.insert(data.end(), bytes.begin(), bytes.end());
        return *this;
    }
    Bytes& byte(int value) {
        data.push_back(std::byte(value));
        return *this;
    }
    Bytes& text(std::string_view value) {
        number(uint32_t(value.size()));
        const auto bytes = io::bytesOf(value);
        data.insert(data.end(), bytes.begin(), bytes.end());
        return *this;
    }
    Bytes& properties(std::initializer_list<std::pair<const char*, std::string>> list) {
        number(uint32_t(list.size()));
        for (const auto& [key, value] : list) text(key).text(value);
        return *this;
    }
};

struct VoxFile {
    Bytes bytes;
    explicit VoxFile(uint32_t version = 200) {
        bytes.number(id("VOX ")).number(version).number(id("MAIN")).number(0).number(0);
    }
    static uint32_t id(const char* name) {
        uint32_t value = 0;
        std::memcpy(&value, name, 4);
        return value;
    }
    VoxFile& chunk(const char* name, const Bytes& content) {
        bytes.number(id(name)).number(uint32_t(content.data.size())).number(0);
        bytes.data.insert(bytes.data.end(), content.data.begin(), content.data.end());
        return *this;
    }
    VoxFile& model(glm::uvec3 size, const std::vector<std::array<int, 4>>& voxels) { // x, y, z, colour
        chunk("SIZE", Bytes().number(size.x).number(size.y).number(size.z));
        Bytes content;
        content.number(uint32_t(voxels.size()));
        for (const auto& voxel : voxels)
            for (const int value : voxel) content.byte(value);
        return chunk("XYZI", content);
    }
    VoxFile& transform(uint32_t node, uint32_t child, const char* name, bool hidden, const std::string& position, int rotation, uint32_t layer = 0) {
        Bytes content;
        content.number(node).properties({{"_name", name}, {"_hidden", hidden ? "1" : "0"}});
        content.number(child).number(~0u).number(layer).number(1);
        return chunk("nTRN", content.properties({{"_r", std::to_string(rotation)}, {"_t", position}}));
    }
    VoxFile& group(uint32_t node, const std::vector<uint32_t>& children) {
        Bytes content;
        content.number(node).number(0).number(uint32_t(children.size()));
        for (const uint32_t child : children) content.number(child);
        return chunk("nGRP", content);
    }
    VoxFile& shape(uint32_t node, uint32_t model) {
        return chunk("nSHP", Bytes().number(node).number(0).number(1).number(model).number(0));
    }
    VoxFile& palette() { // colour i is (i, 0, 255 - i)
        Bytes content;
        for (int i = 1; i <= 256; ++i) content.byte(i & 255).byte(0).byte((255 - i) & 255).byte(255);
        return chunk("RGBA", content);
    }
};

constexpr int kNoRotation = 0b0000100;   // rows: +x, +y, +z
constexpr int kQuarterTurn = 0b0010001;  // rows: -y, +x, +z: a quarter turn around z

// An L of 4 voxels: three along x, one more in y, one more in z at the corner.
const std::vector<std::array<int, 4>> kShape{{0, 0, 0, 1}, {1, 0, 0, 2}, {2, 0, 0, 3}, {0, 1, 0, 4}, {0, 0, 1, 5}};

VoxFile house() {
    VoxFile file;
    file.model({4, 2, 3}, kShape);
    file.transform(0, 1, "", false, "0 0 0", kNoRotation).group(1, {2, 4, 6, 8});
    file.transform(2, 3, "straight", false, "10 20 30", kNoRotation).shape(3, 0);
    file.transform(4, 5, "turned", false, "0 0 30", kQuarterTurn).shape(5, 0);
    file.transform(6, 7, "copy", false, "50 20 30", kNoRotation).shape(7, 0);
    file.transform(8, 9, "hidden", true, "0 0 40", kNoRotation).shape(9, 0);
    file.palette();
    const auto material = [&](uint32_t id, std::initializer_list<std::pair<const char*, std::string>> values) { file.chunk("MATL", Bytes().number(id).properties(values)); };
    material(2, {{"_type", "_metal"}, {"_metal", "0.75"}, {"_rough", "0.25"}});
    material(3, {{"_type", "_glass"}, {"_trans", "0.6"}});
    material(4, {{"_type", "_emit"}, {"_emit", "0.5"}, {"_flux", "2"}});
    file.chunk("NOTE", Bytes().number(1).text(std::string(300, 'x'))); // not used, and longer than the library can take
    return file;
}

std::string errorOf(const std::vector<std::byte>& bytes) {
    try {
        io::importVox(bytes, "x", World());
        return {};
    } catch (const std::runtime_error& error) { return error.what(); }
}

// Every solid voxel of a group: where its lowest corner is in the world, and its material's name.
std::map<std::array<int, 3>, std::string> voxelsOf(const World& world, const std::string& groupName) {
    std::map<std::array<int, 3>, std::string> result;
    for (const PlacedVolume& v : placedVolumes(world)) {
        if (nameOf(world.registry(), world.find(v.entity)) != groupName) continue;
        for (const VoxelRun& run : allRuns(*v.volume))
            for (int x = 0; x < run.length; ++x) {
                const glm::ivec3 p = v.origin + glm::ivec3(run.x + x, run.y, run.z);
                result[{p.x, p.y, p.z}] = world.assets().materials.info(world.materialId(run.material))->name;
            }
    }
    return result;
}

} // namespace

VX_TEST("vox.import") { // E15
    World world;
    UndoStack history;
    const WorldState before = capture(world);
    const TempDir dir;
    io::Storage().write(dir.path() / "house.vox", house().bytes.data);
    const io::VoxImport import = io::importVox(dir.path() / "house.vox", world);
    CHECK(import.objects == 4);
    CHECK(history.perform(world, {"Import house.vox", import.commands, 0, true}).empty());
    updateDerived(world);

    const entt::registry& registry = world.registry();
    const Entity root = world.find(import.root);
    CHECK(world.assets().groups.count() == 1 + 2); // the group around everything, and one model twice: once turned
    CHECK(world.assets().materials.count() == 1 + 5 && world.sceneEntities() == std::vector{import.root});
    CHECK(registry.get<Name>(root).value == "house");
    const std::vector<EntityRecord>& objects = world.assets().groups.get(registry.get<GroupRef>(root).definition)->children;
    CHECK(objects.size() == 4);
    const auto object = [&](const std::string& name) {
        return *std::find_if(objects.begin(), objects.end(), [&](const EntityRecord& o) { return componentOf<Name>(o)->value == name; });
    };
    CHECK(componentOf<Disabled>(object("hidden")) && !componentOf<Disabled>(object("copy")));
    CHECK(componentOf<GroupRef>(object("straight"))->definition == componentOf<GroupRef>(object("copy"))->definition); // linked copies
    CHECK(componentOf<GroupRef>(object("straight"))->definition != componentOf<GroupRef>(object("turned"))->definition);

    // The model of 4 x 2 x 3 is positioned by its middle (2, 1, 1), and (x, y, z) becomes (x, z, -y - 1).
    const auto expected = [](glm::ivec3 t, auto turn) {
        std::map<std::array<int, 3>, std::string> result;
        for (const auto& [x, y, z, colour] : kShape) {
            const glm::ivec3 p = turn(glm::ivec3(x, y, z) - glm::ivec3(2, 1, 1)) + t;
            result[{p.x, p.z - 29, -p.y - 1}] = "house " + std::to_string(colour);
        }
        return result;
    };
    CHECK(voxelsOf(world, "straight") == expected({10, 20, 30}, [](glm::ivec3 p) { return p; }));
    // A quarter turn takes (x, y) to (-y, x); the cell [y, y + 1] ends up at [-y - 1, -y].
    CHECK(voxelsOf(world, "turned") == expected({0, 0, 30}, [](glm::ivec3 p) { return glm::ivec3(-p.y - 1, p.x, p.z); }));
    // The lowest voxel, at 29 in the file, is at y = 0, and every group has its origin at the bottom centre.
    std::optional<CellBox> everything;
    for (const PlacedVolume& v : placedVolumes(world)) {
        if (v.volume->chunks.empty()) continue;
        const CellBox box = *solidBounds(*v.volume);
        CHECK(bottomCentre(box) == glm::ivec3(0));
        everything = everything ? together(*everything, box.movedBy(v.origin)) : box.movedBy(v.origin);
    }
    CHECK(registry.get<Transform>(root).position.y == 0.0f && everything->lo.y == 0);

    const auto material = [&](const std::string& name) {
        MaterialAsset result;
        world.assets().materials.forEach([&](auto, const AssetInfo& info, const MaterialAsset& m) { if (info.name == name) result = m; });
        return result;
    };
    CHECK(material("house 1").albedo.r < 0.001f && material("house 1").albedo.b > 0.98f); // linear, not as in the file
    CHECK(material("house 2").metallic == 0.75f && material("house 2").roughness == 0.25f);
    CHECK(material("house 3").transmission == 0.6f && material("house 4").emission == 2.0f && material("house 5") == MaterialAsset{.albedo = material("house 5").albedo});

    history.undo(world); // all of it is one step
    CHECK(!history.canUndo() && capture(world) == before);
}

VX_TEST("vox.scenes_that_need_too_much_memory") { // a small file can name one model many times, always turned differently
    VoxFile file;
    file.model({40, 40, 40}, {{0, 0, 0, 1}, {39, 39, 39, 1}, {0, 39, 0, 1}, {39, 0, 39, 1}});
    std::vector<uint32_t> children;
    std::vector<int> turns;
    for (const int rows : {0b0100, 0b1000, 0b0001, 0b1001, 0b0010, 0b0110})
        for (int signs = 0; signs < 8; ++signs) turns.push_back(rows | signs << 4);
    for (uint32_t i = 0; i < turns.size(); ++i) children.push_back(2 + 2 * i);
    file.transform(0, 1, "", false, "0 0 0", kNoRotation).group(1, children);
    for (uint32_t i = 0; i < turns.size(); ++i) file.transform(2 + 2 * i, 3 + 2 * i, "x", false, "0 0 0", turns[i]).shape(3 + 2 * i, 0);
    World world;
    const io::VoxImport import = io::importVox(file.bytes.data, "x", world);
    CHECK(import.objects == 48);
    for (const Command& command : import.commands) mustApply(world, command);
    const std::size_t needed = world.mixedChunks();
    CHECK(needed > 48 * 2);
    CHECK(io::importVox(file.bytes.data, "x", World(), needed).objects == 48);
    for (const std::size_t most : {needed - 1, std::size_t(10), std::size_t(0)}) {
        std::string error;
        try {
            io::importVox(file.bytes.data, "x", World(), most);
        } catch (const std::runtime_error& failure) { error = failure.what(); }
        CHECK_MSG(error.find("too much memory") != std::string::npos, "{}", error);
    }
    bool isRefused = false; // the project counts, too
    try {
        io::importVox(file.bytes.data, "x", world, 2 * needed - 1);
    } catch (const std::runtime_error&) { isRefused = true; }
    CHECK(isRefused);
}

VX_TEST("vox.old_files") { // one model, without a scene and a palette
    World world;
    const io::VoxImport import = io::importVox(VoxFile(150).model({3, 3, 5}, {{1, 1, 0, 79}, {1, 1, 4, 80}}).bytes.data, "old", world);
    for (const Command& command : import.commands) mustApply(world, command);
    updateDerived(world);
    CHECK(import.objects == 1 && voxelsOf(world, "old").size() == 2 && world.assets().groups.count() == 1);
    CHECK(world.registry().get<Transform>(world.find(import.root)).position.y == 0.0f);
}

VX_TEST("vox.damaged_files") {
    CHECK(errorOf({}).find("not a MagicaVoxel file") != std::string::npos);
    CHECK(errorOf(VoxFile(199).bytes.data).find("version 199") != std::string::npos);
    CHECK(errorOf(VoxFile().bytes.data).find("no voxels") != std::string::npos);
    const auto isDamaged = [](const VoxFile& file) { return errorOf(file.bytes.data).find("damaged") != std::string::npos; };
    CHECK(isDamaged(VoxFile().chunk("SIZE", Bytes().number(65536).number(65536).number(1)).chunk("XYZI", Bytes().number(0))));
    CHECK(isDamaged(VoxFile().model({4, 2, 3}, kShape).transform(0, 1, "", false, "0 0 0", kNoRotation).group(1, {0}))); // a circle
    CHECK(isDamaged(VoxFile().model({4, 2, 3}, kShape).transform(0, 1, "", false, "0 0 0", kNoRotation)));               // a missing node
    CHECK(isDamaged(VoxFile().model({4, 2, 3}, kShape).transform(0, 1, "", false, "0 0 0", 0b1111).shape(1, 0)));        // no such axis
    CHECK(isDamaged(VoxFile().model({4, 2, 3}, kShape).shape(0, 5)));
    CHECK(isDamaged(VoxFile().chunk("LAYR", Bytes().number(~0u).number(0).number(~0u))));
    CHECK(isDamaged(VoxFile().chunk("nGRP", Bytes().number(0).number(1).number(0xFFFFFFF0u))));
    VoxFile deep; // would overflow the stack
    deep.model({4, 2, 3}, kShape);
    for (uint32_t i = 0; i < 40000; ++i) i % 2 == 0 ? deep.transform(i, i + 1, "", false, "0 0 0", kNoRotation) : deep.group(i, {i + 1});
    CHECK(isDamaged(deep.shape(40000, 0)));

    // Whatever is wrong with a file, there is a message or a result, never a crash.
    const std::vector<std::byte> good = house().bytes.data;
    CHECK(errorOf(good).empty());
    for (std::size_t length = 0; length < good.size(); length += 7) errorOf({good.begin(), good.begin() + std::ptrdiff_t(length)});
    const char* seed = std::getenv("VX_FUZZ_SEED"); // set: a long run with files of its own
    const int rounds = seed ? 25'000 : 2000;
    std::mt19937 random(seed ? unsigned(std::atoi(seed)) : 5u);
    int accepted = 0;
    for (int i = 0; i < rounds; ++i) {
        std::vector<std::byte> bad = good;
        for (int n = 1 + int(random() % 3); n > 0; --n) bad[random() % bad.size()] = std::byte(random() % 4 == 0 ? 255 : random());
        accepted += errorOf(bad).empty();
    }
    CHECK_MSG(accepted > rounds / 20 && accepted < rounds - rounds / 40, "{} of {}", accepted, rounds);
}
