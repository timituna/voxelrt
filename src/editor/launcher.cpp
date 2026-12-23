#include "editor/launcher.h"

#include "core/world.h"
#include "editor/widgets.h"

#include <filesystem>
#include <utility>

#include <imgui_stdlib.h>

namespace vx::editor {

struct Launcher::State {
    std::string openPath, name = "My project", location;
    float voxelSize = kDefaultVoxelSize;
    std::string error;
    bool openRecovery = false;
    std::string recoveryName, savedAt, recoveredAt;
};

namespace {

void drawRecent(const std::vector<LauncherProject>& recent, LauncherOutput& out) {
    ImGui::SeparatorText("Recent projects");
    if (recent.empty()) ImGui::TextDisabled("None yet. Create one on the right.");
    if (!ImGui::BeginTable("recent", 2, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) return;
    ImGui::TableSetupColumn("project", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("actions", ImGuiTableColumnFlags_WidthFixed);
    for (const LauncherProject& project : recent) {
        ImGui::PushID(project.path.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(project.missing);
        const float line = ImGui::GetTextLineHeightWithSpacing();
        ImVec2 at = ImGui::GetCursorScreenPos(); // the two lines of text are drawn over the button
        if (ImGui::Selectable("##open", false, 0, ImVec2(0.0f, line * 2.0f))) out.open = project.path;
        const std::string title = project.name + (project.missing ? "  (not found)" : "");
        const std::string details = project.lastOpened + "   " + project.path;
        ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), title.c_str());
        ImGui::GetWindowDrawList()->AddText(ImVec2(at.x, at.y + line), ImGui::GetColorU32(ImGuiCol_TextDisabled), details.c_str());
        ImGui::EndDisabled();
        ImGui::TableNextColumn();
        if (project.missing) {
            if (ImGui::SmallButton("Locate...")) out.browse = FolderPurpose::LocateProject;
            ImGui::SetItemTooltip("Choose the folder where the project is now.");
            ImGui::SameLine();
        }
        if (ImGui::SmallButton("Remove from list")) out.forget = project.path;
        ImGui::SetItemTooltip("The project's files stay where they are.");
        ImGui::PopID();
    }
    ImGui::EndTable();
}

} // namespace

Launcher::Launcher(std::string defaultLocation) : state_(std::make_unique<State>()) {
    state_->location = std::move(defaultLocation);
}
Launcher::~Launcher() = default;

LauncherOutput Launcher::draw(const std::vector<LauncherProject>& recent) {
    LauncherOutput out;
    State& s = *state_;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoBringToFrontOnFocus;
    const float margin = ImGui::GetFontSize() * 2.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(margin, margin));
    ImGui::Begin("Launcher", nullptr, kFlags);
    ImGui::PopStyleVar();

    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.8f);
    ImGui::TextUnformatted("voxel-app");
    ImGui::PopFont();
    if (!s.error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, kErrorColor);
        ImGui::TextWrapped("%s", s.error.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Spacing();

    const float rightWidth = ImGui::GetFontSize() * 30.0f;
    const float leftWidth = ImGui::GetContentRegionAvail().x - rightWidth - margin;
    if (ImGui::BeginChild("left", ImVec2(leftWidth, 0.0f))) drawRecent(recent, out);
    ImGui::EndChild();
    ImGui::SameLine(0.0f, margin);
    if (ImGui::BeginChild("right", ImVec2(0.0f, 0.0f))) {
        const float browseWidth = ImGui::CalcTextSize("Browse...").x + ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetStyle().ItemSpacing.x;
        const auto folderField = [&](const char* label, const char* id, std::string& path, FolderPurpose purpose, ImGuiInputTextFlags flags) {
            rowLabel(label);
            ImGui::SetNextItemWidth(-browseWidth);
            const bool entered = ImGui::InputText(id, &path, flags);
            ImGui::SameLine();
            ImGui::PushID(id);
            if (ImGui::Button("Browse...")) out.browse = purpose;
            ImGui::PopID();
            return entered;
        };

        ImGui::SeparatorText("New project");
        rowLabel("Name");
        ImGui::InputText("##name", &s.name);
        folderField("Location", "##location", s.location, FolderPurpose::NewProjectLocation, 0);
        rowLabel("Voxel size");
        voxelSizeInput("##voxelSize", s.voxelSize);
        ImGui::SetItemTooltip("How large one voxel is, in metres. You can change it at any time.");
        const std::filesystem::path target = std::filesystem::path(s.location) / s.name;
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Folder: %s", target.string().c_str());
        ImGui::PopTextWrapPos();
        ImGui::BeginDisabled(s.name.empty() || s.location.empty());
        if (ImGui::Button("Create project")) out.create = NewProject{s.name, s.location, s.voxelSize};
        ImGui::EndDisabled();

        ImGui::Dummy(ImVec2(0.0f, margin * 0.5f));
        ImGui::SeparatorText("Open another project");
        const bool entered = folderField("Folder", "##open", s.openPath, FolderPurpose::OpenProject, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::BeginDisabled(s.openPath.empty());
        if (ImGui::Button("Open project") || (entered && !s.openPath.empty())) out.open = s.openPath;
        ImGui::EndDisabled();

        ImGui::Dummy(ImVec2(0.0f, margin * 0.5f));
        ImGui::Separator();
        if (ImGui::Button("Quit")) out.quit = true;
    }
    ImGui::EndChild();

    if (std::exchange(s.openRecovery, false)) ImGui::OpenPopup("Unsaved work found");
    ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Unsaved work found", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::Text("\"%s\" was not closed properly. There is an automatic copy that is newer\nthan the last save. Which one do you want to open?", s.recoveryName.c_str());
        ImGui::Spacing();
        const auto answer = [&](bool useRecovery) {
            out.useRecovery = useRecovery;
            ImGui::CloseCurrentPopup();
        };
        if (ImGui::Button(("Automatic copy, " + s.recoveredAt).c_str())) answer(true);
        ImGui::SetItemTooltip("Opens with unsaved changes: nothing is overwritten until you save.");
        ImGui::SameLine();
        if (ImGui::Button(("Last save, " + s.savedAt).c_str())) answer(false);
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::End();
    if (out.open || out.create) s.error.clear();
    return out;
}

void Launcher::showError(std::string message) {
    state_->error = std::move(message);
}

void Launcher::askAboutRecovery(std::string projectName, std::string savedAt, std::string recoveredAt) {
    state_->recoveryName = std::move(projectName);
    state_->savedAt = std::move(savedAt);
    state_->recoveredAt = std::move(recoveredAt);
    state_->openRecovery = true;
}

void Launcher::onFolderChosen(FolderPurpose purpose, std::string path) {
    if (purpose == FolderPurpose::NewProjectLocation) state_->location = std::move(path);
    else state_->openPath = std::move(path);
}

} // namespace vx::editor
