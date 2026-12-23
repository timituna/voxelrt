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
constexpr const char* kTexturesFolder = "textures";
constexpr const char* kTemporarySuffix = ".new";

std::string groupFile(Uuid id, const char* extension) {
    return std::format("{}/{}{}", kGroupsFolder, toString(id), extension);
}
std::string imageFile(Uuid id, const char* extension) {
    return std::format("{}/{}{}", kTexturesFolder, toString(id), extension);
}
constexpr uint64_t kNeverChanges = 1; // for SavedFiles: an image with other contents has another id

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
        readSettings(project);
        readImages(project);
        readMaterials(true);
        removeUnusedImages();
        readScripts(project);
        readInput();

        const Json* groups = arrayIn(project, "groups");
        if (!groups) throwDamaged(folder_ / kProjectFileName);
        for (const Json& entry : *groups) {
            if (const std::optional<Uuid> id = idIn(entry)) names_[*id] = nameIn(entry, "Group");
            else warn("A group without a valid id was skipped.");
        }
        std::vector<Uuid> listed;
        for (const auto& [id, name] : names_) listed.push_back(id);
        for (const Uuid id : listed) createGroup(id);

        const fs::path scene = scenePath(project);
        const Json root = readJson(folder_ / scene);
        const Json* list = arrayIn(root, "entities");
        if (!list) throwDamaged(folder_ / scene);
        readLooseVoxels();
        createEntities({}, *list);
        if (!out_.warnings.empty()) readUnlistedGroups();
        keepLostGroups();
        out_.saved.keepUnused = !out_.warnings.empty();
    }

private:
    void readImages(const Json& project) {
        const Json* images = arrayIn(project, "images"); // there are none in version 3
        if (!images) return;
        for (const Json& entry : *images) {
            const std::optional<Uuid> id = idIn(entry);
            if (!id) {
                warn("An image without a valid id was skipped.");
                continue;
            }
            CreateImage command{*id, nameIn(entry, "Image"), {}};
            std::string file = imageFile(*id, ".png"), error;
            if (std::error_code ignored; !fs::exists(folder_ / file, ignored)) file = imageFile(*id, ".jpg");
            try {
                command.image = imageFrom(readFile(folder_ / file));
                out_.saved.states[file] = kNeverChanges;
            } catch (const std::runtime_error& failure) { // a placeholder: references and files stay as they are
                warn(std::format("The image \"{}\" is missing or damaged, and materials that have it are plain. {}: {}.", command.name, file, failure.what()));
            }
            if (!apply(command, &error)) warn(std::format("The image \"{}\" was left out: {}.", command.name, error));
        }
    }
    void removeUnusedImages() {
        std::vector<Uuid> all;
        world_.assets().images.forEach([&](AssetHandle<ImageAsset>, const AssetInfo& info, const ImageAsset&) { all.push_back(info.id); });
        for (const Uuid id : all) apply(DestroyImage{id}); // refused if a material has it
    }
    void readScripts(const Json& project) {
        const Json* scripts = arrayIn(project, "scripts"); // there are none in version 3
        if (!scripts) return;
        for (const Json& entry : *scripts) {
            const std::optional<Uuid> id = idIn(entry);
            const std::string path = pathIn(entry, "path");
            if (!id || path.empty() || !apply(CreateScript{*id, path})) warn("A damaged entry in the list of scripts was skipped.");
        }
    }
    void readInput() {
        std::error_code ignored;
        if (!fs::exists(folder_ / kInputFile, ignored)) return; // the default actions, as in projects of version 3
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
                        if (!known && key != "") warn(std::format("The action \"{}\" has a key that does not exist.", action.name));
                    }
                map.push_back(std::move(action));
            }
            if (apply(SetInputMap{std::move(map)}, &error)) return;
        } catch (const std::exception& failure) {
            error = failure.what();
        }
        warn(std::format("The keys for playing are damaged ({}); using the default ones.", error));
    }
    // The list of scripts was damaged. An object keeps its script; the user can say which file it is.
    void addUnknownScripts(const std::vector<AnyComponent>& components) {
        const Scripts* scripts = componentOf<Scripts>(components);
        if (!scripts) return;
        for (const ScriptUse& use : scripts->list) {
            if (world_.assets().scripts.find(use.script).isValid()) continue;
            apply(CreateScript{use.script, std::format("unknown {}.lua", toString(use.script).substr(0, 8))});
            warn(std::format("It is not known which file the script {} of \"{}\" is.", toString(use.script), nameOf(components)));
        }
    }

    // The damage may have hidden some groups from us.
    void readUnlistedGroups() {
        std::error_code error;
        std::vector<Uuid> found;
        for (const fs::directory_entry& entry : fs::directory_iterator(folder_ / kGroupsFolder, error))
            if (const auto id = parseUuid(entry.path().stem().string()); id && entry.path().extension() == ".json") found.push_back(*id);
        std::sort(found.begin(), found.end());
        for (const Uuid id : found) {
            try {
                readJson(folder_ / groupFile(id, ".json"));
            } catch (const std::runtime_error&) {
                continue; // nothing names it, and it says nothing
            }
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
            if (std::binary_search(used.begin(), used.end(), info.id)) return;
            lost.push_back(info.id);
            for (const EntityRecord& child : group.children)
                if (const GroupRef* ref = componentOf<GroupRef>(child)) inside.insert(ref->definition);
        });
        for (const Uuid id : lost) {
            if (inside.contains(id)) continue;
            apply(SaveBlueprint{id, true});
            warn(std::format("Nothing uses the group \"{}\" any more, probably because of the damage. It is now in the Blueprints panel.",
                             world_.assets().groups.info(id)->name));
        }
    }

    // Reads the groups inside first, whether they are in the list or not. The outer ones that are being read
    // are in open_: meeting one of them again means that it contains itself.
    void createGroup(Uuid id) {
        if (world_.assets().groups.find(id).isValid()) return;
        const std::string listedName = names_.contains(id) ? names_.at(id) : "Missing group";
        const fs::path file = folder_ / groupFile(id, ".json");
        Json root;
        const Json* children = nullptr;
        try {
            root = readJson(file);
            children = arrayIn(root, "children");
            if (!children) throwDamaged(file);
        } catch (const std::runtime_error& failure) {
            warn(std::format("\"{}\" cannot be shown: {}.", listedName, failure.what()));
            apply(CreateDefinition{id, listedName, nullptr, {}, true}); // a placeholder: references and files stay as they are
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
            addUnknownScripts(definition.components);
        }
        const std::vector<AnyComponent> components = std::exchange(definition.components, {}); // one by one, so that a bad one costs only itself

        const fs::path voxels = folder_ / groupFile(id, ".vxm");
        std::string error;
        bool isChanged = false;
        if (std::optional<VoxelVolume> volume = readVolume(voxels, name, isChanged, error)) definition.voxels = encodeVolume(*volume);
        else warn(std::format("\"{}\" cannot be shown. File: {} ({})", name, voxels.string(), error));

        open_.insert(id);
        std::vector<std::pair<Uuid, std::vector<AnyComponent>>> entities = readEntities(*children);
        open_.erase(id);
        if (!definition.voxels) { // nothing about it can be changed, so the children have to be there from the start
            for (auto& [child, parts] : entities) definition.children.push_back({child, std::move(parts)});
            definition.components = components;
            if (!apply(definition, &error)) {
                definition.children.clear();
                definition.components.clear();
                apply(definition);
            }
            return;
        }
        apply(definition);
        for (const AnyComponent& component : components)
            if (!apply(SetComponent{id, component, id}, &error)) warn(std::format("\"{}\": {}.", name, error));
        for (const auto& [child, parts] : entities) createEntity(id, child, parts);
        if (!isChanged) out_.saved.states[groupFile(id, ".vxm")] = world_.volume(id)->revision;
    }

    std::vector<std::pair<Uuid, std::vector<AnyComponent>>> readEntities(const Json& list) {
        std::vector<std::pair<Uuid, std::vector<AnyComponent>>> entities;
        for (const Json& json : list) {
            const std::optional<Uuid> id = idIn(json);
            const auto components = json.is_object() ? json.find("components") : json.end();
            if (!id || components == json.end() || !components->is_object()) {
                warn("A damaged entity was skipped.");
                continue;
            }
            std::vector<AnyComponent> values = readComponents(*components, [](const std::string&, const Json&) { return false; });
            addUnknownScripts(values);
            bool isPossible = true;
            for (const AnyComponent& value : values) {
                const GroupRef* ref = std::get_if<GroupRef>(&value);
                if (!ref || ref->definition.isNull()) continue;
                if (open_.contains(ref->definition)) {
                    warn(std::format("\"{}\" was left out: a group cannot contain a copy of itself.", nameOf(values)));
                    isPossible = false;
                } else {
                    createGroup(ref->definition);
                }
            }
            if (isPossible) entities.emplace_back(*id, std::move(values));
        }
        return entities;
    }
    void createEntities(Uuid owner, const Json& list) {
        for (const auto& [id, components] : readEntities(list)) createEntity(owner, id, components);
    }

    // nullopt: see `error`. `isChanged`: it is not what the file says.
    std::optional<VoxelVolume> readVolume(const fs::path& file, const std::string& name, bool& isChanged, std::string& error) {
        std::optional<VoxelVolume> volume;
        try {
            volume = decodeVolume(readFile(file), error, roomForChunks());
        } catch (const std::runtime_error& failure) {
            error = failure.what();
        }
        if (!volume) return std::nullopt;
        mixed_ += countMixed(*volume);
        std::vector<MaterialNumber> numbers(0x10000);
        for (const auto& [number, cells] : volume->usage) {
            const bool isKnown = !world_.materialId(number).isNull();
            numbers[number] = isKnown ? number : kDefaultNumber;
            isChanged |= !isKnown;
        }
        if (isChanged) {
            volume = renumbered(*volume, numbers);
            warn(std::format("\"{}\" uses unknown materials; they are shown as Default.", name));
        }
        return volume;
    }

    void readLooseVoxels() {
        const fs::path file = folder_ / kLooseFile;
        std::string error;
        bool isChanged = false;
        std::optional<VoxelVolume> volume = readVolume(file, "Loose voxels", isChanged, error);
        if (!volume) {
            std::error_code ignored;
            warn(std::format("The loose voxels cannot be shown. File: {} ({}).{}", file.string(), error,
                             fs::exists(file, ignored) ? " When you save, that file is kept with \".damaged\" added to its name." : ""));
            return;
        }
        EditVolume fill;
        for (const auto& [coord, chunk] : volume->chunks) fill.chunks.push_back({coord, encodeChunk(*chunk)});
        volume.reset(); // there is not always room for all of it twice
        apply(fill);
        if (!isChanged) out_.saved.states[kLooseFile] = world_.looseVoxels().revision;
    }

    std::map<Uuid, std::string> names_; // of the groups that the project lists
    std::set<Uuid> open_;
};

} // namespace

std::string backupFolder(int format) {
    return std::format("backup of version {}", format);
}

namespace {
// The old files would be overwritten or deleted, and older versions of the program cannot read the new ones.
void keepOldProject(const fs::path& folder) {
    if (!isProjectFolder(folder)) return;
    int format = kProjectFormatVersion;
    try {
        format = versionOf(readJson(folder / kProjectFileName));
    } catch (const std::runtime_error&) { // damaged: there is nothing to keep
    }
    const fs::path backup = folder / backupFolder(format);
    if (format >= kProjectFormatVersion || fs::exists(backup)) return;
    const fs::path unfinished = fs::path(backup).concat(kTemporarySuffix);
    fs::remove_all(unfinished);
    fs::create_directories(unfinished);
    for (const char* part : {kProjectFileName, kMaterialsFile, "scenes", kGroupsFolder, "models"})
        if (fs::exists(folder / part)) fs::copy(folder / part, unfinished / part, fs::copy_options::recursive);
    fs::rename(unfinished, backup);
}

// There are voxels in this file that we could not show. (Those of older versions are in the backup.)
bool isUnreadable(const fs::path& file) {
    std::error_code ignored;
    if (!fs::exists(file, ignored)) return false;
    try {
        const std::vector<std::byte> bytes = readFile(file);
        const uint32_t format = volumeFormatOf(bytes);
        std::string error;
        return format == 0 || (format >= kVolumeFormatVersion && !decodeVolume(bytes, error));
    } catch (const std::runtime_error&) {
        return true;
    }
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

    try {
        keepOldProject(folder);
    } catch (const fs::filesystem_error& failure) {
        throw std::runtime_error(std::format("the project was made with an older version, and its files cannot be copied to a safe place: {}", failure.what()));
    }

    std::vector<std::string> written; // final names, relative; still under their temporary names
    SavedFiles nowSaved{.states = {}, .keepUnused = saved.keepUnused};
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
            if (world.assets().groups.info(id)->missing) continue; // whatever is on disk stays there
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
    } catch (...) {
        for (const std::string& file : written) fs::remove((folder / file).concat(kTemporarySuffix), error);
        throw;
    }
    const bool keepDamaged = !saved.states.contains(kLooseFile) && isUnreadable(folder / kLooseFile);
    saved.states.clear(); // if a rename fails half-way, the next save writes everything
    if (keepDamaged) storage.rename(folder / kLooseFile, (folder / kLooseFile).concat(".damaged"));
    for (const std::string& file : written) storage.rename((folder / file).concat(kTemporarySuffix), folder / file);
    saved = std::move(nowSaved);

    // Groups and images that no longer belong to the project, and what older versions wrote. Files with other names are
    // not ours.
    std::vector<fs::path> leftovers;
    const auto addLeftovers = [&](const char* directory, std::initializer_list<const char*> extensions, const std::vector<Uuid>& used) {
        for (const fs::directory_entry& entry : fs::directory_iterator(folder / directory, error)) {
            const fs::path& path = entry.path();
            const std::optional<Uuid> id = parseUuid(path.stem().string());
            const bool isOurs = id && std::find(extensions.begin(), extensions.end(), path.extension()) != extensions.end();
            if (isOurs && std::find(used.begin(), used.end(), *id) == used.end()) leftovers.push_back(path);
        }
    };
    if (!saved.keepUnused) {
        addLeftovers(kGroupsFolder, {".vxm", ".json"}, definitions);
        addLeftovers(kTexturesFolder, {".png", ".jpg"}, images);
    }
    addLeftovers("models", {".vxm", ".json"}, {});
    for (const fs::path& path : leftovers) storage.remove(path);
    fs::remove(folder / "models", error); // only if nothing is left in it
}

LoadedProject loadProject(const fs::path& folder) {
    LoadedProject project;
    project.world = std::make_unique<World>();
    const Json root = readJson(folder / kProjectFileName);
    project.format = versionOf(root);
    if (const auto api = root.find("scriptApi"); api != root.end() && api->is_number_integer()) project.scriptApi = api->get<int>();
    if (project.format < 3) readOldProject(folder, root, project);
    else Loader(folder, project).run(root);
    updateDerived(*project.world);
    return project;
}

bool isProjectFolder(const fs::path& folder) {
    std::error_code error;
    return fs::is_regular_file(folder / kProjectFileName, error);
}

} // namespace vx::io
