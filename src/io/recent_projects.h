// The launcher's list of recent projects, in the user's preferences folder (design v2 8.1).
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace vx::io {

struct RecentProject {
    std::string name;
    std::filesystem::path path;
    int64_t lastOpened = 0; // seconds since 1970
};

// Newest first. A missing or damaged list is an empty list.
std::vector<RecentProject> loadRecentProjects(const std::filesystem::path& file);
void saveRecentProjects(const std::filesystem::path& file, const std::vector<RecentProject>& projects); // logs failures

// Moves or adds the project to the front.
void rememberProject(std::vector<RecentProject>& projects, RecentProject project);

} // namespace vx::io
