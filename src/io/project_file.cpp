#include "io/project_file.h"

#include "core/systems.h"
#include "core/volume_codec.h"
#include "core/voxel_ops.h"
#include "io/image_io.h"
#include "io/project_reader.h"

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>

namespace vx::io {
namespace {

namespace fs = std::filesystem;

constexpr const char* kSceneFile = "scenes/main.vxscene";
constexpr const char* kLooseFile = "scenes/main.vxm";
constexpr const char* kGroupsFolder = "groups";
constexpr const char* kTemporarySuffix = ".new";

std::string groupFile(Uuid id, const char* extension) {
    return std::format("{}/{}{}", kGroupsFolder, toString(id), extension);
}

// ---- writing ------------------------------------------------------------------------------------

std::vector<Uuid> imagesInUse(const World& world) { // in order, so that the file only changes when they do
    std::vector<Uuid> images;
    world.assets().images.forEach([&](AssetHandle<ImageAsset>, const AssetInfo& info, const ImageAsset&) {
        if (isImageUsed(world, info.id)) images.push_back(info.id);
    });
    std::sort(images.begin(), images.end());
    return images;
}

Json projectJson(const World& world, const std::string& name, const std::vector<Uuid>& definitions) {
    Json groups = Json::array();
    for (const Uuid id : definitions) groups.push_back({{"id", toString(id)}, {"name", world.assets().groups.info(id)->name}});
    std::vector<std::pair<std::string, Uuid>> scripts;
    world.assets().scripts.forEach([&](AssetHandle<ScriptFile>, const AssetInfo& info, const ScriptFile&) { scripts.emplace_back(info.name, info.id); });
    std::sort(scripts.begin(), scripts.end());
    Json scriptList = Json::array();
    for (const auto& [path, id] : scripts) scriptList.push_back({{"id", toString(id)}, {"path", path}});
    Json images = Json::array();
    for (const Uuid id : imagesInUse(world)) images.push_back({{"id", toString(id)}, {"name", world.assets().images.info(id)->name}});
    return {{"version", kProjectFormatVersion}, {"scriptApi", kScriptApiVersion}, {"name", name}, {"voxelSize", world.voxelSize()}, {"gravity", world.gravity()},
            {"groups", groups}, {"images", images}, {"scripts", scriptList}, {"scenes", Json::array({kSceneFile})}};
}

constexpr const char* kActionTypes[] = {"button", "directions"}; // as ActionType

Json inputJson(const InputMap& map) {
    Json actions = Json::array();
    for (const InputAction& action : map) {
        Json keys = Json::array();
        for (const Key key : action.keys) keys.push_back(keyName(key));
        Json entry{{"name", action.name}, {"type", kActionTypes[std::size_t(action.type)]}, {"keys", std::move(keys)}};
        if (action.type == ActionType::TwoDirections) entry["mouse"] = action.usesMouse;
        actions.push_back(std::move(entry));
    }
    return {{"version", kProjectFormatVersion}, {"actions", std::move(actions)}};
}

Json materialsJson(const World& world) {
    Json materials = Json::array();
    for (uint32_t number = 1; number <= 0xFFFF; ++number) {
        const AssetInfo* info = world.assets().materials.info(world.materialId(MaterialNumber(number)));
        if (!info) continue;
        Json entry{{"number", number}, {"id", toString(info->id)}, {"name", info->name}};
        entry.update(writeFields(*world.material(info->number)));
        materials.push_back(std::move(entry));
    }
    return {{"version", kProjectFormatVersion}, {"materials", materials}};
}

Json componentsJson(const std::vector<AnyComponent>& list) {
    Json components = Json::object();
    for (const AnyComponent& component : list)
        std::visit([&](const auto& value) { components[std::string(componentName(component.index()))] = writeFields(value); }, component);
    return components;
}
Json entityJson(const EntityRecord& record) {
    return {{"id", toString(record.id)}, {"components", componentsJson(record.components)}};
}

Json sceneJson(const World& world) {
    Json entities = Json::array();
    const Entity loose = world.find(kLooseVoxels);
    entities.push_back(entityJson({kLooseVoxels, snapshot(world.registry(), loose)})); // whether they are hidden
    for (const EntityRecord& record : recordsOf(world, {})) entities.push_back(entityJson(record));
    return {{"version", kProjectFormatVersion}, {"entities", std::move(entities)}};
}

Json groupJson(const World& world, Uuid id) {
    const GroupDefinition& group = *world.assets().groups.get(id);
    Json children = Json::array();
    for (const EntityRecord& record : group.children) children.push_back(entityJson(record));
    return {{"version", kProjectFormatVersion}, {"name", world.assets().groups.info(id)->name},
            {"savedAsBlueprint", group.savedAsBlueprint}, {"imageOffset", {group.imageOffset.x, group.imageOffset.y, group.imageOffset.z}}, {"components", componentsJson(group.components)}, {"children", std::move(children)}};
}

// ---- reading ------------------------------------------------------------------------------------

class Loader : ProjectReader {
public:
    using ProjectReader::ProjectReader;

    void run(const Json& project) {
        const Reading reading(*this, kProjectFileName);
        readSettings(project);
        readImages(project);
        readMaterials(true);
        readScripts(project);
        readInput();

        const Json* groups = arrayIn(project, "groups");
        if (!groups) throwDamaged(folder_ / kProjectFileName);
        for (const Json& entry : *groups) {
            if (const std::optional<Uuid> id = idIn(entry)) names_[*id] = nameIn(entry, "Group");
            else lost("A group without a valid id was skipped.");
        }
        std::vector<Uuid> listed;
        for (const auto& [id, name] : names_) listed.push_back(id);
        for (const Uuid id : listed) createGroup(id);

        readScene(scenePath(project));
        removeUnusedImages();
        readUnlistedGroups();
        keepLostGroups();
    }

private:
    void readImages(const Json& project) {
        const Json* images = arrayIn(project, "images"); // there are none in version 3
        if (!images) return;
        for (const Json& entry : *images) {
            const std::optional<Uuid> id = idIn(entry);
            if (id) readImage(*id, nameIn(entry, "Image"));
            else lost("An image without a valid id was skipped.");
        }
    }
    // Only images that something uses are in the list. If nothing does, a material is gone, and may come back.
    void removeUnusedImages() {
        std::vector<std::pair<Uuid, std::string>> all;
        world_.assets().images.forEach([&](AssetHandle<ImageAsset>, const AssetInfo& info, const ImageAsset&) { all.emplace_back(info.id, info.name); });
        for (const auto& [id, name] : all) {
            if (!apply(DestroyImage{id})) continue; // refused if something uses it
            warn(std::format("Nothing uses the image \"{}\" any more. Its file stays where it is: {}.", name, imageFile(id, "")));
            for (const char* extension : {".png", ".jpg", ".hdr"}) out_.saved.states.erase(imageFile(id, extension));
        }
    }
    void readScripts(const Json& project) {
        const Json* scripts = arrayIn(project, "scripts"); // there are none in version 3
        if (!scripts) return;
        for (const Json& entry : *scripts) {
            const std::optional<Uuid> id = idIn(entry);
            const std::string path = pathIn(entry, "path");
            if (!id || path.empty() || !apply(CreateScript{*id, path})) lost("A damaged entry in the list of scripts was skipped.");
        }
    }
    void readInput() {
        std::error_code ignored;
        if (!fs::exists(folder_ / kInputFile, ignored)) return; // the default actions, as in projects of version 3
        const Reading reading(*this, kInputFile);
        InputMap map;
        std::string error;
        try {
            const Json root = readJson(folder_ / kInputFile);
            const Json* actions = arrayIn(root, "actions");
            if (!actions) throwDamaged(folder_ / kInputFile);
            for (const Json& entry : *actions) {
                InputAction action{nameIn(entry, ""), {}, {}};
                const auto type = entry.find("type"), mouse = entry.find("mouse");
                if (type == entry.end() || (*type != kActionTypes[0] && *type != kActionTypes[1])) throw std::runtime_error("an action has no type");
                action.type = *type == kActionTypes[0] ? ActionType::Button : ActionType::TwoDirections;
                action.usesMouse = mouse != entry.end() && mouse->is_boolean() && mouse->get<bool>();
                if (const Json* keys = arrayIn(entry, "keys"))
                    for (const Json& key : *keys) {
                        const std::optional<Key> known = key.is_string() ? keyNamed(key.get_ref<const std::string&>()) : std::nullopt;
                        if (known) action.keys.push_back(*known);
                        else if (action.type == ActionType::TwoDirections) action.keys.push_back(Key::None); // the others keep their places
                        if (!known && key != "") lost(std::format("The action \"{}\" has a key that does not exist.", action.name));
                    }
                map.push_back(std::move(action));
            }
            if (apply(SetInputMap{std::move(map)}, &error)) return;
        } catch (const std::exception& failure) {
            error = failure.what();
        }
        lost(std::format("The keys for playing are damaged ({}); using the default ones.", error));
    }
    // The list of scripts was damaged. An object keeps its script; the user can say which file it is.
    void addUnknownScripts(const std::vector<AnyComponent>& components, const std::string& owner) {
        const Scripts* scripts = componentOf<Scripts>(components);
        if (!scripts) return;
        for (const ScriptUse& use : scripts->list) {
            if (world_.assets().scripts.find(use.script).isValid()) continue;
            apply(CreateScript{use.script, std::format("unknown {}.lua", toString(use.script).substr(0, 8))});
            warn(std::format("It is not known which file the script {} of \"{}\" is.", toString(use.script), owner));
        }
    }

    // Every group is in the list. If one is not, something changed the project's files, for example the merge of two
    // versions, or damage hides it from us.
    void readUnlistedGroups() {
        std::error_code error;
        std::vector<Uuid> found;
        for (const fs::directory_entry& entry : fs::directory_iterator(folder_ / kGroupsFolder, error))
            if (const auto id = parseUuid(entry.path().stem().string()); id && entry.path().extension() == ".json") found.push_back(*id);
        std::sort(found.begin(), found.end());
        for (const Uuid id : found) {
            if (world_.assets().groups.find(id).isValid()) continue;
            try {
                readJson(folder_ / groupFile(id, ".json"));
            } catch (const std::runtime_error& failure) { // nothing names it, and it says nothing
                out_.saved.keepUnused = true;
                warn(std::format("There is a group that the project does not know, and it cannot be read. If you do not need its file, delete it. {}.", failure.what()));
                continue;
            }
            unlisted_.insert(id);
            createGroup(id);
        }
    }

    // Only groups that are used are in the list. If one is not, what used it was damaged, and it would be gone with
    // the next save. As a blueprint it stays, and the user can place it again.
    void keepLostGroups() {
        const std::vector<Uuid> used = definitionsInUse(world_);
        std::vector<Uuid> lost;
        std::set<Uuid> inside; // of other lost ones: they stay with them
        world_.assets().groups.forEach([&](AssetHandle<GroupDefinition>, const AssetInfo& info, const GroupDefinition& group) {
            if (std::binary_search(used.begin(), used.end(), info.id) && !unlisted_.contains(info.id)) return;
            lost.push_back(info.id);
            for (const EntityRecord& child : group.children)
                if (const GroupRef* ref = componentOf<GroupRef>(child)) inside.insert(ref->definition);
        });
        for (const Uuid id : lost) {
            if (inside.contains(id)) continue;
            apply(SaveBlueprint{id, true});
            const std::string& name = world_.assets().groups.info(id)->name;
            warn(unlisted_.contains(id) ? std::format("The project does not list the group \"{}\", but its files are there. It is in the Blueprints panel.", name)
                                        : std::format("Nothing uses the group \"{}\" any more, probably because of the damage. It is now in the Blueprints panel.", name));
        }
    }

    // Reads the groups inside first, whether they are in the list or not. The outer ones that are being read
    // are in open_: meeting one of them again means that it contains itself.
    void createGroup(Uuid id) {
        if (world_.assets().groups.find(id).isValid()) return;
        const std::string listedName = names_.contains(id) ? names_.at(id) : "Missing group";
        const std::string jsonFile = groupFile(id, ".json"), voxelFile = groupFile(id, ".vxm");
        const fs::path file = folder_ / jsonFile;
        const Reading reading(*this, jsonFile);
        for (const std::string& ours : {jsonFile, voxelFile}) out_.saved.states[ours] = kNotCurrent;
        if (!names_.contains(id)) out_.unlistedGroups.insert(id);
        Json root;
        const Json* children = nullptr;
        try {
            root = readJson(file);
            children = arrayIn(root, "children");
            if (!children) throwDamaged(file);
        } catch (const std::runtime_error& failure) {
            warn(std::format("\"{}\" cannot be shown: {}.", listedName, failure.what()));
            apply(CreateDefinition{id, listedName, nullptr, {}, true}); // a placeholder: references and files stay as they are
            for (const std::string& ours : {jsonFile, voxelFile}) keep(ours);
            return;
        }
        const std::string name = nameIn(root, "Group");
        const auto saved = root.find("savedAsBlueprint");
        CreateDefinition definition{id, name, nullptr, {}, saved != root.end() && saved->is_boolean() && saved->get<bool>()};
        if (const Json* offset = arrayIn(root, "imageOffset"); offset && offset->size() == 3)
            for (int i = 0; i < 3; ++i)
                if (const Json& value = (*offset)[std::size_t(i)]; value.is_number_integer() && std::abs(value.get<double>()) < 1e6) definition.imageOffset[i] = value.get<int>();

        if (const auto own = root.find("components"); own != root.end() && own->is_object()) {
            definition.components = readComponents(*own, [](const std::string&, const Json&) { return false; });
            definition.components.erase(definition.components.begin()); // a Name, which entities always have
            addUnknownScripts(definition.components, name);
        }
        const std::vector<AnyComponent> components = definition.components;

        std::string error;
        if (std::optional<VoxelVolume> volume = readVolume(voxelFile, name, error)) {
            definition.voxels = encodeVolume(*volume);
        } else {
            warn(std::format("\"{}\" cannot be shown. File: {} ({})", name, (folder_ / voxelFile).string(), error));
            for (const std::string& ours : {jsonFile, voxelFile}) keep(ours);
        }

        open_.insert(id);
        const std::vector<std::pair<Uuid, std::vector<AnyComponent>>> entities = readEntities(*children);
        open_.erase(id);
        for (const auto& [child, parts] : entities) definition.children.push_back({child, parts});
        definition.components = components;
        if (!apply(definition)) { // something is not possible. One by one, it costs only itself
            definition.children.clear();
            definition.components.clear();
            apply(definition);
            if (!definition.voxels) return; // nothing about a placeholder can be changed
            for (const AnyComponent& component : components)
                if (!apply(SetComponent{id, component, id}, &error)) lost(std::format("\"{}\": {}.", name, error));
            for (const auto& [child, parts] : entities) createEntity(id, child, parts);
        }
        if (definition.voxels) out_.saved.states[voxelFile] = world_.volume(id)->revision;
    }

    std::vector<std::pair<Uuid, std::vector<AnyComponent>>> readEntities(const Json& list) {
        std::vector<std::pair<Uuid, std::vector<AnyComponent>>> entities;
        for (const Json& json : list) {
            const std::optional<Uuid> id = idIn(json);
            const auto components = json.is_object() ? json.find("components") : json.end();
            if (!id || components == json.end() || !components->is_object()) {
                lost("A damaged entity was skipped.");
                continue;
            }
            std::vector<AnyComponent> values = readComponents(*components, [](const std::string&, const Json&) { return false; });
            addUnknownScripts(values, nameOf(values));
            bool isPossible = true;
            for (const AnyComponent& value : values) {
                const GroupRef* ref = std::get_if<GroupRef>(&value);
                if (!ref || ref->definition.isNull()) continue;
                if (open_.contains(ref->definition)) {
                    lost(std::format("\"{}\" was left out: a group cannot contain a copy of itself.", nameOf(values)));
                    isPossible = false;
                } else if (open_.size() >= kMostLevels) {
                    lost(std::format("\"{}\" was left out: groups can be at most {} deep in each other.", nameOf(values), kMostLevels));
                    isPossible = false;
                } else {
                    createGroup(ref->definition);
                }
            }
            if (isPossible) entities.emplace_back(*id, std::move(values));
        }
        return entities;
    }
    void readScene(const fs::path& file) {
        const Reading reading(*this, file.generic_string());
        const Json root = readJson(folder_ / file);
        const Json* list = arrayIn(root, "entities");
        if (!list) throwDamaged(folder_ / file);
        readLooseVoxels();
        for (const auto& [id, components] : readEntities(*list)) createEntity({}, id, components);
    }

    // nullopt: see `error`.
    std::optional<VoxelVolume> readVolume(const std::string& file, const std::string& name, std::string& error) {
        std::optional<VoxelVolume> volume;
        try {
            volume = decodeVolume(readFile(folder_ / file), error, roomForChunks());
        } catch (const std::runtime_error& failure) {
            error = failure.what();
        }
        if (!volume || !addUnknownMaterials(*volume, name, error)) return std::nullopt;
        mixed_ += countMixed(*volume);
        return volume;
    }
    // The voxels keep their numbers, so that everything looks right again as soon as materials.json does.
    bool addUnknownMaterials(const VoxelVolume& volume, const std::string& name, std::string& error) {
        for (const auto& [number, cells] : volume.usage) {
            if (!world_.materialId(number).isNull()) continue;
            const std::string placeholder = std::format("Missing material {}", number);
            if (!apply(CreateMaterial{generateUuid(), placeholder, number, {}}, &error)) return false;
            warn(std::format("\"{}\" has voxels of material number {}, which is not in {}. It is there again as \"{}\", without its colour.",
                             name, number, kMaterialsFile, placeholder));
        }
        return true;
    }

    void readLooseVoxels() {
        const Reading reading(*this, kLooseFile);
        std::string error;
        std::optional<VoxelVolume> volume = readVolume(kLooseFile, "Loose voxels", error);
        if (!volume) return lost(std::format("The loose voxels cannot be shown. File: {} ({}).", (folder_ / kLooseFile).string(), error));
        EditVolume fill;
        for (const auto& [coord, chunk] : volume->chunks) fill.chunks.push_back({coord, encodeChunk(*chunk)});
        volume.reset(); // there is not always room for all of it twice
        apply(fill);
        out_.saved.states[kLooseFile] = world_.looseVoxels().revision;
    }

    std::map<Uuid, std::string> names_; // of the groups that the project lists
    std::set<Uuid> unlisted_;           // that were found without the list
    std::set<Uuid> open_;
};

} // namespace

std::string backupFolder(int format) {
    return std::format("backup of version {}", format);
}

namespace {
// The old files would be overwritten or deleted, and older versions of the program cannot read the new ones. Returns
// the format of what is in the folder.
int keepOldProject(const fs::path& folder) {
    int format = kProjectFormatVersion;
    if (!isProjectFolder(folder)) return format;
    try {
        format = versionOf(readJson(folder / kProjectFileName));
    } catch (const std::runtime_error&) { // damaged: there is nothing to keep
    }
    const fs::path backup = folder / backupFolder(format);
    if (format >= kProjectFormatVersion || fs::exists(backup)) return format;
    const fs::path unfinished = fs::path(backup).concat(kTemporarySuffix);
    fs::remove_all(unfinished);
    fs::create_directories(unfinished);
    for (const char* part : {kProjectFileName, kMaterialsFile, "scenes", kGroupsFolder, "models"})
        if (fs::exists(folder / part)) fs::copy(folder / part, unfinished / part, fs::copy_options::recursive);
    fs::rename(unfinished, backup);
    return format;
}

std::optional<std::vector<std::byte>> contentsOf(const fs::path& file) {
    try {
        return readFile(file);
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

// The name under which a damaged file is kept. Empty: it is there already.
std::string nameForDamaged(const fs::path& folder, const std::string& file, const std::optional<std::vector<std::byte>>& contents) {
    for (int i = 1;; ++i) {
        std::string name = i == 1 ? file + ".damaged" : std::format("{}.damaged {}", file, i);
        std::error_code ignored;
        if (!fs::exists(folder / name, ignored)) return name;
        if (contents && contentsOf(folder / name) == contents) return {};
    }
}

void removeOldModels(const fs::path& folder, Storage& storage) { // they are in the backup
    std::vector<fs::path> models;
    std::error_code error;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder / "models", error))
        if (const fs::path& path = entry.path(); parseUuid(path.stem().string()) && (path.extension() == ".vxm" || path.extension() == ".json")) models.push_back(path);
    for (const fs::path& path : models) storage.remove(path);
    fs::remove(folder / "models", error); // only if nothing is left in it
}
} // namespace

void saveProject(const fs::path& folder, const World& world, const std::string& name, SavedFiles& saved, Storage& storage) {
    std::error_code error;
    const std::vector<Uuid> images = imagesInUse(world);
    std::vector<fs::path> directories{folder, folder / kGroupsFolder, folder / "scenes"};
    if (!images.empty()) directories.push_back(folder / kTexturesFolder);
    for (const fs::path& directory : directories) {
        fs::create_directories(directory, error);
        if (error) throw std::runtime_error(std::format("cannot create {}: {}", directory.string(), error.message()));
    }

    int oldFormat = 0;
    try {
        oldFormat = keepOldProject(folder);
    } catch (const fs::filesystem_error& failure) {
        throw std::runtime_error(std::format("the project was made with an older version, and its files cannot be copied to a safe place: {}", failure.what()));
    }

    std::vector<std::string> written; // final names, relative; still under their temporary names
    std::vector<std::string> copies;  // of damaged files, in the same way
    std::vector<std::pair<std::string, std::string>> moves; // damaged files that nothing replaces
    SavedFiles nowSaved{.states = {}, .damaged = {}, .keepUnused = saved.keepUnused};
    const auto write = [&](const std::string& file, uint64_t state, const auto& contents) {
        nowSaved.states[file] = state;
        const auto known = saved.states.find(file);
        if (known != saved.states.end() && known->second == state && fs::exists(folder / file, error)) return;
        written.push_back(file);
        storage.write((folder / file).concat(kTemporarySuffix), contents());
    };
    const auto writeVolume = [&](const std::string& file, const VoxelVolume& volume) {
        EncodedBytes bytes;
        write(file, volume.revision, [&] { return std::span<const std::byte>(*(bytes = encodeVolume(volume))); });
    };
    const auto writeText = [&](const std::string& file, const Json& json) {
        const std::string text = json.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
        write(file, std::hash<std::string>{}(text), [&] { return bytesOf(text); });
    };
    const std::vector<Uuid> definitions = definitionsInUse(world);
    try {
        for (const Uuid id : definitions) {
            const std::string json = groupFile(id, ".json"), voxels = groupFile(id, ".vxm");
            if (world.assets().groups.info(id)->missing) { // whatever is on disk stays there
                for (const std::string& file : {json, voxels})
                    if (saved.states.contains(file)) nowSaved.states[file] = kNotCurrent;
                continue;
            }
            writeVolume(voxels, *world.volume(id));
            writeText(json, groupJson(world, id));
        }
        for (const Uuid id : images)
            if (const auto& bytes = world.assets().images.get(id)->file) // otherwise whatever is on disk stays there
                write(imageFile(id, imageExtension(*bytes)), kNeverChanges, [&] { return std::span<const std::byte>(*bytes); });
        writeText(kMaterialsFile, materialsJson(world));
        writeText(kInputFile, inputJson(world.input()));
        writeVolume(kLooseFile, world.looseVoxels());
        writeText(kSceneFile, sceneJson(world));
        written.push_back(kProjectFileName); // always written, and last: it makes the rest count
        const std::string project = projectJson(world, name, definitions).dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
        storage.write((folder / kProjectFileName).concat(kTemporarySuffix), bytesOf(project));

        for (const std::string& file : saved.damaged) {
            const bool isReplaced = std::find(written.begin(), written.end(), file) != written.end();
            const bool isDeleted = saved.states.contains(file) && !nowSaved.states.contains(file); // with the placeholder for it
            if (!isReplaced && !isDeleted) {
                nowSaved.damaged.insert(file);
                continue;
            }
            const std::optional<std::vector<std::byte>> contents = contentsOf(folder / file);
            const std::string kept = fs::exists(folder / file, error) ? nameForDamaged(folder, file, contents) : "";
            if (kept.empty()) continue;
            if (contents && isReplaced) { // there is always a file with the right name, even after a crash
                copies.push_back(kept);
                storage.write((folder / kept).concat(kTemporarySuffix), *contents);
            } else moves.emplace_back(file, kept);
        }
    } catch (...) {
        for (const auto* list : {&written, &copies})
            for (const std::string& file : *list) fs::remove((folder / file).concat(kTemporarySuffix), error);
        throw;
    }
    std::vector<std::string> unused; // groups and images that no longer belong to the project
    for (auto& [file, state] : saved.states) {
        if (!nowSaved.states.contains(file)) unused.push_back(file);
        state = kNotCurrent; // if a rename fails half-way, the next save writes everything
    }
    for (const std::string& file : copies) storage.rename((folder / file).concat(kTemporarySuffix), folder / file);
    for (const auto& [from, to] : moves) storage.rename(folder / from, folder / to);
    saved.damaged = nowSaved.damaged;
    for (const std::string& file : written) storage.rename((folder / file).concat(kTemporarySuffix), folder / file);
    saved = std::move(nowSaved);
    if (!saved.keepUnused)
        for (const std::string& file : unused) storage.remove(folder / file);
    if (oldFormat < 3) removeOldModels(folder, storage);
}

namespace {
bool isPlaceholder(const World& world, const std::string& groupFile) {
    const std::optional<Uuid> id = parseUuid(fs::path(groupFile).stem().string());
    const AssetInfo* info = id ? world.assets().groups.info(*id) : nullptr;
    return info && info->missing;
}
void markNotCurrent(SavedFiles& saved) { // another version of the project will be saved over them
    for (auto& [file, state] : saved.states) state = kNotCurrent;
}
SavedFiles nothingReadable() { // so much is damaged that the project cannot be opened
    return {.states = {}, .damaged = {kProjectFileName, kMaterialsFile, kInputFile, kSceneFile, kLooseFile}, .keepUnused = true};
}
} // namespace

LoadedProject loadProject(const fs::path& folder, std::size_t mostMixed) {
    LoadedProject project;
    project.world = std::make_unique<World>();
    const Json root = readJson(folder / kProjectFileName);
    project.format = versionOf(root);
    if (const auto api = root.find("scriptApi"); api != root.end() && api->is_number_integer()) project.scriptApi = api->get<int>();
    if (project.format < 3) readOldProject(folder, root, project);
    else Loader(folder, project, mostMixed).run(root);
    updateDerived(*project.world);

    std::string kept; // those of placeholders are not touched at all
    std::error_code error;
    for (const std::string& file : project.saved.damaged)
        if (fs::exists(folder / file, error) && !(file.starts_with(kGroupsFolder) && isPlaceholder(*project.world, file))) kept += (kept.empty() ? "" : ", ") + file;
    if (!kept.empty()) project.warnings.push_back(std::format("When you save, these files are also kept as they are now, with \".damaged\" added to their names: {}.", kept));
    return project;
}

void continueCopyIn(const fs::path& folder, LoadedProject& copy) {
    LoadedProject there;
    try {
        there = loadProject(folder);
    } catch (const std::runtime_error&) {
        copy.saved = nothingReadable();
        return;
    }
    markNotCurrent(there.saved);
    for (const Uuid id : there.unlistedGroups) {
        const AssetInfo& info = *there.world->assets().groups.info(id);
        if (info.missing || copy.world->assets().groups.find(id).isValid()) continue;
        for (const char* extension : {".json", ".vxm"}) there.saved.states.erase(groupFile(id, extension));
        copy.warnings.push_back(std::format("The folder of the project has a group \"{}\" that neither the project nor its automatic copy lists. Its files stay there: {}. "
                                            "When you have saved and open the project again, the group is in the Blueprints panel.",
                                            info.name, groupFile(id, "")));
    }
    copy.saved = std::move(there.saved);
}

SavedFiles savedFilesIn(const fs::path& folder) {
    SavedFiles saved;
    try {
        saved = loadProject(folder).saved;
        markNotCurrent(saved);
    } catch (const std::runtime_error&) {
        saved = nothingReadable();
    }
    return saved;
}

bool isProjectFolder(const fs::path& folder) {
    std::error_code error;
    return fs::is_regular_file(folder / kProjectFileName, error);
}

} // namespace vx::io
