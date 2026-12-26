// The module dependency rules of design 4.2, checked on the source text.
#include "test.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>

namespace fs = std::filesystem;

namespace {

struct Rule {
    std::set<std::string> modules;               // allowed in #include "module/..."
    std::vector<std::string> forbiddenLibraries; // prefixes of #include <...>
};

const std::map<std::string, Rule> kRules{
    {"core", {{"core"}, {"vulkan", "SDL3", "imgui", "vk_mem_alloc", "VkBootstrap", "stb", "nlohmann", "ogt_vox", "Jolt"}}},
    {"play", {{"play", "core"}, {"vulkan", "SDL3", "imgui", "vk_mem_alloc", "VkBootstrap", "stb", "nlohmann", "ogt_vox", "lua"}}},
    {"script", {{"script", "play", "core"}, {"vulkan", "SDL3", "imgui", "vk_mem_alloc", "VkBootstrap", "stb", "nlohmann", "ogt_vox", "lua", "lauxlib"}}},
    {"script_lua", {{"script_lua", "script", "play", "core"}, {"vulkan", "SDL3", "imgui", "vk_mem_alloc", "VkBootstrap", "stb", "nlohmann", "ogt_vox"}}},
    {"gpu", {{"gpu", "core"}, {"SDL3", "imgui", "entt", "stb", "ogt_vox"}}},
    {"render", {{"render", "gpu", "core"}, {"SDL3", "imgui", "entt", "stb", "vk_mem_alloc", "VkBootstrap", "ogt_vox"}}},
    {"present", {{"present", "gpu", "core"}, {"entt", "vk_mem_alloc", "VkBootstrap", "stb", "ogt_vox"}}},
    {"editor", {{"editor", "core"}, {"vulkan", "SDL3", "imgui_impl", "vk_mem_alloc", "VkBootstrap", "stb", "ogt_vox"}}},
    {"io", {{"io", "core"}, {"vulkan", "SDL3", "imgui", "entt", "vk_mem_alloc", "VkBootstrap"}}},
    {"app", {{"app", "editor", "render", "present", "io", "gpu", "script_lua", "script", "play", "core"}, {"vk_mem_alloc", "VkBootstrap", "stb", "ogt_vox", "lua", "lauxlib"}}},
};
const std::set<std::string> kEcsHeaders{"core/world.h", "core/systems.h", "core/components.h", "core/commands.h", "core/reflect.h"};

} // namespace

VX_TEST("rules.module_dependencies") {
    int files = 0;
    std::string problems;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(fs::path(VX_SOURCE_DIR) / "src")) {
        if (entry.path().extension() != ".h" && entry.path().extension() != ".cpp") continue;
        ++files;
        const std::string module = fs::relative(entry.path(), fs::path(VX_SOURCE_DIR) / "src").begin()->string(); // it may have folders
        const std::string file = entry.path().filename().string();
        CHECK_MSG(kRules.contains(module), "{} has no rule: add one here and to design 4.2", module);
        const Rule& rule = kRules.at(module);
        const auto report = [&](const std::string& include) { problems += "\n  " + module + "/" + file + " includes " + include; };

        std::ifstream stream(entry.path());
        for (std::string line; std::getline(stream, line);) {
            if (!line.starts_with("#include ")) continue;
            const std::string name = line.substr(10, line.find_first_of(">\"", 10) - 10);
            if (line[9] == '"') {
                const bool ecs = kEcsHeaders.contains(name);
                if (!rule.modules.contains(name.substr(0, name.find('/')))) report(name);
                if (module == "gpu" && ecs) report(name);
                if (module == "render" && ecs && file != "extract.cpp") report(name);
            } else if (std::any_of(rule.forbiddenLibraries.begin(), rule.forbiddenLibraries.end(),
                                   [&](const std::string& prefix) { return name.starts_with(prefix); })) {
                report(name);
            }
        }
    }
    CHECK(files > 30);
    CHECK_MSG(problems.empty(), "{}", problems);
}
