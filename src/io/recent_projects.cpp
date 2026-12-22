#include "io/recent_projects.h"

#include "core/log.h"
#include "io/files.h"
#include "io/json_visit.h"

#include <algorithm>

namespace vx::io {
namespace {
constexpr std::size_t kMostProjects = 30;
}

std::vector<RecentProject> loadRecentProjects(const std::filesystem::path& file) {
    std::vector<RecentProject> projects;
    std::error_code error;
    if (!std::filesystem::exists(file, error)) return projects;
    try {
        const std::vector<std::byte> bytes = readFile(file);
        const auto* text = reinterpret_cast<const char*>(bytes.data());
        const Json root = Json::parse(text, text + bytes.size());
        for (const Json& entry : root.at("projects"))
            projects.push_back({entry.at("name").get<std::string>(), entry.at("path").get<std::string>(), entry.at("lastOpened").get<int64_t>()});
    } catch (const std::exception&) {
        log::warn("{} is damaged; the list of recent projects starts again", file.string());
        projects.clear();
    }
    if (projects.size() > kMostProjects) projects.resize(kMostProjects);
    return projects;
}

void saveRecentProjects(const std::filesystem::path& file, const std::vector<RecentProject>& projects) {
    Json list = Json::array();
    for (const RecentProject& p : projects) list.push_back({{"name", p.name}, {"path", p.path.string()}, {"lastOpened", p.lastOpened}});
    try {
        replaceFile(file, Json{{"version", 1}, {"projects", list}}.dump(2, ' ', false, Json::error_handler_t::replace) + "\n");
    } catch (const std::exception& problem) {
        log::warn("cannot save the list of recent projects: {}", problem.what());
    }
}

void rememberProject(std::vector<RecentProject>& projects, RecentProject project) {
    std::erase_if(projects, [&](const RecentProject& p) { return p.path == project.path; });
    projects.insert(projects.begin(), std::move(project));
    if (projects.size() > kMostProjects) projects.resize(kMostProjects);
}

} // namespace vx::io
