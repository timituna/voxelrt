// Opens projects of versions 0.2 (format 1) and 0.3 (format 2). They had voxel models with palettes, used by
// entities that could have other entities below them. In memory they become what a project is now: a model or
// an entity with others below it is a group, and equal ones that shared their models stay linked copies.
#include "core/systems.h"
#include "core/voxel_ops.h"
#include "io/files.h"
#include "io/project_reader.h"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

namespace vx::io {
namespace {

namespace fs = std::filesystem;

constexpr Uuid kLooseModel{0x100c017000004000ull, 0x8000000000000002ull}; // in format 2: the loose voxels

struct OldEntity {
    std::vector<AnyComponent> components; // those that still exist
    Uuid parent, model;                   // null = none
    uint32_t order = 0;
    std::vector<Uuid> children;
};

template <class T> const T* find(const std::vector<AnyComponent>& components) {
    for (const AnyComponent& c : components)
        if (const T* value = std::get_if<T>(&c)) return value;
    return nullptr;
}
template <class T> void set(std::vector<AnyComponent>& components, T value) {
    std::erase_if(components, [](const AnyComponent& c) { return std::holds_alternative<T>(c); });
    components.push_back(std::move(value));
}

class OldLoader : ProjectReader {
public:
    using ProjectReader::ProjectReader;

    void run(const Json& project) {
        readSettings(project);
        readMaterials(false);
        readModels(project);
        readScene(project);
        const glm::mat4 none(1.0f);
        for (const Uuid id : roots_) place(id, none, false, glm::ivec3(0), scene_, 1);
        for (const auto& [id, components] : scene_) createEntity({}, id, components);
        // Version 1 had a list of models apart from the scene. What nothing uses is still there: as a blueprint.
        for (const auto& [id, model] : models_)
            if (!usedModels_.contains(id)) apply(CreateDefinition{id, model.name, model.voxels, {}, true});
    }

private:
    using Records = std::vector<EntityRecord>;

    struct Model {
        std::string name;
        EncodedBytes voxels; // null: cannot be read
        std::size_t mixed = 0;
    };

    void readModels(const Json& project) {
        const Json* models = arrayIn(project, "models");
        if (!models) throwDamaged(folder_ / kProjectFileName);
        for (const Json& entry : *models) {
            const std::optional<Uuid> id = idIn(entry);
            if (!id || models_.contains(*id)) {
                warn("A model without a valid id was skipped.");
                continue;
            }
            const std::string name = nameIn(entry, "Model");
            const fs::path file = folder_ / "models" / (toString(*id) + ".vxm");
            std::string error;
            std::optional<OldModel> model;
            try {
                model = decodeOldModel(readFile(file), error, roomForChunks());
            } catch (const std::runtime_error& failure) {
                error = failure.what();
            }
            if (model) toNumbers(*model, name);
            else warn(std::format("\"{}\" cannot be shown. File: {} ({})", name, file.string(), error));
            const std::size_t mixed = model ? countMixed(model->volume) : 0;
            mixed_ += mixed;
            if (*id != kLooseModel) {
                models_[*id] = {name, model ? encodeVolume(model->volume) : nullptr, mixed};
            } else if (model) {
                EditVolume fill;
                for (const auto& [coord, chunk] : model->volume.chunks) fill.chunks.push_back({coord, encodeChunk(*chunk)});
                apply(fill);
            }
        }
    }

    void toNumbers(OldModel& model, const std::string& name) {
        std::vector<MaterialNumber> numbers(256, kDefaultNumber);
        numbers[0] = kAir;
        bool unknown = false;
        for (const auto& [slot, cells] : model.volume.usage) {
            const Uuid material = model.palette[slot];
            if (material.isNull()) continue; // it was shown as Default
            if (const AssetInfo* info = world_.assets().materials.info(material)) numbers[slot] = info->number;
            else unknown = true;
        }
        if (unknown) warn(std::format("\"{}\" uses unknown materials; they are shown as Default.", name));
        model.volume = renumbered(model.volume, numbers);
    }

    void readScene(const Json& project) {
        const fs::path scene = scenePath(project);
        const Json root = readJson(folder_ / scene);
        const Json* list = arrayIn(root, "entities");
        if (!list) throwDamaged(folder_ / scene);
        std::vector<Uuid> inFile;
        for (const Json& json : *list) {
            const std::optional<Uuid> id = idIn(json);
            const auto components = json.is_object() ? json.find("components") : json.end();
            if (!id || entities_.contains(*id) || components == json.end() || !components->is_object()) {
                warn("A damaged entity was skipped.");
                continue;
            }
            OldEntity entity;
            const auto idField = [&](const Json& fields, const char* name) {
                const auto it = fields.is_object() ? fields.find(name) : fields.end();
                const std::optional<Uuid> value = it != fields.end() && it->is_string() ? parseUuid(it->get<std::string>()) : std::nullopt;
                return value.value_or(Uuid{});
            };
            entity.components = readComponents(*components, [&](const std::string& key, const Json& fields) {
                if (key == "Hierarchy") {
                    entity.parent = idField(fields, "parent");
                    const auto order = fields.is_object() ? fields.find("order") : fields.end();
                    if (order != fields.end() && order->is_number_unsigned()) entity.order = order->get<uint32_t>();
                } else if (key == "VoxelModelRef") {
                    entity.model = idField(fields, "model");
                } else return false;
                return true;
            });
            if (*id == kLooseVoxels) {
                createEntity({}, *id, entity.components);
                continue;
            }
            if (!entity.model.isNull() && !models_.contains(entity.model)) {
                warn(std::format("\"{}\": the voxel model does not exist.", nameOf(entity.components)));
                entity.model = {};
            }
            entities_.emplace(*id, std::move(entity));
            inFile.push_back(*id);
        }
        for (const Uuid id : inFile) {
            OldEntity& entity = entities_.at(id);
            bool isLost = !entity.parent.isNull() && !entities_.contains(entity.parent);
            std::set<Uuid> seen{id};
            for (Uuid up = entity.parent; !isLost && !up.isNull(); up = entities_.contains(up) ? entities_.at(up).parent : Uuid{})
                isLost = !seen.insert(up).second; // a cycle
            if (isLost) {
                warn(std::format("\"{}\" has lost its parent and is now at the top level.", nameOf(entity.components)));
                entity.parent = {};
            }
            (entity.parent.isNull() ? roots_ : entities_.at(entity.parent).children).push_back(id);
        }
        const auto sort = [&](std::vector<Uuid>& ids) {
            std::sort(ids.begin(), ids.end(), [&](Uuid a, Uuid b) { return std::pair(entities_.at(a).order, a) < std::pair(entities_.at(b).order, b); });
        };
        sort(roots_);
        for (auto& [id, entity] : entities_) sort(entity.children);
    }

    // Turns the entity and everything below it into records for `out`, the contents of a group at `origin` or
    // the scene. `worldFromParent` includes rotations: groups do not have them, so what is inside keeps its
    // place in the world instead.
    void place(Uuid id, const glm::mat4& worldFromParent, bool hidden, glm::ivec3 origin, Records& out, std::size_t level) {
        const OldEntity& old = entities_.at(id);
        if (level > kMostLevels) return warn(std::format("\"{}\" was left out: groups can be at most {} deep in each other.", nameOf(old.components), kMostLevels));
        std::vector<AnyComponent> components = old.components;
        const Transform* local = find<Transform>(components);
        const glm::mat4 worldFromLocal = local ? worldFromParent * toMatrix(*local) : worldFromParent;
        const auto relativeTo = [&](glm::ivec3 zero) {
            Transform t = toTransform(worldFromLocal);
            t.position -= glm::vec3(zero);
            return t;
        };
        const bool isGroup = !old.children.empty() || !old.model.isNull();
        const bool sceneOnly = find<ActiveCamera>(components) || find<Environment>(components);
        const bool hasContent = sceneOnly || find<Camera>(components) || find<SunLight>(components) || find<PointLight>(components);

        if (!isGroup || hasContent) { // something that is no group, or that was more than a group
            std::vector<AnyComponent> alone = components;
            if (local) set(alone, relativeTo(sceneOnly ? glm::ivec3(0) : origin));
            if (sceneOnly && hidden) set(alone, Disabled{});
            (sceneOnly ? scene_ : out).push_back({id, std::move(alone)});
            if (!isGroup) return;
        }

        const glm::ivec3 position(glm::round(glm::clamp(glm::vec3(worldFromLocal[3]), -1e6f, 1e6f)));
        Records children;
        const bool isHidden = hidden || find<Disabled>(components);
        for (const Uuid child : old.children) place(child, worldFromLocal, isHidden, position, children, level + 1);
        const std::string name = nameOf(components);
        std::vector<AnyComponent> group{Name{name}, Transform{glm::vec3(position - origin), {1.0f, 0.0f, 0.0f, 0.0f}}, GroupRef{definitionOf(id, old.model, name, std::move(children))}};
        if (find<Disabled>(components)) group.push_back(Disabled{});
        out.push_back({hasContent ? combine(id, kLooseModel) : id, std::move(group)});
    }

    // Copies that shared their model and have the same things in the same places are linked copies.
    Uuid definitionOf(Uuid entity, Uuid model, const std::string& name, Records children) {
        bool hasVoxels = !model.isNull();
        Json key = Json::array({toString(model)});
        for (const EntityRecord& child : children) {
            for (const AnyComponent& component : child.components) {
                key.push_back(component.index());
                std::visit([&](const auto& value) { key.push_back(writeFields(value)); }, component);
                hasVoxels |= std::holds_alternative<GroupRef>(component);
            }
        }
        if (!hasVoxels) key.push_back(toString(entity)); // a few lamps that look the same were never linked
        const auto [known, isNew] = definitions_.try_emplace(key.dump());
        if (!isNew) return known->second;
        // The first one that shows a model keeps its id.
        const bool isFirst = !model.isNull() && usedModels_.insert(model).second;
        known->second = isFirst ? model : combine(entity, kLooseModel);
        static const EncodedBytes kNoVoxels = encodeVolume({});
        Model shown = model.isNull() ? Model{name, kNoVoxels} : models_.at(model);
        if (!isFirst && shown.mixed > roomForChunks()) { // it was one model for all of them
            warn(std::format("\"{}\" cannot be shown: it needs too much memory.", name));
            shown.voxels = nullptr;
        } else if (!isFirst) {
            mixed_ += shown.mixed;
        }
        std::string error;
        CreateDefinition definition{known->second, shown.name, shown.voxels, {}};
        if (!shown.voxels) definition.children = children; // a placeholder cannot be changed later
        if (!apply(definition, &error)) warn(std::format("\"{}\": {}.", name, error));
        if (shown.voxels)
            for (const EntityRecord& child : children) createEntity(known->second, child.id, child.components);
        return known->second;
    }

    std::map<Uuid, Model> models_;
    std::set<Uuid> usedModels_;
    std::map<Uuid, OldEntity> entities_;
    std::vector<Uuid> roots_;
    Records scene_;
    std::map<std::string, Uuid> definitions_;
};

} // namespace

void readOldProject(const fs::path& folder, const Json& project, LoadedProject& out) {
    OldLoader(folder, out).run(project);
    out.saved = {}; // the first save keeps all of the old files, see backupFolder()
}

} // namespace vx::io
