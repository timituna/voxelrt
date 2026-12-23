// The files in the scripts/ folder of a project (design v3 4.2 and 10.2). The user edits them in an editor of their
// own, so this only reads them, apart from what the user asks for. Paths are relative to scripts/ and use '/'.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace vx::io {

inline constexpr const char* kScriptFolder = "scripts";

struct ScriptOnDisk {
    std::string path;
    std::filesystem::file_time_type changed;
    std::uintmax_t size = 0;
    bool operator==(const ScriptOnDisk&) const = default;
};
// Everything with one of these extensions (".lua"), by path. Never throws: what cannot be read is not there.
std::vector<ScriptOnDisk> findScripts(const std::filesystem::path& project, const std::vector<std::string>& extensions);

// nullopt: there is no such file, it is not below scripts/, or it is larger than a script can be.
std::optional<std::string> readScript(const std::filesystem::path& project, const std::string& path);

// A new file; throws std::runtime_error, also if there is one already or if the name is not possible.
void createScript(const std::filesystem::path& project, const std::string& path, const std::string& text);

// Files that are made from the program itself, by path below the project's folder: written if they differ.
// Best effort: a project on a read-only disk works without them.
void writeGeneratedFiles(const std::filesystem::path& project, const std::map<std::string, std::string>& files);

} // namespace vx::io
