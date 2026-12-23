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
inline constexpr const char* kTexturesFolder = "textures";
std::string imageFile(Uuid id, const char* extension);

// For SavedFiles::states.
inline constexpr uint64_t kNeverChanges = 1;      // an image with other contents has another id
inline constexpr uint64_t kNotCurrent = ~uint64_t(0); // it has to be written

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
    ProjectReader(std::filesystem::path folder, LoadedProject& out, std::size_t mostMixed = kMostMixedChunks)
        : folder_(std::move(folder)), out_(out), world_(*out.world), mostMixed_(mostMixed) {}

protected:
    // Something is wrong, but saving loses nothing: what is damaged stays as it is, or a placeholder stands for it.
    void warn(std::string text);
    // Something in the file that is being read cannot be used. Saving keeps that file under another name.
    void lost(std::string text);
    void keep(const std::string& file); // see SavedFiles::damaged
    struct Reading { // the file that is being read, relative to the folder
        Reading(ProjectReader& reader, std::string file) : now(reader.reading_), before(std::exchange(now, std::move(file))) {}
        ~Reading() { now = std::move(before); }
        Reading(const Reading&) = delete;
        Reading& operator=(const Reading&) = delete;
        std::string &now, before;
    };
    bool apply(const Command& command, std::string* error = nullptr);
    std::size_t roomForChunks() const { return mostMixed_ - std::min(mostMixed_, mixed_); }

    void readSettings(const Json& project); // name, voxel size and gravity
    // `numbered`: every material has its number in the file. Otherwise they are numbered in order.
    void readMaterials(bool numbered);
    void readImage(Uuid id, const std::string& name); // if its file is missing or damaged, a placeholder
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
            if (!known && !other(key, fields)) lost(std::format("\"{}\": unknown component {} was left out.", name, key));
        }
        return result;
    }
    template <class T> bool readInto(const std::string& name, const std::string& key, const Json& fields, T& value) {
        if (!fields.is_object()) {
            lost(std::format("\"{}\": {} is damaged and was left out.", name, key));
            return false;
        }
        JsonReader reader(fields);
        visit(value, reader);
        if (!reader.problem().empty()) lost(std::format("\"{}\", {}: {}; using the default.", name, key, reader.problem()));
        return true;
    }
    static const std::string& nameOf(const std::vector<AnyComponent>& components) { return std::get<Name>(components.front()).value; }

    // A bad component costs only itself. The loose voxels exist already.
    void createEntity(Uuid owner, Uuid id, const std::vector<AnyComponent>& components);

    std::filesystem::path folder_;
    LoadedProject& out_;
    World& world_;
    std::size_t mostMixed_, mixed_ = 0; // chunks that take memory, in all volumes so far
    std::string reading_;
};

// Projects of the versions before 0.4 (format 1 and 2, ADR-0034): palettes become material numbers, and
// entities with children or voxels become groups.
void readOldProject(const std::filesystem::path& folder, const Json& project, LoadedProject& out);

} // namespace vx::io
