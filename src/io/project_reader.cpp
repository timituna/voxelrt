#include "io/project_reader.h"

#include "io/files.h"
#include "io/image_io.h"

#include <algorithm>
#include <stdexcept>

namespace vx::io {

namespace fs = std::filesystem;

void throwDamaged(const fs::path& file) {
    throw std::runtime_error(std::format("{} is damaged", file.string()));
}

Json readJson(const fs::path& file) {
    const std::vector<std::byte> bytes = readFile(file);
    const auto* text = reinterpret_cast<const char*>(bytes.data());
    Json root;
    try {
        root = Json::parse(text, text + bytes.size());
    } catch (const Json::exception&) {
        throwDamaged(file);
    }
    const auto version = root.is_object() ? root.find("version") : root.end();
    if (!root.is_object() || version == root.end() || !version->is_number_integer() || version->get<double>() < 1.0) throwDamaged(file);
    if (version->get<double>() > kProjectFormatVersion)
        throw std::runtime_error(std::format("{} was written by a newer version of this program", file.string()));
    return root;
}

int versionOf(const Json& root) {
    return root["version"].get<int>();
}

std::string pathIn(const Json& object, const char* name) {
    const auto value = object.is_object() ? object.find(name) : object.end();
    if (value == object.end() || !value->is_string()) return {};
    const std::string text = value->get<std::string>();
    const std::filesystem::path path(text);
    const std::string first = path.begin() == path.end() ? "" : path.lexically_normal().begin()->string();
    return path.is_absolute() || first == ".." || first == "." ? std::string{} : text;
}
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

std::string imageFile(Uuid id, const char* extension) {
    return std::format("{}/{}{}", kTexturesFolder, toString(id), extension);
}

void ProjectReader::keep(const std::string& file) {
    out_.saved.damaged.insert(file);
    out_.saved.keepUnused = true;
}
void ProjectReader::lost(std::string text) {
    keep(reading_);
    warn(std::move(text));
}
void ProjectReader::warn(std::string text) {
    constexpr std::size_t kMost = 50; // one more line says that there are others
    if (out_.warnings.size() < kMost) out_.warnings.push_back(std::move(text));
    else if (out_.warnings.size() == kMost) out_.warnings.push_back("There are more problems than are listed here.");
}

bool ProjectReader::apply(const Command& command, std::string* error) {
    ApplyResult result = world_.apply(command);
    if (!result.ok && error) *error = result.error;
    return result.ok;
}

void ProjectReader::readSettings(const Json& project) {
    out_.name = nameIn(project, "Untitled");
    const auto size = project.find("voxelSize");
    if (size == project.end() || !size->is_number() || !apply(SetVoxelSize{size->get<float>()}))
        lost(std::format("The voxel size is damaged; using {} m.", world_.voxelSize()));
    const auto gravity = project.find("gravity"); // new in version 4
    if (gravity != project.end() && (!gravity->is_number() || !apply(SetGravity{gravity->get<float>()})))
        lost(std::format("The gravity is damaged; using {} metres per second squared.", world_.gravity()));
}

void ProjectReader::readImage(Uuid id, const std::string& name) {
    CreateImage command{id, name, {}};
    std::string file = imageFile(id, ".png"), error;
    for (const char* const extension : {".jpg", ".hdr"})
        if (std::error_code ignored; !fs::exists(folder_ / file, ignored)) file = imageFile(id, extension);
    try {
        command.image = imageFrom(io::readFile(folder_ / file));
    } catch (const std::runtime_error& failure) { // a placeholder: references and files stay as they are
        warn(std::format("The image \"{}\" is missing or damaged, so it is not shown. {}: {}.", name, file, failure.what()));
    }
    if (!apply(command, &error)) return lost(std::format("The image \"{}\" was left out: {}.", name, error));
    if (command.image.file) out_.saved.states[file] = kNeverChanges;
}

void ProjectReader::readMaterials(bool numbered) {
    const Reading reading(*this, kMaterialsFile);
    const Json root = readJson(folder_ / kMaterialsFile);
    const Json* materials = arrayIn(root, "materials");
    if (!materials) throwDamaged(folder_ / kMaterialsFile);
    struct Entry {
        Uuid id;
        std::string name;
        MaterialAsset value;
    };
    std::vector<Entry> withoutNumber; // they get one when all others have theirs
    const auto create = [&](const Entry& entry, MaterialNumber number) {
        std::string error;
        if (apply(CreateMaterial{entry.id, entry.name, number, entry.value}, &error)) return;
        lost(std::format("Material \"{}\": {}.", entry.name, error));
        apply(CreateMaterial{entry.id, entry.name, number, {}}); // keep the voxels that use it together
    };
    for (const Json& json : *materials) {
        const std::optional<Uuid> id = idIn(json);
        if (!id) {
            lost("A material without a valid id was skipped.");
            continue;
        }
        Entry entry{*id, nameIn(json, "Material"), {}};
        entry.value.lightsSurroundings = versionOf(root) >= 5; // before, people have put lamps next to what glows
        JsonReader reader(json);
        visit(entry.value, reader);
        if (!reader.problem().empty()) lost(std::format("Material \"{}\": {}; using the default.", entry.name, reader.problem()));
        for (std::size_t kind = 0; kind < kImageKinds; ++kind)
            for (Uuid& image : imagesOf(entry.value, ImageKind(kind))) {
                if (image.isNull() || world_.assets().images.find(image).isValid()) continue;
                warn(std::format("Material \"{}\" has an image that the project does not list: {}.", entry.name, toString(image)));
                readImage(image, "unknown image");
                if (!world_.assets().images.find(image).isValid()) image = {}; // there are too many
            }
        if (*id == kDefaultMaterial) { // every World has it from the start
            std::string error;
            apply(RenameAsset{*id, entry.name});
            if (!apply(SetMaterial{*id, entry.value}, &error)) lost(std::format("Material \"{}\": {}.", entry.name, error));
            continue;
        }
        const auto number = json.find("number");
        if (numbered && number != json.end() && number->is_number_integer() && number->get<double>() >= 1.0 && number->get<double>() <= 65535.0 &&
            world_.materialId(number->get<MaterialNumber>()).isNull()) {
            create(entry, number->get<MaterialNumber>());
        } else {
            if (numbered) lost(std::format("Material \"{}\" has no valid number, so it is not known which voxels had it.", entry.name));
            withoutNumber.push_back(std::move(entry));
        }
    }
    for (const Entry& entry : withoutNumber) create(entry, world_.nextMaterialNumber());
}

fs::path ProjectReader::scenePath(const Json& project) {
    const Json* scenes = arrayIn(project, "scenes");
    if (!scenes || scenes->empty() || !scenes->front().is_string()) throwDamaged(folder_ / kProjectFileName);
    const std::string path = pathIn({{"path", scenes->front()}}, "path");
    if (path.empty()) throw std::runtime_error("the project names a scene file outside its folder");
    return path;
}

void ProjectReader::createEntity(Uuid owner, Uuid id, const std::vector<AnyComponent>& components) {
    std::string error;
    const std::string& name = nameOf(components);
    if (id == kLooseVoxels && owner.isNull()) {
        if (std::any_of(components.begin(), components.end(), [](const AnyComponent& c) { return std::holds_alternative<Disabled>(c); }))
            apply(SetComponent{id, Disabled{}});
        return;
    }
    if (!apply(CreateEntity{id, {components.front()}, owner}, &error)) {
        lost(std::format("\"{}\" was left out: {}.", name, error));
        return;
    }
    for (std::size_t i = 1; i < components.size(); ++i)
        if (!apply(SetComponent{id, components[i], owner}, &error)) lost(std::format("\"{}\": {}.", name, error));
}

} // namespace vx::io
