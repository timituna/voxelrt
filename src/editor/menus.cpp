// Menu bar, keyboard shortcuts and the modal dialogs of the editor.
#include "editor/panels.h"
#include "editor/widgets.h"

#include <format>

#include <imgui_stdlib.h>

namespace vx::editor {
namespace {

void fileMenu(const PanelContext& c) {
    const ProjectInfo& project = c.frame.project;
    const bool isEditing = !c.isPlaying();
    if (ImGui::MenuItem("Save", "Ctrl+S", false, !project.path.empty() && isEditing)) c.request(Request::Save);
    if (project.path.empty()) ImGui::SetItemTooltip("This is a built-in scene without a project folder.");
    else if (!isEditing) ImGui::SetItemTooltip("Stop the game first: what has changed in it is never saved.");
    if (ImGui::MenuItem("Open project...")) c.state.openOpenProject = true;
    if (ImGui::MenuItem("Import .vox...", nullptr, false, isEditing)) c.state.openImport = true;
    ImGui::SetItemTooltip("Adds a scene made with MagicaVoxel to this project.");
    if (ImGui::MenuItem("Capture...", nullptr, false, c.frame.play != PlayState::Playing)) whenSettled(c, [](const PanelContext& now) { now.state.openCapture = true; });
    ImGui::SetItemTooltip(c.frame.play == PlayState::Playing ? "Pause the game first." : "Makes a large, clean picture of what the camera sees.");
    if (ImGui::MenuItem("Project settings...", nullptr, false, isEditing)) c.state.openProjectSettings = true;
    ImGui::Separator();
    if (ImGui::MenuItem("Close project")) c.request(Request::CloseProject);
    if (ImGui::MenuItem("Quit", "Ctrl+Q")) c.request(Request::Quit);
}

bool mayUndo(const PanelContext& c) { // also what was not put down yet
    return c.frame.project.undo.has_value() || c.state.floating;
}
bool mayRedo(const PanelContext& c) {
    return c.frame.project.redo.has_value() && !c.state.floating;
}
void ungroupOrTakeOut(const PanelContext& c) {
    if (hasSelectedGroup(c)) ungroupSelected(c);
    else if (!c.state.openGroup.isNull() && !c.state.selection.empty()) takeOutSelected(c);
}

void editMenu(const PanelContext& c) {
    const ProjectInfo& project = c.frame.project;
    const Selection& selection = c.state.selection;
    const std::string undoText = c.state.floating ? "Undo " + c.state.floating->name : project.undo ? "Undo " + *project.undo : "Undo";
    const std::string redoText = mayRedo(c) ? "Redo " + *project.redo : "Redo";
    if (ImGui::MenuItem((undoText + "###undo").c_str(), "Ctrl+Z", false, mayUndo(c))) undo(c);
    if (ImGui::MenuItem((redoText + "###redo").c_str(), "Ctrl+Shift+Z", false, mayRedo(c))) c.request(Request::Redo);
    ImGui::Separator();
    if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, !selection.empty())) duplicateSelected(c, false);
    ImGui::SetItemTooltip("A copy of its own: changing one of them does not change the other.");
    if (ImGui::MenuItem("Duplicate linked", "Ctrl+Shift+D", false, hasSelectedGroup(c))) duplicateSelected(c, true);
    ImGui::SetItemTooltip("A copy of the group that shares its contents with the original: changing one of them changes both.");
    if (ImGui::MenuItem("Delete", "Del", false, !selection.empty())) deleteSelected(c);
    ImGui::Separator();
    if (ImGui::MenuItem("Group", "Ctrl+G", false, !selection.empty())) groupSelected(c);
    if (ImGui::MenuItem("Add to group...", nullptr, false, !selection.empty())) {
        c.state.tools.active = Tool::Select;
        c.state.tools.choosesGroup = true;
    }
    const bool takesOut = !hasSelectedGroup(c) && !c.state.openGroup.isNull() && !selection.empty();
    if (ImGui::MenuItem(takesOut ? "Take out of the group###ungroup" : "Ungroup###ungroup", "Ctrl+Shift+G", false, takesOut || hasSelectedGroup(c))) ungroupOrTakeOut(c);
    ImGui::Separator();
    if (ImGui::MenuItem(c.state.openGroup.isNull() ? "Select all loose voxels###all" : "Select all voxels of the group###all", "Ctrl+A")) selectAll(c);
    if (ImGui::MenuItem("Deselect", "Esc", false, !selection.empty())) deselect(c);
    if (ImGui::MenuItem("Close the group", "Esc", false, !c.state.openGroup.isNull())) leaveGroup(c);
}

void shortcuts(const PanelContext& c) {
    // Not in the middle of a drag, and not while typing: a text field has an undo of its own.
    if (isBusy(c.state) || ImGui::GetIO().WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) return;
    playShortcuts(c);
    constexpr ImGuiInputFlags kGlobal = ImGuiInputFlags_RouteGlobal;
    constexpr ImGuiInputFlags kRepeat = kGlobal | ImGuiInputFlags_Repeat;
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Q, kGlobal)) c.request(Request::Quit);
    if (c.isPlaying()) {
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, kGlobal)) c.notify("Stop the game first: what has changed in it is never saved.");
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) deselect(c);
        return;
    }
    if (mayUndo(c) && ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, kRepeat)) undo(c);
    if (mayRedo(c) && (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, kRepeat) ||
                       ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, kRepeat)))
        c.request(Request::Redo);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, kGlobal) && !c.frame.project.path.empty()) c.request(Request::Save);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_D, kGlobal)) duplicateSelected(c, false);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_D, kGlobal)) duplicateSelected(c, true);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_G, kGlobal)) groupSelected(c);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_G, kGlobal)) ungroupOrTakeOut(c);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_A, kGlobal)) selectAll(c);
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) deleteSelected(c);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { // back to the start, one step at a time
        if (c.state.tools.choosesGroup) c.state.tools.choosesGroup = false;
        else if (!c.state.openGroup.isNull()) leaveGroup(c);
        else if (!c.state.selection.empty()) deselect(c);
        else setTool(c, Tool::Select);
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
    rowLabel("Gravity");
    float gravity = c.world.gravity();
    if (ImGui::DragFloat("##gravity", &gravity, 0.05f, 0.0f, 1000.0f, "%.2f m/s²", ImGuiSliderFlags_AlwaysClamp)) c.change("Change gravity", {SetGravity{gravity}});
    ImGui::SetItemTooltip("How fast characters fall during play: 9.81 on Earth, 1.62 on the Moon.\nThe voxel size says how many voxels that are.");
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

void imageDialog(const PanelContext& c) {
    if (!beginDialog("Add an image", c.state.openImage)) return;
    if (const auto path = pathDialog(c, c.state.image.material.isNull() ? "A picture of everything around: PNG, JPEG or HDR file, twice as wide as high. It is copied into the project."
                                                                          : "PNG or JPEG file. It is copied into the project.", c.state.image.path, Request::BrowseForImage, "Add")) {
        c.out.importImage = c.state.image;
        c.out.importImage->path = *path;
    }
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
    if (!beginDialog("Notice", c.state.openProblems)) return;
    ImGui::TextUnformatted(c.state.problemsTitle.c_str());
    ImGui::Spacing();
    if (ImGui::BeginChild("list", ImVec2(ImGui::GetFontSize() * 44.0f, ImGui::GetFontSize() * 14.0f), ImGuiChildFlags_Borders)) {
        ImGui::PushTextWrapPos(0.0f);
        for (const std::string& line : c.state.problems) {
            ImGui::Bullet();
            ImGui::TextWrapped("%s", line.c_str());
        }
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
    if (ImGui::BeginMenu("Edit", !c.isPlaying())) {
        editMenu(c);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (ImGui::MenuItem("Reset layout")) c.state.resetLayout = true;
        ImGui::EndMenu();
    }
    drawPlayControls(c);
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
    imageDialog(c);
    unsavedDialog(c);
    problemsDialog(c);
    drawCaptureDialog(c);
    drawDeleteMaterialDialog(c);
    drawDeleteBlueprintDialog(c);
    drawNewScriptDialog(c);
    drawKeyDialog(c);
}

} // namespace vx::editor
