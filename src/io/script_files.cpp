#include "io/script_files.h"

#include "core/log.h"
#include "io/files.h"

#include <algorithm>
#include <format>
#include <stdexcept>

namespace vx::io {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kMostScripts = 2000;
constexpr std::uintmax_t kLargestScript = 4u << 20;

// A path as projects store them: below scripts/, without "..", and the same on every system.
bool isScriptPath(const std::string& path) {
    if (path.empty() || path.front() == '/' || path.find_first_of("\\:*?\"<>|") != std::string::npos) return false;
    for (const fs::path& part : fs::path(path))
        if (part.empty() || part.string().front() == '.') return false; // "..", hidden files
    return true;
}

} // namespace

std::vector<ScriptOnDisk> findScripts(const fs::path& project, const std::vector<std::string>& extensions) {
    std::vector<ScriptOnDisk> found;
    if (project.empty()) return found;
    const fs::path folder = project / kScriptFolder;
    std::error_code error;
    // Links to folders are not followed: they could lead anywhere, also back to where they are.
    for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, error), end; !error && it != end; it.increment(error)) {
        if (it->path().filename().string().starts_with('.')) { // the folder of a version control system, for example
            it.disable_recursion_pending();
            continue;
        }
        std::error_code problem; // of this file only
        if (!it->is_regular_file(problem) || std::find(extensions.begin(), extensions.end(), it->path().extension().string()) == extensions.end()) continue;
        ScriptOnDisk script{.path = it->path().lexically_relative(folder).generic_string(), .changed = it->last_write_time(problem), .size = 0};
        if (!problem) script.size = it->file_size(problem);
        if (!problem && isScriptPath(script.path)) found.push_back(std::move(script));
        if (found.size() == kMostScripts) break;
    }
    std::sort(found.begin(), found.end(), [](const ScriptOnDisk& a, const ScriptOnDisk& b) { return a.path < b.path; });
    return found;
}

std::optional<std::string> readScript(const fs::path& project, const std::string& path) {
    if (project.empty() || !isScriptPath(path)) return std::nullopt;
    const fs::path file = project / kScriptFolder / path;
    std::error_code error;
    if (!fs::is_regular_file(file, error) || fs::file_size(file, error) > kLargestScript || error) return std::nullopt;
    try {
        const std::vector<std::byte> bytes = readFile(file);
        return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

void createScript(const fs::path& project, const std::string& path, const std::string& text) {
    if (project.empty()) throw std::runtime_error("a built-in scene has no folder for scripts");
    if (!isScriptPath(path)) throw std::runtime_error(std::format("\"{}\" cannot be the name of a script", path));
    const fs::path file = project / kScriptFolder / path;
    std::error_code error;
    if (fs::exists(file, error)) throw std::runtime_error(std::format("there is a script {} already", path));
    fs::create_directories(file.parent_path(), error);
    if (error) throw std::runtime_error(std::format("cannot create {}: {}", file.parent_path().string(), error.message()));
    replaceFile(file, text);
}

void writeGeneratedFiles(const fs::path& project, const std::map<std::string, std::string>& files) {
    for (const auto& [path, text] : files) {
        const fs::path file = project / path;
        std::error_code error;
        try {
            if (fs::is_regular_file(file, error)) {
                const std::vector<std::byte> old = readFile(file);
                if (std::ranges::equal(old, bytesOf(text))) continue;
            }
            fs::create_directories(file.parent_path(), error);
            replaceFile(file, text);
        } catch (const std::runtime_error& problem) {
            log::warn("{}", problem.what());
            return; // the others would fail, too
        }
    }
}

} // namespace vx::io
