// Internal to vx_io: what reading a project of any version needs. See project_file.cpp and old_project.cpp.
#pragma once

#include "core/reflect.h"
#include "core/volume_codec.h"
#include "core/world.h"
#include "io/json_visit.h"
#include "io/project_file.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vx::io {

inline constexpr const char* kMaterialsFile = "materials.json";
inline constexpr const char* kInputFile = "input.json";

// ---- JSON ---------------------------------------------------------------------------------------
Json readJson(const std::filesystem::path& file); // throws if it is not an object with a version that we know
int versionOf(const Json& root);
const Json* arrayIn(const Json& object, const char* name); // nullptr: there is none
std::optional<Uuid> idIn(const Json& object);
std::string nameIn(const Json& object, const char* fallback);
std::string pathIn(const Json& object, const char* name); // relative and inside of the folder it is for; empty: there is none
[[noreturn]] void throwDamaged(const std::filesystem::path& file);

class ProjectReader {
public:
    ProjectReader(std::filesystem::path folder, LoadedProject& out) : folder_(std::move(folder)), out_(out), world_(*out.world) {}

protected:
    void warn(std::string text);
    bool apply(const Command& command, std::string* error = nullptr);
    std::size_t roomForChunks() const { return kMostMixedChunks - std::min(kMostMixedChunks, mixed_); }

    void readSettings(const Json& project); // name, voxel size and gravity
    // `numbered`: every material has its number in the file. Otherwise they are numbered in order.
    void readMaterials(bool numbered);
    std::filesystem::path scenePath(const Json& project); // relative to the folder

    // The components that are known. What is damaged is left out, with a warning; `other(key, fields)` says
    // whether it could use a component that is not known.
    template <class F> std::vector<AnyComponent> readComponents(const Json& components, F&& other) {
        std::string name = "Entity";
        if (const auto it = components.find("Name"); it != components.end() && it->is_object())
            if (const auto value = it->find("value"); value != it->end() && value->is_string()) name = value->get<std::string>();
        std::vector<AnyComponent> result{Name{name}};
        for (const auto& [key, fields] : components.items()) {
            bool known = key == componentName<Name>();
            forEachComponentType([&]<class T>(std::type_identity<T>) {
                if (known || key != componentName<T>()) return;
                known = true;
                T value;
                if (readInto(name, key, fields, value)) result.push_back(value);
            });
            if (!known && !other(key, fields)) warn(std::format("\"{}\": unknown component {} was left out.", name, key));
        }
        return result;
    }
    template <class T> bool readInto(const std::string& name, const std::string& key, const Json& fields, T& value) {
        if (!fields.is_object()) {
            warn(std::format("\"{}\": {} is damaged and was left out.", name, key));
            return false;
        }
        JsonReader reader(fields);
        visit(value, reader);
        if (!reader.problem().empty()) warn(std::format("\"{}\", {}: {}; using the default.", name, key, reader.problem()));
        return true;
    }
    static const std::string& nameOf(const std::vector<AnyComponent>& components) { return std::get<Name>(components.front()).value; }

    // A bad component costs only itself. The loose voxels exist already.
    void createEntity(Uuid owner, Uuid id, const std::vector<AnyComponent>& components);

    std::filesystem::path folder_;
    LoadedProject& out_;
    World& world_;
    std::size_t mixed_ = 0; // chunks that take memory, in all volumes so far
};

// Projects of the versions before 0.4 (format 1 and 2, ADR-0034): palettes become material numbers, and
// entities with children or voxels become groups.
void readOldProject(const std::filesystem::path& folder, const Json& project, LoadedProject& out);

} // namespace vx::io
