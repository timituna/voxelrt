// Projects on disk (design v2 8): nothing is lost, damage is survived, a failed save hurts nothing.
#include "world_state.h"

#include "app/scenes.h"
#include "app/session.h"
#include "io/files.h"
#include "io/project_file.h"
#include "io/recent_projects.h"
#include "temp_dir.h"

#include <algorithm>
#include <filesystem>
#include <format>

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

// A world with everything in it that a project can hold.
void fillWorld(World& world) {
    app::buildScene(world, app::SceneKind::Test);
    RandomCommands commands(world, 99);
    for (int i = 0; i < 300; ++i) world.apply(commands.next());
    addEntity(world, "Ünïcödé \"quotes\" \\ \n 光", {Transform{{0.1f, 1e-20f, -3e20f}, {1, 0, 0, 0}}, Disabled{}, Camera{}, SunLight{}, PointLight{}});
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
    io::SavedModels saved;
    io::Storage storage;
    io::saveProject(dir.path() / "p", world, "My \"project\"", saved, storage);
    const io::LoadedProject loaded = io::loadProject(dir.path() / "p");
    for (const std::string& warning : loaded.warnings) CHECK_MSG(false, "{}", warning);
    CHECK(loaded.name == "My \"project\"");
    CHECK(capture(*loaded.world) == capture(world));

    // Saving what was loaded writes the same files.
    const auto before = filesIn(dir.path() / "p");
    io::SavedModels none;
    io::saveProject(dir.path() / "p", *loaded.world, loaded.name, none, storage);
    CHECK(filesIn(dir.path() / "p") == before);
}

VX_TEST("project.saving_writes_only_changed_models") {
    struct Counting : io::Storage {
        void write(const fs::path& file, std::span<const std::byte> bytes) override {
            if (file.string().find(".vxm") != std::string::npos) ++models;
            io::Storage::write(file, bytes);
        }
        int models = 0;
    } storage;
    const TempDir dir;
    World world;
    app::buildScene(world, app::SceneKind::Models);
    io::SavedModels saved;
    const auto save = [&] {
        storage.models = 0;
        io::saveProject(dir.path(), world, "p", saved, storage);
        return storage.models;
    };
    CHECK(save() == 5);
    CHECK(save() == 0);
    Uuid model;
    world.assets().models.forEach([&](auto, const AssetInfo& info, const VoxelModel&) { model = info.id; });
    mustApply(world, SetVoxels{model, {{1, 1, 1, 1}}});
    mustApply(world, RenameAsset{model, "Renamed"}); // names are in project.vxproj
    CHECK(save() == 1);
    CHECK(capture(*io::loadProject(dir.path()).world) == capture(world));

    // A deleted model loses its file; other files in the folder are not ours to touch.
    writeText(dir.path() / "models/notes.txt", "mine");
    writeText(dir.path() / "models/backup.vxm", "mine");
    for (const Uuid entity : entitiesUsing(world, model)) mustApply(world, DestroyEntity{entity});
    const ApplyResult destroyed = mustApply(world, DestroyModel{model});
    save();
    CHECK(!fs::exists(dir.path() / "models" / (toString(model) + ".vxm")));
    CHECK(fs::exists(dir.path() / "models/notes.txt") && fs::exists(dir.path() / "models/backup.vxm"));
    mustApply(world, destroyed.inverse); // undo after saving
    CHECK(save() == 1);
    CHECK(capture(*io::loadProject(dir.path()).world) == capture(world));
}

VX_TEST("project.a_failed_save_leaves_the_previous_one") {
    const TempDir dir;
    World world;
    fillWorld(world);
    io::SavedModels saved;
    io::Storage good;
    io::saveProject(dir.path(), world, "p", saved, good);
    const WorldState old = capture(world);
    const auto oldFiles = filesIn(dir.path());

    RandomCommands commands(world, 5);
    for (int i = 0; i < 200; ++i) world.apply(commands.next());
    const WorldState changed = capture(world);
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
        saved.clear();
    }
    CHECK(failures > 6);
}

VX_TEST("project.damaged_files_never_crash") {
    const TempDir dir;
    const fs::path folder = dir.path() / "p";
    {
        World world;
        app::buildNewProject(world, 0.1f);
        io::SavedModels saved;
        io::Storage storage;
        io::saveProject(folder, world, "p", saved, storage);
    }
    const auto good = filesIn(folder);
    CHECK(good.size() == 4);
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
    Uuid model;
    session->world().assets().models.forEach([&](auto, const AssetInfo& info, const VoxelModel&) { model = info.id; });
    const fs::path modelPath = folder / "models" / (toString(model) + ".vxm");
    const std::vector<std::byte> modelBytes = io::readFile(modelPath);

    // Without its file, a model stays in the project as a placeholder, and so do the entities that use it.
    fs::remove(modelPath);
    auto damaged = app::Session::open(folder);
    CHECK(damaged->warnings().size() == 1 && damaged->warnings()[0].find("Ground") != std::string::npos);
    CHECK(damaged->world().assets().models.info(model)->missing && entitiesUsing(damaged->world(), model).size() == 1);
    CHECK(!damaged->world().apply(SetVoxels{model, {{0, 0, 0, 1}}}).ok);
    damaged->save(storage); // and saving does not forget it
    CHECK(!fs::exists(modelPath));
    storage.write(modelPath, modelBytes);
    CHECK(app::Session::open(folder)->warnings().empty());
    CHECK(capture(app::Session::open(folder)->world()) == capture(session->world()));

    // A damaged file is not overwritten either.
    storage.write(modelPath, std::span(modelBytes).first(50));
    damaged = app::Session::open(folder);
    CHECK(damaged->warnings().size() == 1);
    damaged->save(storage);
    CHECK(io::readFile(modelPath).size() == 50);
    storage.write(modelPath, modelBytes);

    // Unknown and impossible things in the scene are named and left out.
    replaceIn(folder / "scenes/main.vxscene", "\"SunLight\"", "\"FutureLight\"");
    replaceIn(folder / "scenes/main.vxscene", "\"fovY\": ", "\"fovY\": \"wide\", \"was\": ");
    damaged = app::Session::open(folder);
    CHECK_MSG(damaged->warnings().size() == 2, "{} warnings", damaged->warnings().size());
    CHECK(damaged->world().registry().view<const PersistentId>().size() == 4);
    CHECK(damaged->world().registry().view<const Camera>().size() == 1);
}

VX_TEST("project.parents_may_come_after_children") {
    const TempDir dir;
    World world;
    const Uuid a = addEntity(world, "a"), b = addEntity(world, "b", {Hierarchy{a, 0}}), c = addEntity(world, "c", {Hierarchy{b, 0}});
    io::SavedModels saved;
    io::Storage storage;
    io::saveProject(dir.path(), world, "p", saved, storage);
    const fs::path scene = dir.path() / "scenes/main.vxscene";
    const auto entity = [](Uuid id, const char* name, Uuid parent) {
        return std::format(R"({{"id": "{}", "components": {{"Name": {{"value": "{}"}}, "Hierarchy": {{"parent": "{}", "order": 0}}}}}})", toString(id), name,
                           toString(parent));
    };
    writeText(scene, std::format(R"({{"version": 1, "entities": [{}, {}, {}]}})", entity(c, "c", b), entity(b, "b", a), entity(a, "a", {})));
    io::LoadedProject reversed = io::loadProject(dir.path());
    CHECK(reversed.warnings.empty() && capture(*reversed.world).entities.size() == 3);
    CHECK(reversed.world->registry().get<Hierarchy>(reversed.world->find(c)).parent == b);

    writeText(scene, std::format(R"({{"version": 1, "entities": [{}, {}, {}]}})", entity(c, "c", b), entity(b, "b", a), entity(a, "a", c)));
    io::LoadedProject cycle = io::loadProject(dir.path());
    CHECK(cycle.warnings.size() == 1 && capture(*cycle.world).entities.size() == 3);
}

VX_TEST("project.newer_and_foreign_folders_are_refused") {
    const TempDir dir;
    io::Storage storage;
    const auto session = app::Session::create(dir.path(), "p", 0.5f, storage);
    CHECK(openError(session->folder()).empty());
    CHECK(openError(dir.path()).find("not a project") != std::string::npos);
    CHECK(openError(dir.path() / "nothing").find("not a project") != std::string::npos);
    replaceIn(session->folder() / "project.vxproj", "\"version\": 1", "\"version\": 999");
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
    const Uuid model = generateUuid();
    VoxelModel voxels = makeVoxelModel({16, 16, 16});
    voxels.cells[5] = 3;
    rebuildDerived(voxels);
    edit(*session, CreateModel{model, "new", encodeModel(voxels)});
    CHECK(session->autosaveIfDue(now, storage) && fs::exists(copy));
    CHECK(session->hasUnsavedChanges()); // the project itself is as before
    CHECK(!Session::open(folder)->world().assets().models.get(model));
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
    CHECK(!Session::open(folder)->world().assets().models.get(model)); // still untouched
    session->save(storage);
    CHECK(!fs::exists(copy) && !Session::newerRecovery(folder) && capture(Session::open(folder)->world()) == unsaved);

    edit(*session, SetVoxelSize{0.9f}); // leaving without saving
    session->autosave(storage);
    session->discardRecovery();
    CHECK(!fs::exists(copy) && !Session::newerRecovery(folder));
    CHECK(session->autosaveIfDue(later(std::chrono::hours(1)), storage)); // but the project stayed open after all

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
