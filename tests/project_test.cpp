// Projects on disk (design v2 8): nothing is lost, damage is survived, a failed save hurts nothing.
#include "images.h"
#include "world_state.h"

#include "app/scenes.h"
#include "app/session.h"
#include "io/files.h"
#include "io/image_io.h"
#include "io/project_file.h"
#include "io/recent_projects.h"
#include "temp_dir.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <functional>
#include <set>

using namespace vx;
using namespace vxtest;
namespace fs = std::filesystem;

namespace {

std::map<std::string, std::vector<std::byte>> filesIn(const fs::path& folder) {
    std::map<std::string, std::vector<std::byte>> files;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(folder))
        if (entry.is_regular_file()) files[entry.path().lexically_relative(folder).generic_string()] = io::readFile(entry.path());
    return files;
}

void writeText(const fs::path& file, std::string_view text) {
    io::Storage().write(file, io::bytesOf(text));
}
std::string readText(const fs::path& file) {
    const std::vector<std::byte> bytes = io::readFile(file);
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}
void replaceIn(const fs::path& file, const std::string& from, const std::string& to) {
    std::string text = readText(file);
    const std::size_t at = text.find(from);
    CHECK_MSG(at != std::string::npos, "{} not in {}", from, file.string());
    writeText(file, text.replace(at, from.size(), to));
}
// Like a merge that dropped some lines: without the entries of a list that contain this text. They have no lists of
// objects in them.
std::string withoutEntry(std::string text, const std::string& part) {
    for (std::size_t at; (at = text.find(part)) != std::string::npos;) {
        const std::size_t from = text.rfind('{', at), end = text.find('}', at) + 1;
        const std::size_t comma = text.find_first_not_of(" \n", end), before = text.find_last_not_of(" \n", from - 1);
        if (text[comma] == ',') text.erase(from, comma + 1 - from);
        else if (text[before] == ',') text.erase(before, end - before);
        else text.erase(from, end - from);
    }
    return text;
}

// What a file keeps of a World: definitions that nothing uses are left out (design v2.5 8).
WorldState savedStateOf(const World& world) {
    WorldState state = capture(world);
    const std::vector<Uuid> used = definitionsInUse(world);
    std::erase_if(state.definitions, [&](const auto& entry) { return !std::binary_search(used.begin(), used.end(), entry.first); });
    std::erase_if(state.images, [&](const auto& entry) { return !isImageUsed(world, entry.first); });
    return state;
}
uint64_t voxelsShown(World& world) {
    updateDerived(world);
    uint64_t count = 0;
    for (const PlacedVolume& v : placedVolumes(world)) count += countVoxels(*v.volume);
    return count;
}

// A world with everything in it that a project can hold.
void fillWorld(World& world) {
    app::buildScene(world, app::SceneKind::Test);
    RandomCommands commands(world, 99);
    for (int i = 0; i < 300; ++i) world.apply(commands.next());
    addEntity(world, "Ünïcödé \"quotes\" \\ \n 光", {Transform{{0.1f, 1e-20f, -3e20f}, {1, 0, 0, 0}}, Disabled{}, Camera{}, SunLight{}, PointLight{}});
}
Uuid definitionNamed(const World& world, const std::string& name) {
    Uuid found;
    world.assets().groups.forEach([&](auto, const AssetInfo& info, const GroupDefinition&) { if (info.name == name) found = info.id; });
    CHECK_MSG(!found.isNull(), "{}", name);
    return found;
}

std::string openError(const fs::path& folder) {
    try {
        app::Session::open(folder);
    } catch (const std::runtime_error& error) {
        return error.what();
    }
    return {};
}

class FailingStorage : public io::Storage {
public:
    explicit FailingStorage(int allowed) : allowed_(allowed) {}
    void write(const fs::path& file, std::span<const std::byte> bytes) override {
        if (allowed_ == 0) io::Storage::write(file, bytes.first(bytes.size() / 2)); // the disk is full
        spend();
        io::Storage::write(file, bytes);
    }
    void rename(const fs::path& from, const fs::path& to) override {
        spend();
        io::Storage::rename(from, to);
    }
    bool failed() const { return failed_; }

private:
    void spend() {
        if (allowed_-- == 0) failed_ = true;
        if (failed_) throw std::runtime_error("no space left on device");
    }
    int allowed_;
    bool failed_ = false;
};

} // namespace

VX_TEST("project.save_and_load_keep_everything") {
    const TempDir dir;
    World world;
    fillWorld(world);
    io::SavedFiles saved;
    io::Storage storage;
    io::saveProject(dir.path() / "p", world, "My \"project\"", saved, storage);
    const io::LoadedProject loaded = io::loadProject(dir.path() / "p");
    for (const std::string& warning : loaded.warnings) CHECK_MSG(false, "{}", warning);
    CHECK(loaded.name == "My \"project\"");
    CHECK(capture(*loaded.world) == savedStateOf(world));
    CHECK(definitionsInUse(world).size() > 3 && world.assets().groups.count() > definitionsInUse(world).size());
    CHECK(!capture(*loaded.world).images.empty());

    // Saving what was loaded writes the same files.
    const auto before = filesIn(dir.path() / "p");
    io::SavedFiles none;
    io::saveProject(dir.path() / "p", *loaded.world, loaded.name, none, storage);
    CHECK(filesIn(dir.path() / "p") == before);
}

VX_TEST("project.saving_writes_only_changed_files") {
    struct Recording : io::Storage {
        void write(const fs::path& file, std::span<const std::byte> bytes) override {
            files.insert(file.parent_path().filename().string() + "/" + file.stem().string()); // without ".new"
            io::Storage::write(file, bytes);
        }
        std::set<std::string> files;
    } storage;
    const TempDir dir;
    World world;
    app::buildScene(world, app::SceneKind::Models);
    io::SavedFiles saved;
    using Files = std::set<std::string>;
    const std::string top = dir.path().filename().string() + "/";
    const auto save = [&] {
        storage.files.clear();
        io::saveProject(dir.path(), world, "p", saved, storage);
        CHECK(storage.files.erase(top + "project.vxproj") == 1); // always, and last
        return storage.files;
    };
    CHECK(save().size() == 4 * 2 + 4); // four groups, the materials, the keys, the loose voxels and the scene
    CHECK(save().empty());
    const Uuid tree = definitionNamed(world, "Tree");
    const std::string json = "groups/" + toString(tree) + ".json", voxels = "groups/" + toString(tree) + ".vxm";
    setVoxels(world, tree, {runAt({100, 1, 1}, 1)});
    CHECK(save() == Files{voxels});
    mustApply(world, RenameAsset{tree, "Renamed"});
    CHECK(save() == Files{json});
    setVoxels(world, {}, {runAt({100, 1, 1}, 1)});
    CHECK(save() == Files{"scenes/main.vxm"});
    CHECK(capture(*io::loadProject(dir.path()).world) == capture(world));

    // A group that nothing uses any more loses its files; other files in the folder are not ours to touch.
    writeText(dir.path() / "groups/notes.txt", "mine");
    writeText(dir.path() / "groups/backup.vxm", "mine");
    std::vector<Command> back;
    for (const EntityKey& user : groupsUsing(world, tree)) back.push_back(mustApply(world, DestroyEntity{user.id}).inverse);
    CHECK(save() == Files{"scenes/main.vxscene"});
    CHECK(!fs::exists(dir.path() / json) && !fs::exists(dir.path() / voxels));
    CHECK(fs::exists(dir.path() / "groups/notes.txt") && fs::exists(dir.path() / "groups/backup.vxm"));
    mustApply(world, back.front()); // undo after saving
    CHECK((save() == Files{json, voxels, "scenes/main.vxscene"}));
    CHECK(capture(*io::loadProject(dir.path()).world) == capture(world));

    // A blueprint stays without a copy.
    mustApply(world, SaveBlueprint{tree, true});
    mustApply(world, DestroyEntity{groupsUsing(world, tree).front().id});
    save();
    CHECK(capture(*io::loadProject(dir.path()).world) == capture(world));
}

VX_TEST("project.a_failed_save_leaves_the_previous_one") {
    const TempDir dir;
    World world;
    fillWorld(world);
    io::SavedFiles saved;
    io::Storage good;
    io::saveProject(dir.path(), world, "p", saved, good);
    const WorldState old = savedStateOf(world);
    const auto oldFiles = filesIn(dir.path());

    RandomCommands commands(world, 5);
    for (int i = 0; i < 60; ++i) world.apply(commands.next());
    const WorldState changed = savedStateOf(world);
    CHECK(changed != old);
    bool finished = false;
    int failures = 0;
    for (int allowed = 0; !finished; ++allowed) {
        CHECK(allowed < 1000);
        FailingStorage storage(allowed);
        try {
            io::saveProject(dir.path(), world, "p", saved, storage);
            finished = true;
        } catch (const std::runtime_error&) {
            ++failures;
            if (filesIn(dir.path()) == oldFiles) continue; // the usual case: untouched
        }
        // It broke while renaming: every single file is whole, either old or new, so it still opens.
        if (!finished) CHECK(io::loadProject(dir.path()).world);
        // And the next save repairs it.
        io::saveProject(dir.path(), world, "p", saved, good);
        CHECK(capture(*io::loadProject(dir.path()).world) == changed);
        if (finished) break;
        for (const auto& [name, bytes] : filesIn(dir.path())) fs::remove(dir.path() / name); // back to the old save
        for (const auto& [name, bytes] : oldFiles) good.write(dir.path() / name, bytes);
        saved = {};
    }
    CHECK(failures > 6);
}

VX_TEST("project.damaged_files_never_crash") {
    const TempDir dir;
    const fs::path folder = dir.path() / "p";
    {
        World world;
        app::buildNewProject(world, 0.1f);
        addGroup(world, addDefinition(world, solidBox({3, 3, 3}, 4), "Box", {{generateUuid(), {Name{"Lamp"}, Transform{}, PointLight{}}}}));
        io::SavedFiles saved;
        io::Storage storage;
        io::saveProject(folder, world, "p", saved, storage);
    }
    const auto good = filesIn(folder);
    CHECK(good.size() == 7);
    std::mt19937 rng(17);
    int opened = 0, refused = 0;
    for (const auto& [name, bytes] : good) {
        for (int i = 0; i < 120; ++i) {
            std::vector<std::byte> bad = bytes;
            if (i % 3 == 0) bad.resize(rng() % bad.size()); // cut off
            else if (i % 3 == 1)
                for (int k = 0; k < 4; ++k) bad[rng() % bad.size()] = std::byte(rng() % 256);
            else { // repeat or move a part: often still valid JSON
                const std::size_t from = rng() % bad.size(), length = std::min<std::size_t>(rng() % 200, bad.size() - from);
                const std::vector<std::byte> part(bad.begin() + std::ptrdiff_t(from), bad.begin() + std::ptrdiff_t(from + length));
                bad.insert(bad.begin() + std::ptrdiff_t(rng() % bad.size()), part.begin(), part.end());
            }
            io::Storage().write(folder / name, bad);
            try {
                const io::LoadedProject project = io::loadProject(folder);
                capture(*project.world); // consistent
                ++opened;
            } catch (const std::runtime_error& error) {
                CHECK(std::string(error.what()).size() > 5);
                ++refused;
            }
        }
        io::Storage().write(folder / name, bytes);
    }
    CHECK(opened > 0 && refused > 0);
}

VX_TEST("project.small_damage_costs_only_itself") {
    const TempDir dir;
    io::Storage storage;
    const auto session = app::Session::create(dir.path(), "p", 0.1f, storage);
    const fs::path folder = session->folder();
    const Uuid inner = addDefinition(session->world(), solidBox({2, 2, 2}), "Handle");
    const Uuid crate = addDefinition(session->world(), solidBox({9, 9, 9}), "Crate");
    addGroup(session->world(), inner, {}, crate);
    const Uuid user = addGroup(session->world(), crate);
    session->save(storage);
    const fs::path voxelPath = folder / "groups" / (toString(crate) + ".vxm"), jsonPath = folder / "groups" / (toString(crate) + ".json");

    // Without one of its files, a group stays in the project as a placeholder, and so do the copies.
    // Saving neither forgets it nor overwrites what is left.
    for (const fs::path& path : {voxelPath, jsonPath}) {
        const std::vector<std::byte> bytes = io::readFile(path);
        for (const std::size_t left : {std::size_t(0), bytes.size() / 2}) {
            if (left == 0) fs::remove(path);
            else storage.write(path, std::span(bytes).first(left));
            const auto damaged = app::Session::open(folder);
            CHECK(!damaged->warnings().empty() && damaged->warnings()[0].find("Crate") != std::string::npos);
            CHECK(damaged->warnings().size() == (path == jsonPath && left == 0 ? 2u : 1u)); // the first time also about the handle inside
            CHECK(damaged->world().assets().groups.info(crate)->missing && groupsUsing(damaged->world(), crate).size() == 1);
            CHECK(!damaged->world().volume(crate) && voxelsShown(damaged->world()) == 128 * 8 * 128 + (path == voxelPath ? 8u : 0u));
            damaged->save(storage);
            CHECK(left == 0 ? !fs::exists(path) : io::readFile(path).size() == left);
        }
        storage.write(path, bytes);
    }
    CHECK(app::Session::open(folder)->world().find(user) != entt::null);
    session->save(storage);

    // Unknown and impossible things in the scene are named and left out.
    const fs::path scene = folder / "scenes/main.vxscene";
    replaceIn(scene, "\"SunLight\"", "\"FutureLight\"");
    replaceIn(scene, "\"fovY\": ", "\"fovY\": \"wide\", \"was\": ");
    const io::LoadedProject damaged = io::loadProject(folder);
    const auto mentions = [&](const char* text) {
        return std::count_if(damaged.warnings.begin(), damaged.warnings.end(), [&](const std::string& w) { return w.find(text) != std::string::npos; });
    };
    CHECK(mentions("FutureLight") == 1 && mentions("fovY") == 1);
    CHECK(damaged.world->sceneEntities().size() == 4);
    CHECK(damaged.world->registry().view<const Camera>().size() == 1);
}

// What a damaged file does not say any more may be what kept another group in the project.
VX_TEST("project.damaged_keys_become_the_default_ones") {
    const TempDir dir;
    World world;
    const InputMap map{{"fire", ActionType::Button, {Key::MouseLeft}}, {"steer", ActionType::TwoDirections, {Key::Up, Key::Left, Key::Down, Key::Right}, true}};
    mustApply(world, SetInputMap{map});
    io::SavedFiles saved;
    io::Storage storage;
    io::saveProject(dir.path(), world, "Keys", saved, storage);
    const fs::path file = dir.path() / "input.json";
    const std::string text = readText(file);
    CHECK(io::loadProject(dir.path()).world->input() == map);
    const auto loadedWith = [&](std::string_view from, std::string_view to, std::size_t warnings) {
        std::string changed = text;
        CHECK(changed.find(from) != std::string::npos);
        changed.replace(changed.find(from), from.size(), to);
        writeText(file, changed);
        const io::LoadedProject project = io::loadProject(dir.path());
        CHECK_MSG(project.warnings.size() == warnings, "{} warnings", project.warnings.size());
        return project.world->input();
    };
    CHECK(loadedWith("{", "[", 2) == defaultInput()); // the second one says that the file is kept
    CHECK(loadedWith("\"directions\"", "\"pedals\"", 2) == defaultInput());
    CHECK(loadedWith("\"steer\"", "\"fire\"", 2) == defaultInput()); // twice
    InputMap changed = map;
    changed[1].keys[1] = Key::None;
    CHECK(loadedWith("\"Left\"", "\"Levt\"", 2) == changed); // the others keep their places
    const std::string damaged = readText(file);
    io::LoadedProject project = io::loadProject(dir.path());
    io::saveProject(dir.path(), *project.world, "Keys", project.saved, storage);
    CHECK(readText(dir.path() / "input.json.damaged") == damaged && io::loadProject(dir.path()).warnings.empty());
    fs::remove(file);
    CHECK(io::loadProject(dir.path()).world->input() == defaultInput());
}

VX_TEST("project.damage_never_deletes_other_groups") {
    const TempDir dir;
    io::Storage storage;
    const auto session = app::Session::create(dir.path(), "p", 0.1f, storage);
    World& world = session->world();
    const fs::path folder = session->folder();
    const Uuid cup = addDefinition(world, solidBox({2, 3, 2}), "Cup"), chair = addDefinition(world, solidBox({5, 9, 5}), "Chair");
    const Uuid room = addDefinition(world, solidBox({30, 1, 30}), "Room"), house = addDefinition(world, solidBox({40, 2, 40}), "House");
    addGroup(world, cup, {1, 9, 1}, room);
    addGroup(world, chair, {4, 1, 4}, room);
    addGroup(world, room, {5, 2, 5}, house);
    addGroup(world, house);
    const Uuid spare = addDefinition(world, solidBox({7, 7, 7}), "Spare"); // only a blueprint
    mustApply(world, SaveBlueprint{spare, true});
    const Uuid outside = addGroup(world, chair, {90, 0, 0}); // the same chair again
    session->save(storage);
    const WorldState whole = capture(world);
    const auto files = filesIn(folder);

    const std::string group = "groups/", json = group + toString(house) + ".json", voxels = group + toString(house) + ".vxm", scene = "scenes/main.vxscene";
    const auto cutOff = [&](const std::string& name) { storage.write(folder / name, std::span(files.at(name)).first(files.at(name).size() / 2)); };
    struct Damage {
        const char* what;
        std::string file; // that is repaired in the end
        std::function<void()> apply;
    };
    const std::vector<Damage> damages{
        {"a blueprint without id", "project.vxproj", [&] { replaceIn(folder / "project.vxproj", toString(spare), "nonsense"); }},
        {"cut off", json, [&] { cutOff(json); }},
        {"lost", json, [&] { fs::remove(folder / json); }},
        {"without its voxels", voxels, [&] { cutOff(voxels); }},
        {"names no group", json, [&] { replaceIn(folder / json, toString(room), "nonsense"); }},
        {"an entity without id", json, [&] { replaceIn(folder / json, "\"id\"", "\"was\""); }},
        {"an entity of the scene without id", scene, [&] { replaceIn(folder / scene, "\"id\": \"" + toString(world.sceneEntities()[world.sceneEntities().size() - 2]), "\"was\": \""); }},
    };
    for (const Damage& damage : damages) {
        for (const bool viaRecovery : {false, true}) {
            for (const auto& [name, bytes] : filesIn(folder)) fs::remove(folder / name);
            for (const auto& [name, bytes] : files) storage.write(folder / name, bytes);
            damage.apply();
            for (int round = 0; round < 3; ++round) { // the damage stays for a while
                auto damaged = app::Session::open(folder);
                CHECK_MSG(round > 0 || !damaged->warnings().empty(), "{}", damage.what);
                if (viaRecovery) {
                    damaged->autosave(storage);
                    damaged = app::Session::open(folder, true);
                }
                if (round == 1 && damaged->world().find(outside) != entt::null) // now only the damaged group has a chair, for all we know
                    CHECK(damaged->history().perform(damaged->world(), {"Delete", {DestroyEntity{outside}}, 0, true}).empty());
                damaged->save(storage);
            }
            storage.write(folder / damage.file, files.at(damage.file));
            const io::LoadedProject repaired = io::loadProject(folder);
            const WorldState now = capture(*repaired.world);
            for (const Uuid id : {cup, chair, room, house, spare}) {
                CHECK_MSG(now.definitions.contains(id), "{}: \"{}\" is gone", damage.what, whole.definitions.at(id).name);
                WorldState::Definition definition = now.definitions.at(id);
                definition.saved = whole.definitions.at(id).saved; // it may have become a blueprint
                CHECK_MSG(definition == whole.definitions.at(id), "{}: \"{}\" has changed", damage.what, definition.name);
            }
        }
    }

    // Groups that may have been in a damaged one can be used in the meantime.
    for (const auto& [name, bytes] : filesIn(folder)) fs::remove(folder / name);
    for (const auto& [name, bytes] : files) storage.write(folder / name, bytes);
    cutOff(json);
    const io::LoadedProject damaged = io::loadProject(folder);
    const Assets& assets = damaged.world->assets();
    CHECK(assets.groups.get(room)->savedAsBlueprint && !assets.groups.get(cup)->savedAsBlueprint && !assets.groups.get(chair)->savedAsBlueprint);
    CHECK(damaged.warnings.size() == 2 && damaged.warnings[1].find("Room") != std::string::npos);
}

VX_TEST("project.damaged_loose_voxels") {
    const TempDir dir;
    io::Storage storage;
    const auto session = app::Session::create(dir.path(), "p", 0.1f, storage);
    const fs::path file = session->folder() / "scenes/main.vxm", kept = session->folder() / "scenes/main.vxm.damaged";
    const std::vector<std::byte> bytes = io::readFile(file);
    CHECK(countVoxels(session->world().looseVoxels()) > 0);

    storage.write(file, std::span(bytes).first(60)); // damaged: saving keeps it under another name
    auto damaged = app::Session::open(session->folder());
    CHECK(damaged->warnings().size() == 2 && damaged->warnings()[1].find("scenes/main.vxm.") != std::string::npos && damaged->world().looseVoxels().chunks.empty());
    CHECK(!fs::exists(kept));
    damaged->save(storage);
    CHECK(io::readFile(kept).size() == 60 && app::Session::open(session->folder())->warnings().empty());

    fs::remove(kept); // the same after a crash: the automatic copy does not know the damaged file
    storage.write(file, std::span(bytes).first(60));
    damaged = app::Session::open(session->folder());
    setVoxels(damaged->world(), {}, {runAt({0, 0, 0}, 1)});
    damaged->autosave(storage);
    app::Session::open(session->folder(), true)->save(storage);
    CHECK(fs::exists(kept) && io::readFile(kept).size() == 60 && app::Session::open(session->folder())->warnings().empty());

    storage.write(file, std::span(bytes).first(70)); // damaged once more: the first one is not overwritten
    app::Session::open(session->folder())->save(storage);
    CHECK(io::readFile(kept).size() == 60 && io::readFile(fs::path(kept).concat(" 2")).size() == 70);
    storage.write(file, std::span(bytes).first(70)); // the same again: it is there already
    app::Session::open(session->folder())->save(storage);
    CHECK(!fs::exists(fs::path(kept).concat(" 3")));

    fs::remove(file); // gone: start again without loose voxels
    damaged = app::Session::open(session->folder());
    CHECK(damaged->warnings().size() == 1 && damaged->world().looseVoxels().chunks.empty());
    setVoxels(damaged->world(), {}, {runAt({0, 0, 0}, 1)});
    damaged->save(storage);
    CHECK(app::Session::open(session->folder())->warnings().empty() && io::readFile(kept).size() == 60);

    storage.write(file, bytes);
    CHECK(capture(app::Session::open(session->folder())->world()) == capture(session->world()));
}

VX_TEST("project.groups_that_contain_themselves") { // design v2.5 8: loading checks it
    const TempDir dir;
    World world;
    const Uuid a = addDefinition(world, solidBox({2, 2, 2}), "a"), b = addDefinition(world, solidBox({3, 3, 3}), "b"), c = addDefinition(world, {}, "c");
    addGroup(world, b, {}, a);
    addGroup(world, c, {}, b);
    addGroup(world, a);
    io::SavedFiles saved;
    io::Storage storage;
    io::saveProject(dir.path(), world, "p", saved, storage);
    writeText(dir.path() / "groups" / (toString(c) + ".json"),
              std::format(R"({{"version": 3, "name": "c", "children": [{{"id": "{}", "components": {{"Name": {{"value": "again"}}, "GroupRef": {{"definition": "{}"}}}}}}]}})",
                          toString(generateUuid()), toString(a)));
    const io::LoadedProject project = io::loadProject(dir.path());
    CHECK(!project.warnings.empty() && project.warnings[0].find("copy of itself") != std::string::npos);
    CHECK(project.warnings.size() <= 3); // depending on where the circle was cut, nothing uses one of them any more
    CHECK(capture(*project.world).entities == capture(world).entities && project.world->assets().groups.count() == 3);
}

// Files that describe thousands of groups in each other ended 0.5.0: much of the program follows them recursively.
VX_TEST("project.groups_that_are_very_deep_in_each_other") {
    const TempDir dir;
    World world;
    app::buildNewProject(world, 0.1f);
    io::SavedFiles saved;
    io::Storage storage;
    io::saveProject(dir.path(), world, "p", saved, storage);
    constexpr int kDeep = 1200;
    const auto id = [](int n) { return toString(Uuid{0x1111111111114111ull, 0x8000000000000000ull + uint64_t(n)}); };
    const auto entity = [&](int n) {
        return std::format(R"({{"id": "{}", "components": {{"Name": {{"value": "Level {}"}}, "Transform": {{"position": [1, 0, 0]}}, "GroupRef": {{"definition": "{}"}}}}}})", id(n + kDeep), n, id(n));
    };
    const std::vector<std::byte> voxels = *encodeVolume(solidBox({2, 2, 2}));
    std::string list;
    for (int i = 0; i < kDeep; ++i) {
        writeText(dir.path() / "groups" / (id(i) + ".json"),
                  std::format(R"({{"version": 4, "name": "Level {}", "children": [{}]}})", i, i + 1 < kDeep ? entity(i + 1) : ""));
        storage.write(dir.path() / "groups" / (id(i) + ".vxm"), voxels);
        list += std::format(R"({}{{"id": "{}", "name": "Level {}"}})", i ? ", " : "", id(i), i);
    }
    const std::string project = readText(dir.path() / "project.vxproj");
    const std::size_t at = project.find("\"groups\": []");
    CHECK(at != std::string::npos);
    writeText(dir.path() / "project.vxproj", std::string(project).replace(at, 12, "\"groups\": [" + list + "]"));
    replaceIn(dir.path() / "scenes/main.vxscene", "\"entities\": [", "\"entities\": [" + entity(0) + ", ");

    io::LoadedProject loaded = io::loadProject(dir.path());
    CHECK(!loaded.warnings.empty() && loaded.warnings[0].find("256 deep") != std::string::npos);
    CHECK(loaded.world->assets().groups.count() == kDeep); // all are there, only not all in each other
    uint32_t deepest = 0;
    for (const SceneTree::Node& node : loaded.world->tree().nodes) deepest = std::max(deepest, node.depth + 1);
    CHECK_MSG(deepest <= kMostLevels && deepest > 0, "{}", deepest);
    const auto deep = io::readFile(dir.path() / "groups" / (id(255) + ".json"));
    io::saveProject(dir.path(), *loaded.world, "p", loaded.saved, storage);
    CHECK(io::loadProject(dir.path()).warnings.empty());
    std::size_t kept = 0;
    for (const auto& [name, bytes] : filesIn(dir.path() / "groups")) kept += name.ends_with(".json.damaged");
    CHECK_MSG(kept >= kDeep / kMostLevels, "{}", kept);
}

VX_TEST("project.unknown_material_numbers") {
    const TempDir dir;
    World world;
    const MaterialNumber red = addMaterial(world, "Red"), blue = addMaterial(world, "Blue");
    setVoxels(world, {}, {runAt({0, 0, 0}, red, 10), runAt({0, 1, 0}, blue, 10)});
    io::SavedFiles saved;
    io::Storage storage;
    io::saveProject(dir.path(), world, "p", saved, storage);
    replaceIn(dir.path() / "materials.json", std::format("\"number\": {}", red), "\"number\": -1");
    const io::LoadedProject project = io::loadProject(dir.path());
    CHECK(!project.warnings.empty());
    CHECK(cellAt(project.world->looseVoxels(), {0, 1, 0}) == blue && cellAt(project.world->looseVoxels(), {0, 0, 0}) != kAir);
    CHECK(project.world->assets().materials.count() == 3); // Red is still there

    replaceIn(dir.path() / "materials.json", "\"number\": -1", "\"number\": 40000");
    const io::LoadedProject other = io::loadProject(dir.path());
    CHECK(other.warnings.size() == 1 && other.warnings[0].find(std::format("material number {}", red)) != std::string::npos);
    CHECK(cellAt(other.world->looseVoxels(), {0, 0, 0}) == red && other.world->assets().materials.count() == 4);
}

// In 0.5.0, voxels whose material was not in the list became Default for good with the next save, and an image that only
// such a material had was deleted.
VX_TEST("project.a_material_that_disappears_can_come_back") {
    const TempDir dir;
    World world;
    const Uuid image = generateUuid();
    mustApply(world, CreateImage{image, "bricks.jpg", io::imageFrom(jpegFile())});
    MaterialAsset look;
    look.albedo = {0.8f, 0.1f, 0.1f};
    look.images.fill(image);
    const MaterialNumber bricks = addMaterial(world, "Bricks", look), blue = addMaterial(world, "Blue");
    setVoxels(world, {}, {runAt({0, 0, 0}, bricks, 10), runAt({0, 1, 0}, blue, 10)});
    addGroup(world, addDefinition(world, solidBox({4, 4, 4}, bricks), "Wall"));
    io::SavedFiles saved;
    io::Storage storage;
    io::saveProject(dir.path(), world, "p", saved, storage);
    const WorldState whole = capture(world);
    const std::string materials = readText(dir.path() / "materials.json"), project = readText(dir.path() / "project.vxproj");
    const fs::path picture = dir.path() / "textures" / (toString(image) + ".jpg");
    CHECK(fs::exists(picture));

    writeText(dir.path() / "materials.json", withoutEntry(materials, "\"Bricks\""));
    io::LoadedProject damaged = io::loadProject(dir.path());
    const auto mentions = [&](const std::string& text) {
        return std::count_if(damaged.warnings.begin(), damaged.warnings.end(), [&](const std::string& w) { return w.find(text) != std::string::npos; });
    };
    const std::string placeholder = std::format("Missing material {}", bricks);
    CHECK(damaged.warnings.size() == 2 && mentions(placeholder) == 1 && mentions("bricks.jpg") == 1);
    CHECK(cellAt(damaged.world->looseVoxels(), {0, 0, 0}) == bricks && cellAt(damaged.world->looseVoxels(), {0, 1, 0}) == blue);
    CHECK(damaged.world->assets().materials.info(damaged.world->materialId(bricks))->name == placeholder);
    for (int i = 0; i < 2; ++i) { // also after the project was opened without a problem in between
        io::saveProject(dir.path(), *damaged.world, "p", damaged.saved, storage);
        damaged = io::loadProject(dir.path());
        CHECK(damaged.warnings.empty() && fs::exists(picture));
    }

    // With the file as it was, everything is: no matter whether the list of images comes back, too.
    writeText(dir.path() / "materials.json", materials);
    CHECK(capture(*io::loadProject(dir.path()).world).materials == whole.materials && capture(*io::loadProject(dir.path()).world).looseVoxels == whole.looseVoxels);
    writeText(dir.path() / "project.vxproj", project);
    const io::LoadedProject repaired = io::loadProject(dir.path());
    CHECK(repaired.warnings.empty() && capture(*repaired.world) == whole);
}

// In 0.5.0 there was no warning, and the next save deleted the group's files.
VX_TEST("project.a_group_that_is_not_listed_is_found") {
    const TempDir dir;
    io::Storage storage;
    auto session = app::Session::create(dir.path(), "p", 0.1f, storage);
    const fs::path folder = session->folder(), file = folder / "project.vxproj";
    const Uuid wheel = addDefinition(session->world(), solidBox({2, 2, 2}), "Wheel"), cart = addDefinition(session->world(), solidBox({5, 2, 5}), "Cart");
    addGroup(session->world(), wheel, {1, 0, 0}, cart);
    mustApply(session->world(), SaveBlueprint{cart, true});
    session->save(storage);
    const auto files = filesIn(folder);
    const WorldState whole = capture(session->world());
    const auto forget = [&] { writeText(file, withoutEntry(withoutEntry(readText(file), "\"Cart\""), "\"Wheel\"")); };
    forget();
    session = app::Session::open(folder);
    CHECK(session->warnings().size() == 1 && session->warnings()[0].find("Cart") != std::string::npos && capture(session->world()) == whole);
    session->save(storage);
    CHECK(filesIn(folder) == files && app::Session::open(folder)->warnings().empty());

    // The user can still delete it.
    forget();
    session = app::Session::open(folder);
    CHECK(session->history().perform(session->world(), {"Delete", {SaveBlueprint{cart, false}}, 0, true}).empty());
    session->save(storage);
    CHECK(filesIn(folder / "groups").empty() && app::Session::open(folder)->warnings().empty());

    // What came into the folder while the project was open is not deleted either.
    for (const auto& [name, bytes] : files)
        if (name.starts_with("groups/")) storage.write(folder / name, bytes);
    session->save(storage);
    CHECK(filesIn(folder / "groups").size() == 4 && app::Session::open(folder)->world().assets().groups.get(cart));
}

// The list of scripts lost a line. In 0.5.1 opening it ended the program if a group had the script.
VX_TEST("project.a_script_that_is_not_listed_is_kept") {
    const TempDir dir;
    io::Storage storage;
    auto session = app::Session::create(dir.path(), "p", 0.1f, storage);
    const fs::path folder = session->folder();
    World& world = session->world();
    const Uuid door = addDefinition(world, solidBox({2, 2, 2}), "Door"), script = generateUuid(), second = generateUuid();
    addGroup(world, door, {1, 0, 0});
    const Uuid lamp = addEntity(world, "Lamp", {Transform{}, PointLight{}});
    mustApply(world, CreateScript{script, "door.lua"});
    mustApply(world, CreateScript{second, "lamp.lua"});
    mustApply(world, SetComponent{door, Scripts{{{script, {{"speed", 5.0}}}}}, door});
    mustApply(world, SetComponent{lamp, Scripts{{{second, {}}}}});
    session->save(storage);
    writeText(folder / "project.vxproj", withoutEntry(withoutEntry(readText(folder / "project.vxproj"), "\"door.lua\""), "\"lamp.lua\""));
    session = app::Session::open(folder);
    CHECK(session->warnings().size() == 2);
    CHECK(session->warnings()[0].find("\"Door\"") != std::string::npos && session->warnings()[1].find("\"Lamp\"") != std::string::npos);
    const Scripts* const scripts = componentOf<Scripts>(session->world().assets().groups.get(door)->components);
    CHECK(scripts && scripts->list.size() == 1 && scripts->list[0].script == script);
    const std::vector<ScriptProperty>& properties = scripts->list[0].properties;
    CHECK(properties.size() == 1 && properties[0].name == "speed" && properties[0].value == PropertyValue(5.0));
    session->save(storage);
    CHECK(app::Session::open(folder)->warnings().empty());
}

// Neither the project nor its automatic copy lists a group: the user has not deleted it, and does not know about it.
VX_TEST("project.recovery_keeps_groups_that_are_not_listed") {
    const TempDir dir;
    io::Storage storage;
    auto session = app::Session::create(dir.path(), "p", 0.1f, storage);
    const fs::path folder = session->folder(), file = folder / "project.vxproj";
    const std::string without = readText(file);
    const Uuid wheel = addDefinition(session->world(), solidBox({2, 2, 2}), "Wheel"), cart = addDefinition(session->world(), solidBox({5, 2, 5}), "Cart");
    const Uuid old = addDefinition(session->world(), solidBox({3, 3, 3}), "Old");
    addGroup(session->world(), wheel, {1, 0, 0}, cart);
    mustApply(session->world(), SaveBlueprint{cart, true});
    mustApply(session->world(), SaveBlueprint{old, true});
    session->save(storage);
    const auto files = filesIn(folder / "groups");
    // The copy of a session that did not know Cart and Wheel, and in which Old was deleted.
    mustApply(session->world(), SaveBlueprint{cart, false});
    mustApply(session->world(), SaveBlueprint{old, false});
    session->autosave(storage);
    writeText(file, withoutEntry(withoutEntry(readText(file), "\"Cart\""), "\"Wheel\""));

    session = app::Session::open(folder, true);
    CHECK(session->warnings().size() == 2);
    for (const char* const name : {"\"Cart\"", "\"Wheel\""})
        CHECK(std::any_of(session->warnings().begin(), session->warnings().end(), [&](const std::string& warning) { return warning.find(name) != std::string::npos; }));
    session->save(storage);
    const auto left = filesIn(folder / "groups");
    CHECK(left.size() == 4);
    for (const auto& [name, bytes] : left) CHECK(files.at(name) == bytes && !name.starts_with(toString(old)));
    session = app::Session::open(folder);
    CHECK(session->warnings().size() == 1 && session->warnings()[0].find("Cart") != std::string::npos);
    CHECK(session->world().assets().groups.get(cart) && session->world().assets().groups.get(wheel));
}

// Groups and loose voxels that are too many only together: in 0.5.0 the file of the latter was overwritten, although
// the program said that it would keep it.
VX_TEST("project.too_many_voxels_together") {
    const TempDir dir;
    World world;
    const Uuid group = addDefinition(world, solidBox({70, 3, 3}), "Beam"); // 3 chunks
    addGroup(world, group);
    setVoxels(world, {}, {runAt({0, 0, 0}, 1, 5), runAt({40, 0, 0}, 1, 5), runAt({80, 0, 0}, 1, 5)});
    io::SavedFiles saved;
    io::Storage storage;
    io::saveProject(dir.path(), world, "p", saved, storage);
    const fs::path file = dir.path() / "scenes/main.vxm";
    const std::vector<std::byte> bytes = io::readFile(file);
    CHECK(io::loadProject(dir.path(), 6).warnings.empty());
    io::LoadedProject project = io::loadProject(dir.path(), 5);
    CHECK(project.warnings.size() == 2 && project.world->looseVoxels().chunks.empty() && project.world->volume(group));
    io::saveProject(dir.path(), *project.world, "p", project.saved, storage);
    CHECK(io::readFile(fs::path(file).concat(".damaged")) == bytes && io::readFile(file) != bytes);
}

// What the program cannot use is still in a copy of the file, whatever it was.
VX_TEST("project.what_is_left_out_is_kept_in_a_copy") {
    const TempDir dir;
    io::Storage storage;
    auto session = app::Session::create(dir.path(), "p", 0.1f, storage);
    const fs::path folder = session->folder();
    const Uuid box = addDefinition(session->world(), solidBox({3, 3, 3}), "Box", {{generateUuid(), {Name{"Lamp"}, Transform{}, PointLight{}}}});
    addGroup(session->world(), box);
    session->save(storage);
    const auto good = filesIn(folder);
    const std::string group = "groups/" + toString(box) + ".json";
    const std::vector<std::tuple<std::string, std::string, std::string>> damages{
        {"scenes/main.vxscene", "\"SunLight\"", "\"FutureLight\""}, {group, "\"PointLight\"", "\"FutureLight\""},
        {"materials.json", "\"roughness\": ", "\"roughness\": \"very\", \"was\": "}, {"project.vxproj", "\"gravity\": ", "\"gravity\": \"low\", \"was\": "}};
    for (const auto& [file, from, to] : damages) {
        replaceIn(folder / file, from, to);
        const std::vector<std::byte> bytes = io::readFile(folder / file);
        session = app::Session::open(folder);
        CHECK_MSG(session->warnings().size() == 2 && session->warnings()[1].find(file) != std::string::npos, "{}", file);
        for (int allowed = 0;; ++allowed) { // also if the disk is full, or the computer goes off
            FailingStorage failing(allowed);
            try {
                session->save(failing);
                break;
            } catch (const std::runtime_error&) {
                const auto now = filesIn(folder);
                CHECK_MSG(now.at(file) == bytes || now.at(file + ".damaged") == bytes, "{} after {} steps", file, allowed);
            }
        }
        CHECK(io::readFile(folder / (file + ".damaged")) == bytes && !fs::exists(folder / (file + ".damaged 2")));
        CHECK(app::Session::open(folder)->warnings().empty());
        fs::remove(folder / (file + ".damaged"));
        for (const auto& [name, contents] : good) storage.write(folder / name, contents);
    }

    // A group that cannot be shown stays as it is until the user deletes it; its files are kept even then.
    const fs::path json = folder / group, voxels = folder / ("groups/" + toString(box) + ".vxm");
    storage.write(voxels, std::span(good.at("groups/" + toString(box) + ".vxm")).first(20));
    session = app::Session::open(folder);
    CHECK(session->warnings().size() == 1);
    session->save(storage);
    CHECK(io::readFile(voxels).size() == 20 && io::readFile(json) == good.at(group));
    CHECK(session->history().perform(session->world(), {"Delete", {DestroyEntity{session->world().sceneEntities().back()}}, 0, true}).empty());
    session->save(storage);
    CHECK(!fs::exists(json) && !fs::exists(voxels));
    CHECK(io::readFile(fs::path(json).concat(".damaged")) == good.at(group) && io::readFile(fs::path(voxels).concat(".damaged")).size() == 20);
    CHECK(app::Session::open(folder)->warnings().empty()); // and it does not come back
}

VX_TEST("project.newer_and_foreign_folders_are_refused") {
    const TempDir dir;
    io::Storage storage;
    const auto session = app::Session::create(dir.path(), "p", 0.5f, storage);
    CHECK(openError(session->folder()).empty());
    CHECK(openError(dir.path()).find("not a project") != std::string::npos);
    CHECK(openError(dir.path() / "nothing").find("not a project") != std::string::npos);
    replaceIn(session->folder() / "project.vxproj", std::format("\"version\": {}", io::kProjectFormatVersion), "\"version\": 999");
    CHECK(openError(session->folder()).find("newer version") != std::string::npos);
}

VX_TEST("project.create_checks_the_target") {
    const TempDir dir;
    io::Storage storage;
    const auto fails = [&](const std::string& name) {
        try {
            app::Session::create(dir.path(), name, 0.1f, storage);
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    fs::create_directories(dir.path() / "full");
    writeText(dir.path() / "full/file.txt", "mine");
    for (const char* name : {"", ".", "..", "a/b", "full"}) CHECK_MSG(fails(name), "{}", name);
    CHECK(filesIn(dir.path()).size() == 1);
    fs::create_directories(dir.path() / "empty");
    CHECK(!fails("empty") && !fails("deep"));

    const auto session = app::Session::open(dir.path() / "deep" / ""); // a trailing slash is fine
    CHECK(session->name() == "deep" && session->folder().filename() == "deep" && !session->hasUnsavedChanges());
    CHECK(session->world().voxelSize() == 0.1f);
}

VX_TEST("project.changing_the_voxel_size_changes_one_number") { // design v2 4.4
    const TempDir dir;
    io::Storage storage;
    const auto session = app::Session::create(dir.path(), "p", 0.1f, storage);
    const auto before = filesIn(session->folder());
    CHECK(session->history().perform(session->world(), {"Change voxel size", {SetVoxelSize{0.25f}}, 0, true}).empty());
    CHECK(session->hasUnsavedChanges());
    session->save(storage);
    CHECK(!session->hasUnsavedChanges());
    const auto after = filesIn(session->folder());
    for (const auto& [name, bytes] : before) CHECK((after.at(name) == bytes) == (name != "project.vxproj"));
    CHECK(app::Session::open(session->folder())->world().voxelSize() == 0.25f);
}

// One small project per version of the format stays in the repository, so that old projects are always
// tested (design v2 11). When the version goes up: add a folder, and never change the ones that are there.
//
// VX_WRITE_SAMPLE_PROJECT=1 creates the folder of the current version.
namespace {
constexpr Uuid kOldLooseModel{0x100c017000004000ull, 0x8000000000000002ull}; // new ids are derived from this one

Uuid sampleId(uint64_t n) {
    return Uuid{0x5a3b1e0000004000ull, 0x8000000000000000ull + n};
}
void buildSampleProject(World& world, int version) { // what it is in memory, whatever the format
    const auto apply = [&](const Command& command) { mustApply(world, command); };
    const auto id = sampleId;
    apply(SetVoxelSize{0.05f});
    apply(CreateMaterial{id(1), "Rot \u00e4 \"1\"", 2, {.albedo = {0.8f, 0.1f, 0.05f}, .roughness = 0.4f}});
    apply(CreateMaterial{id(2), "Glass", 3, {.albedo = {0.7f, 0.9f, 0.8f}, .roughness = 0.05f, .transmission = 0.9f, .tintDistance = 12.5f}});
    apply(CreateMaterial{id(3), "Lamp", 4, {.albedo = {1.0f, 0.8f, 0.4f}, .metallic = 0.25f, .emission = 6.0f}});
    std::vector<VoxelRun> box;
    for (int z = 0; z < 33; ++z) // more than one chunk; the old formats had a palette slot without a material here
        for (int x = 0; x < 40; ++x)
            for (int y = 0; y < (x < 2 || z > 30 ? 12 : 2); ++y) box.push_back(runAt({x - 20, y, z - 16}, y > 6 ? 3 : (x + z) % 7 == 0 ? 1 : 2));
    box.push_back(runAt({19, 2, -16}, 4));
    apply(CreateDefinition{id(10), "Box", encodeVolume({}), {}});
    setVoxels(world, id(10), box);
    apply(CreateDefinition{id(11), "Empty", encodeVolume({}), {}});
    const Uuid group = combine(id(23), kOldLooseModel);
    apply(CreateDefinition{group, "Group", encodeVolume({}),
                           {{id(24), {Name{"Box"}, Transform{}, GroupRef{id(10)}}},
                            {id(25), {Name{"Hidden"}, at({0, 20, 0}), Disabled{}, GroupRef{id(11)}}}}});
    if (version >= 3) apply(CreateDefinition{id(12), "Blueprint", encodeVolume(solidBox({3, 2, 1}, 4)), {}, true});
    if (version >= 4) {
        apply(CreateScript{id(30), "lamp.lua"});
        apply(CreateScript{id(31), "doors/door \u00e4.lua"});
        const std::vector<ScriptProperty> values{{"speed", 30.5}, {"open", true}, {"label", std::string("5a3b1e00-0000-4000-8000-00000000000a")}, {"at", glm::vec2(1, -2)}, {"axis", glm::vec3(0, 1, 0)}, {"other", id(26)}};
        apply(SetComponent{id(10), Scripts{{{id(30), values}, {id(31), {}}}}, id(10)});
        apply(SetComponent{id(10), SpotLight{.color = {1.0f, 0.9f, 0.8f}, .intensity = 40.0f, .range = 900.0f, .important = true}, id(10)});
        apply(SetComponent{id(12), Collision{false}, id(12)});
        apply(SetComponent{id(12), Character{.width = 3.0f, .height = 7.0f, .jumpHeight = 5.5f}, id(12)});
        apply(SetGravity{1.625f});
        apply(SetInputMap{{{"move", ActionType::TwoDirections, {Key::Up, Key::Left, Key::Down, Key::Right, Key::W, Key::None, Key::S, Key::None}, true},
                           {"open \u00e4", ActionType::Button, {Key::MouseLeft, Key::Backslash}},
                           {"nothing", ActionType::Button, {}}}});
        apply(CreateImage{id(40), "stripes.jpg", io::imageFrom(jpegFile())});
        MaterialAsset lamp = *world.material(4);
        lamp.layout = TextureLayout::TopSidesBottom;
        lamp.images[std::size_t(Side::South)] = id(40);
        lamp.imageSize = 8.0f;
        lamp.filter = TextureFilter::Smooth;
        if (version >= 5) {
            lamp.bumps[std::size_t(Side::South)] = lamp.roughnessImages[std::size_t(Side::Top)] = lamp.glowImages[std::size_t(Side::Bottom)] = id(40);
            lamp.flipBumps = true;
        }
        apply(SetMaterial{id(3), lamp});
    }
    if (version >= 5) {
        MaterialAsset glass = *world.material(3);
        glass.bending = 1.5f;
        glass.frosting = 0.25f;
        glass.castsCaustics = false;
        apply(SetMaterial{id(2), glass});
        apply(CreateEntity{id(32), {Name{"Bulb"}, at({4, 9, 2}), PointLight{.range = 50.0f, .size = 2.5f, .falloff = Falloff::Physical}}});
        apply(CreateEntity{id(33), {Name{"Sun"}, at({0, 0, 0}), SunLight{.size = 0.05f}}});
    } else {
        std::vector<std::pair<Uuid, MaterialAsset>> all; // voxels that glow did not light anything
        world.assets().materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset& material) { all.push_back({info.id, material}); });
        for (auto& [material, value] : all) {
            value.lightsSurroundings = false;
            apply(SetMaterial{material, value});
        }
    }
    // The order in old projects: by a number, and then by id.
    Environment environment{{0.2f, 0.4f, 0.8f}, {0.7f, 0.8f, 0.8f}, 0.7f};
    if (version >= 5) {
        environment.visibility = 900.0f;
        environment.hazeColor = {0.7f, 0.8f, 0.9f};
        environment.glare = 0.6f;
        environment.fogStrength = 0.25f;
        environment.fogHeight = 14.0f;
        environment.sky = SkyKind::Realistic;
        environment.skyImage = id(40);
        environment.skyBrightness = 0.5f;
        environment.skyRotation = 1.25f;
        environment.timeOfDay = 19.5f;
        environment.sunHeight = 1.0f;
        environment.north = -0.75f;
        environment.air = 0.375f;
    }
    apply(CreateEntity{id(20), {Name{"Settings"}, environment}});
    apply(CreateEntity{id(21), {Name{"Camera"}, Transform{{0, 40, 60}, {0.9659258f, -0.2588190f, 0, 0}}, Camera{0.9f, 500.0f}, ActiveCamera{}}});
    if (version >= 5) apply(SetComponent{id(21), CameraEffects{1.5f, true, 2.0f, 0.5f, 8.0f, 0.375f, 0.75f, 0.25f, 40.0f}});
    apply(CreateEntity{id(22), {Name{"Sun"}, Transform{{0, 50, 0}, {0.8660254f, -0.5f, 0, 0}}, SunLight{{1.0f, 0.95f, 0.9f}, 2.5f}}});
    apply(CreateEntity{id(26), {Name{"Lamp"}, at({10, 9, 5}), PointLight{{1.0f, 0.7f, 0.3f}, 5.0f, 45.0f}}});
    if (version >= 4) apply(SetComponent{id(21), FollowCamera{.target = id(23), .distance = 25.0f, .turnSpeed = 1.0f}});
    if (version >= 4) {
        Water water{.width = 300, .length = 77, .depth = 12, .material = id(3)};
        if (version >= 5) {
            water.rippleStrength = 0.4f;
            water.rippleSize = 20.0f;
            water.rippleSpeed = 1.5f;
        }
        water.waves[0] = {2.5f, 90.0f, 11.0f, 0.5f};
        water.waves[3] = {1.0f, 13.0f, 0.0f, -1.0f};
        apply(CreateEntity{id(28), {Name{"Sea"}, at({-40, 2, 9}), water}});
        const ParticleEmitter spray{.source = ParticleSource::Shore, .water = id(28), .rate = 1.5f, .burst = 7, .spread = 0.5f, .gravity = -0.25f, .startColor = {0.5f, 0.25f, 1.0f}, .contact = ParticleContact::Stop};
        apply(CreateEntity{id(29), {Name{"Spray"}, Transform{}, spray}});
    }
    if (version >= 2) {
        setVoxels(world, {}, {runAt({-100, -1, -70}, 4, 200), runAt({2000, 40, 3}, 1)});
        apply(CreateEntity{id(27), {Name{"Linked box"}, at({90, 0, 0}), GroupRef{id(10)}}});
    }
    apply(CreateEntity{id(23), {Name{"Group"}, at({3, 0, 0}), GroupRef{group}}});
}

// Rotations go through a matrix when an old project is opened, which changes their last digits.
bool nearlyEqual(WorldState a, WorldState b) {
    if (a.entities.size() != b.entities.size()) return false;
    for (std::size_t i = 0; i < a.entities.size(); ++i) {
        std::vector<AnyComponent>&x = a.entities[i].second, &y = b.entities[i].second;
        for (std::size_t c = 0; c < std::min(x.size(), y.size()); ++c) {
            Transform *s = std::get_if<Transform>(&x[c]), *t = std::get_if<Transform>(&y[c]);
            if (s && t && std::abs(glm::dot(s->rotation, t->rotation)) > 0.99999f) s->rotation = t->rotation;
        }
    }
    return a == b;
}
} // namespace

VX_TEST("project.projects_of_every_version_open") {
    const fs::path samples = fs::path(VX_SOURCE_DIR) / "tests/projects";
    if (const char* write = std::getenv("VX_WRITE_SAMPLE_PROJECT"); write && *write == '1') {
        World current;
        buildSampleProject(current, io::kProjectFormatVersion);
        io::SavedFiles saved;
        io::Storage storage;
        io::saveProject(samples / std::format("v{}", io::kProjectFormatVersion), current, "Sample", saved, storage);
    }
    for (int version = 1; version <= io::kProjectFormatVersion; ++version) {
        World expected;
        buildSampleProject(expected, version);
        const io::LoadedProject project = io::loadProject(samples / std::format("v{}", version));
        CHECK_MSG(project.warnings.empty(), "{}", project.warnings.front());
        CHECK(project.name == "Sample" && project.format == version);
        const WorldState state = capture(*project.world), wanted = capture(expected);
        CHECK_MSG(state.definitions == wanted.definitions, "version {}", version);
        CHECK_MSG(state.materials == wanted.materials && state.looseVoxels == wanted.looseVoxels, "version {}", version);
        CHECK_MSG(nearlyEqual(state, wanted), "version {}", version);
    }
}

// Before 0.4, parents could be turned, models were shared by entities with different children, and any camera
// could be the active one.
VX_TEST("project.old_projects_become_groups") {
    const TempDir dir;
    const fs::path folder = dir.path() / "p";
    fs::copy(fs::path(VX_SOURCE_DIR) / "tests/projects/v2", folder, fs::copy_options::recursive);
    const auto id = [](int n) { return toString(sampleId(uint64_t(n))); };
    const auto entity = [&](int n, const char* name, int parent, int order, const std::string& more) {
        return std::format(R"({{"id": "{}", "components": {{"Name": {{"value": "{}"}}, "Hierarchy": {{"parent": {}, "order": {}}}{}}}}})", id(n), name,
                           parent ? "\"" + id(parent) + "\"" : "null", order, more);
    };
    const auto place = [](int x, int y, int z, bool turned = false) {
        return std::format(R"(, "Transform": {{"position": [{}, {}, {}], "rotation": {}}})", x, y, z, turned ? "[0, 0.70710678, 0, 0.70710678]" : "[0, 0, 0, 1]");
    };
    const std::string box = std::format(R"(, "VoxelModelRef": {{"model": "{}"}})", id(10));
    const std::string light = R"(, "PointLight": {"color": [1, 1, 1], "intensity": 1, "range": 9})";
    std::string list = entity(103, "lamp a", 101, 0, place(0, 5, 0) + light); // children before their parents
    for (const std::string& next :
         {entity(100, "turned", 0, 1, place(100, 0, 0, true)), entity(101, "house a", 100, 0, place(10, 0, 0) + box), entity(102, "house b", 0, 2, place(-50, 0, 0) + box),
          entity(104, "lamp a", 102, 0, place(0, 5, 0) + light), entity(105, "house c", 0, 3, place(-90, 0, 0) + box), entity(106, "house d", 0, 4, place(-130, 0, 0) + box),
          entity(107, "eye", 105, 0, place(0, 9, 0) + R"(, "Camera": {}, "ActiveCamera": {})"), entity(108, "lost", 999, 5, place(1, 2, 3)),
          entity(109, "house e", 0, 6, place(-170, 0, 0) + box), entity(110, "lamp a", 109, 0, place(0, 5, 0) + light)})
        list += ", " + next;
    writeText(folder / "scenes/main.vxscene", R"({"version": 2, "entities": [)" + list + "]}");
    io::Storage storage;
    const auto session = app::Session::open(folder);
    World& world = session->world();
    CHECK_MSG(session->warnings().size() == 1 && session->warnings()[0].find("lost its parent") != std::string::npos, "{} warnings", session->warnings().size());
    updateDerived(world);
    const entt::registry& registry = world.registry();
    const auto named = [&](const std::string& name) {
        for (const SceneTree::Node& node : world.tree().nodes)
            if (nameOf(registry, node.entity) == name) return node.entity;
        return Entity{entt::null};
    };
    const auto position = [&](const std::string& name) { return glm::vec3(registry.get<WorldTransform>(named(name)).worldFromLocal[3]); };
    // Everything is where it was: a quarter turn takes +x to -z. Voxels never turned.
    CHECK(position("house a") == glm::vec3(100, 0, -10) && glm::distance(position("lamp a"), glm::vec3(100, 5, -10)) < 1e-3f);
    CHECK(parentOf(world, named("house a")) == named("turned") && parentOf(world, named("lamp a")) == named("house a"));
    const auto definition = [&](const std::string& name) { return registry.get<GroupRef>(named(name)).definition; };
    CHECK(sameCells(*world.volume(definition("house a")), *world.volume(definition("house d"))));
    CHECK(definition("house d") == definition("house c")); // the camera is no part of the group
    CHECK(definition("house b") == definition("house e")); // the same model and the same lamp: linked copies
    CHECK(definition("house a") != definition("house d") && definition("house b") != definition("house d"));
    CHECK(parentOf(world, named("eye")) == entt::null && registry.all_of<ActiveCamera>(named("eye")) && position("eye") == glm::vec3(-90, 9, 0));
    // Models that nothing showed are blueprints now.
    const Uuid empty = definitionNamed(world, "Empty");
    CHECK(world.assets().groups.get(empty)->savedAsBlueprint && groupsUsing(world, empty).empty());

    // The first save keeps the old files, in a folder that an older version can open.
    const auto old = filesIn(folder);
    session->save(storage);
    const fs::path backup = folder / io::backupFolder(2);
    CHECK(filesIn(backup) == old && !fs::exists(folder / "models"));
    CHECK(app::Session::open(folder)->warnings().empty() && capture(app::Session::open(folder)->world()) == capture(world));
    setVoxels(world, {}, {runAt({0, 0, 0}, 1)});
    session->save(storage);
    CHECK(filesIn(backup) == old); // once
    CHECK(io::loadProject(backup).format == 2);
}

VX_TEST("project.the_first_save_keeps_the_files_of_version_3") {
    const TempDir dir;
    const fs::path folder = dir.path() / "p";
    fs::copy(fs::path(VX_SOURCE_DIR) / "tests/projects/v3", folder, fs::copy_options::recursive);
    const auto old = filesIn(folder);
    io::Storage storage;
    const auto session = app::Session::open(folder);
    const WorldState state = capture(session->world());
    session->save(storage);
    const fs::path backup = folder / io::backupFolder(3);
    CHECK(filesIn(backup) == old);
    CHECK(io::loadProject(backup).format == 3 && capture(*io::loadProject(backup).world) == state);
    CHECK(io::loadProject(folder).format == io::kProjectFormatVersion && capture(*io::loadProject(folder).world) == state);
}

VX_TEST("project.autosave_and_recovery") { // E13
    using Session = app::Session;
    const TempDir dir;
    io::Storage storage;
    auto session = Session::create(dir.path(), "p", 0.1f, storage);
    const fs::path folder = session->folder(), copy = folder / ".recovery";
    const auto edit = [&](Session& s, Command command) { CHECK(s.history().perform(s.world(), {"Edit", {std::move(command)}, 0, true}).empty()); };
    auto now = std::chrono::steady_clock::now();
    const auto later = [&](std::chrono::seconds time) { return now += time; };

    CHECK(!session->autosaveIfDue(later(std::chrono::hours(1)), storage)); // nothing to save
    const Uuid group = generateUuid();
    edit(*session, CreateDefinition{group, "new", encodeVolume(solidBox({5, 1, 1}, 3)), {}});
    edit(*session, CreateEntity{generateUuid(), {Name{"new"}, Transform{}, GroupRef{group}}});
    CHECK(session->autosaveIfDue(now, storage) && fs::exists(copy));
    CHECK(session->hasUnsavedChanges()); // the project itself is as before
    CHECK(!Session::open(folder)->world().assets().groups.get(group));
    CHECK(!session->autosaveIfDue(later(std::chrono::hours(1)), storage)); // the copy is up to date
    edit(*session, SetVoxelSize{0.7f});
    CHECK(session->autosaveIfDue(now, storage));
    edit(*session, SetVoxelSize{0.8f});
    CHECK(!session->autosaveIfDue(later(Session::kAutosaveInterval - std::chrono::seconds(1)), storage)); // too early
    CHECK(session->autosaveIfDue(later(std::chrono::seconds(1)), storage));
    const auto unsaved = capture(session->world());

    session.reset(); // like a crash: nobody asked to discard the copy
    CHECK(Session::newerRecovery(folder).has_value());
    session = Session::open(folder, true);
    CHECK(session->warnings().empty() && session->hasUnsavedChanges() && capture(session->world()) == unsaved);
    CHECK(!Session::open(folder)->world().assets().groups.get(group)); // still untouched
    session->save(storage);
    CHECK(!fs::exists(copy) && !Session::newerRecovery(folder) && capture(Session::open(folder)->world()) == unsaved);

    edit(*session, SetVoxelSize{0.9f}); // leaving without saving
    session->autosave(storage);
    session->discardRecovery();
    CHECK(!fs::exists(copy) && !Session::newerRecovery(folder));
    CHECK(session->autosaveIfDue(later(std::chrono::hours(1)), storage)); // but the project stayed open after all

    // The copy of a session that ended in a crash, but the user opened the project itself: nothing of it gets into the next.
    const Uuid other = generateUuid();
    edit(*session, CreateDefinition{other, "other", encodeVolume(solidBox({2, 1, 1})), {}, true});
    session->autosave(storage);
    session = Session::open(folder);
    edit(*session, SetVoxelSize{0.6f});
    session->autosave(storage);
    CHECK(Session::open(folder, true)->warnings().empty() && !Session::open(folder, true)->world().assets().groups.get(other));

    fs::last_write_time(folder / "project.vxproj", fs::last_write_time(copy / "project.vxproj") + std::chrono::seconds(5));
    CHECK(!Session::newerRecovery(folder)); // older than the save: not offered
}

VX_TEST("project.a_failed_autosave_is_tried_again") {
    const TempDir dir;
    io::Storage storage;
    const auto session = app::Session::create(dir.path(), "p", 0.1f, storage);
    const auto before = filesIn(session->folder());
    CHECK(session->history().perform(session->world(), {"Edit", {SetVoxelSize{0.5f}}, 0, true}).empty());
    auto now = std::chrono::steady_clock::now() + std::chrono::hours(1);
    FailingStorage fullDisk(1);
    bool failed = false;
    try {
        session->autosaveIfDue(now, fullDisk);
    } catch (const std::runtime_error&) { failed = true; }
    CHECK(failed);
    for (const auto& [name, bytes] : before) CHECK(filesIn(session->folder()).at(name) == bytes);
    CHECK(!app::Session::newerRecovery(session->folder()));
    CHECK(!session->autosaveIfDue(now + std::chrono::seconds(1), storage)); // no message on every frame
    CHECK(session->autosaveIfDue(now + app::Session::kAutosaveInterval, storage));
    CHECK(app::Session::open(session->folder(), true)->world().voxelSize() == 0.5f);
}

VX_TEST("project.recent_list") {
    const TempDir dir;
    const fs::path file = dir.path() / "recent.json";
    CHECK(io::loadRecentProjects(file).empty());
    std::vector<io::RecentProject> list;
    for (int i = 0; i < 50; ++i) io::rememberProject(list, {"p" + std::to_string(i), "/projects/" + std::to_string(i), i});
    io::rememberProject(list, {"p25 again", "/projects/25", 100});
    CHECK(list.size() == 30 && list[0].name == "p25 again" && list[1].name == "p49");
    CHECK(std::count_if(list.begin(), list.end(), [](const io::RecentProject& p) { return p.path == "/projects/25"; }) == 1);
    io::saveRecentProjects(file, list);
    const auto loaded = io::loadRecentProjects(file);
    CHECK(loaded.size() == list.size() && loaded[0].path == list[0].path && loaded[0].lastOpened == 100);
    for (const char* text : {"", "[", "{}", "{\"projects\": [1, {}, {\"path\": 5}]}"}) {
        writeText(file, text);
        CHECK(io::loadRecentProjects(file).empty());
    }
}
