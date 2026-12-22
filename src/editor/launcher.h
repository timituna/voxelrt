// The start screen (design v2 8.1): recent projects, open, create. Like the editor it only returns what
// the user wants; vx_app carries it out.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vx::editor {

struct LauncherProject {
    std::string name, path;
    std::string lastOpened; // ready to show
    bool missing = false;   // the folder is gone or is not a project
};

enum class FolderPurpose { OpenProject, NewProjectLocation, LocateProject };

struct NewProject {
    std::string name;
    std::string location; // the project gets a folder with its name in here
    float voxelSize;
};

struct LauncherOutput {
    std::optional<std::string> open;
    std::optional<NewProject> create;
    std::optional<std::string> forget; // remove this path from the list; never deletes files
    std::optional<FolderPurpose> browse;
    std::optional<bool> useRecovery;   // the answer to askAboutRecovery()
    bool quit = false;
};

class Launcher {
public:
    explicit Launcher(std::string defaultLocation);
    ~Launcher();

    LauncherOutput draw(const std::vector<LauncherProject>& recent);

    void showError(std::string message);
    void askAboutRecovery(std::string projectName, std::string savedAt, std::string recoveredAt);
    void onFolderChosen(FolderPurpose purpose, std::string path);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace vx::editor
