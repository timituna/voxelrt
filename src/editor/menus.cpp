// Menu bar, keyboard shortcuts and the modal dialogs of the editor.
#include "editor/panels.h"
#include "editor/widgets.h"

#include <format>

#include <imgui_stdlib.h>

namespace vx::editor {
namespace {

void fileMenu(const PanelContext& c) {
    const ProjectInfo& project = c.frame.project;
    if (ImGui::MenuItem("Save", "Ctrl+S", false, !project.path.empty())) c.request(Request::Save);
    if (project.path.empty()) ImGui::SetItemTooltip("This is a built-in scene without a project folder.");
    if (ImGui::MenuItem("Open project...")) c.state.openOpenProject = true;
    if (ImGui::MenuItem("Import .vox...")) c.state.openImport = true;
    ImGui::SetItemTooltip("Adds a scene made with MagicaVoxel to this project.");
    if (ImGui::MenuItem("Project settings...")) c.state.openProjectSettings = true;
    ImGui::Separator();
    if (ImGui::MenuItem("Close project")) c.request(Request::CloseProject);
    if (ImGui::MenuItem("Quit", "Ctrl+Q")) c.request(Request::Quit);
}

void editMenu(const PanelContext& c) {
    const ProjectInfo& project = c.frame.project;
    const std::string undo = project.undo ? "Undo " + *project.undo : "Undo";
    const std::string redo = project.redo ? "Redo " + *project.redo : "Redo";
    if (ImGui::MenuItem((undo + "###undo").c_str(), "Ctrl+Z", false, project.undo.has_value())) c.request(Request::Undo);
    if (ImGui::MenuItem((redo + "###redo").c_str(), "Ctrl+Shift+Z", false, project.redo.has_value())) c.request(Request::Redo);
    ImGui::Separator();
    const bool voxels = hasSelectedVoxels(c.state), entity = !voxels && !c.state.selection.isNull() && c.state.selection != kLooseVoxels;
    if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, voxels || entity)) duplicateSelection(c, false);
    ImGui::SetItemTooltip("A copy of its own: changing one of them does not change the other.");
    if (ImGui::MenuItem("Duplicate linked", "Ctrl+Shift+D", false, entity)) duplicateSelection(c, true);
    ImGui::SetItemTooltip("A copy that shares its voxels with the original: changing one of them changes both.");
    if (ImGui::MenuItem("Delete", "Del", false, voxels || entity)) deleteSelection(c);
    ImGui::Separator();
    if (ImGui::MenuItem(voxels && isTargetGroup(c) ? "Add voxels to the group###group" : "Group voxels###group", "Ctrl+G", false, voxels)) groupSelection(c);
    if (ImGui::MenuItem(voxels ? "Take voxels out of the group###ungroup" : "Ungroup###ungroup", "Ctrl+Shift+G", false, canUngroup(c))) ungroupSelection(c);
    if (ImGui::MenuItem(c.state.openGroup.isNull() ? "Select all loose voxels###all" : "Select all voxels of the group###all", "Ctrl+A")) selectAll(c);
}

void shortcuts(const PanelContext& c) {
    // Not in the middle of a drag, and not while typing: a text field has an undo of its own.
    if (isBusy(c.state) || ImGui::GetIO().WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) return;
    constexpr ImGuiInputFlags kGlobal = ImGuiInputFlags_RouteGlobal;
    constexpr ImGuiInputFlags kRepeat = kGlobal | ImGuiInputFlags_Repeat;
    const ProjectInfo& project = c.frame.project;
    if (project.undo && ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, kRepeat)) c.request(Request::Undo);
    if (project.redo && (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, kRepeat) ||
                         ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, kRepeat)))
        c.request(Request::Redo);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, kGlobal) && !project.path.empty()) c.request(Request::Save);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Q, kGlobal)) c.request(Request::Quit);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_D, kGlobal)) duplicateSelection(c, false);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_D, kGlobal)) duplicateSelection(c, !hasSelectedVoxels(c.state));
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_G, kGlobal)) groupSelection(c);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_G, kGlobal)) ungroupSelection(c);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_A, kGlobal)) selectAll(c);
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) deleteSelection(c);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { // back to the start, one step at a time
        if (hasSelectedVoxels(c.state)) selectVoxels(c, {}, {});
        else if (c.state.tools.active != Tool::Select) c.state.tools.active = Tool::Select;
        else if (!c.state.selection.isNull()) c.state.selection = {};
        else if (!c.state.openGroup.isNull()) leaveGroup(c, false);
    }
}

void projectSettingsDialog(const PanelContext& c) {
    if (!beginDialog("Project settings", c.state.openProjectSettings)) return;
    ImGui::Dummy(ImVec2(ImGui::GetFontSize() * 26.0f, 0.0f));
    rowLabel("Name");
    ImGui::TextUnformatted(c.frame.project.name.c_str());
    rowLabel("Folder");
    ImGui::TextUnformatted(c.frame.project.path.empty() ? "(built-in scene)" : c.frame.project.path.c_str());
    rowLabel("Voxel size");
    float metres = c.world.voxelSize();
    if (voxelSizeInput("##voxelSize", metres)) c.change("Change voxel size", {SetVoxelSize{metres}});
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 27.0f);
    ImGui::TextDisabled("How large one voxel is. The scene looks the same at any size: everything is stored in voxels, so "
                        "only the measurements in metres change. 32 voxels are %s wide.", metresText(32.0f * c.world.voxelSize()).c_str());
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    if (ImGui::Button("Close") || escapePressed()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// A path to type or to browse for. Returns it when the user confirms.
std::optional<std::string> pathDialog(const PanelContext& c, const char* label, std::string& path, Request browse, const char* confirm) {
    ImGui::TextUnformatted(label);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 28.0f);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool entered = ImGui::InputText("##path", &path, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Browse...")) c.request(browse);
    ImGui::Spacing();
    ImGui::BeginDisabled(path.empty());
    const bool confirmed = ImGui::Button(confirm) || (entered && !path.empty());
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || escapePressed() || confirmed) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return confirmed ? std::optional(path) : std::nullopt;
}

void openProjectDialog(const PanelContext& c) {
    if (beginDialog("Open project", c.state.openOpenProject))
        c.out.openProject = pathDialog(c, "Folder of the project:", c.state.openPath, Request::BrowseForProject, "Open");
}

void importDialog(const PanelContext& c) {
    if (beginDialog("Import .vox", c.state.openImport))
        c.out.importVox = pathDialog(c, "MagicaVoxel file:", c.state.importPath, Request::BrowseForVoxFile, "Import");
}

void unsavedDialog(const PanelContext& c) {
    if (!beginDialog("Unsaved changes", c.state.openUnsaved)) return;
    ImGui::Text("Save the changes to \"%s\" before %s?", c.frame.project.name.c_str(), c.state.unsavedBefore.c_str());
    ImGui::Spacing();
    const auto answer = [&](UnsavedAnswer a) {
        c.out.unsavedAnswer = a;
        ImGui::CloseCurrentPopup();
    };
    ImGui::BeginDisabled(c.frame.project.path.empty());
    if (ImGui::Button("Save")) answer(UnsavedAnswer::Save);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Discard")) answer(UnsavedAnswer::Discard);
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || escapePressed()) answer(UnsavedAnswer::Cancel);
    ImGui::EndPopup();
}

void problemsDialog(const PanelContext& c) {
    if (!beginDialog("Problems", c.state.openProblems)) return;
    ImGui::TextUnformatted(c.state.problemsTitle.c_str());
    ImGui::Spacing();
    if (ImGui::BeginChild("list", ImVec2(ImGui::GetFontSize() * 44.0f, ImGui::GetFontSize() * 14.0f), ImGuiChildFlags_Borders)) {
        ImGui::PushTextWrapPos(0.0f);
        for (const std::string& line : c.state.problems) ImGui::BulletText("%s", line.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::EndChild();
    if (ImGui::Button("Close") || escapePressed()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

} // namespace

void drawMenuBar(const PanelContext& c) {
    shortcuts(c);
    if (!ImGui::BeginMainMenuBar()) return;
    if (ImGui::BeginMenu("File")) {
        fileMenu(c);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        editMenu(c);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (ImGui::MenuItem("Reset layout")) c.state.resetLayout = true;
        ImGui::EndMenu();
    }
    const std::string title = c.frame.project.name + (c.frame.project.unsaved ? " *" : "");
    ImGui::SetCursorPosX(ImGui::GetWindowWidth() - ImGui::CalcTextSize(title.c_str()).x - ImGui::GetStyle().ItemSpacing.x * 2.0f);
    ImGui::TextDisabled("%s", title.c_str());
    if (c.frame.project.unsaved) ImGui::SetItemTooltip("There are unsaved changes.");
    ImGui::EndMainMenuBar();
}

void drawDialogs(const PanelContext& c) {
    projectSettingsDialog(c);
    openProjectDialog(c);
    importDialog(c);
    unsavedDialog(c);
    problemsDialog(c);
    drawDeleteMaterialDialog(c);
}

} // namespace vx::editor
