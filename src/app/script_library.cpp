#include "app/script_library.h"

#include "script/reference.h"
#include "script_lua/lua_script.h"

#include <utility>

namespace vx::app {
namespace {

constexpr const char* kNewScript = R"(-- What the inspector shows. The values here are the defaults.
properties = {
    speed = 30,
}

function start(self)
end

function update(self, dt)
    self.object:turn(self.speed * dt)
end
)";

// Tells the Lua language server where the definitions are, and which functions do not exist here.
constexpr const char* kLanguageServerSettings = R"({
    "runtime.version": "Lua 5.4",
    "runtime.builtin": { "io": "disable", "os": "disable", "debug": "disable", "package": "disable" },
    "workspace.library": [".api"],
    "diagnostics.globals": ["properties", "start", "update", "stop", "on_touch", "on_shore", "on_message", "on_timer"],
    "diagnostics.disable": ["lowercase-global", "duplicate-set-field"]
}
)";

} // namespace

std::vector<script::LanguageInfo> scriptLanguages() {
    return {script::luaLanguage()};
}

ScriptLibrary::ScriptLibrary(std::filesystem::path project) : project_(std::move(project)) {
    for (const script::LanguageInfo& language : scriptLanguages()) extensions_.emplace_back(language.extension);
    refresh();
}

bool ScriptLibrary::refresh() {
    lastLook_ = std::chrono::steady_clock::now();
    std::vector<io::ScriptOnDisk> now = io::findScripts(project_, extensions_);
    if (now == onDisk_) return false;
    onDisk_ = std::move(now);
    // A script can take its properties from another file with require(), so all of them are read again.
    const std::map<std::string, std::string> all = texts();
    const script::ScriptSource source = [&](const std::string& path) {
        const auto text = all.find(path);
        return text == all.end() ? std::nullopt : std::optional(text->second);
    };
    files_.clear();
    for (const io::ScriptOnDisk& script : onDisk_) files_[script.path] = script::inspectScript(scriptLanguages(), script.path, source);
    return true;
}

bool ScriptLibrary::refreshIfDue(std::chrono::steady_clock::time_point now) {
    return now - lastLook_ >= std::chrono::seconds(1) && refresh();
}

std::map<std::string, std::string> ScriptLibrary::texts() const {
    std::map<std::string, std::string> all;
    for (const io::ScriptOnDisk& script : onDisk_)
        if (std::optional<std::string> text = io::readScript(project_, script.path)) all[script.path] = std::move(*text);
    return all;
}

void ScriptLibrary::create(const std::string& path) {
    io::createScript(project_, path, kNewScript);
    refresh();
}

void writeScriptHelp(const std::filesystem::path& project) {
    if (project.empty()) return;
    std::map<std::string, std::string> files{{".api/api.md", script::referenceMarkdown()}, {".api/engine.lua", script::luaDefinitions()}};
    std::error_code error;
    std::filesystem::create_directory(project / io::kScriptFolder, error); // so that it is clear where they belong
    if (!std::filesystem::exists(project / ".luarc.json", error)) files[".luarc.json"] = kLanguageServerSettings; // the user may change it
    io::writeGeneratedFiles(project, files);
}

std::vector<std::string> missingScripts(const World& world, const ScriptFiles& files) {
    std::vector<std::string> missing;
    world.assets().scripts.forEach([&](AssetHandle<ScriptFile>, const AssetInfo& info, const ScriptFile&) {
        if (!files.contains(info.name) && isScriptUsed(world, info.id)) missing.push_back(info.name);
    });
    return missing;
}

} // namespace vx::app
