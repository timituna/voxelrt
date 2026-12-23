// The scripts of the open project as they are in its folder right now. The user changes them in another program, so
// the folder is looked at again and again (design v3 4.2, 10.2).
#pragma once

#include "core/world.h"
#include "io/script_files.h"
#include "script/language.h"

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace vx::app {

std::vector<script::LanguageInfo> scriptLanguages();

class ScriptLibrary {
public:
    explicit ScriptLibrary(std::filesystem::path project); // empty: a built-in scene, which has none

    // Returns true if something is different than before.
    bool refresh();
    bool refreshIfDue(std::chrono::steady_clock::time_point now); // once per second

    const ScriptFiles& files() const { return files_; } // valid until the next refresh
    bool hasFolder() const { return !project_.empty(); }

    // All texts as they are now: what is changed while the game runs is used at the next Play.
    std::map<std::string, std::string> texts() const;

    // A new script with the functions that most of them need. Throws std::runtime_error.
    void create(const std::string& path);
    std::filesystem::path fileOf(const std::string& path) const { return project_ / io::kScriptFolder / path; }

private:
    std::filesystem::path project_;
    std::vector<std::string> extensions_;
    std::vector<io::ScriptOnDisk> onDisk_;
    ScriptFiles files_;
    std::chrono::steady_clock::time_point lastLook_{};
};

// What other programs need to help with writing scripts: the reference, and the definitions for code completion.
// In a project that does not have them, or has those of another version.
void writeScriptHelp(const std::filesystem::path& project);

// Scripts that the project uses and that are not in the folder: their paths.
std::vector<std::string> missingScripts(const World& world, const ScriptFiles& files);

} // namespace vx::app
