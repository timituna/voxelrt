#include "io/project_file.h"

#include "core/reflect.h"
#include "core/systems.h"
#include "io/json_visit.h"

#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace vx::io {
namespace {

namespace fs = std::filesystem;

constexpr const char* kMaterialsFile = "materials.json";
constexpr const char* kSceneFile = "scenes/main.vxscene";
constexpr const char* kTemporarySuffix = ".new";

fs::path modelFile(Uuid id) {
    return fs::path("models") / (toString(id) + ".vxm");
}

// ---- writing ------------------------------------------------------------------------------------

Json projectJson(const World& world, const std::string& name) {
    Json models = Json::array();
    world.assets().models.forEach([&](AssetHandle<VoxelModel>, const AssetInfo& info, const VoxelModel&) {
        models.push_back({{"id", toString(info.id)}, {"name", info.name}});
    });
    return {{"version", kProjectFormatVersion}, {"name", name}, {"voxelSize", world.voxelSize()},
            {"models", models}, {"scenes", Json::array({kSceneFile})}};
}

Json materialsJson(const World& world) {
    Json materials = Json::array();
    world.assets().materials.forEach([&](AssetHandle<MaterialAsset>, const AssetInfo& info, const MaterialAsset& material) {
        Json entry{{"id", toString(info.id)}, {"name", info.name}};
        entry.update(writeFields(material));
        materials.push_back(std::move(entry));
    });
    return {{"version", kProjectFormatVersion}, {"materials", materials}};
}

Json sceneJson(const World& world) {
    const entt::registry& registry = world.registry();
    Json entities = Json::array();
    for (const Entity entity : sceneOrder(registry)) { // parents before children
        Json components = Json::object();
        for (const AnyComponent& component : snapshot(registry, entity)) {
            std::visit([&](const auto& value) { components[std::string(componentName(component.index()))] = writeFields(value); }, component);
        }
        entities.push_back({{"id", toString(idOf(registry, entity))}, {"components", std::move(components)}});
    }
    return {{"version", kProjectFormatVersion}, {"entities", std::move(entities)}};
}

// ---- reading ------------------------------------------------------------------------------------

Json readJson(const fs::path& file) {
    const std::vector<std::byte> bytes = readFile(file);
    const auto* text = reinterpret_cast<const char*>(bytes.data());
    Json root;
    try {
        root = Json::parse(text, text + bytes.size());
    } catch (const Json::exception&) {
        throw std::runtime_error(std::format("{} is damaged", file.string()));
    }
    const auto version = root.is_object() ? root.find("version") : root.end();
    if (!root.is_object() || version == root.end() || !version->is_number_integer())
        throw std::runtime_error(std::format("{} is damaged", file.string()));
    if (version->get<double>() > kProjectFormatVersion)
        throw std::runtime_error(std::format("{} was written by a newer version of this program", file.string()));
    return root;
}

// Members of a JSON object with the expected type, or nullptr.
const Json* arrayIn(const Json& object, const char* name) {
    const auto it = object.is_object() ? object.find(name) : object.end();
    return it != object.end() && it->is_array() ? &*it : nullptr;
}
std::optional<Uuid> idIn(const Json& object) {
    const auto it = object.is_object() ? object.find("id") : object.end();
    if (it == object.end() || !it->is_string()) return std::nullopt;
    const std::optional<Uuid> id = parseUuid(it->get_ref<const std::string&>());
    return id && !id->isNull() ? id : std::nullopt;
}
std::string nameIn(const Json& object, const char* fallback) {
    const auto it = object.find("name");
    return it != object.end() && it->is_string() && !it->get_ref<const std::string&>().empty() ? it->get<std::string>() : fallback;
}

class Loader {
public:
    Loader(fs::path folder, LoadedProject& out) : folder_(std::move(folder)), out_(out), world_(*out.world) {}

    void run() {
        const Json project = readJson(folder_ / kProjectFileName);
        out_.name = nameIn(project, "Untitled");
        const auto size = project.find("voxelSize");
        if (size == project.end() || !size->is_number() || !apply(SetVoxelSize{size->get<float>()}))
            warn(std::format("The voxel size is damaged; using {} m.", world_.voxelSize()));
        readMaterials();
        readModels(project);
        readScene(project);
        showUnusedModels();
    }

private:
    void warn(std::string text) {
        constexpr std::size_t kMost = 50; // one more line says that there are others
        if (out_.warnings.size() < kMost) out_.warnings.push_back(std::move(text));
        else if (out_.warnings.size() == kMost) out_.warnings.push_back("There are more problems than are listed here.");
    }

    bool apply(const Command& command, std::string* error = nullptr) {
        ApplyResult result = world_.apply(command);
        if (!result.ok && error) *error = result.error;
        return result.ok;
    }

    void readMaterials() {
        const Json root = readJson(folder_ / kMaterialsFile);
        const Json* materials = arrayIn(root, "materials");
        if (!materials) throw std::runtime_error(std::format("{} is damaged", (folder_ / kMaterialsFile).string()));
        for (const Json& entry : *materials) {
            const std::optional<Uuid> id = idIn(entry);
            if (!id) {
                warn("A material without a valid id was skipped.");
                continue;
            }
            const std::string name = nameIn(entry, "Material");
            MaterialAsset value;
            JsonReader reader(entry);
            visit(value, reader);
            if (!reader.problem().empty()) warn(std::format("Material \"{}\": {}; using the default.", name, reader.problem()));
            std::string error;
            const bool exists = *id == kDefaultMaterial; // every World has it from the start
            if (exists) apply(RenameAsset{*id, name});
            if (!apply(exists ? Command(SetMaterial{*id, value}) : Command(CreateMaterial{*id, name, value}), &error)) {
                warn(std::format("Material \"{}\": {}.", name, error));
                if (!exists) apply(CreateMaterial{*id, name, {}}); // keep the voxels that use it together
            }
        }
    }

    void readModels(const Json& project) {
        const Json* models = arrayIn(project, "models");
        if (!models) throw std::runtime_error(std::format("{} is damaged", (folder_ / kProjectFileName).string()));
        for (const Json& entry : *models) {
            const std::optional<Uuid> id = idIn(entry);
            if (!id || (world_.assets().models.find(*id).isValid() && !(*id == kLooseModel && !looseSeen_))) {
                warn("A model without a valid id was skipped.");
                continue;
            }
            const bool isLoose = *id == kLooseModel;
            looseSeen_ |= isLoose;
            const std::string name = nameIn(entry, "Model");
            const fs::path file = folder_ / modelFile(*id);
            std::string error;
            if (std::error_code ignored; isLoose && !fs::exists(file, ignored)) {
                warn(std::format("The file with the loose voxels is gone: {}", file.string()));
                continue;
            }
            try {
                if (createModel(*id, name, readFile(file), error)) {
                    out_.saved[*id] = world_.assets().models.info(*id)->revision;
                    continue;
                }
            } catch (const std::runtime_error& failure) {
                error = failure.what();
            }
            warn(std::format("\"{}\" cannot be shown. File: {} ({})", name, file.string(), error));
            if (isLoose) warn("Voxels can only be drawn inside groups until that file is repaired or deleted.");
            apply(CreateModel{*id, name, nullptr}); // a placeholder: references and the file stay as they are
        }
    }

    bool createModel(Uuid id, const std::string& name, std::vector<std::byte> bytes, std::string& error) {
        std::optional<VoxelModel> model = decodeModel(bytes, error);
        if (!model) return false;
        bool unknown = false;
        for (Uuid& material : model->palette) {
            if (material.isNull() || world_.assets().materials.find(material).isValid()) continue;
            material = kDefaultMaterial;
            unknown = true;
        }
        if (unknown) warn(std::format("\"{}\" uses unknown materials; they are shown as Default.", name));
        const EncodedModel encoded = unknown ? encodeModel(*model) : std::make_shared<const std::vector<std::byte>>(std::move(bytes));
        return apply(CreateModel{id, name, encoded}, &error);
    }

    struct EntityEntry {
        std::string name;
        std::vector<AnyComponent> components; // without Name and Hierarchy
        Hierarchy hierarchy;
        bool hasHierarchy = false;
        bool visited = false;
    };

    // Version 1 had a list of models apart from the scene. What no entity uses would be out of reach now, so it
    // becomes a hidden group. Nothing else needs an upgrade: the entities with a model are the groups.
    void showUnusedModels() {
        std::vector<Uuid> unused;
        world_.assets().models.forEach([&](AssetHandle<VoxelModel>, const AssetInfo& info, const VoxelModel&) {
            if (info.id != kLooseModel && entitiesUsing(world_, info.id).empty()) unused.push_back(info.id);
        });
        if (unused.empty()) return;
        const Uuid parent = generateUuid();
        apply(CreateEntity{parent, {Name{"Unused models"}, Hierarchy{{}, 1u << 20}, Transform{}, Disabled{}}});
        for (uint32_t i = 0; i < unused.size(); ++i)
            apply(CreateEntity{generateUuid(), {Name{world_.assets().models.info(unused[i])->name}, Hierarchy{parent, i}, Transform{}, VoxelModelRef{unused[i]}}});
    }

    void readScene(const Json& project) {
        const Json* scenes = arrayIn(project, "scenes");
        if (!scenes || scenes->empty() || !scenes->front().is_string())
            throw std::runtime_error(std::format("{} is damaged", (folder_ / kProjectFileName).string()));
        const fs::path relative = scenes->front().get<std::string>();
        if (relative.is_absolute() || relative.lexically_normal().string().starts_with(".."))
            throw std::runtime_error("the project names a scene file outside its folder");
        const Json root = readJson(folder_ / relative);
        const Json* list = arrayIn(root, "entities");
        if (!list) throw std::runtime_error(std::format("{} is damaged", (folder_ / relative).string()));

        std::vector<Uuid> order;
        std::map<Uuid, EntityEntry> entities;
        for (const Json& json : *list) {
            const std::optional<Uuid> id = idIn(json);
            const auto components = json.is_object() ? json.find("components") : json.end();
            if (!id || entities.contains(*id) || components == json.end() || !components->is_object()) {
                warn("A damaged entity was skipped.");
                continue;
            }
            entities[*id] = readEntity(*components);
            order.push_back(*id);
        }

        // Parents have to exist before their children, whatever the order in the file.
        for (const Uuid id : order) {
            std::vector<Uuid> chain; // the entity and its ancestors that are still waiting
            for (Uuid up = id; !up.isNull() && entities.contains(up) && !entities.at(up).visited; up = entities.at(up).hierarchy.parent) {
                entities.at(up).visited = true;
                chain.push_back(up);
            }
            for (; !chain.empty(); chain.pop_back()) {
                EntityEntry& entry = entities.at(chain.back());
                if (!entry.hierarchy.parent.isNull() && world_.find(entry.hierarchy.parent) == entt::null) { // missing or a cycle
                    warn(std::format("\"{}\" has lost its parent and is now at the top level.", entry.name));
                    entry.hierarchy.parent = {};
                }
                createEntity(chain.back(), entry);
            }
        }
    }

    EntityEntry readEntity(const Json& components) {
        EntityEntry entry;
        entry.name = "Entity";
        if (const auto it = components.find("Name"); it != components.end()) {
            if (it->is_object() && it->contains("value") && (*it)["value"].is_string()) entry.name = (*it)["value"].get<std::string>();
        }
        for (const auto& [key, fields] : components.items()) {
            bool known = false;
            forEachComponentType([&]<class T>(std::type_identity<T>) {
                if (key != componentName<T>()) return;
                known = true;
                if constexpr (!std::is_same_v<T, Name>) {
                    T value;
                    if (!fields.is_object()) {
                        warn(std::format("\"{}\": {} is damaged and was left out.", entry.name, key));
                        return;
                    }
                    JsonReader reader(fields);
                    visit(value, reader);
                    if (!reader.problem().empty()) warn(std::format("\"{}\", {}: {}; using the default.", entry.name, key, reader.problem()));
                    if constexpr (std::is_same_v<T, Hierarchy>) {
                        entry.hierarchy = value;
                        entry.hasHierarchy = true;
                    } else {
                        entry.components.push_back(value);
                    }
                }
            });
            if (!known) warn(std::format("\"{}\": unknown component {} was left out.", entry.name, key));
        }
        return entry;
    }

    void createEntity(Uuid id, const EntityEntry& entry) {
        if (id == kLooseVoxels) { // always exists
            const auto isDisabled = [](const AnyComponent& c) { return std::holds_alternative<Disabled>(c); };
            if (std::any_of(entry.components.begin(), entry.components.end(), isDisabled)) apply(SetComponent{id, Disabled{}});
            return;
        }
        std::vector<AnyComponent> basics{Name{entry.name}};
        if (entry.hasHierarchy) basics.push_back(entry.hierarchy);
        std::string error;
        if (!apply(CreateEntity{id, basics}, &error)) {
            warn(std::format("\"{}\" was left out: {}.", entry.name, error));
            return;
        }
        for (const AnyComponent& component : entry.components) { // one by one: a bad one costs only itself
            if (!apply(SetComponent{id, component}, &error)) warn(std::format("\"{}\": {}.", entry.name, error));
        }
    }

    bool looseSeen_ = false;
    fs::path folder_;
    LoadedProject& out_;
    World& world_;
};

} // namespace

void saveProject(const fs::path& folder, const World& world, const std::string& name, SavedModels& saved, Storage& storage) {
    std::error_code error;
    for (const fs::path& directory : {folder, folder / "models", folder / "scenes"}) {
        fs::create_directories(directory, error);
        if (error) throw std::runtime_error(std::format("cannot create {}: {}", directory.string(), error.message()));
    }

    std::vector<fs::path> written; // final names, relative; still under their temporary names
    const auto write = [&](const fs::path& file, std::span<const std::byte> bytes) {
        written.push_back(file);
        storage.write((folder / file).concat(kTemporarySuffix), bytes);
    };
    SavedModels nowSaved;
    std::set<std::string> modelFiles;
    try {
        world.assets().models.forEach([&](AssetHandle<VoxelModel>, const AssetInfo& info, const VoxelModel& model) {
            modelFiles.insert(modelFile(info.id).filename().string());
            if (info.missing) return; // whatever is on disk stays there
            nowSaved[info.id] = info.revision;
            const auto known = saved.find(info.id);
            if (known != saved.end() && known->second == info.revision && fs::exists(folder / modelFile(info.id), error)) return;
            write(modelFile(info.id), *encodeModel(model));
        });
        const auto writeText = [&](const char* file, const Json& json) { write(file, bytesOf(json.dump(2, ' ', false, Json::error_handler_t::replace) + "\n")); };
        writeText(kMaterialsFile, materialsJson(world));
        writeText(kSceneFile, sceneJson(world));
        writeText(kProjectFileName, projectJson(world, name)); // last: it makes the rest count
    } catch (...) {
        for (const fs::path& file : written) fs::remove((folder / file).concat(kTemporarySuffix), error);
        throw;
    }
    saved.clear(); // if a rename fails half-way, the next save writes everything
    for (const fs::path& file : written) storage.rename((folder / file).concat(kTemporarySuffix), folder / file);
    saved = std::move(nowSaved);

    // Models that no longer belong to the project. Files with other names are not ours.
    std::vector<fs::path> leftovers;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder / "models", error)) {
        const fs::path& path = entry.path();
        if (path.extension() == ".vxm" && parseUuid(path.stem().string()) && !modelFiles.contains(path.filename().string()))
            leftovers.push_back(path);
    }
    for (const fs::path& path : leftovers) storage.remove(path);
}

LoadedProject loadProject(const fs::path& folder) {
    LoadedProject project;
    project.world = std::make_unique<World>();
    Loader(folder, project).run();
    return project;
}

bool isProjectFolder(const fs::path& folder) {
    std::error_code error;
    return fs::is_regular_file(folder / kProjectFileName, error);
}

} // namespace vx::io
